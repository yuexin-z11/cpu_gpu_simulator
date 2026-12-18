#include "socsim/stats.hpp"

#include <iomanip>
#include <sstream>

namespace socsim {

namespace {
// fixed 4 decimals, so the same double always prints as the same text
std::string fixed4(double v) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(4) << v;
    return out.str();
}
}  // namespace

double CpuStats::cpi() const {
    if (instructions == 0) return 0.0;
    return static_cast<double>(cycles) / static_cast<double>(instructions);
}

double CpuStats::prediction_accuracy() const {
    if (branches == 0) return 0.0;
    return static_cast<double>(branches - mispredicts) / static_cast<double>(branches);
}

double GpuStats::divergence_efficiency(std::uint32_t warp_size) const {
    if (warp_instructions == 0 || warp_size == 0) return 0.0;
    return static_cast<double>(active_lane_sum)
           / (static_cast<double>(warp_instructions) * warp_size);
}

double GpuStats::lines_per_mem_instruction() const {
    if (warp_mem_instructions == 0) return 0.0;
    return static_cast<double>(cache_line_requests) / static_cast<double>(warp_mem_instructions);
}

std::vector<std::string> csv_header() {
    // csv_row must return values in exactly this order
    return {"passed",
            "total_cycles",
            "gpu_cycles",
            "cpu_instructions",
            "gpu_warp_instructions",
            "divergence_efficiency",
            "lines_per_mem_instruction",
            "cpu_l1_hit_rate",
            "gpu_l1_hit_rate",
            "l2_hit_rate",
            "l2_misses",
            "cpu_cpi",
            "cpu_branch_accuracy"};
}

std::vector<std::string> csv_row(const RunResult& r, std::uint32_t warp_size) {
    // same order as csv_header(); integers as-is, decimals through fixed4
    return {r.passed ? "1" : "0", std::to_string(r.total_cycles), std::to_string(r.gpu.cycles),
            std::to_string(r.cpu.instructions), std::to_string(r.gpu.warp_instructions),
            fixed4(r.gpu.divergence_efficiency(warp_size)),
            fixed4(r.gpu.lines_per_mem_instruction()), fixed4(r.cpu_l1.hit_rate()),
            fixed4(r.gpu_l1.hit_rate()), fixed4(r.l2.hit_rate()), std::to_string(r.l2.misses),
            fixed4(r.cpu.cpi()),
            // only the pipelined model guesses branches, so blank for the simple one
            r.cpu.pipelined ? fixed4(r.cpu.prediction_accuracy()) : std::string()};
}

std::string format_summary(const RunResult& r, std::uint32_t warp_size) {
    std::ostringstream out;
    out << (r.passed ? "PASS" : "FAIL") << "  (" << r.exit_reason << ", exit code " << r.exit_code
        << ")\n"
        << "total cycles: " << r.total_cycles << '\n';

    // cpu: instructions and where its time went
    out << "cpu: " << r.cpu.instructions << " instructions, " << r.cpu.mem_stall_cycles
        << " memory stall cycles\n";
    if (r.cpu.pipelined) {
        // pipeline: CPI, hazard stalls, and how well branches were guessed
        out << std::fixed << std::setprecision(2) << "  pipelined: CPI " << r.cpu.cpi() << ", "
            << r.cpu.data_stall_cycles << " data stall cycles, " << r.cpu.branch_stall_cycles
            << " branch stall cycles\n"
            << std::setprecision(1) << "  branches: " << r.cpu.branches << ", " << r.cpu.mispredicts
            << " mispredicted (" << 100.0 * r.cpu.prediction_accuracy() << "% right)\n";
    }

    // gpu: work done and the two SIMT metrics
    out << std::fixed << std::setprecision(1);
    out << "gpu: " << r.gpu.cycles << " cycles over " << r.gpu.kernels
        << (r.gpu.kernels == 1 ? " kernel, " : " kernels, ") << r.gpu.warp_instructions
        << " warp instructions\n"
        << "  divergence efficiency: " << 100.0 * r.gpu.divergence_efficiency(warp_size) << "%\n";
    out << std::setprecision(2)
        << "  cache lines per warp memory instruction: " << r.gpu.lines_per_mem_instruction()
        << '\n';

    // caches: hit rate as a percentage, then the raw counts
    out << std::setprecision(1);
    const auto cache_line = [&out](const char* name, const CacheStats& c) {
        out << name << ": " << 100.0 * c.hit_rate() << "% hits (" << c.hits << " hits, " << c.misses
            << " misses)\n";
    };
    cache_line("cpu L1", r.cpu_l1);
    cache_line("gpu L1", r.gpu_l1);
    cache_line("L2", r.l2);
    out << "dram: " << r.dram.requests << " requests, " << r.dram.bytes << " bytes\n";
    return out.str();
}

}  // namespace socsim
