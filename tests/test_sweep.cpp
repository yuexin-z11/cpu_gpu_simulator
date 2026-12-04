#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "check.hpp"
#include "socsim/config.hpp"
#include "socsim/stats.hpp"
#include "socsim/sweep_runner.hpp"

using namespace socsim;

// matmul at four L2 sizes, built by hand (load_sweep comes later)
static SweepSpec matmul_l2_spec() {
    SweepSpec spec;
    spec.program          = SOCSIM_SOURCE_DIR "/programs/bin/matmul.elf";
    const ChipConfig base = load_config(SOCSIM_SOURCE_DIR "/configs/default.json");
    for (std::uint32_t size : {4096u, 16384u, 32768u, 65536u}) {
        SweepPoint p;
        p.label                = "l2.size_bytes=" + std::to_string(size);
        p.config               = base;
        p.config.l2.size_bytes = size;
        spec.points.push_back(p);
    }
    return spec;
}

// each result lands in its own point's slot, whatever the thread count
TEST(sweep_results_match_their_points) {
    const SweepSpec spec              = matmul_l2_spec();
    const std::vector<RunResult> runs = run_sweep(spec, 4);

    EXPECT_EQ(runs.size(), 4u);
    for (const RunResult& r : runs)
        EXPECT_EQ(r.passed, true);
    // a bigger L2 never misses more, so the slots are in point order
    for (std::size_t i = 1; i < runs.size(); ++i) {
        EXPECT(runs[i].l2.misses <= runs[i - 1].l2.misses);
    }
}

// 1 worker and 4 workers give byte-identical CSV rows
TEST(sweep_is_deterministic_across_thread_counts) {
    const SweepSpec spec              = matmul_l2_spec();
    const std::vector<RunResult> one  = run_sweep(spec, 1);
    const std::vector<RunResult> four = run_sweep(spec, 4);

    EXPECT_EQ(one.size(), four.size());
    for (std::size_t i = 0; i < one.size(); ++i) {
        const std::uint32_t lanes = spec.points[i].config.gpu.warp_size;
        EXPECT(csv_row(one[i], lanes) == csv_row(four[i], lanes));
    }
}

// writes `text` to a temp file and returns its path
static std::string write_temp(const std::string& name, const std::string& text) {
    const std::string path = (std::filesystem::temp_directory_path() / name).string();
    std::ofstream out(path);
    out << text;
    return path;
}

// two parameters expand into their cross product, sorted keys, last key fastest
TEST(sweep_load_cross_product_order) {
    // keys written out of order on purpose; json sorts them
    const std::string path = write_temp("socsim_sweep_2x3.json", R"({
        "program": "x.elf",
        "parameters": {
            "l2.size_bytes": [8192, 16384, 32768],
            "gpu.num_warps": [2, 4]
        }
    })");
    const SweepSpec spec   = load_sweep(path);

    EXPECT_EQ(spec.program, std::string("x.elf"));
    // 2 x 3 combinations
    EXPECT_EQ(spec.points.size(), 6u);
    EXPECT_EQ(spec.points[0].label, std::string("gpu.num_warps=2,l2.size_bytes=8192"));
    // the last key turns first
    EXPECT_EQ(spec.points[1].label, std::string("gpu.num_warps=2,l2.size_bytes=16384"));
    // point 3: the first key has carried over
    EXPECT_EQ(spec.points[3].config.gpu.num_warps, 4u);
    EXPECT_EQ(spec.points[3].config.l2.size_bytes, 8192u);
    // keys that were not swept keep their defaults
    EXPECT_EQ(spec.points[5].config.l2.ways, 4u);
}

// a parameter with no values is an error, not an empty sweep
TEST(sweep_load_rejects_empty_list) {
    const std::string path = write_temp(
        "socsim_sweep_empty.json", R"({"program": "x.elf", "parameters": {"l2.size_bytes": []}})");
    EXPECT_THROW(load_sweep(path));
}
