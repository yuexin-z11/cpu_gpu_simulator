// cycle breakdowns add up, and each hint fires on the program it is meant for
#include <string>
#include <vector>

#include "check.hpp"
#include "socsim/breakdown.hpp"
#include "socsim/config.hpp"
#include "socsim/simulator.hpp"

using namespace socsim;

// runs programs/bin/<name>.elf on configs/<config>.json
static RunResult run(const std::string& name, const std::string& config = "default") {
    Simulator sim(load_config(SOCSIM_SOURCE_DIR "/configs/" + config + ".json"));
    sim.load_program(SOCSIM_SOURCE_DIR "/programs/bin/" + name + ".elf");
    return sim.run();
}

// the titles of the hints for `r`, in order
static std::vector<std::string> titles(const RunResult& r) {
    std::vector<std::string> out;
    for (const Hint& h : hints(r, 16))
        out.push_back(h.title);
    return out;
}

// a made-up result with two kernels: phases, CPU parts, and GPU parts by hand
TEST(breakdown_by_hand) {
    RunResult r;
    r.total_cycles = 1000;
    // kernels ran 400 cycles in total between cycle 200 and cycle 700
    r.gpu.kernels      = 2;
    r.gpu.first_launch = 200;
    r.gpu.last_done    = 700;
    r.gpu.cycles       = 400;
    // 150 issues with 1,200 active lanes of 16 per warp
    r.gpu.warp_instructions = 150;
    r.gpu.active_lane_sum   = 1200;
    r.cpu.cycles            = 1000;
    r.cpu.fence_poll_cycles = 300;
    r.cpu.mem_stall_cycles  = 100;

    const Breakdown b = breakdown(r, 16);
    EXPECT_EQ(b.cpu_setup, 200u);
    EXPECT_EQ(b.gpu_kernels, 400u);
    // 700 - 200 - 400
    EXPECT_EQ(b.cpu_between, 100u);
    EXPECT_EQ(b.cpu_check, 300u);
    // 1000 - 300 - 100
    EXPECT_EQ(b.cpu_working, 600u);
    EXPECT_EQ(b.gpu_issuing, 150u);
    EXPECT_EQ(b.gpu_waiting, 250u);
    // 150 x 16 - 1,200
    EXPECT_EQ(b.gpu_idle_lane_slots, 1200u);
}

// hint thresholds: coalescing > 1.5 lines, divergence < 90%, GPU waiting > 50%,
// CPU waiting > 25%, CPU memory stalls > 30%
TEST(hints_by_hand) {
    RunResult r;
    r.cpu.cycles = 1000;
    r.gpu.cycles = 400;
    // 3.00 lines, 50% of lanes, 250 of 400 cycles waiting, 300 of 1,000 CPU cycles waiting
    r.gpu.warp_mem_instructions = 10;
    r.gpu.cache_line_requests   = 30;
    r.gpu.warp_instructions     = 150;
    r.gpu.active_lane_sum       = 1200;
    r.cpu.fence_poll_cycles     = 300;
    // 100 of 1,000 is under the memory stall threshold
    r.cpu.mem_stall_cycles           = 100;
    const std::vector<std::string> t = titles(r);
    EXPECT_EQ(t.size(), 4u);
    EXPECT_EQ(t[0], std::string("poor coalescing"));
    EXPECT_EQ(t[1], std::string("branch divergence"));
    EXPECT_EQ(t[2], std::string("GPU waits on memory"));
    EXPECT_EQ(t[3], std::string("CPU idle while the GPU runs"));

    // just under every threshold: 1.50 lines, 90% of lanes, 200 of 400, 250 of 1,000
    r.gpu.cache_line_requests = 15;
    r.gpu.active_lane_sum     = 2160;
    r.gpu.warp_instructions   = 150;
    r.gpu.cycles              = 300;
    r.cpu.fence_poll_cycles   = 250;
    EXPECT(titles(r).empty());
}

// every program, on both CPU models: phases add up to the run, parts to the CPU and GPU
TEST(breakdown_adds_up) {
    for (const char* config : {"default", "pipelined"}) {
        for (const char* name : {"vecadd", "vecadd_strided", "branchy", "branchy_aligned", "matmul",
                                 "pipeline", "pipeline_sync"}) {
            const RunResult r = run(name, config);
            const Breakdown b = breakdown(r, 16);
            EXPECT_EQ(b.cpu_setup + b.gpu_kernels + b.cpu_between + b.cpu_check, r.total_cycles);
            EXPECT_EQ(b.cpu_working + b.cpu_waiting_gpu + b.cpu_memory_stalls + b.cpu_data_stalls
                          + b.cpu_branch_stalls,
                      r.cpu.cycles);
            EXPECT_EQ(b.gpu_issuing + b.gpu_waiting, r.gpu.cycles);
        }
    }
}

// each hint shows up on the program built to show its problem, and not on its fixed twin
TEST(hints_on_programs) {
    const std::vector<std::string> strided = titles(run("vecadd_strided"));
    EXPECT_EQ(strided[0], std::string("poor coalescing"));
    EXPECT_EQ(titles(run("vecadd"))[0], std::string("GPU waits on memory"));

    EXPECT_EQ(titles(run("branchy"))[0], std::string("branch divergence"));
    EXPECT(titles(run("branchy_aligned")).empty());

    EXPECT_EQ(titles(run("matmul"))[0], std::string("CPU idle while the GPU runs"));
}

// queuing kernels lets the CPU work instead of waiting (17 vs 7,014 cycles in a wait loop)
TEST(breakdown_queue_saves_waiting) {
    EXPECT_EQ(run("pipeline").cpu.fence_poll_cycles, 17u);
    EXPECT_EQ(run("pipeline_sync").cpu.fence_poll_cycles, 7014u);
}
