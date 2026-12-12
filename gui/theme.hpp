#pragma once
// colours, fonts, and the fixed panel layout of the replay window

#include <imgui.h>

namespace gui {

// fonts loaded by load_fonts; null until then (ImGui's built-in font is used instead)
struct Fonts {
    // panel text
    ImFont* body = nullptr;
    // titles and the welcome screen heading
    ImFont* heading = nullptr;
    // numbers that line up in columns
    ImFont* mono = nullptr;
};

// loads Roboto and Cousine (shipped with Dear ImGui) at `scale` x their base size
Fonts load_fonts(float scale);

// dark blue theme with rounded corners, sized for `scale`
void apply_theme(float scale);

// colours shared by the panels
namespace color {
const ImVec4 kAccent(0.35f, 0.65f, 1.00f, 1.0f);
const ImVec4 kMuted(0.60f, 0.64f, 0.72f, 1.0f);
const ImVec4 kGood(0.38f, 0.85f, 0.50f, 1.0f);
const ImVec4 kWarn(1.00f, 0.75f, 0.30f, 1.0f);
const ImVec4 kBad(1.00f, 0.42f, 0.42f, 1.0f);
// phases on the timeline: CPU setup, GPU kernel, CPU check
const ImVec4 kSetup(0.29f, 0.48f, 0.80f, 1.0f);
const ImVec4 kKernel(0.25f, 0.70f, 0.45f, 1.0f);
const ImVec4 kCheck(0.88f, 0.60f, 0.25f, 1.0f);
// green above 80%, amber above 50%, red below
ImVec4 for_rate(double percent);
// one colour per warp, repeating after eight
ImVec4 for_warp(unsigned warp);
}  // namespace color

// the five panels, each placed in a fixed spot that follows the window size
enum class Panel { config, stats, timeline, lanes, cache };

// positions and sizes the next window as `panel`; call right before ImGui::Begin
void place(Panel panel);

// flags for a panel that cannot be moved, resized, or collapsed
constexpr ImGuiWindowFlags kPanelFlags =
    ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse
    | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;

}  // namespace gui
