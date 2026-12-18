#include "socsim/memory_system.hpp"

namespace socsim {

MemorySystem::MemorySystem(const ChipConfig& cfg)
    : cpu_l1_("cpu_l1", cfg.cpu_l1),
      gpu_l1_("gpu_l1", cfg.gpu_l1),
      l2_("l2", cfg.l2),
      dram_(cfg.dram) {}

Cycle MemorySystem::access(Cycle now, const MemRequest& req) {
    // control registers are not cached
    if (req.addr == mmio::kDoorbell || req.addr == mmio::kFence || req.addr == mmio::kQueueTail
        || req.addr == mmio::kQueueDone)
        return 1;

    // each side has its own L1
    Cache& l1 = (req.source == Requester::gpu) ? gpu_l1_ : cpu_l1_;

    // L1: wait for its port (one line at a time), then look up the tag
    const Cycle l1_start = l1.reserve_port(now);
    Cycle t              = (l1_start - now) + l1.config().hit_latency;
    const bool l1_hit    = l1.access(req.addr, req.is_write);
    record_cache(l1_start, req.source == Requester::gpu ? 1u : 0u, l1_hit);
    if (l1_hit) return t;

    // L1 miss -> shared L2; its port is free only after the L1 lookup is done
    const Cycle l2_start = l2_.reserve_port(now + t);
    t                    = (l2_start - now) + l2_.config().hit_latency;
    const bool l2_hit    = l2_.access(req.addr, req.is_write);
    record_cache(l2_start, 2u, l2_hit);
    if (l2_hit) return t;

    // L2 miss -> DRAM fetches one full L2 line, starting after the L1 and L2 lookups
    const std::uint32_t line = l2_.config().line_bytes;
    const Cycle done         = dram_.access(now + t, line);
    if (log_) log_->record(now + t, EventKind::dram_access, 0, line);
    // dram returns a finish time, so turn it back into a latency
    return done - now;
}

void MemorySystem::record_cache(Cycle when, std::uint32_t id, bool hit) {
    if (log_) log_->record(when, EventKind::cache_access, id, hit ? 1u : 0u);
}

}  // namespace socsim
