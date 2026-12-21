#include "socsim/cpu_core.hpp"

#include "socsim/event_log.hpp"

#include <algorithm>

namespace socsim {

namespace {
// whether `op` reads rs1 (lui, auipc, jal, and the immediate CSR forms do not)
bool uses_rs1(Op op) {
    switch (op) {
    case Op::lui:
    case Op::auipc:
    case Op::jal:
    case Op::fence:
    case Op::ecall:
    case Op::ebreak:
    case Op::csrrwi:
    case Op::csrrsi:
    case Op::csrrci:
    case Op::invalid: return false;
    default: return true;
    }
}

// whether `op` reads rs2: branches, stores, and register-register ALU, mul, div
bool uses_rs2(Op op) {
    switch (op_class(op)) {
    case OpClass::store:
    case OpClass::mul:
    case OpClass::div: return true;
    case OpClass::branch: return is_conditional(op);
    case OpClass::alu:
        switch (op) {
        case Op::add:
        case Op::sub:
        case Op::sll:
        case Op::slt:
        case Op::sltu:
        case Op::xor_:
        case Op::srl:
        case Op::sra:
        case Op::or_:
        case Op::and_: return true;
        default: return false;
        }
    default: return false;
    }
}

// whether `op` writes rd: everything but branches, stores, fence, ecall, ebreak
bool writes_rd(Op op) {
    if (is_conditional(op)) return false;
    switch (op) {
    case Op::sb:
    case Op::sh:
    case Op::sw:
    case Op::fence:
    case Op::ecall:
    case Op::ebreak:
    case Op::invalid: return false;
    default: return true;
    }
}
}  // namespace

CpuCore::CpuCore(const CpuConfig& cfg, MemorySystem& mem, EventLog& log)
    : cfg_(cfg), mem_(mem), log_(log), predictor_(cfg.predictor, cfg.predictor_entries) {}

void CpuCore::reset(Addr entry, Addr stack_top) {
    regs_    = RegFile{};
    regs_.pc = entry;
    // sp
    regs_.x[2]       = stack_top;
    busy_until_      = 0;
    halted_          = false;
    doorbell_        = false;
    exit_code_       = 0;
    stats_           = CpuStats{};
    stats_.pipelined = cfg_.model == CpuModel::pipelined;
    ex_free_         = 0;
    mem_free_        = 0;
    fetch_ready_     = 0;
    reg_ready_.fill(0);
    predictor_.reset();
    prev_start_     = 0;
    prev_wait_      = false;
    prev_wait_load_ = false;
}

bool CpuCore::note_wait(const DecodedInst& inst, const ExecResult& r, Cycle start) {
    // a wait loop: loads of the fence or a queue counter, and the branch that follows them
    const bool wait_load = r.mem && !r.mem->is_write
                           && (r.mem->addr == mmio::kFence || r.mem->addr == mmio::kQueueDone
                               || r.mem->addr == mmio::kQueueTail);
    const bool wait      = wait_load || (prev_wait_load_ && is_conditional(inst.op));
    if (prev_wait_) stats_.fence_poll_cycles += start - prev_start_;
    prev_start_     = start;
    prev_wait_      = wait;
    prev_wait_load_ = wait_load;
    return wait;
}

Cycle CpuCore::cost(const DecodedInst& inst) const {
    switch (op_class(inst.op)) {
    // multiply and divide take longer than simple alu ops
    case OpClass::mul: return cfg_.mul_cycles;
    case OpClass::div: return cfg_.div_cycles;
    // branches and jumps
    case OpClass::branch: return cfg_.branch_cycles;
    // alu, load/store issue, and system ops take one alu slot
    default: return cfg_.alu_cycles;
    }
}

void CpuCore::handle_ecall() {
    // a7 (x17) holds the syscall number, 93 = exit
    if (regs_.x[17] == 93) {
        halted_ = true;
        // a0 (x10) holds the exit code
        exit_code_ = regs_.x[10];
    }
}

bool CpuCore::step(Cycle now) {
    if (halted_) return false;
    return cfg_.model == CpuModel::pipelined ? step_pipelined(now) : step_simple(now);
}

bool CpuCore::step_simple(Cycle now) {
    // still busy with the previous instruction
    if (now < busy_until_) return true;

    // fetch and decode the instruction at pc
    const Word raw         = mem_.data().read32(regs_.pc);
    const DecodedInst inst = decode(raw);

    // the CPU has no CSRs (lane id etc. are GPU-only)
    auto no_csrs       = [](std::uint16_t) -> std::optional<Word> { return std::nullopt; };
    const ExecResult r = execute(inst, regs_, mem_.data(), no_csrs);

    // time in a wait loop is counted as waiting, not as stalls
    const bool waiting = note_wait(inst, r, now);

    // time for this instruction: issue cost plus any memory latency
    Cycle t = cost(inst);
    if (r.mem) {
        // the executor does not know who issued the request
        MemRequest req  = *r.mem;
        req.source      = Requester::cpu;
        const Cycle lat = mem_.access(now, req);
        t += lat;
        if (!waiting) stats_.mem_stall_cycles += lat;
        // a store to the doorbell starts the GPU
        if (req.is_write && req.addr == mmio::kDoorbell) doorbell_ = true;
    }
    busy_until_ = now + t;

    if (r.is_ecall) handle_ecall();

    // move to the next instruction
    regs_.pc = r.next_pc;
    ++stats_.instructions;
    stats_.cycles = busy_until_;
    return !halted_;
}

// pipelined timing, IF ID EX MEM WB with full forwarding and blocking caches:
// an instruction enters EX once EX is free, its operands can be forwarded, and the
// front end has refilled after a wrong guess; it executes (and touches memory) at its
// EX start, or at its MEM start for loads and stores
bool CpuCore::step_pipelined(Cycle now) {
    if (now < busy_until_) return true;

    const DecodedInst inst = decode(mem_.data().read32(regs_.pc));
    const OpClass cls      = op_class(inst.op);
    const bool is_mem      = cls == OpClass::load || cls == OpClass::store;

    // operands: forwarded results are usable from reg_ready_ on (x0 is always ready)
    Cycle operands = 0;
    if (uses_rs1(inst.op)) operands = std::max(operands, reg_ready_[inst.rs1]);
    if (uses_rs2(inst.op)) operands = std::max(operands, reg_ready_[inst.rs2]);
    const Cycle in_order = std::max(ex_free_, fetch_ready_);
    const Cycle ex       = std::max(in_order, operands);
    // mul and div hold EX for their whole latency; the rest take one cycle
    const Cycle ex_cycles = cost(inst);
    // MEM starts when EX is done and the instruction ahead has left MEM
    const Cycle mem_start = std::max(ex + ex_cycles, mem_free_);

    // wait until the cycle this instruction acts, so memory sees it at the right time
    const Cycle act = is_mem ? mem_start : ex;
    if (act > now) {
        busy_until_ = act;
        return true;
    }

    auto no_csrs       = [](std::uint16_t) -> std::optional<Word> { return std::nullopt; };
    const ExecResult r = execute(inst, regs_, mem_.data(), no_csrs);
    // time in a wait loop is counted as waiting, not as stalls
    const bool waiting = note_wait(inst, r, ex);

    // MEM stage time: a load waits for its data; a store goes to a store buffer
    Cycle mem_cycles = 1;
    Cycle load_ready = 0;
    if (r.mem) {
        MemRequest req  = *r.mem;
        req.source      = Requester::cpu;
        const Cycle lat = mem_.access(now, req);
        if (req.is_write && req.addr == mmio::kDoorbell) doorbell_ = true;
        if (!req.is_write) {
            mem_cycles = lat;
            load_ready = mem_start + lat;
            // cycles beyond a 1-cycle hit hold up the pipeline
            if (!waiting) stats_.mem_stall_cycles += lat - 1;
        }
    }
    // structural waits for a busy MEM stage count as memory stalls too
    if (!waiting) {
        stats_.mem_stall_cycles += mem_start - (ex + ex_cycles);
        stats_.data_stall_cycles += ex - in_order;
    }

    // result available for forwarding: loads at the end of MEM, the rest at the end of EX
    if (writes_rd(inst.op) && inst.rd != 0)
        reg_ready_[inst.rd] = (cls == OpClass::load) ? load_ready : ex + ex_cycles;

    // branches resolve at the end of EX; a wrong (or no) guess refills IF and ID
    if (is_control(inst.op)) {
        ++stats_.branches;
        const std::optional<Addr> guess = predictor_.predict(regs_.pc, inst.op);
        if (!guess || *guess != r.next_pc) {
            ++stats_.mispredicts;
            fetch_ready_ = ex + ex_cycles + cfg_.mispredict_penalty;
            if (!waiting) stats_.branch_stall_cycles += cfg_.mispredict_penalty;
        }
        predictor_.update(regs_.pc, inst.op, r.next_pc);
    }

    // the next instruction may enter EX once this one moves on to MEM
    ex_free_    = mem_start;
    mem_free_   = mem_start + mem_cycles;
    busy_until_ = std::max(ex_free_, fetch_ready_);

    if (r.is_ecall) handle_ecall();
    regs_.pc = r.next_pc;
    ++stats_.instructions;
    // the last instruction is done when it leaves MEM (writeback overlaps)
    stats_.cycles = mem_free_;
    return !halted_;
}

}  // namespace socsim
