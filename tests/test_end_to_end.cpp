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
    for (const char* name : {"vecadd", "vecadd_strided", "branchy", "branchy_aligned", "matmul"}) {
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
