#include <filesystem>
#include <string>
#include <vector>

#include "check.hpp"
#include "socsim/stats.hpp"
#include "socsim/sweep_runner.hpp"

using namespace socsim;

// result 5: the shipped sweeps give identical rows with 1 worker and with many
TEST(sweeps_are_deterministic) {
    // the sweep files use paths relative to the repo root
    std::filesystem::current_path(SOCSIM_SOURCE_DIR);

    for (const char* file : {"sweeps/vecadd.json", "sweeps/matmul_l2.json"}) {
        const SweepSpec spec              = load_sweep(file);
        const std::vector<RunResult> one  = run_sweep(spec, 1);
        const std::vector<RunResult> many = run_sweep(spec, 4);

        EXPECT_EQ(one.size(), spec.points.size());
        for (std::size_t i = 0; i < one.size(); ++i) {
            const std::uint32_t lanes = spec.points[i].config.gpu.warp_size;
            // every config still runs its program correctly
            EXPECT_EQ(one[i].passed, true);
            EXPECT(csv_row(one[i], lanes) == csv_row(many[i], lanes));
        }
    }
}

// bench_sweep throws if any worker count changes a result, so finishing is the check
TEST(bench_finishes_with_identical_results) {
    std::filesystem::current_path(SOCSIM_SOURCE_DIR);
    const SweepSpec spec             = load_sweep("sweeps/matmul_l2.json");
    const std::vector<BenchRow> rows = bench_sweep(spec, {1, 2, 4});

    // one row per worker count, in the order asked for
    EXPECT_EQ(rows.size(), 3u);
    EXPECT_EQ(rows[0].threads, 1u);
    EXPECT_EQ(rows.back().threads, 4u);
}
