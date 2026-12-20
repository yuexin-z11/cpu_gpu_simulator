#include <vector>

#include "check.hpp"
#include "socsim/cpu_core.hpp"
#include "socsim/event_log.hpp"

using namespace socsim;

// a 5-instruction program: 6 * 7, then exit with a0 as the exit code
TEST(cpu_runs_program_and_exits) {
    MemorySystem mem(ChipConfig{});
    EventLog log;
    CpuCore cpu(CpuConfig{}, mem, log);

    // addi a0, zero, 6 / addi a1, zero, 7 / mul a0, a0, a1 / addi a7, zero, 93 / ecall
    const Word program[] = {0x00600513, 0x00700593, 0x02B50533, 0x05D00893, 0x00000073};
    // write the program at address 0
    for (Addr i = 0; i < 5; ++i)
        mem.data().write32(i * 4, program[i]);

    // start at 0, stack at the top of a 64 KB region
    cpu.reset(0, 0x10000);

    // call step once per cycle until the program exits (with a safety stop)
    Cycle now = 0;
    while (cpu.step(now) && now < 1000)
        ++now;

    EXPECT_EQ(cpu.halted(), true);
    EXPECT_EQ(cpu.exit_code(), 42u);
    EXPECT_EQ(cpu.stats().instructions, 5u);
    EXPECT_EQ(cpu.stats().cycles, 7u);
}

// runs `words` at address 0 on a default chip with the CPU set to `cpu`, until exit
static CpuStats run_words(const std::vector<Word>& words, const CpuConfig& cpu) {
    MemorySystem mem(ChipConfig{});
    EventLog log;
    CpuCore core(cpu, mem, log);
    for (std::size_t i = 0; i < words.size(); ++i)
        mem.data().write32(static_cast<Addr>(i * 4), words[i]);
    core.reset(0, 0x10000);
    Cycle now = 0;
    while (core.step(now) && now < 10000)
        ++now;
    EXPECT_EQ(core.halted(), true);
    return core.stats();
}

// a pipelined CPU with predictor `p`
static CpuConfig pipelined(Predictor p) {
    CpuConfig c;
    c.model     = CpuModel::pipelined;
    c.predictor = p;
    return c;
}

// clang-format off
// addi t0, x0, 0x400 / lw t1, 0(t0)  (cold miss, 106 cycles) / lw t3, 4(t0)  (same line, hit)
// add t4, t3, t3  (needs t3 straight away) / addi a7, x0, 93 / ecall
static const std::vector<Word> kLoadUse = {0x40000293, 0x0002A303, 0x0042AE03,
                                           0x01CE0EB3, 0x05D00893, 0x00000073};
// the same, but add t4, t0, t0  (independent of the load)
static const std::vector<Word> kNoUse = {0x40000293, 0x0002A303, 0x0042AE03,
                                         0x00528EB3, 0x05D00893, 0x00000073};
// addi t0, x0, 10 / loop: addi t0, t0, -1 / bne t0, x0, loop  (taken 9 times, then falls
// through) / addi a7, x0, 93 / ecall
static const std::vector<Word> kLoop = {0x00A00293, 0xFFF28293, 0xFE029EE3,
                                        0x05D00893, 0x00000073};
// clang-format on

// load-use: the add waits 1 cycle for the hit's data; an independent add does not wait
TEST(cpu_pipeline_load_use_hazard) {
    const CpuStats dep = run_words(kLoadUse, pipelined(Predictor::two_bit));
    // EX starts: 0, 1, 2, 109 (MEM busy with the miss until 108), add 109, ...; ends at 113
    EXPECT_EQ(dep.instructions, 6u);
    EXPECT_EQ(dep.data_stall_cycles, 1u);
    EXPECT_EQ(dep.cycles, 113u);
    // miss beyond 1 cycle (105) + the second load waiting for MEM (105)
    EXPECT_EQ(dep.mem_stall_cycles, 210u);

    const CpuStats indep = run_words(kNoUse, pipelined(Predictor::two_bit));
    EXPECT_EQ(indep.data_stall_cycles, 0u);
    EXPECT_EQ(indep.cycles, 112u);
}

// branches: none guesses nothing (10 stalls), not_taken misses the 9 taken ones,
// two_bit misses only the first taken one and the final fall-through
TEST(cpu_pipeline_branch_predictors) {
    const CpuStats none = run_words(kLoop, pipelined(Predictor::none));
    EXPECT_EQ(none.instructions, 23u);
    EXPECT_EQ(none.branches, 10u);
    EXPECT_EQ(none.mispredicts, 10u);
    // 23 instructions, 1 per cycle, + 10 x 2 refill cycles + 1 for the last one to leave MEM
    EXPECT_EQ(none.branch_stall_cycles, 20u);
    EXPECT_EQ(none.cycles, 44u);

    const CpuStats not_taken = run_words(kLoop, pipelined(Predictor::not_taken));
    EXPECT_EQ(not_taken.mispredicts, 9u);
    EXPECT_EQ(not_taken.cycles, 42u);

    const CpuStats two_bit = run_words(kLoop, pipelined(Predictor::two_bit));
    EXPECT_EQ(two_bit.mispredicts, 2u);
    EXPECT_EQ(two_bit.cycles, 28u);
    // 8 of 10 guessed right
    EXPECT(two_bit.prediction_accuracy() == 0.8);
}

// the simple model is the default and fills in none of the pipeline stats
TEST(cpu_simple_model_is_default) {
    const CpuStats s = run_words(kLoop, CpuConfig{});
    EXPECT_EQ(s.pipelined, false);
    EXPECT_EQ(s.mispredicts, 0u);
    EXPECT_EQ(s.data_stall_cycles, 0u);
}
