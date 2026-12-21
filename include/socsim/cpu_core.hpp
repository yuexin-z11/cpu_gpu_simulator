#pragma once
// in-order RV32IM CPU, timed either one instruction at a time (simple) or as a
// 5-stage pipeline with forwarding, hazards, and branch prediction (pipelined)

#include <array>

#include "socsim/branch_predictor.hpp"
#include "socsim/config.hpp"
#include "socsim/executor.hpp"
#include "socsim/memory_system.hpp"
#include "socsim/stats.hpp"
#include "socsim/types.hpp"

namespace socsim {

class EventLog;

class CpuCore {
public:
    CpuCore(const CpuConfig& cfg, MemorySystem& mem, EventLog& log);

    void reset(Addr entry, Addr stack_top);

    // runs one instruction if the core is not stalled. returns false once
    // the program has exited (ecall exit)
    bool step(Cycle now);

    bool halted() const { return halted_; }
    std::uint32_t exit_code() const { return exit_code_; }

    // set when the host stores to mmio::kDoorbell; cleared by the Simulator
    bool doorbell_rung() const { return doorbell_; }
    void clear_doorbell() { doorbell_ = false; }

    const CpuStats& stats() const { return stats_; }

private:
    Cycle cost(const DecodedInst& inst) const;
    void handle_ecall();
    bool step_simple(Cycle now);
    bool step_pipelined(Cycle now);
    // whether the instruction just run is part of a loop waiting for the GPU, and charges
    // the time since the previous instruction started to fence_poll_cycles when that one was
    bool note_wait(const DecodedInst& inst, const ExecResult& r, Cycle start);

    CpuConfig cfg_;
    MemorySystem& mem_;
    // kept for CPU events in the replay; nothing is recorded from the CPU yet
    [[maybe_unused]] EventLog& log_;
    RegFile regs_;
    Cycle busy_until_        = 0;
    bool halted_             = false;
    bool doorbell_           = false;
    std::uint32_t exit_code_ = 0;
    CpuStats stats_;

    // pipelined model: earliest cycle the next instruction can start EX (the one
    // ahead has moved on to MEM), and earliest cycle MEM is free
    Cycle ex_free_  = 0;
    Cycle mem_free_ = 0;
    // earliest EX start for the instruction after a wrong guess (fetch refill)
    Cycle fetch_ready_ = 0;
    // cycle each register's newest value can be forwarded into EX
    std::array<Cycle, 32> reg_ready_{};
    BranchPredictor predictor_;

    // wait-loop tracking: when the previous instruction started, whether it was in a
    // wait loop, and whether it was a load of the fence or a queue counter
    Cycle prev_start_    = 0;
    bool prev_wait_      = false;
    bool prev_wait_load_ = false;
};

}  // namespace socsim
