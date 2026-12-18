#include "socsim/config.hpp"

#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>

#include <nlohmann/json.hpp>

namespace socsim {

namespace {
// copies j[key] into out when the key is present, so missing keys keep their defaults
template <typename T>
void read(const nlohmann::json& j, const char* key, T& out) {
    if (j.contains(key)) out = j.at(key).get<T>();
}

// reads one cache section ("cpu_l1", "gpu_l1" or "l2") if it is present
void read_cache(const nlohmann::json& j, const char* key, CacheConfig& out) {
    if (!j.contains(key)) return;
    const nlohmann::json& s = j.at(key);
    read(s, "size_bytes", out.size_bytes);
    read(s, "line_bytes", out.line_bytes);
    read(s, "ways", out.ways);
    read(s, "hit_latency", out.hit_latency);
    read(s, "bytes_per_cycle", out.bytes_per_cycle);
}

// a cache section, the same layout read_cache expects
nlohmann::json cache_to_json(const CacheConfig& c) {
    return {{"size_bytes", c.size_bytes},
            {"line_bytes", c.line_bytes},
            {"ways", c.ways},
            {"hit_latency", c.hit_latency},
            {"bytes_per_cycle", c.bytes_per_cycle}};
}

// true for 1, 2, 4, 8, ... (a power of two has exactly one bit set)
bool is_pow2(std::uint32_t x) {
    return x != 0 && (x & (x - 1)) == 0;
}

// throws if one cache's geometry cannot be built; `name` goes in the message
void check_cache(const std::string& name, const CacheConfig& c) {
    // line_addr clears offset bits, which only works for a power of two
    if (!is_pow2(c.line_bytes)) {
        throw std::invalid_argument(name + ": line_bytes must be a power of two");
    }
    if (c.ways == 0) throw std::invalid_argument(name + ": ways must be at least 1");
    // the number of sets must be a whole number, at least 1
    const std::uint32_t set_bytes = c.line_bytes * c.ways;
    if (c.size_bytes == 0 || c.size_bytes % set_bytes != 0) {
        throw std::invalid_argument(name + ": size_bytes must be a multiple of line_bytes * ways");
    }
    // the port time divides by the bandwidth
    if (c.bytes_per_cycle == 0) {
        throw std::invalid_argument(name + ": bytes_per_cycle must be at least 1");
    }
}
}  // namespace

const char* model_name(CpuModel m) {
    return m == CpuModel::pipelined ? "pipelined" : "simple";
}

const char* predictor_name(Predictor p) {
    switch (p) {
    case Predictor::none: return "none";
    case Predictor::not_taken: return "not_taken";
    default: return "two_bit";
    }
}

CpuModel model_from_name(const std::string& name) {
    if (name == "simple") return CpuModel::simple;
    if (name == "pipelined") return CpuModel::pipelined;
    throw std::invalid_argument("cpu: model must be \"simple\" or \"pipelined\"");
}

Predictor predictor_from_name(const std::string& name) {
    if (name == "none") return Predictor::none;
    if (name == "not_taken") return Predictor::not_taken;
    if (name == "two_bit") return Predictor::two_bit;
    throw std::invalid_argument("cpu: predictor must be \"none\", \"not_taken\" or \"two_bit\"");
}

ChipConfig config_from_json(const nlohmann::json& j) {
    ChipConfig c;
    // cpu instruction costs
    if (j.contains("cpu")) {
        const nlohmann::json& s = j.at("cpu");
        read(s, "alu_cycles", c.cpu.alu_cycles);
        read(s, "mul_cycles", c.cpu.mul_cycles);
        read(s, "div_cycles", c.cpu.div_cycles);
        read(s, "branch_cycles", c.cpu.branch_cycles);
        // the pipeline options are names in JSON
        if (s.contains("model")) c.cpu.model = model_from_name(s.at("model").get<std::string>());
        if (s.contains("predictor"))
            c.cpu.predictor = predictor_from_name(s.at("predictor").get<std::string>());
        read(s, "predictor_entries", c.cpu.predictor_entries);
        read(s, "mispredict_penalty", c.cpu.mispredict_penalty);
    }
    // gpu shape
    if (j.contains("gpu")) {
        const nlohmann::json& s = j.at("gpu");
        read(s, "num_warps", c.gpu.num_warps);
        read(s, "warp_size", c.gpu.warp_size);
    }
    // the three caches share one reader
    read_cache(j, "cpu_l1", c.cpu_l1);
    read_cache(j, "gpu_l1", c.gpu_l1);
    read_cache(j, "l2", c.l2);
    // dram timing
    if (j.contains("dram")) {
        const nlohmann::json& s = j.at("dram");
        read(s, "latency", c.dram.latency);
        read(s, "bytes_per_cycle", c.dram.bytes_per_cycle);
    }
    // safety stop
    read(j, "max_cycles", c.max_cycles);
    return c;
}

nlohmann::json config_to_json(const ChipConfig& c) {
    nlohmann::json j;
    j["cpu"] = {{"alu_cycles", c.cpu.alu_cycles},
                {"mul_cycles", c.cpu.mul_cycles},
                {"div_cycles", c.cpu.div_cycles},
                {"branch_cycles", c.cpu.branch_cycles},
                {"model", model_name(c.cpu.model)},
                {"predictor", predictor_name(c.cpu.predictor)},
                {"predictor_entries", c.cpu.predictor_entries},
                {"mispredict_penalty", c.cpu.mispredict_penalty}};
    j["gpu"] = {{"num_warps", c.gpu.num_warps}, {"warp_size", c.gpu.warp_size}};
    // the three caches share one writer
    j["cpu_l1"]     = cache_to_json(c.cpu_l1);
    j["gpu_l1"]     = cache_to_json(c.gpu_l1);
    j["l2"]         = cache_to_json(c.l2);
    j["dram"]       = {{"latency", c.dram.latency}, {"bytes_per_cycle", c.dram.bytes_per_cycle}};
    j["max_cycles"] = c.max_cycles;
    return j;
}

ChipConfig load_config(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open config: " + path);
    ChipConfig c = config_from_json(nlohmann::json::parse(in));
    validate(c);
    return c;
}

void validate(const ChipConfig& c) {
    // the three caches share one check
    check_cache("cpu_l1", c.cpu_l1);
    check_cache("gpu_l1", c.gpu_l1);
    check_cache("l2", c.l2);
    // the predictor indexes its tables with pc bits
    if (!is_pow2(c.cpu.predictor_entries)) {
        throw std::invalid_argument("cpu: predictor_entries must be a power of two");
    }
    // active_mask has one bit per lane, 32 bits
    if (c.gpu.warp_size == 0 || c.gpu.warp_size > 32) {
        throw std::invalid_argument("gpu: warp_size must be 1 to 32");
    }
    if (c.gpu.num_warps == 0) throw std::invalid_argument("gpu: num_warps must be at least 1");
    // the transfer time divides by the bandwidth
    if (c.dram.bytes_per_cycle == 0) {
        throw std::invalid_argument("dram: bytes_per_cycle must be at least 1");
    }
}

}  // namespace socsim
