#pragma once
// where a run's cycles went, and hints that point at the likely cause of slow parts

#include <cstdint>
#include <string>
#include <vector>

#include "socsim/stats.hpp"

namespace socsim {

struct Breakdown {
    // the whole run by phase; these four add up to total_cycles
    std::uint64_t cpu_setup   = 0;
    std::uint64_t gpu_kernels = 0;
    std::uint64_t cpu_between = 0;
    std::uint64_t cpu_check   = 0;

    // the CPU's cycles by what it was doing; these five add up to cpu.cycles
    std::uint64_t cpu_working       = 0;
    std::uint64_t cpu_waiting_gpu   = 0;
    std::uint64_t cpu_memory_stalls = 0;
    std::uint64_t cpu_data_stalls   = 0;
    std::uint64_t cpu_branch_stalls = 0;

    // the GPU's kernel cycles: issuing one warp instruction, or every warp waiting
    // (on memory, or already finished); these two add up to gpu.cycles
    std::uint64_t gpu_issuing = 0;
    std::uint64_t gpu_waiting = 0;
    // issued lane slots that did no work because of divergence
    std::uint64_t gpu_idle_lane_slots = 0;
};

// one suggestion: a short name, then what was seen and what to try
struct Hint {
    std::string title;
    std::string detail;
};

Breakdown breakdown(const RunResult& r, std::uint32_t warp_size);

// rules over the result; an empty list means nothing stood out
std::vector<Hint> hints(const RunResult& r, std::uint32_t warp_size);

// the breakdown and hints as text, for `socsim run`
std::string format_breakdown(const RunResult& r, std::uint32_t warp_size);

}  // namespace socsim
