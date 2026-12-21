#include "socsim/gpu_core.hpp"

#include <algorithm>
#include <stdexcept>

#include "socsim/coalescer.hpp"
#include "socsim/decoder.hpp"
#include "socsim/event_log.hpp"

namespace socsim {

namespace {
// GPU lane stacks sit above the CPU stack (link.ld: __stack_top = 0x00F00000)
constexpr Addr kGpuStackBase = 0x00F0'0000;
// 1 KB per lane
constexpr std::uint32_t kLaneStackBytes = 0x400;
}  // namespace

GpuCore::GpuCore(const GpuConfig& cfg, MemorySystem& mem, EventLog& log)
    : cfg_(cfg), mem_(mem), log_(log) {}

namespace {
// reads the 3-word launch packet at `at`, in struct order
LaunchPacket read_packet(const FlatMemory& m, Addr at) {
    LaunchPacket pkt;
    pkt.kernel_entry = m.read32(at + 0);
    pkt.args_ptr     = m.read32(at + 4);
    pkt.num_warps    = m.read32(at + 8);
    return pkt;
}
}  // namespace

void GpuCore::reset() {
    warps_.clear();
    rr_next_      = 0;
    busy_         = false;
    launch_cycle_ = 0;
    from_queue_   = false;
    queue_head_   = 0;
    queue_done_   = 0;
    kernel_index_ = 0;
    stats_        = GpuStats{};
}

void GpuCore::launch(Cycle now) {
    // a doorbell while a kernel runs is ignored
    if (busy_) return;
    start(read_packet(mem_.data(), mmio::kLaunchPacket), false, now);
}

void GpuCore::start(const LaunchPacket& pkt, bool from_queue, Cycle now) {
    // one Warp per requested warp, each with warp_size lanes
    warps_.clear();
    for (std::uint32_t w = 0; w < pkt.num_warps; ++w) {
        warps_.emplace_back(w, cfg_.warp_size);
        // each warp gets its own block of lane stacks
        const Addr base = kGpuStackBase + w * cfg_.warp_size * kLaneStackBytes;
        warps_.back().launch(pkt.kernel_entry, pkt.args_ptr, base, kLaneStackBytes);
    }

    rr_next_      = 0;
    launch_cycle_ = now;
    from_queue_   = from_queue;
    if (stats_.kernels == 0 && kernel_index_ == 0) stats_.first_launch = now;
    busy_ = true;
    log_.record(now, EventKind::kernel_start, kernel_index_, pkt.num_warps);
    // a kernel with no warps is done at once
    if (warps_.empty()) finish(now);
}

void GpuCore::finish(Cycle now) {
    if (from_queue_) {
        // one more queued kernel done; the host waits until this reaches its tail
        mem_.data().write32(mmio::kQueueDone, ++queue_done_);
    } else {
        // tell the CPU the kernel is done
        mem_.data().write32(mmio::kFence, mmio::kFenceDone);
    }
    // launch to completion, added up over kernels
    stats_.cycles += now - launch_cycle_;
    ++stats_.kernels;
    stats_.last_done = now;
    busy_            = false;
    log_.record(now, EventKind::kernel_done, kernel_index_, 0);
    ++kernel_index_;
}

std::uint32_t GpuCore::select_warp(Cycle now) {
    const std::uint32_t n = static_cast<std::uint32_t>(warps_.size());
    for (std::uint32_t k = 0; k < n; ++k) {
        // start at rr_next_ and wrap around the end
        const std::uint32_t i = (rr_next_ + k) % n;
        const Warp& w         = warps_[i];
        // skip finished warps and warps still waiting on memory
        if (w.done() || w.ready_at > now) continue;
        // next search starts after this warp
        rr_next_ = (i + 1) % n;
        return i;
    }
    // no warp can issue this cycle
    return n;
}

void GpuCore::issue(Warp& w, Cycle now) {
    // every active lane runs the same instruction
    const Addr pc                           = w.next_pc();
    const std::vector<std::uint32_t> active = w.active_lanes();
    const DecodedInst inst                  = decode(mem_.data().read32(pc));

    // which lanes run this instruction, as bits (lane i -> bit i)
    // taken now, before any lane can finish
    std::uint32_t mask = 0;
    for (std::uint32_t lane : active)
        mask |= 1u << lane;

    // memory requests from this instruction, one per lane, before coalescing
    std::vector<MemRequest> lane_reqs;

    for (std::uint32_t lane : active) {
        RegFile& r = w.lane(lane);

        // each lane sees its own identity through the read-only CSRs
        auto csrs = [&](std::uint16_t c) -> std::optional<Word> {
            if (c == csr::kLaneId) return lane;
            if (c == csr::kWarpId) return w.id();
            if (c == csr::kBlockSize) return cfg_.warp_size;
            return std::nullopt;
        };

        const ExecResult res = execute(inst, r, mem_.data(), csrs);
        // the GPU has no operating system or memory ordering instructions
        if (res.is_ecall || res.is_ebreak || res.is_fence) {
            throw std::runtime_error("ecall/ebreak/fence not supported on the GPU");
        }
        if (res.mem) {
            MemRequest q = *res.mem;
            q.source     = Requester::gpu;
            lane_reqs.push_back(q);
        }

        // move this lane on; returning to the sentinel ends the lane
        r.pc = res.next_pc;
        if (r.pc == Warp::kExitSentinel) w.finish_lane(lane);
    }

    // one issue slot for the instruction itself
    Cycle t = 1;
    if (!lane_reqs.empty()) {
        // merge lanes that touch the same cache line
        const std::vector<MemRequest> lines =
            coalesce(lane_reqs, mem_.gpu_l1().config().line_bytes);
        // the warp waits for its slowest line
        Cycle worst = 0;
        for (const MemRequest& q : lines)
            worst = std::max(worst, mem_.access(now, q));
        t += worst;
        ++stats_.warp_mem_instructions;
        stats_.cache_line_requests += lines.size();
    }
    // the warp cannot issue again until this instruction is done
    w.ready_at = now + t;

    ++stats_.warp_instructions;
    // for divergence efficiency: active lanes / warp size
    stats_.active_lane_sum += active.size();
    // record which lanes issued, for the replay window
    log_.record(now, EventKind::warp_issue, w.id(), mask);
}

void GpuCore::step(Cycle now) {
    if (!busy_) {
        // idle: start the next queued kernel, if the host has submitted one
        const std::uint32_t tail = mem_.data().read32(mmio::kQueueTail);
        if (queue_head_ == tail) return;
        const Addr slot = mmio::kQueue + (queue_head_ % mmio::kQueueSlots) * mmio::kQueueSlotBytes;
        ++queue_head_;
        start(read_packet(mem_.data(), slot), true, now);
        if (!busy_) return;
    }
    const std::uint32_t i = select_warp(now);
    if (i < warps_.size()) issue(warps_[i], now);

    // the kernel ends when every warp is done and its last instruction has finished
    for (const Warp& w : warps_) {
        if (!w.done()) return;
        if (w.ready_at > now) return;
    }

    finish(now);
}

}  // namespace socsim
