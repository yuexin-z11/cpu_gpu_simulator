#pragma once
// one SIMT GPU core: round-robin warp scheduling, one instruction per warp
// per issue, coalesced memory access through the GPU L1

#include <cstdint>
#include <vector>

#include "socsim/config.hpp"
#include "socsim/memory_system.hpp"
#include "socsim/stats.hpp"
#include "socsim/types.hpp"
#include "socsim/warp.hpp"

namespace socsim {

class EventLog;

class GpuCore {
public:
    GpuCore(const GpuConfig& cfg, MemorySystem& mem, EventLog& log);

    // forgets any kernel, queue position, and stats, ready for a new program
    void reset();

    // reads the launch packet from memory and starts the kernel (single-launch path)
    void launch(Cycle now);

    // starts the next queued kernel if idle, then issues at most one warp instruction;
    // when a kernel finishes it writes the fence or bumps the queue's done count
    void step(Cycle now);

    bool busy() const { return busy_; }
    const GpuStats& stats() const { return stats_; }

private:
    // sets up warps for `pkt` and starts it at `now`
    void start(const LaunchPacket& pkt, bool from_queue, Cycle now);
    // ends the current kernel and tells the host
    void finish(Cycle now);
    void issue(Warp& w, Cycle now);
    // round-robin; returns size() if none ready
    std::uint32_t select_warp(Cycle now);

    GpuConfig cfg_;
    MemorySystem& mem_;
    EventLog& log_;
    std::vector<Warp> warps_;
    std::uint32_t rr_next_ = 0;
    bool busy_             = false;
    Cycle launch_cycle_    = 0;
    // whether the running kernel came from the queue (else the single-launch path)
    bool from_queue_ = false;
    // queued kernels started and finished so far
    std::uint32_t queue_head_ = 0;
    std::uint32_t queue_done_ = 0;
    // index of the running kernel, for the event log
    std::uint32_t kernel_index_ = 0;
    GpuStats stats_;
};

}  // namespace socsim
