#include <string>

#include "check.hpp"
#include "socsim/config.hpp"
#include "socsim/simulator.hpp"

using namespace socsim;

// runs programs/bin/<name>.elf on configs/default.json
static RunResult run_program(const std::string& name) {
    Simulator sim(load_config(SOCSIM_SOURCE_DIR "/configs/default.json"));
    sim.load_program(SOCSIM_SOURCE_DIR "/programs/bin/" + name + ".elf");
    return sim.run();
}

TEST(default_config_loads) {
    const ChipConfig c = load_config(SOCSIM_SOURCE_DIR "/configs/default.json");
    EXPECT(c.gpu.warp_size > 0);
}

// every example program checks its own output and exits 0
TEST(all_programs_pass) {
    for (const char* name : {"vecadd", "vecadd_strided", "branchy", "branchy_aligned", "matmul",
                             "pipeline", "pipeline_sync"}) {
        const RunResult r = run_program(name);
        EXPECT_EQ(r.passed, true);
        EXPECT_EQ(r.exit_reason, std::string("exit"));
    }
}

// result 1: strided access needs more cache lines and more GPU cycles
TEST(coalescing_trend) {
    const RunResult coalesced = run_program("vecadd");
    const RunResult strided   = run_program("vecadd_strided");

    const double coalesced_lines = coalesced.gpu.lines_per_mem_instruction();
    const double strided_lines   = strided.gpu.lines_per_mem_instruction();
    // vecadd: every warp access is exactly one line
    EXPECT(coalesced_lines == 1.0);
    EXPECT(strided_lines > coalesced_lines);
    EXPECT(strided.gpu.cycles > coalesced.gpu.cycles);
}

// result 2: branchy runs about half its lanes; branchy_aligned runs them all, and faster
TEST(divergence_trend) {
    const std::uint32_t lanes = 16;
    const RunResult split     = run_program("branchy");
    const RunResult aligned   = run_program("branchy_aligned");

    // about 50%, with a little room for the code before and after the branch
    const double e = split.gpu.divergence_efficiency(lanes);
    EXPECT(e > 0.45 && e < 0.55);
    // no divergence at all
    EXPECT(aligned.gpu.divergence_efficiency(lanes) == 1.0);
    EXPECT(aligned.gpu.cycles < split.gpu.cycles);
}

// pipeline queues three kernels; single-launch programs still run exactly one
TEST(pipeline_runs_three_queued_kernels) {
    const RunResult r = run_program("pipeline");
    EXPECT_EQ(r.passed, true);
    EXPECT_EQ(r.gpu.kernels, 3u);
    EXPECT_EQ(run_program("vecadd").gpu.kernels, 1u);
}

// result 6: queuing the kernels lets the CPU work during them, so the run is shorter
// while the GPU does the same work
TEST(queue_overlap_trend) {
    const RunResult queued   = run_program("pipeline");
    const RunResult blocking = run_program("pipeline_sync");
    EXPECT_EQ(queued.gpu.kernels, 3u);
    EXPECT_EQ(blocking.gpu.kernels, 3u);
    EXPECT_EQ(queued.gpu.warp_instructions, blocking.gpu.warp_instructions);
    EXPECT_EQ(queued.total_cycles, 35104u);
    EXPECT_EQ(blocking.total_cycles, 42059u);
}

// runs programs/bin/<name>.elf on configs/default.json with a pipelined CPU and predictor `p`
static RunResult run_pipelined(const std::string& name, Predictor p) {
    ChipConfig cfg    = load_config(SOCSIM_SOURCE_DIR "/configs/default.json");
    cfg.cpu.model     = CpuModel::pipelined;
    cfg.cpu.predictor = p;
    Simulator sim(cfg);
    sim.load_program(SOCSIM_SOURCE_DIR "/programs/bin/" + name + ".elf");
    return sim.run();
}

// result 7: every program still passes on the pipelined CPU; with the 2-bit predictor it
// beats the simple model, and on branchy better guessing means fewer cycles
TEST(cpu_pipeline_trend) {
    for (const char* name : {"vecadd", "vecadd_strided", "branchy", "branchy_aligned", "matmul",
                             "pipeline", "pipeline_sync"}) {
        const RunResult piped = run_pipelined(name, Predictor::two_bit);
        EXPECT_EQ(piped.passed, true);
        EXPECT(piped.total_cycles < run_program(name).total_cycles);
    }
    const RunResult none      = run_pipelined("branchy", Predictor::none);
    const RunResult not_taken = run_pipelined("branchy", Predictor::not_taken);
    const RunResult two_bit   = run_pipelined("branchy", Predictor::two_bit);
    EXPECT(none.passed && not_taken.passed);
    EXPECT(two_bit.total_cycles < not_taken.total_cycles);
    EXPECT(not_taken.total_cycles < none.total_cycles);
    EXPECT(two_bit.cpu.prediction_accuracy() > 0.9);
}
