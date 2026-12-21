// the replay window's panels, drawn with Dear ImGui and ImPlot

#include "panels.hpp"

#include <algorithm>
#include <bitset>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <string>

#include <imgui.h>
#include <implot.h>

#include "socsim/breakdown.hpp"

namespace gui {

namespace {
using socsim::Cycle;

const char* const kCacheNames[3] = {"CPU L1", "GPU L1", "L2"};
const ImVec4 kCacheColors[3]     = {color::kAccent, color::kGood, color::kWarn};

// 69742 -> "69,742"
std::string grouped(std::uint64_t v) {
    std::string digits = std::to_string(v);
    for (int i = static_cast<int>(digits.size()) - 3; i > 0; i -= 3)
        digits.insert(i, ",");
    return digits;
}

std::string file_name(const std::string& path) {
    return std::filesystem::path(path).filename().string();
}

// text in `font` if it was loaded, otherwise in the current font
void text_in(ImFont* font, const ImVec4& col, const char* text) {
    if (font) ImGui::PushFont(font);
    ImGui::TextColored(col, "%s", text);
    if (font) ImGui::PopFont();
}

// a combo box over fixed choices for a uint32 field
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

// one combo for the CPU timing model and, when pipelined, its branch predictor
void pick_cpu(socsim::CpuConfig& cpu) {
    using socsim::CpuModel;
    using socsim::Predictor;
    struct Choice {
        const char* name;
        CpuModel model;
        Predictor predictor;
    };
    static const Choice kChoices[] = {
        {"simple", CpuModel::simple, Predictor::two_bit},
        {"pipelined, no prediction", CpuModel::pipelined, Predictor::none},
        {"pipelined, not taken", CpuModel::pipelined, Predictor::not_taken},
        {"pipelined, 2-bit", CpuModel::pipelined, Predictor::two_bit},
    };
    // the simple model ignores the predictor, so it matches on the model alone
    const auto is = [&](const Choice& c) {
        return c.model == cpu.model
               && (c.model == CpuModel::simple || c.predictor == cpu.predictor);
    };
    const char* preview = kChoices[0].name;
    for (const Choice& c : kChoices)
        if (is(c)) preview = c.name;
    if (ImGui::BeginCombo("CPU", preview)) {
        for (const Choice& c : kChoices) {
            if (ImGui::Selectable(c.name, is(c))) {
                cpu.model     = c.model;
                cpu.predictor = c.predictor;
            }
        }
        ImGui::EndCombo();
    }
}

// the phase at cycle `c`, with its colour; kernels are numbered when there are several
std::string phase_at(const Phases& p, Cycle c, ImVec4& col) {
    if (p.kernels.empty() || c < p.launch) {
        col = color::kSetup;
        return "CPU setup";
    }
    const std::size_t n = p.kernels.size();
    for (std::size_t k = 0; k < n; ++k) {
        if (c < p.kernels[k].launch) {
            col = color::kSetup;
            return "CPU between kernels";
        }
        if (c < p.kernels[k].done) {
            col = color::kKernel;
            if (n == 1) return "GPU kernel";
            return "GPU kernel " + std::to_string(k + 1) + " of " + std::to_string(n);
        }
    }
    col = color::kCheck;
    return "CPU check";
}

// launch cycle of the first kernel after `c`, wrapping round to the first kernel
Cycle next_launch(const Phases& p, Cycle c) {
    for (const KernelSpan& k : p.kernels)
        if (k.launch > c) return k.launch;
    return p.launch;
}

double rate(const HitMiss& hm) {
    const std::uint64_t total = hm.hits + hm.misses;
    return total == 0 ? 0.0 : 100.0 * static_cast<double>(hm.hits) / static_cast<double>(total);
}

// one "label   value" row of a two-column table: the label muted, the value in `col` and `mono`
void stat_row(ImFont* mono, const char* label, const std::string& value, const ImVec4& col) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextColored(color::kMuted, "%s", label);
    ImGui::TableNextColumn();
    text_in(mono, col, value.c_str());
}

// one coloured piece of a breakdown bar
struct Part {
    const char* name;
    std::uint64_t cycles;
    ImVec4 col;
};

// a labelled bar split into `parts` (in proportion to their cycles), then a legend with
// each part's cycles and share; parts with no cycles are left out
void breakdown_bar(const char* label, const std::vector<Part>& parts) {
    std::uint64_t total = 0;
    for (const Part& p : parts)
        total += p.cycles;
    if (total == 0) return;

    // the label in a fixed-width column, the bar beside it
    const float label_w = ImGui::CalcTextSize("GPU").x + ImGui::GetStyle().ItemSpacing.x * 2;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine(label_w);
    ImDrawList* dl     = ImGui::GetWindowDrawList();
    const ImVec2 o     = ImGui::GetCursorScreenPos();
    const float width  = ImGui::GetContentRegionAvail().x;
    const float height = ImGui::GetFrameHeight();
    float x            = o.x;
    for (const Part& p : parts) {
        if (p.cycles == 0) continue;
        const float w =
            width * static_cast<float>(static_cast<double>(p.cycles) / static_cast<double>(total));
        dl->AddRectFilled(ImVec2(x, o.y), ImVec2(x + w, o.y + height),
                          ImGui::ColorConvertFloat4ToU32(p.col));
        // the share inside the piece when it fits
        char pct[16];
        std::snprintf(pct, sizeof(pct), "%.0f%%", 100.0 * static_cast<double>(p.cycles) / total);
        const ImVec2 t = ImGui::CalcTextSize(pct);
        if (w > t.x + 8)
            dl->AddText(ImVec2(x + (w - t.x) / 2, o.y + (height - t.y) / 2),
                        IM_COL32(255, 255, 255, 235), pct);
        x += w;
    }
    ImGui::Dummy(ImVec2(width, height));

    // legend under the bar, lined up with it: swatch, name, cycles
    ImGui::SetCursorPosX(label_w);
    for (const Part& p : parts) {
        if (p.cycles == 0) continue;
        ImGui::ColorButton(p.name, p.col, ImGuiColorEditFlags_NoTooltip,
                           ImVec2(ImGui::GetTextLineHeight(), ImGui::GetTextLineHeight()));
        ImGui::SameLine();
        ImGui::Text("%s", p.name);
        ImGui::SameLine();
        ImGui::TextColored(color::kMuted, "%s", grouped(p.cycles).c_str());
        ImGui::SameLine(0, 24);
    }
    ImGui::NewLine();
    ImGui::Spacing();
}

// the Breakdown tab: where the whole run's cycles went, then the hints
void draw_breakdown(const Replay& replay) {
    const socsim::RunResult& r = replay.result();
    const std::uint32_t lanes  = replay.config().gpu.warp_size;
    const socsim::Breakdown b  = socsim::breakdown(r, lanes);
    const ImVec4 kPurple(0.72f, 0.55f, 0.95f, 1.0f);
    const ImVec4 kGrey(0.42f, 0.45f, 0.52f, 1.0f);

    // hints first, so they show without scrolling
    ImGui::SeparatorText("Hints");
    const std::vector<socsim::Hint> list = socsim::hints(r, lanes);
    if (list.empty()) {
        ImGui::TextColored(color::kGood, "Nothing stood out in this run.");
    }
    for (const socsim::Hint& h : list) {
        ImGui::Bullet();
        ImGui::TextColored(color::kWarn, "%s", h.title.c_str());
        ImGui::SameLine();
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(h.detail.c_str());
        ImGui::PopTextWrapPos();
    }

    ImGui::SeparatorText("Where the whole run's cycles went");
    breakdown_bar("Run", {{"CPU setup", b.cpu_setup, color::kSetup},
                          {"GPU kernels", b.gpu_kernels, color::kKernel},
                          {"CPU between kernels", b.cpu_between, kGrey},
                          {"CPU check", b.cpu_check, color::kCheck}});
    breakdown_bar("CPU", {{"working", b.cpu_working, color::kAccent},
                          {"waiting for GPU", b.cpu_waiting_gpu, kGrey},
                          {"memory stalls", b.cpu_memory_stalls, color::kWarn},
                          {"data stalls", b.cpu_data_stalls, color::kBad},
                          {"branch stalls", b.cpu_branch_stalls, kPurple}});
    breakdown_bar("GPU", {{"issuing", b.gpu_issuing, color::kKernel},
                          {"all warps waiting", b.gpu_waiting, color::kWarn}});
}

// shown in a panel before any run is loaded
void waiting() {
    ImGui::TextColored(color::kMuted, "Pick a program and press Run.");
}
}  // namespace

void draw_controls(UiState& ui, Replay& replay) {
    place(Panel::config);
    ImGui::Begin("Config", nullptr, kPanelFlags);
    // labels sit right of the widgets, so leave room for the longest one
    ImGui::PushItemWidth(-ImGui::CalcTextSize("DRAM bandwidth").x
                         - ImGui::GetStyle().ItemSpacing.x);

    // program picker, showing file names only
    ImGui::SeparatorText("Program");
    if (!ui.programs.empty()) {
        ui.program_index =
            std::clamp(ui.program_index, 0, static_cast<int>(ui.programs.size()) - 1);
        if (ImGui::BeginCombo("program", file_name(ui.programs[ui.program_index]).c_str())) {
            for (int i = 0; i < static_cast<int>(ui.programs.size()); ++i) {
                if (ImGui::Selectable(file_name(ui.programs[i]).c_str(), i == ui.program_index))
                    ui.program_index = i;
            }
            ImGui::EndCombo();
        }
    } else {
        ImGui::TextColored(color::kBad, "no programs found in programs/bin");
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
    pick_cpu(ui.config.cpu);
    ImGui::PopItemWidth();

    // Run takes most of the row; Help reopens the welcome popup
    const float help_w = ImGui::CalcTextSize("Help").x + ImGui::GetStyle().FramePadding.x * 4;
    const float run_w = ImGui::GetContentRegionAvail().x - help_w - ImGui::GetStyle().ItemSpacing.x;
    if (ImGui::Button("Run", ImVec2(run_w, 0)) && !ui.programs.empty()) {
        try {
            socsim::validate(ui.config);
            replay.load(ui.config, ui.programs[ui.program_index]);
            ui.error.clear();
        } catch (const std::exception& e) {
            ui.error = e.what();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Help", ImVec2(help_w, 0))) ui.show_help = true;
    if (!ui.error.empty()) ImGui::TextColored(color::kBad, "%s", ui.error.c_str());

    // playback: jump, step, play, speed, and a cursor slider over the whole run
    ImGui::SeparatorText("Playback");
    if (!replay.loaded()) {
        waiting();
        ImGui::End();
        return;
    }
    const Phases& p = replay.phases();
    if (ImGui::Button("|<")) replay.seek(0);
    ImGui::SetItemTooltip("back to cycle 0");
    ImGui::SameLine();
    if (ImGui::Button("Kernel")) replay.seek(next_launch(p, replay.cursor()));
    ImGui::SetItemTooltip("jump to the next GPU kernel launch");
    ImGui::SameLine();
    if (ImGui::Button("+1")) replay.step(1);
    ImGui::SameLine();
    if (ImGui::Button("+100")) replay.step(100);
    ImGui::SameLine();
    if (ImGui::Button(replay.playing ? "Pause" : "Play", ImVec2(-1, 0))) {
        // playing from the end starts over
        if (!replay.playing && replay.cursor() >= p.end) replay.seek(0);
        replay.playing = !replay.playing;
    }
    ImGui::PushItemWidth(-ImGui::CalcTextSize("DRAM bandwidth").x
                         - ImGui::GetStyle().ItemSpacing.x);
    ImGui::SliderFloat("speed", &replay.cycles_per_second, 1.0f, 200000.0f, "%.0f cycles/s",
                       ImGuiSliderFlags_Logarithmic);
    std::uint64_t cursor     = replay.cursor();
    const std::uint64_t zero = 0, end = p.end;
    if (ImGui::SliderScalar("cycle", ImGuiDataType_U64, &cursor, &zero, &end)) replay.seek(cursor);
    ImGui::PopItemWidth();
    ImGui::End();
}

void draw_timeline(const UiState& ui, const Replay& replay) {
    place(Panel::timeline);
    ImGui::Begin("Timeline", nullptr, kPanelFlags);
    if (!replay.loaded()) {
        waiting();
        ImGui::End();
        return;
    }
    const Phases& p   = replay.phases();
    const Cycle c     = replay.cursor();
    const double span = std::max<double>(1.0, static_cast<double>(p.end));

    // where the cursor is, in the colour of its phase
    ImVec4 phase_col;
    const std::string phase = phase_at(p, c, phase_col);
    if (ui.fonts.mono) ImGui::PushFont(ui.fonts.mono);
    ImGui::Text("cycle %s / %s", grouped(c).c_str(), grouped(p.end).c_str());
    if (ui.fonts.mono) ImGui::PopFont();
    ImGui::SameLine(0, 20);
    ImGui::TextColored(phase_col, "%s", phase.c_str());

    // one bar for the whole run, split into the three phases, names inside when they fit;
    // the gap above it leaves room for the cursor marker
    ImGui::Dummy(ImVec2(0, 10));
    ImDrawList* dl     = ImGui::GetWindowDrawList();
    const ImVec2 o     = ImGui::GetCursorScreenPos();
    const float width  = ImGui::GetContentRegionAvail().x;
    const float height = ImGui::GetFrameHeight() * 1.4f;
    const auto x_of    = [&](Cycle at) {
        return o.x + width * static_cast<float>(static_cast<double>(at) / span);
    };
    const bool ran     = !p.kernels.empty();
    const Cycle launch = ran ? p.launch : p.end;
    const Cycle done   = ran ? p.kernel_done : p.end;
    // draws one span of the bar with `name` inside, or `short_name` if only that fits
    const auto segment = [&](Cycle from, Cycle to, const ImVec4& col, const char* name,
                             const char* short_name = nullptr) {
        const ImVec2 a(x_of(from), o.y), b(x_of(to), o.y + height);
        dl->AddRectFilled(a, b, ImGui::ColorConvertFloat4ToU32(col));
        for (const char* label : {name, short_name}) {
            if (!label) continue;
            const ImVec2 t = ImGui::CalcTextSize(label);
            if (b.x - a.x <= t.x + 8) continue;
            dl->AddText(ImVec2((a.x + b.x - t.x) / 2, o.y + (height - t.y) / 2),
                        IM_COL32(255, 255, 255, 235), label);
            break;
        }
    };
    segment(0, launch, color::kSetup, "CPU setup");
    // each kernel in green, CPU time between kernels in the setup colour
    Cycle gpu_cycles = 0;
    for (std::size_t k = 0; k < p.kernels.size(); ++k) {
        const KernelSpan& s = p.kernels[k];
        if (k > 0) segment(p.kernels[k - 1].done, s.launch, color::kSetup, "CPU");
        const std::string name =
            p.kernels.size() == 1 ? "GPU kernel" : "Kernel " + std::to_string(k + 1);
        const std::string short_name = "K" + std::to_string(k + 1);
        segment(s.launch, s.done, color::kKernel, name.c_str(), short_name.c_str());
        // a dark line where one kernel hands over to the next
        if (k > 0)
            dl->AddLine(ImVec2(x_of(s.launch), o.y), ImVec2(x_of(s.launch), o.y + height),
                        IM_COL32(10, 14, 24, 255), 2.0f);
        gpu_cycles += s.done - s.launch;
    }
    segment(done, p.end, color::kCheck, "CPU check");
    // the cursor: a white line with a marker above the bar
    const float x = x_of(c);
    dl->AddLine(ImVec2(x, o.y - 6), ImVec2(x, o.y + height + 6), IM_COL32(255, 255, 255, 255),
                3.0f);
    dl->AddTriangleFilled(ImVec2(x - 7, o.y - 12), ImVec2(x + 7, o.y - 12), ImVec2(x, o.y - 3),
                          IM_COL32(255, 255, 255, 255));
    ImGui::Dummy(ImVec2(width, height + 8));

    // legend with each phase's length
    const auto legend = [](const ImVec4& col, const char* name, Cycle len) {
        ImGui::ColorButton(name, col, ImGuiColorEditFlags_NoTooltip,
                           ImVec2(ImGui::GetTextLineHeight(), ImGui::GetTextLineHeight()));
        ImGui::SameLine();
        ImGui::Text("%s", name);
        ImGui::SameLine();
        ImGui::TextColored(color::kMuted, "%s cycles", grouped(len).c_str());
        ImGui::SameLine(0, 30);
    };
    legend(color::kSetup, "CPU setup", launch);
    const std::string kernels_label =
        p.kernels.size() > 1 ? std::to_string(p.kernels.size()) + " GPU kernels" : "GPU kernel";
    legend(color::kKernel, kernels_label.c_str(), gpu_cycles);
    legend(color::kCheck, "CPU check", p.end - done);
    ImGui::NewLine();
    ImGui::End();
}

void draw_warp_lanes(const UiState& ui, const Replay& replay) {
    place(Panel::lanes);
    ImGui::Begin("Warp lanes", nullptr, kPanelFlags);
    if (!replay.loaded()) {
        waiting();
        ImGui::End();
        return;
    }
    if (replay.num_warps() == 0) {
        ImGui::TextColored(color::kMuted, "This program never launched a GPU kernel.");
        ImGui::End();
        return;
    }
    const std::uint32_t lanes = replay.config().gpu.warp_size;
    ImGui::TextColored(color::kMuted,
                       "Each warp's latest instruction at the cursor: a filled box is a lane "
                       "that ran it, an empty box a lane that waited.");

    // one row per warp in its own colour: a box per lane, then the mask and how many ran
    ImDrawList* dl    = ImGui::GetWindowDrawList();
    const float box   = ImGui::GetFrameHeight() * 0.9f;
    const float pad   = box * 0.22f;
    const float label = ImGui::CalcTextSize("W00").x + 10;
    for (std::uint32_t w = 0; w < replay.num_warps(); ++w) {
        const ImVec4 col         = color::for_warp(w);
        const std::uint32_t mask = replay.lane_mask(w);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(col, "W%u", w);
        ImGui::SameLine(label);
        const ImVec2 o = ImGui::GetCursorScreenPos();
        for (std::uint32_t lane = 0; lane < lanes; ++lane) {
            const ImVec2 a(o.x + lane * (box + pad), o.y + (ImGui::GetFrameHeight() - box) / 2);
            const ImVec2 b(a.x + box, a.y + box);
            if (mask & (1u << lane)) {
                dl->AddRectFilled(a, b, ImGui::ColorConvertFloat4ToU32(col), 3.0f);
            } else {
                dl->AddRect(a, b, IM_COL32(90, 98, 115, 255), 3.0f, 0, 1.5f);
            }
        }
        ImGui::Dummy(ImVec2(lanes * (box + pad), ImGui::GetFrameHeight()));
        ImGui::SameLine(0, 16);
        const auto active = static_cast<unsigned>(std::bitset<32>(mask).count());
        if (replay.last_issue(w) == 0 && mask == 0) {
            ImGui::TextColored(color::kMuted, "not issued yet");
        } else {
            char hex[16];
            std::snprintf(hex, sizeof(hex), "0x%04X", mask);
            text_in(ui.fonts.mono, col, hex);
            ImGui::SameLine();
            ImGui::Text("%2u / %u lanes", active, lanes);
            ImGui::SameLine();
            ImGui::TextColored(color::kMuted, "at cycle %s", grouped(replay.last_issue(w)).c_str());
        }
    }
    ImGui::End();
}

namespace {
// the Cache tab: hit and miss counts up to the cursor, and hit rate over the run
void draw_cache_tab(const UiState& ui, const Replay& replay) {
    // hits and misses from the start of the run up to the cursor
    ImGui::TextColored(color::kMuted, "Lookups from cycle 0 up to the cursor");
    if (ImGui::BeginTable(
            "counts", 4,
            ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchSame)) {
        ImGui::TableSetupColumn("cache");
        ImGui::TableSetupColumn("hits");
        ImGui::TableSetupColumn("misses");
        ImGui::TableSetupColumn("hit rate");
        ImGui::TableHeadersRow();
        if (ui.fonts.mono) ImGui::PushFont(ui.fonts.mono);
        for (std::uint32_t id = 0; id < 3; ++id) {
            const HitMiss hm   = replay.cache_counts(id);
            const bool touched = hm.hits + hm.misses > 0;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextColored(kCacheColors[id], "%s", kCacheNames[id]);
            ImGui::TableNextColumn();
            ImGui::Text("%s", grouped(hm.hits).c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%s", grouped(hm.misses).c_str());
            ImGui::TableNextColumn();
            if (touched) {
                ImGui::TextColored(color::for_rate(rate(hm)), "%.1f%%", rate(hm));
            } else {
                ImGui::TextColored(color::kMuted, "-");
            }
        }
        if (ui.fonts.mono) ImGui::PopFont();
        ImGui::EndTable();
    }

    // cumulative hit rate across the whole run, with the cursor marked
    const HitRateSeries& s = replay.hit_rates();
    if (ImPlot::BeginPlot("Cumulative hit rate over the run", ImVec2(-1, -1))) {
        ImPlot::SetupAxes("cycle", "hit rate", ImPlotAxisFlags_AutoFit, 0);
        ImPlot::SetupAxisLimits(ImAxis_Y1, 0.0, 1.05, ImPlotCond_Always);
        ImPlot::SetupLegend(ImPlotLocation_SouthEast);
        const int n = static_cast<int>(s.cycle.size());
        for (std::uint32_t id = 0; id < 3; ++id) {
            ImPlot::SetNextLineStyle(kCacheColors[id], 2.5f);
            ImPlot::PlotLine(kCacheNames[id], s.cycle.data(), s.rate[id].data(), n);
        }
        const double cursor = static_cast<double>(replay.cursor());
        ImPlot::SetNextLineStyle(ImVec4(1, 1, 1, 0.85f), 2.0f);
        ImPlot::PlotInfLines("cursor", &cursor, 1);
        ImPlot::EndPlot();
    }
}
}  // namespace

void draw_cache(const UiState& ui, const Replay& replay) {
    place(Panel::cache);
    ImGui::Begin("Analysis", nullptr, kPanelFlags);
    if (!replay.loaded()) {
        waiting();
        ImGui::End();
        return;
    }
    // Cache first, so it is what shows until the Breakdown tab is picked
    if (ImGui::BeginTabBar("analysis")) {
        if (ImGui::BeginTabItem("Cache")) {
            draw_cache_tab(ui, replay);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Breakdown")) {
            draw_breakdown(replay);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

void draw_stats(const UiState& ui, const Replay& replay) {
    place(Panel::stats);
    // every row fits; only the bottom padding would add a scrollbar
    ImGui::Begin("Stats", nullptr, kPanelFlags | ImGuiWindowFlags_NoScrollbar);
    if (!replay.loaded()) {
        waiting();
        ImGui::End();
        return;
    }
    const socsim::RunResult& r = replay.result();
    const std::uint32_t lanes  = replay.config().gpu.warp_size;

    // program name and the result of its own output check
    text_in(ui.fonts.heading, ImGui::GetStyle().Colors[ImGuiCol_Text],
            file_name(replay.program()).c_str());
    ImGui::SameLine(0, 14);
    ImGui::TextColored(r.passed ? color::kGood : color::kBad, "%s", r.passed ? "PASS" : "FAIL");
    ImGui::SameLine();
    ImGui::TextColored(color::kMuted, "(%s)", r.exit_reason.c_str());

    const auto pct = [](double v) {
        char b[16];
        std::snprintf(b, sizeof(b), "%.1f%%", v);
        return std::string(b);
    };
    const double div   = 100.0 * r.gpu.divergence_efficiency(lanes);
    const double lines = r.gpu.lines_per_mem_instruction();
    char lines_text[16];
    std::snprintf(lines_text, sizeof(lines_text), "%.2f", lines);

    if (ImGui::BeginTable("stats", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthStretch, 1.4f);
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImFont* mono      = ui.fonts.mono;
        const ImVec4 text = ImGui::GetStyle().Colors[ImGuiCol_Text];
        stat_row(mono, "total cycles", grouped(r.total_cycles), text);
        stat_row(mono, "GPU cycles", grouped(r.gpu.cycles), color::kKernel);
        // only worth a row when the command queue ran several
        if (r.gpu.kernels > 1) stat_row(mono, "GPU kernels", grouped(r.gpu.kernels), text);
        stat_row(mono, "CPU instructions", grouped(r.cpu.instructions), text);
        char cpi_text[16];
        std::snprintf(cpi_text, sizeof(cpi_text), "%.2f", r.cpu.cpi());
        stat_row(mono, "CPU CPI", cpi_text, text);
        // only the pipelined CPU guesses branches
        if (r.cpu.pipelined) {
            const double acc = 100.0 * r.cpu.prediction_accuracy();
            stat_row(mono, "branch accuracy", pct(acc), color::for_rate(acc));
        }
        stat_row(mono, "warp instructions", grouped(r.gpu.warp_instructions), text);
        // 100% = every lane of every issue did work
        stat_row(mono, "divergence efficiency", pct(div), color::for_rate(div));
        // 1.00 = perfectly coalesced
        stat_row(mono, "lines per memory instr", lines_text,
                 lines <= 1.5 ? color::kGood : (lines <= 4.0 ? color::kWarn : color::kBad));
        stat_row(mono, "CPU L1 hit rate", pct(100.0 * r.cpu_l1.hit_rate()),
                 color::for_rate(100.0 * r.cpu_l1.hit_rate()));
        stat_row(mono, "GPU L1 hit rate", pct(100.0 * r.gpu_l1.hit_rate()),
                 color::for_rate(100.0 * r.gpu_l1.hit_rate()));
        stat_row(mono, "L2 hit rate", pct(100.0 * r.l2.hit_rate()),
                 color::for_rate(100.0 * r.l2.hit_rate()));
        stat_row(mono, "DRAM requests", grouped(r.dram.requests), text);
        ImGui::EndTable();
    }
    ImGui::End();
}

void draw_help(UiState& ui) {
    const char* const kTitle = "Welcome to SoCSim";
    if (ui.show_help) {
        ImGui::OpenPopup(kTitle);
        ui.show_help = false;
    }
    // centred, about two thirds of the window wide
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x * 0.62f, 0), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal(kTitle, nullptr,
                                ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove
                                    | ImGuiWindowFlags_NoSavedSettings
                                    | ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    const auto para = [](const char* text) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
    };
    const auto item = [](const ImVec4& col, const char* name, const char* text) {
        ImGui::Bullet();
        ImGui::TextColored(col, "%s", name);
        ImGui::SameLine();
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
    };

    text_in(ui.fonts.heading, color::kAccent, "SoCSim replay");
    para(
        "SoCSim simulates a small chip: a RISC-V CPU and a GPU that share caches and memory. "
        "The CPU prepares data and launches a kernel on the GPU, which runs it in warps of "
        "lanes. This window runs one program with every event recorded, then lets you move "
        "through the run cycle by cycle.");

    ImGui::SeparatorText("The panels");
    item(color::kAccent, "Config",
         "pick a program and the chip's cache and memory sizes, then Run.");
    item(color::kSetup, "Timeline", "the run's three phases; the white marker is the cursor.");
    item(color::kKernel, "Warp lanes",
         "for each warp, which lanes ran its latest instruction; a half-filled row is "
         "divergence.");
    item(color::kWarn, "Analysis",
         "Cache: hits and misses up to the cursor, and hit rate over the run; Breakdown: where "
         "the cycles went, with hints about the likely cause.");
    item(color::kMuted, "Stats", "totals for the whole run, coloured green, amber, or red.");

    ImGui::SeparatorText("Try this");
    item(color::kGood, "1.",
         "Run branchy.elf, press Kernel, then Play: every warp runs only "
         "half its lanes at a time.");
    item(color::kGood, "2.",
         "Run branchy_aligned.elf: the same work with every lane busy, "
         "and fewer GPU cycles.");
    item(color::kGood, "3.",
         "Compare vecadd.elf with vecadd_strided.elf in Stats: cache lines "
         "per memory instruction go from 1.00 to about 14.6.");
    item(color::kGood, "4.",
         "Shrink the L2 to 4096 B and rerun matmul.elf: watch its L2 hit "
         "rate fall.");
    item(color::kGood, "5.",
         "Run pipeline.elf: the CPU queues three kernels at once, and the timeline "
         "shows them run back to back; Kernel steps from one to the next.");
    item(color::kGood, "6.",
         "Set CPU to pipelined and rerun branchy.elf with each predictor: no prediction "
         "is slower than the simple CPU, and the 2-bit predictor is the fastest.");

    ImGui::SeparatorText("Controls");
    para(
        "|< jumps to the start and Kernel to the next kernel launch, +1 and +100 step, Play runs "
        "at "
        "the speed slider's rate, and the cycle slider moves anywhere. Help reopens this "
        "page.");

    ImGui::Spacing();
    if (ImGui::Button("Start exploring", ImVec2(-1, ImGui::GetFrameHeight() * 1.3f)))
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

}  // namespace gui
