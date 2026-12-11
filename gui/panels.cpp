// the replay window's panels, drawn with Dear ImGui and ImPlot

#include "panels.hpp"

#include <algorithm>
#include <bitset>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>

#include <imgui.h>
#include <implot.h>

namespace gui {

namespace {
using socsim::Cycle;

// phase colours: setup, kernel, check
const ImU32 kSetupColor  = IM_COL32(70, 110, 170, 255);
const ImU32 kKernelColor = IM_COL32(60, 160, 90, 255);
const ImU32 kCheckColor  = IM_COL32(200, 140, 60, 255);
const ImVec4 kActiveLane(0.30f, 0.80f, 0.45f, 1.0f);

const char* const kCacheNames[3] = {"CPU L1", "GPU L1", "L2"};

unsigned long long ull(std::uint64_t v) {
    return static_cast<unsigned long long>(v);
}

// a combo box over power-of-two choices for a uint32 field
void pick_u32(const char* label, std::uint32_t& value, const std::uint32_t* options, int count,
              const char* unit) {
    char preview[32];
    std::snprintf(preview, sizeof(preview), "%u %s", value, unit);
    if (ImGui::BeginCombo(label, preview)) {
        for (int i = 0; i < count; ++i) {
            char item[32];
            std::snprintf(item, sizeof(item), "%u %s", options[i], unit);
            if (ImGui::Selectable(item, options[i] == value)) value = options[i];
        }
        ImGui::EndCombo();
    }
}

const char* phase_at(const Phases& p, Cycle c) {
    if (p.launch == 0 || c < p.launch) return "CPU setup";
    if (c < p.kernel_done) return "GPU kernel";
    return "CPU check";
}

double rate(const HitMiss& hm) {
    const std::uint64_t total = hm.hits + hm.misses;
    return total == 0 ? 0.0 : 100.0 * static_cast<double>(hm.hits) / static_cast<double>(total);
}
}  // namespace

void set_default_layout(const char* panel) {
    struct Box {
        const char* name;
        float x, y, w, h;
    };
    static const Box kBoxes[] = {
        {"Config", 0, 0, 340, 470},     {"Stats", 0, 470, 340, 330},
        {"Timeline", 340, 0, 940, 150}, {"Warp lanes", 340, 150, 940, 250},
        {"Cache", 340, 400, 940, 400},
    };
    for (const Box& b : kBoxes) {
        if (std::strcmp(b.name, panel) == 0) {
            ImGui::SetNextWindowPos(ImVec2(b.x, b.y), ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSize(ImVec2(b.w, b.h), ImGuiCond_FirstUseEver);
        }
    }
}

void draw_controls(UiState& ui, Replay& replay) {
    set_default_layout("Config");
    ImGui::Begin("Config");

    // program picker, showing file names only
    ImGui::SeparatorText("Program");
    if (!ui.programs.empty()) {
        ui.program_index =
            std::clamp(ui.program_index, 0, static_cast<int>(ui.programs.size()) - 1);
        const std::string current =
            std::filesystem::path(ui.programs[ui.program_index]).filename().string();
        if (ImGui::BeginCombo("program", current.c_str())) {
            for (int i = 0; i < static_cast<int>(ui.programs.size()); ++i) {
                const std::string name = std::filesystem::path(ui.programs[i]).filename().string();
                if (ImGui::Selectable(name.c_str(), i == ui.program_index)) ui.program_index = i;
            }
            ImGui::EndCombo();
        }
    } else {
        ImGui::TextDisabled("no programs found");
    }

    // the chip settings the comparisons sweep over
    ImGui::SeparatorText("Chip");
    static const std::uint32_t kCacheSizes[] = {2048, 4096, 8192, 16384, 32768, 65536, 131072};
    static const std::uint32_t kWarpSizes[]  = {8, 16, 32};
    static const std::uint32_t kBandwidths[] = {4, 8, 16, 32, 64};
    pick_u32("GPU L1", ui.config.gpu_l1.size_bytes, kCacheSizes, 7, "B");
    pick_u32("L2", ui.config.l2.size_bytes, kCacheSizes, 7, "B");
    pick_u32("warp size", ui.config.gpu.warp_size, kWarpSizes, 3, "lanes");
    const std::uint32_t lat_min = 10, lat_max = 400;
    ImGui::SliderScalar("DRAM latency", ImGuiDataType_U32, &ui.config.dram.latency, &lat_min,
                        &lat_max, "%u cycles");
    pick_u32("DRAM bandwidth", ui.config.dram.bytes_per_cycle, kBandwidths, 5, "B/cycle");

    if (ImGui::Button("Run", ImVec2(120, 0)) && !ui.programs.empty()) {
        try {
            socsim::validate(ui.config);
            replay.load(ui.config, ui.programs[ui.program_index]);
            ui.error.clear();
        } catch (const std::exception& e) {
            ui.error = e.what();
        }
    }
    if (!ui.error.empty()) ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), "%s", ui.error.c_str());

    // playback: jump, step, play, and a cursor slider over the whole run
    ImGui::SeparatorText("Playback");
    if (!replay.loaded()) {
        ImGui::TextDisabled("press Run to simulate a program");
        ImGui::End();
        return;
    }
    const Phases& p = replay.phases();
    if (ImGui::Button("|<")) replay.seek(0);
    ImGui::SameLine();
    if (ImGui::Button("kernel")) replay.seek(p.launch);
    ImGui::SameLine();
    if (ImGui::Button("+1")) replay.step(1);
    ImGui::SameLine();
    if (ImGui::Button("+100")) replay.step(100);
    ImGui::SameLine();
    if (ImGui::Button(replay.playing ? "Pause" : "Play")) {
        // playing from the end starts over
        if (!replay.playing && replay.cursor() >= p.end) replay.seek(0);
        replay.playing = !replay.playing;
    }
    ImGui::SliderFloat("speed", &replay.cycles_per_second, 1.0f, 200000.0f, "%.0f cycles/s",
                       ImGuiSliderFlags_Logarithmic);
    std::uint64_t cursor     = replay.cursor();
    const std::uint64_t zero = 0, end = p.end;
    if (ImGui::SliderScalar("cycle", ImGuiDataType_U64, &cursor, &zero, &end)) replay.seek(cursor);
    ImGui::End();
}

void draw_timeline(const Replay& replay) {
    set_default_layout("Timeline");
    ImGui::Begin("Timeline");
    if (!replay.loaded()) {
        ImGui::TextDisabled("no run loaded");
        ImGui::End();
        return;
    }
    const Phases& p   = replay.phases();
    const Cycle c     = replay.cursor();
    const double span = std::max<double>(1.0, static_cast<double>(p.end));
    ImGui::Text("cycle %llu / %llu   %s", ull(c), ull(p.end), phase_at(p, c));

    // one bar for the whole run, split into the three phases
    ImDrawList* dl     = ImGui::GetWindowDrawList();
    const ImVec2 o     = ImGui::GetCursorScreenPos();
    const float width  = ImGui::GetContentRegionAvail().x;
    const float height = 28.0f;
    const auto x_of    = [&](Cycle at) {
        return o.x + width * static_cast<float>(static_cast<double>(at) / span);
    };
    const Cycle launch = p.launch ? p.launch : p.end;
    const Cycle done   = p.launch ? p.kernel_done : p.end;
    dl->AddRectFilled(ImVec2(x_of(0), o.y), ImVec2(x_of(launch), o.y + height), kSetupColor);
    dl->AddRectFilled(ImVec2(x_of(launch), o.y), ImVec2(x_of(done), o.y + height), kKernelColor);
    dl->AddRectFilled(ImVec2(x_of(done), o.y), ImVec2(x_of(p.end), o.y + height), kCheckColor);
    // the cursor, a white line slightly taller than the bar
    dl->AddLine(ImVec2(x_of(c), o.y - 4), ImVec2(x_of(c), o.y + height + 4),
                IM_COL32(255, 255, 255, 255), 2.0f);
    ImGui::Dummy(ImVec2(width, height + 6));

    // legend with each phase's length
    const auto legend = [](ImU32 color, const char* name, Cycle len) {
        ImGui::ColorButton(name, ImGui::ColorConvertU32ToFloat4(color),
                           ImGuiColorEditFlags_NoTooltip, ImVec2(12, 12));
        ImGui::SameLine();
        ImGui::Text("%s: %llu cycles", name, ull(len));
        ImGui::SameLine(0, 24);
    };
    legend(kSetupColor, "CPU setup", launch);
    legend(kKernelColor, "GPU kernel", done - launch);
    legend(kCheckColor, "CPU check", p.end - done);
    ImGui::NewLine();
    ImGui::End();
}

void draw_warp_lanes(const Replay& replay) {
    set_default_layout("Warp lanes");
    ImGui::Begin("Warp lanes");
    if (!replay.loaded() || replay.num_warps() == 0) {
        ImGui::TextDisabled(replay.loaded() ? "this program never ran a kernel" : "no run loaded");
        ImGui::End();
        return;
    }
    const std::uint32_t lanes = replay.config().gpu.warp_size;
    ImGui::TextDisabled("each warp's latest instruction at the cursor; filled = lane active");

    // one row per warp: a box per lane, then how many were active
    ImDrawList* dl   = ImGui::GetWindowDrawList();
    const float box  = 16.0f;
    const float pad  = 3.0f;
    const ImU32 idle = IM_COL32(110, 110, 110, 255);
    for (std::uint32_t w = 0; w < replay.num_warps(); ++w) {
        const std::uint32_t mask = replay.lane_mask(w);
        ImGui::Text("W%u", w);
        ImGui::SameLine(40);
        const ImVec2 o = ImGui::GetCursorScreenPos();
        for (std::uint32_t lane = 0; lane < lanes; ++lane) {
            const ImVec2 a(o.x + lane * (box + pad), o.y);
            const ImVec2 b(a.x + box, a.y + box);
            if (mask & (1u << lane)) {
                dl->AddRectFilled(a, b, ImGui::ColorConvertFloat4ToU32(kActiveLane), 2.0f);
            } else {
                dl->AddRect(a, b, idle, 2.0f);
            }
        }
        ImGui::Dummy(ImVec2(lanes * (box + pad), box));
        ImGui::SameLine();
        const auto active = static_cast<int>(std::bitset<32>(mask).count());
        if (replay.last_issue(w) == 0 && mask == 0) {
            ImGui::TextDisabled("not issued yet");
        } else {
            ImGui::Text("%2d / %u lanes  (issued at cycle %llu)", active, lanes,
                        ull(replay.last_issue(w)));
        }
    }
    ImGui::End();
}

void draw_cache(const Replay& replay) {
    set_default_layout("Cache");
    ImGui::Begin("Cache");
    if (!replay.loaded()) {
        ImGui::TextDisabled("no run loaded");
        ImGui::End();
        return;
    }

    // hits and misses from the start of the run up to the cursor
    if (ImGui::BeginTable("counts", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("cache");
        ImGui::TableSetupColumn("hits");
        ImGui::TableSetupColumn("misses");
        ImGui::TableSetupColumn("hit rate");
        ImGui::TableHeadersRow();
        for (std::uint32_t id = 0; id < 3; ++id) {
            const HitMiss hm = replay.cache_counts(id);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(kCacheNames[id]);
            ImGui::TableNextColumn();
            ImGui::Text("%llu", ull(hm.hits));
            ImGui::TableNextColumn();
            ImGui::Text("%llu", ull(hm.misses));
            ImGui::TableNextColumn();
            ImGui::Text("%.1f%%", rate(hm));
        }
        ImGui::EndTable();
    }

    // cumulative hit rate across the whole run, with the cursor marked
    const HitRateSeries& s = replay.hit_rates();
    if (ImPlot::BeginPlot("cumulative hit rate", ImVec2(-1, -1))) {
        ImPlot::SetupAxes("cycle", "hit rate", ImPlotAxisFlags_AutoFit, 0);
        ImPlot::SetupAxisLimits(ImAxis_Y1, 0.0, 1.05, ImPlotCond_Always);
        const int n = static_cast<int>(s.cycle.size());
        for (std::uint32_t id = 0; id < 3; ++id)
            ImPlot::PlotLine(kCacheNames[id], s.cycle.data(), s.rate[id].data(), n);
        const double cursor = static_cast<double>(replay.cursor());
        ImPlot::PlotInfLines("cursor", &cursor, 1);
        ImPlot::EndPlot();
    }
    ImGui::End();
}

void draw_stats(const Replay& replay) {
    set_default_layout("Stats");
    ImGui::Begin("Stats");
    if (!replay.loaded()) {
        ImGui::TextDisabled("no run loaded");
        ImGui::End();
        return;
    }
    const socsim::RunResult& r = replay.result();
    const std::uint32_t lanes  = replay.config().gpu.warp_size;
    ImGui::TextUnformatted(std::filesystem::path(replay.program()).filename().string().c_str());
    ImGui::TextColored(r.passed ? ImVec4(0.4f, 0.9f, 0.5f, 1) : ImVec4(1, 0.4f, 0.4f, 1),
                       "%s  (%s)", r.passed ? "PASS" : "FAIL", r.exit_reason.c_str());
    ImGui::SeparatorText("whole run");
    ImGui::Text("total cycles      %llu", ull(r.total_cycles));
    ImGui::Text("GPU cycles        %llu", ull(r.gpu.cycles));
    ImGui::Text("CPU instructions  %llu", ull(r.cpu.instructions));
    ImGui::Text("warp instructions %llu", ull(r.gpu.warp_instructions));
    ImGui::SeparatorText("SIMT");
    ImGui::Text("divergence efficiency  %.1f%%", 100.0 * r.gpu.divergence_efficiency(lanes));
    ImGui::Text("lines per memory instr %.2f", r.gpu.lines_per_mem_instruction());
    ImGui::SeparatorText("memory");
    ImGui::Text("CPU L1 %.1f%%  GPU L1 %.1f%%  L2 %.1f%%", 100.0 * r.cpu_l1.hit_rate(),
                100.0 * r.gpu_l1.hit_rate(), 100.0 * r.l2.hit_rate());
    ImGui::Text("DRAM   %llu requests, %llu bytes", ull(r.dram.requests), ull(r.dram.bytes));
    ImGui::End();
}

}  // namespace gui
