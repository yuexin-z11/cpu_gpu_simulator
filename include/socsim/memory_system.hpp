#pragma once
// routes requests through L1 -> shared L2 -> DRAM and returns latency

#include "socsim/cache.hpp"
#include "socsim/config.hpp"
#include "socsim/dram.hpp"
#include "socsim/event_log.hpp"
#include "socsim/flat_memory.hpp"
#include "socsim/types.hpp"

namespace socsim {

class MemorySystem {
public:
    explicit MemorySystem(const ChipConfig& cfg);

    // timing only: returns the number of cycles the request takes when
    // issued at `now`. the caller reads/writes data through data()
    Cycle access(Cycle now, const MemRequest& req);

    FlatMemory& data() { return data_; }
    const FlatMemory& data() const { return data_; }

    const Cache& cpu_l1() const { return cpu_l1_; }
    const Cache& gpu_l1() const { return gpu_l1_; }
    const Cache& l2() const { return l2_; }
    const Dram& dram() const { return dram_; }

    // sends cache and DRAM events to `log` (the Simulator's); nullptr turns it off
    void set_event_log(EventLog* log) { log_ = log; }

private:
    // records one lookup: id 0 = cpu L1, 1 = gpu L1, 2 = L2
    void record_cache(Cycle when, std::uint32_t id, bool hit);

    FlatMemory data_;
    Cache cpu_l1_;
    Cache gpu_l1_;
    Cache l2_;
    Dram dram_;
    EventLog* log_ = nullptr;
};

}  // namespace socsim
