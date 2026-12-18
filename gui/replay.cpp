// runs one simulation with event recording on and answers "what was happening at cycle X"

#include "replay.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "socsim/simulator.hpp"

namespace gui {

namespace {
// points per curve in the hit-rate plot
constexpr std::size_t kSamples = 400;

// how many of the sorted `cycles` are at or before `c`
std::uint64_t count_upto(const std::vector<socsim::Cycle>& cycles, socsim::Cycle c) {
    return static_cast<std::uint64_t>(std::upper_bound(cycles.begin(), cycles.end(), c)
                                      - cycles.begin());
}
}  // namespace

void Replay::load(const socsim::ChipConfig& cfg, const std::string& program) {
    socsim::Simulator sim(cfg);
    sim.event_log().set_enabled(true);
    sim.load_program(program);
    const socsim::RunResult result = sim.run();

    // sort the log into per-warp issues and per-cache hit/miss times
    Phases phases;
    phases.end = result.total_cycles;
    std::vector<std::vector<Issue>> issues;
    std::array<std::vector<socsim::Cycle>, 3> hits, misses;
    for (const socsim::Event& e : sim.event_log().events()) {
        switch (e.kind) {
        // kernels run one at a time, so each done closes the latest start
        case socsim::EventKind::kernel_start:
            phases.kernels.push_back(KernelSpan{e.cycle, e.cycle});
            break;
        case socsim::EventKind::kernel_done:
            if (!phases.kernels.empty()) phases.kernels.back().done = e.cycle;
            break;
        case socsim::EventKind::warp_issue:
            if (e.id >= issues.size()) issues.resize(e.id + 1);
            issues[e.id].push_back(Issue{e.cycle, e.value});
            break;
        case socsim::EventKind::cache_access:
            if (e.id < 3) (e.value ? hits : misses)[e.id].push_back(e.cycle);
            break;
        default: break;
        }
    }
    if (!phases.kernels.empty()) {
        phases.launch      = phases.kernels.front().launch;
        phases.kernel_done = phases.kernels.back().done;
    }
    // port queueing can record a lookup later than the next request's start, so sort
    for (auto& w : issues)
        std::stable_sort(w.begin(), w.end(),
                         [](const Issue& a, const Issue& b) { return a.cycle < b.cycle; });
    for (std::size_t id = 0; id < 3; ++id) {
        std::sort(hits[id].begin(), hits[id].end());
        std::sort(misses[id].begin(), misses[id].end());
    }

    // cumulative hit rate at evenly spaced cycles across the run
    HitRateSeries series;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (std::size_t i = 0; i <= kSamples; ++i) {
        const auto c = static_cast<socsim::Cycle>(static_cast<double>(phases.end) * i / kSamples);
        series.cycle.push_back(static_cast<double>(c));
        for (std::size_t id = 0; id < 3; ++id) {
            const double h = static_cast<double>(count_upto(hits[id], c));
            const double m = static_cast<double>(count_upto(misses[id], c));
            series.rate[id].push_back(h + m > 0 ? h / (h + m) : nan);
        }
    }

    // swap everything in only after the run succeeded
    cfg_         = cfg;
    program_     = program;
    result_      = result;
    phases_      = phases;
    issues_      = std::move(issues);
    hit_cycles_  = std::move(hits);
    miss_cycles_ = std::move(misses);
    hit_rates_   = std::move(series);
    cursor_      = 0;
    carry_       = 0.0;
    playing      = false;
    loaded_      = true;
}

void Replay::step(socsim::Cycle cycles) {
    seek(cursor_ + cycles);
}

void Replay::seek(socsim::Cycle cycle) {
    cursor_ = std::min(cycle, phases_.end);
    carry_  = 0.0;
}

void Replay::advance(double seconds) {
    if (!loaded_ || !playing) return;
    const double cycles = seconds * cycles_per_second + carry_;
    const auto whole    = static_cast<socsim::Cycle>(std::floor(cycles));
    const double rest   = cycles - static_cast<double>(whole);
    seek(cursor_ + whole);
    carry_ = rest;
    if (cursor_ >= phases_.end) playing = false;
}

std::ptrdiff_t Replay::issue_index(std::uint32_t warp) const {
    if (warp >= issues_.size()) return -1;
    const std::vector<Issue>& w = issues_[warp];
    // first issue after the cursor; the one before it is the latest at or before
    const auto it = std::upper_bound(w.begin(), w.end(), cursor_,
                                     [](socsim::Cycle c, const Issue& i) { return c < i.cycle; });
    return (it - w.begin()) - 1;
}

std::uint32_t Replay::lane_mask(std::uint32_t warp) const {
    const std::ptrdiff_t i = issue_index(warp);
    return i < 0 ? 0u : issues_[warp][static_cast<std::size_t>(i)].mask;
}

socsim::Cycle Replay::last_issue(std::uint32_t warp) const {
    const std::ptrdiff_t i = issue_index(warp);
    return i < 0 ? 0 : issues_[warp][static_cast<std::size_t>(i)].cycle;
}

HitMiss Replay::cache_counts(std::uint32_t id) const {
    if (id >= 3) return {};
    return HitMiss{count_upto(hit_cycles_[id], cursor_), count_upto(miss_cycles_[id], cursor_)};
}

}  // namespace gui
