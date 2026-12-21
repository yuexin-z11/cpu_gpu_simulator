#include "socsim/breakdown.hpp"

#include <algorithm>
#include <cstdio>
#include <sstream>

namespace socsim {

namespace {
// `part` / `whole` as a fraction, 0 when there is no whole
double share(std::uint64_t part, std::uint64_t whole) {
    return whole == 0 ? 0.0 : static_cast<double>(part) / static_cast<double>(whole);
}

// 0.256 -> "26%"
std::string percent(double fraction) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%.0f%%", 100.0 * fraction);
    return buf;
}

// a - b, or 0 if b is larger
std::uint64_t minus(std::uint64_t a, std::uint64_t b) {
    return a > b ? a - b : 0;
}
}  // namespace

Breakdown breakdown(const RunResult& r, std::uint32_t warp_size) {
    Breakdown b;
    const GpuStats& g = r.gpu;
    if (g.kernels == 0) {
        // no kernel: the whole run is CPU work before any launch
        b.cpu_setup = r.total_cycles;
    } else {
        b.cpu_setup   = g.first_launch;
        b.gpu_kernels = g.cycles;
        // the span from first launch to last completion that no kernel covered
        b.cpu_between = minus(g.last_done - g.first_launch, g.cycles);
        b.cpu_check   = minus(r.total_cycles, g.last_done);
    }

    const CpuStats& c   = r.cpu;
    b.cpu_waiting_gpu   = c.fence_poll_cycles;
    b.cpu_memory_stalls = c.mem_stall_cycles;
    b.cpu_data_stalls   = c.data_stall_cycles;
    b.cpu_branch_stalls = c.branch_stall_cycles;
    // whatever is left was spent doing the work itself
    b.cpu_working = minus(c.cycles, b.cpu_waiting_gpu + b.cpu_memory_stalls + b.cpu_data_stalls
                                        + b.cpu_branch_stalls);

    // one warp instruction issues per cycle at most
    b.gpu_issuing         = std::min(g.warp_instructions, g.cycles);
    b.gpu_waiting         = g.cycles - b.gpu_issuing;
    b.gpu_idle_lane_slots = minus(g.warp_instructions * warp_size, g.active_lane_sum);
    return b;
}

std::vector<Hint> hints(const RunResult& r, std::uint32_t warp_size) {
    std::vector<Hint> out;
    const Breakdown b = breakdown(r, warp_size);
    const GpuStats& g = r.gpu;
    char buf[320];

    // coalescing: 1 cache line per warp memory instruction is ideal
    const double lines = g.lines_per_mem_instruction();
    if (g.warp_mem_instructions > 0 && lines > 1.5) {
        std::snprintf(buf, sizeof(buf),
                      "each warp memory instruction touched %.2f cache lines (1.00 is ideal); "
                      "have neighbouring lanes use neighbouring words",
                      lines);
        out.push_back({"poor coalescing", buf});
    }

    // divergence: below 90% of lanes active
    const double eff = g.divergence_efficiency(warp_size);
    if (g.warp_instructions > 0 && eff < 0.9) {
        std::snprintf(buf, sizeof(buf),
                      "only %s of lanes did work per warp instruction; keep the lanes of a "
                      "warp on the same branch path (for example, branch on the warp id)",
                      percent(eff).c_str());
        out.push_back({"branch divergence", buf});
    }

    // the GPU idles for most of its kernels while warps wait on memory
    const double gpu_wait = share(b.gpu_waiting, g.cycles);
    if (g.cycles > 0 && gpu_wait > 0.5) {
        std::snprintf(buf, sizeof(buf),
                      "no warp could issue in %s of kernel cycles (GPU L1 hit rate %s, L2 %s); "
                      "more warps or better locality would hide the latency",
                      percent(gpu_wait).c_str(), percent(r.gpu_l1.hit_rate()).c_str(),
                      percent(r.l2.hit_rate()).c_str());
        out.push_back({"GPU waits on memory", buf});
    }

    // the CPU sits in a wait loop for a large part of the run
    const double cpu_wait = share(b.cpu_waiting_gpu, r.cpu.cycles);
    if (cpu_wait > 0.25) {
        std::snprintf(buf, sizeof(buf),
                      "the CPU spent %s of its cycles waiting for the GPU; queue kernels with "
                      "enqueue_kernel and give the CPU other work meanwhile",
                      percent(cpu_wait).c_str());
        out.push_back({"CPU idle while the GPU runs", buf});
    }

    // the CPU stalls on memory for a large part of the run
    const double cpu_mem = share(b.cpu_memory_stalls, r.cpu.cycles);
    if (cpu_mem > 0.3) {
        std::snprintf(buf, sizeof(buf),
                      r.cpu.pipelined
                          ? "the CPU stalled on memory for %s of its cycles (CPU L1 hit rate %s); "
                            "a larger CPU L1 or L2 would cut the misses"
                          : "the CPU stalled on memory for %s of its cycles (CPU L1 hit rate %s); "
                            "the pipelined CPU (configs/pipelined.json) overlaps hits and "
                            "buffers stores",
                      percent(cpu_mem).c_str(), percent(r.cpu_l1.hit_rate()).c_str());
        out.push_back({"CPU memory stalls", buf});
    }

    // branch prediction, for the pipelined CPU only
    if (r.cpu.pipelined && r.cpu.branches > 0 && r.cpu.prediction_accuracy() < 0.9) {
        const auto lost = static_cast<unsigned long long>(r.cpu.branch_stall_cycles);
        // every branch missed means no predictor at all
        if (r.cpu.mispredicts == r.cpu.branches)
            std::snprintf(buf, sizeof(buf),
                          "with no prediction every branch waits to resolve, costing %llu "
                          "cycles; the 2-bit predictor learns loops and repeated branches",
                          lost);
        else
            std::snprintf(buf, sizeof(buf),
                          "only %s of branches were guessed right, costing %llu cycles; the "
                          "2-bit predictor learns loops and repeated branches",
                          percent(r.cpu.prediction_accuracy()).c_str(), lost);
        out.push_back({"branch mispredictions", buf});
    }
    return out;
}

std::string format_breakdown(const RunResult& r, std::uint32_t warp_size) {
    const Breakdown b = breakdown(r, warp_size);
    std::ostringstream out;
    // one "name cycles (share)" item
    const auto item = [&out](const char* name, std::uint64_t cycles, std::uint64_t whole) {
        out << "  " << name << ' ' << cycles << " (" << percent(share(cycles, whole)) << ')';
    };

    out << "breakdown:\n run:";
    item("cpu setup", b.cpu_setup, r.total_cycles);
    item("gpu kernels", b.gpu_kernels, r.total_cycles);
    if (b.cpu_between > 0) item("cpu between kernels", b.cpu_between, r.total_cycles);
    item("cpu check", b.cpu_check, r.total_cycles);

    out << "\n cpu:";
    item("working", b.cpu_working, r.cpu.cycles);
    item("waiting for gpu", b.cpu_waiting_gpu, r.cpu.cycles);
    item("memory stalls", b.cpu_memory_stalls, r.cpu.cycles);
    if (r.cpu.pipelined) {
        item("data stalls", b.cpu_data_stalls, r.cpu.cycles);
        item("branch stalls", b.cpu_branch_stalls, r.cpu.cycles);
    }
    if (r.gpu.cycles > 0) {
        out << "\n gpu:";
        item("issuing", b.gpu_issuing, r.gpu.cycles);
        item("all warps waiting", b.gpu_waiting, r.gpu.cycles);
        out << "  idle lane slots " << b.gpu_idle_lane_slots;
    }
    out << '\n';

    const std::vector<Hint> list = hints(r, warp_size);
    out << (list.empty() ? "hints: none, nothing stood out\n" : "hints:\n");
    for (const Hint& h : list)
        out << "  - " << h.title << ": " << h.detail << '\n';
    return out.str();
}

}  // namespace socsim
