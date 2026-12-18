#pragma once
// runs one simulation with event recording on and answers "what was happening at cycle X"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "socsim/config.hpp"
#include "socsim/event_log.hpp"
#include "socsim/stats.hpp"

namespace gui {

// one GPU kernel's start and end, in cycles
struct KernelSpan {
    socsim::Cycle launch = 0;
    socsim::Cycle done   = 0;
};

// where the run's phases start and end, in cycles
struct Phases {
    // first launch and last completion; both 0 if the program never launched a kernel
    socsim::Cycle launch      = 0;
    socsim::Cycle kernel_done = 0;
    socsim::Cycle end         = 0;
    // every kernel, in launch order
    std::vector<KernelSpan> kernels;
};

// hits and misses of one cache, counted up to some cycle
struct HitMiss {
    std::uint64_t hits   = 0;
    std::uint64_t misses = 0;
};

// cumulative hit rate of each cache over the run, sampled for plotting
struct HitRateSeries {
    std::vector<double> cycle;
    // index = cache id (0 cpu L1, 1 gpu L1, 2 L2); NaN until the cache is first used
    std::array<std::vector<double>, 3> rate;
};

class Replay {
public:
    // runs `program` on `cfg` to completion with the event log enabled
    void load(const socsim::ChipConfig& cfg, const std::string& program);

    bool loaded() const { return loaded_; }
    const socsim::RunResult& result() const { return result_; }
    const socsim::ChipConfig& config() const { return cfg_; }
    const std::string& program() const { return program_; }
    const Phases& phases() const { return phases_; }

    // playback position, in simulated cycles (clamped to the end of the run)
    socsim::Cycle cursor() const { return cursor_; }
    void step(socsim::Cycle cycles);
    void seek(socsim::Cycle cycle);
    // advances by `seconds` of wall time at cycles_per_second, keeping the fraction,
    // so slow speeds still move; stops playing at the end
    void advance(double seconds);

    // warps that issued at least once in this run
    std::uint32_t num_warps() const { return static_cast<std::uint32_t>(issues_.size()); }
    // active lane mask of `warp` at its latest issue at or before the cursor (0 if none yet)
    std::uint32_t lane_mask(std::uint32_t warp) const;
    // cycle of that latest issue, or 0 if the warp has not issued yet
    socsim::Cycle last_issue(std::uint32_t warp) const;
    // hits and misses of cache `id` (0 cpu L1, 1 gpu L1, 2 L2) at or before the cursor
    HitMiss cache_counts(std::uint32_t id) const;
    const HitRateSeries& hit_rates() const { return hit_rates_; }

    bool playing            = false;
    float cycles_per_second = 2000.0f;

private:
    struct Issue {
        socsim::Cycle cycle;
        std::uint32_t mask;
    };

    // index of the latest issue of `warp` at or before the cursor, or -1
    std::ptrdiff_t issue_index(std::uint32_t warp) const;

    socsim::ChipConfig cfg_;
    std::string program_;
    socsim::RunResult result_;
    Phases phases_;
    // per warp, sorted by cycle
    std::vector<std::vector<Issue>> issues_;
    // per cache id, sorted cycles of each hit and each miss
    std::array<std::vector<socsim::Cycle>, 3> hit_cycles_;
    std::array<std::vector<socsim::Cycle>, 3> miss_cycles_;
    HitRateSeries hit_rates_;
    socsim::Cycle cursor_ = 0;
    // fractional cycles left over from advance()
    double carry_ = 0.0;
    bool loaded_  = false;
};

}  // namespace gui
