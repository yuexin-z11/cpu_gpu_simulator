#include <string>
#include <vector>

#include "check.hpp"
#include "socsim/stats.hpp"

using namespace socsim;

// one row per run: same column count as the header, decimals always 4 places
TEST(stats_csv_row_matches_header) {
    RunResult r;
    r.passed           = true;
    r.total_cycles     = 1000;
    r.gpu.cycles       = 400;
    r.cpu.instructions = 250;
    // 10 issues with 120 active lanes in total, warp size 16
    r.gpu.warp_instructions = 10;
    r.gpu.active_lane_sum   = 120;
    // 4 memory instructions that needed 6 cache lines
    r.gpu.warp_mem_instructions = 4;
    r.gpu.cache_line_requests   = 6;
    // cpu L1: 3 hits, 1 miss; gpu L1: never used; L2: 1 hit, 2 misses
    r.cpu_l1.hits   = 3;
    r.cpu_l1.misses = 1;
    r.l2.hits       = 1;
    r.l2.misses     = 2;

    const std::vector<std::string> row = csv_row(r, 16);

    // one value per header column
    EXPECT_EQ(row.size(), csv_header().size());
    EXPECT_EQ(row[0], std::string("1"));
    EXPECT_EQ(row[1], std::string("1000"));
    EXPECT_EQ(row[2], std::string("400"));
    EXPECT_EQ(row[3], std::string("250"));
    EXPECT_EQ(row[4], std::string("10"));
    // divergence efficiency = 120 / (10 x 16)
    EXPECT_EQ(row[5], std::string("0.7500"));
    // lines per memory instruction = 6 / 4
    EXPECT_EQ(row[6], std::string("1.5000"));
    // cpu L1 hit rate = 3 / 4
    EXPECT_EQ(row[7], std::string("0.7500"));
    // gpu L1 was never used, so 0
    EXPECT_EQ(row[8], std::string("0.0000"));
    // L2 hit rate = 1 / 3, rounded to 4 places
    EXPECT_EQ(row[9], std::string("0.3333"));
    EXPECT_EQ(row[10], std::string("2"));
}
