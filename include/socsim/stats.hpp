#pragma once
// results of one simulation run

#include <cstdint>
#include <string>
#include <vector>

#include "socsim/cache.hpp"
#include "socsim/dram.hpp"

namespace socsim {

struct CpuStats {
    std::uint64_t instructions = 0;
    std::uint64_t cycles       = 0;
    // memory stalls outside the wait loops below
    std::uint64_t mem_stall_cycles = 0;
    // cycles spent in a loop polling the fence or the queue counters, waiting for the GPU
    std::uint64_t fence_poll_cycles = 0;
    // the rest is filled in by the pipelined model only
    bool pipelined = false;
    // branches and jumps executed
    std::uint64_t branches = 0;
    // of those, how many had the next pc guessed wrong (every one with predictor none)
    std::uint64_t mispredicts = 0;
    // cycles an instruction waited for an operand (load-use, mul, div results),
    // outside the wait loops
    std::uint64_t data_stall_cycles = 0;
    // cycles lost refilling the pipeline after a wrong guess, outside the wait loops
    std::uint64_t branch_stall_cycles = 0;

    // cycles per instruction, from the first fetch to the last instruction's end
    double cpi() const;
    // correctly guessed branches and jumps / all of them
    double prediction_accuracy() const;
};

struct GpuStats {
    // issued warp instructions
    std::uint64_t warp_instructions = 0;
    // sum of active lanes over issues
    std::uint64_t active_lane_sum       = 0;
    std::uint64_t warp_mem_instructions = 0;
    // after coalescing
    std::uint64_t cache_line_requests = 0;
    // launch to completion, summed over every kernel
    std::uint64_t cycles = 0;
    // kernels run to completion
    std::uint64_t kernels = 0;
    // cycle of the first kernel launch and of the last kernel's completion
    std::uint64_t first_launch = 0;
    std::uint64_t last_done    = 0;

    // active lanes / warp size, averaged over issued instructions
    double divergence_efficiency(std::uint32_t warp_size) const;
    // cache lines per warp memory instruction
    double lines_per_mem_instruction() const;
};

struct RunResult {
    bool passed = false;
    // e.g. "ecall exit", "max_cycles"
    std::string exit_reason;
    std::uint32_t exit_code    = 0;
    std::uint64_t total_cycles = 0;
    CpuStats cpu;
    GpuStats gpu;
    CacheStats cpu_l1;
    CacheStats gpu_l1;
    CacheStats l2;
    DramStats dram;
};

// CSV helpers so the sweep runner and single runs share one column order
std::vector<std::string> csv_header();
std::vector<std::string> csv_row(const RunResult& r, std::uint32_t warp_size);

// human-readable summary for `socsim run`
std::string format_summary(const RunResult& r, std::uint32_t warp_size);

}  // namespace socsim
