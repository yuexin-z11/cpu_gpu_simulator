#pragma once
// chip configuration, loaded from JSON (see configs/default.json)

#include <cstdint>
#include <string>

#include <nlohmann/json_fwd.hpp>

namespace socsim {

struct CacheConfig {
    std::uint32_t size_bytes = 4096;
    std::uint32_t line_bytes = 64;
    std::uint32_t ways       = 4;
    // cycles
    std::uint32_t hit_latency = 1;
    // port bandwidth; 64 = one 64 B line per cycle
    std::uint32_t bytes_per_cycle = 64;
};

struct DramConfig {
    // cycles
    std::uint32_t latency = 100;
    // bandwidth limit
    std::uint32_t bytes_per_cycle = 16;
};

// simple = one instruction at a time, each waiting for its memory access;
// pipelined = 5-stage in-order pipeline with forwarding, hazards, and branch prediction
enum class CpuModel : std::uint8_t { simple, pipelined };

// how the pipelined CPU guesses the next pc after a branch or jump
// none = stall until it resolves, not_taken = always pc + 4,
// two_bit = 2-bit counters plus a branch target buffer
enum class Predictor : std::uint8_t { none, not_taken, two_bit };

struct CpuConfig {
    std::uint32_t alu_cycles    = 1;
    std::uint32_t mul_cycles    = 3;
    std::uint32_t div_cycles    = 20;
    std::uint32_t branch_cycles = 1;
    CpuModel model              = CpuModel::simple;
    Predictor predictor         = Predictor::two_bit;
    // counter and target buffer entries (power of two)
    std::uint32_t predictor_entries = 64;
    // cycles lost when the guessed next pc is wrong (fetch and decode refill)
    std::uint32_t mispredict_penalty = 2;
};

// "simple" / "pipelined" and "none" / "not_taken" / "two_bit"; the readers throw on
// any other name
const char* model_name(CpuModel m);
const char* predictor_name(Predictor p);
CpuModel model_from_name(const std::string& name);
Predictor predictor_from_name(const std::string& name);

struct GpuConfig {
    std::uint32_t num_warps = 4;
    std::uint32_t warp_size = 16;
};

struct ChipConfig {
    CpuConfig cpu;
    GpuConfig gpu;
    CacheConfig cpu_l1;
    CacheConfig gpu_l1;
    CacheConfig l2;
    DramConfig dram;
    // safety stop
    std::uint64_t max_cycles = 100'000'000;
};

ChipConfig config_from_json(const nlohmann::json& j);
nlohmann::json config_to_json(const ChipConfig& c);
ChipConfig load_config(const std::string& path);

// throws std::invalid_argument if a value is unusable (e.g. size not a
// multiple of line_bytes * ways)
void validate(const ChipConfig& c);

}  // namespace socsim
