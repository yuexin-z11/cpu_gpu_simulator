// replay window logic: phases, lane masks, and cache counts at a cursor (no OpenGL needed)

#include <set>
#include <string>

#include "check.hpp"
#include "replay.hpp"
#include "socsim/config.hpp"
#include "socsim/simulator.hpp"
#include "socsim/stats.hpp"

using namespace socsim;

// runs programs/bin/<name>.elf on configs/default.json in a Replay
static gui::Replay replay_of(const std::string& name) {
    gui::Replay r;
    r.load(load_config(SOCSIM_SOURCE_DIR "/configs/default.json"),
           SOCSIM_SOURCE_DIR "/programs/bin/" + name + ".elf");
    return r;
}

// every lane mask seen by any warp across the kernel, sampled every few cycles
static std::set<std::uint32_t> masks_during_kernel(gui::Replay& r) {
    std::set<std::uint32_t> seen;
    for (Cycle c = r.phases().launch; c <= r.phases().kernel_done; c += 7) {
        r.seek(c);
        for (std::uint32_t w = 0; w < r.num_warps(); ++w)
            seen.insert(r.lane_mask(w));
    }
    return seen;
}

// turning recording on must not change any result
TEST(replay_recording_does_not_change_results) {
    const ChipConfig cfg = load_config(SOCSIM_SOURCE_DIR "/configs/default.json");
    Simulator plain(cfg);
    plain.load_program(SOCSIM_SOURCE_DIR "/programs/bin/branchy.elf");
    const RunResult off = plain.run();
    const gui::Replay r = replay_of("branchy");
    EXPECT(csv_row(off, 16) == csv_row(r.result(), 16));
}

// vecadd's timeline: setup, kernel, check (gpu cycles = done - launch = 2,522)
TEST(replay_phases) {
    const gui::Replay r = replay_of("vecadd");
    EXPECT_EQ(r.phases().launch, 24079u);
    EXPECT_EQ(r.phases().kernel_done, 26601u);
    EXPECT_EQ(r.phases().end, 33399u);
    EXPECT_EQ(r.num_warps(), 4u);
}

// lane masks at the cursor: nothing before launch, all 16 lanes at the first issue
TEST(replay_lane_mask_at_cursor) {
    gui::Replay r = replay_of("vecadd");
    // one cycle before the launch
    r.seek(24078);
    EXPECT_EQ(r.lane_mask(0), 0x00000000u);
    EXPECT_EQ(r.last_issue(0), 0u);
    // at the launch only warp 0 has issued (round robin picks one warp per cycle)
    r.seek(24079);
    EXPECT_EQ(r.lane_mask(0), 0x0000FFFFu);
    EXPECT_EQ(r.lane_mask(1), 0x00000000u);
}

// branchy splits warps into even and odd lanes; branchy_aligned never does
TEST(replay_divergence_masks) {
    gui::Replay split               = replay_of("branchy");
    const std::set<std::uint32_t> s = masks_during_kernel(split);
    EXPECT(s.count(0x00005555u) == 1);
    EXPECT(s.count(0x0000AAAAu) == 1);

    gui::Replay aligned             = replay_of("branchy_aligned");
    const std::set<std::uint32_t> a = masks_during_kernel(aligned);
    // only "not issued yet" and "all 16 lanes"
    EXPECT_EQ(a.size(), 2u);
    EXPECT(a.count(0x0000FFFFu) == 1);
}

// cache counts at the end of the run equal the simulator's own stats
TEST(replay_cache_counts) {
    gui::Replay r = replay_of("vecadd");
    // the GPU L1 is untouched before the kernel starts
    r.seek(24078);
    EXPECT_EQ(r.cache_counts(1).hits + r.cache_counts(1).misses, 0u);
    r.seek(r.phases().end);
    EXPECT_EQ(r.cache_counts(0).hits, 2886u);
    EXPECT_EQ(r.cache_counts(1).misses, 193u);
    EXPECT_EQ(r.cache_counts(2).hits, r.result().l2.hits);
    EXPECT_EQ(r.cache_counts(2).misses, r.result().l2.misses);
}

// seek clamps to the end; advance keeps fractional cycles between frames
TEST(replay_playback) {
    gui::Replay r = replay_of("vecadd");
    r.seek(1000000);
    EXPECT_EQ(r.cursor(), 33399u);
    // 2.5 cycles per second for two 1 s frames from cycle 10 (2 + 3 = 5 cycles)
    r.seek(10);
    r.playing           = true;
    r.cycles_per_second = 2.5f;
    r.advance(1.0);
    r.advance(1.0);
    EXPECT_EQ(r.cursor(), 15u);
}

// pipeline's timeline: three kernels back to back, and the CPU keeps working meanwhile
TEST(replay_pipeline_kernels) {
    gui::Replay r        = replay_of("pipeline");
    const gui::Phases& p = r.phases();
    EXPECT_EQ(p.kernels.size(), 3u);
    // in order, each starting once the previous one is done
    EXPECT(p.kernels[0].done <= p.kernels[1].launch);
    EXPECT(p.kernels[1].done <= p.kernels[2].launch);
    EXPECT_EQ(p.launch, p.kernels[0].launch);
    EXPECT_EQ(p.kernel_done, p.kernels[2].done);
    // the spans add up to the GPU cycles in the stats
    Cycle sum = 0;
    for (const gui::KernelSpan& k : p.kernels)
        sum += k.done - k.launch;
    EXPECT_EQ(sum, r.result().gpu.cycles);
    // CPU L1 lookups go on while the queue runs (the CPU works out the expected answer)
    r.seek(p.launch);
    const std::uint64_t before = r.cache_counts(0).hits + r.cache_counts(0).misses;
    r.seek(p.kernel_done);
    const std::uint64_t after = r.cache_counts(0).hits + r.cache_counts(0).misses;
    EXPECT(after > before);
}
