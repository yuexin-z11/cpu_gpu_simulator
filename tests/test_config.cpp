#include <stdexcept>

#include <nlohmann/json.hpp>

#include "check.hpp"
#include "socsim/config.hpp"

using namespace socsim;

// configs/default.json overrides the C++ defaults in ChipConfig{}
TEST(config_loads_default_json) {
    const ChipConfig c = load_config(SOCSIM_SOURCE_DIR "/configs/default.json");

    // the C++ default L2 is 4 KB with a 1-cycle hit; the JSON says otherwise
    EXPECT_EQ(c.l2.size_bytes, 65536u);
    EXPECT_EQ(c.l2.hit_latency, 10u);
    EXPECT_EQ(c.l2.ways, 8u);
    // gpu L1 is bigger than the cpu L1
    EXPECT_EQ(c.gpu_l1.size_bytes, 8192u);
    EXPECT_EQ(c.gpu.warp_size, 16u);
    EXPECT_EQ(c.dram.latency, 100u);
    EXPECT_EQ(c.max_cycles, 100000000u);
}

// a partial config changes only the keys it names
TEST(config_partial_keeps_defaults) {
    const nlohmann::json j = nlohmann::json::parse(R"({"l2": {"size_bytes": 8192}})");
    const ChipConfig c     = config_from_json(j);

    // the one key that was given
    EXPECT_EQ(c.l2.size_bytes, 8192u);
    // everything else keeps the ChipConfig{} default (see config.hpp)
    EXPECT_EQ(c.l2.line_bytes, 64u);
    EXPECT_EQ(c.l2.ways, 4u);
    EXPECT_EQ(c.cpu.mul_cycles, 3u);
}

// writing a config to JSON and reading it back gives the same config
TEST(config_round_trip) {
    ChipConfig c;
    // change one value in every section, away from its default
    c.cpu.div_cycles       = 7;
    c.gpu.num_warps        = 8;
    c.cpu_l1.ways          = 2;
    c.gpu_l1.hit_latency   = 3;
    c.l2.size_bytes        = 131072;
    c.dram.bytes_per_cycle = 32;
    c.max_cycles           = 5000;

    const ChipConfig back = config_from_json(config_to_json(c));

    // every changed value survives the trip
    EXPECT_EQ(back.cpu.div_cycles, 7u);
    EXPECT_EQ(back.gpu.num_warps, 8u);
    EXPECT_EQ(back.cpu_l1.ways, 2u);
    EXPECT_EQ(back.gpu_l1.hit_latency, 3u);
    EXPECT_EQ(back.l2.size_bytes, 131072u);
    EXPECT_EQ(back.dram.bytes_per_cycle, 32u);
    EXPECT_EQ(back.max_cycles, 5000u);
    // and untouched values keep their defaults
    EXPECT_EQ(back.l2.line_bytes, 64u);

    // writing it out again gives exactly the same JSON
    EXPECT_EQ(config_to_json(back), config_to_json(c));
}

// true if validate rejects `c` with std::invalid_argument
static bool rejects(const ChipConfig& c) {
    try {
        validate(c);
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// good configs pass; each bad value is caught on its own
TEST(config_validate) {
    // the defaults and the shipped default.json are both valid
    EXPECT_EQ(rejects(ChipConfig{}), false);
    EXPECT_EQ(rejects(load_config(SOCSIM_SOURCE_DIR "/configs/default.json")), false);

    // line size that is not a power of two
    ChipConfig c    = ChipConfig{};
    c.l2.line_bytes = 48;
    EXPECT_EQ(rejects(c), true);

    // size that is not a whole number of sets (64 B x 4 ways = 256 B per set)
    c                   = ChipConfig{};
    c.cpu_l1.size_bytes = 1025;
    EXPECT_EQ(rejects(c), true);

    // more lanes than active_mask has bits
    c               = ChipConfig{};
    c.gpu.warp_size = 33;
    EXPECT_EQ(rejects(c), true);

    // the largest warp that still fits is fine
    c               = ChipConfig{};
    c.gpu.warp_size = 32;
    EXPECT_EQ(rejects(c), false);

    // no DRAM bandwidth
    c                      = ChipConfig{};
    c.dram.bytes_per_cycle = 0;
    EXPECT_EQ(rejects(c), true);
}

// the CPU model and predictor are read by name; unknown names and table sizes are refused
TEST(config_cpu_pipeline_options) {
    const ChipConfig c = config_from_json(nlohmann::json::parse(
        R"({"cpu": {"model": "pipelined", "predictor": "not_taken", "predictor_entries": 128}})"));
    EXPECT(c.cpu.model == CpuModel::pipelined);
    EXPECT(c.cpu.predictor == Predictor::not_taken);
    EXPECT_EQ(c.cpu.predictor_entries, 128u);
    // defaults: the simple model, with a 2-bit predictor ready if the model is switched
    EXPECT(ChipConfig{}.cpu.model == CpuModel::simple);
    EXPECT(ChipConfig{}.cpu.predictor == Predictor::two_bit);
    // a round trip keeps the names
    EXPECT(config_from_json(config_to_json(c)).cpu.predictor == Predictor::not_taken);

    // "gshare" is not a predictor SoCSim has
    bool threw = false;
    try {
        config_from_json(nlohmann::json::parse(R"({"cpu": {"predictor": "gshare"}})"));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    EXPECT_EQ(threw, true);
    // 48 entries cannot be indexed with pc bits
    ChipConfig bad            = ChipConfig{};
    bad.cpu.predictor_entries = 48;
    EXPECT_EQ(rejects(bad), true);
}
