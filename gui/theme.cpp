// colours, fonts, and the fixed panel layout of the replay window

#include "theme.hpp"

#include <filesystem>
#include <string>

namespace gui {

namespace {
// text size in pixels before high-DPI scaling
constexpr float kBodySize    = 18.0f;
constexpr float kHeadingSize = 24.0f;

ImFont* try_font(const char* file, float size) {
    const std::string path = std::string(SOCSIM_FONT_DIR) + "/" + file;
    if (!std::filesystem::exists(path)) return nullptr;
    return ImGui::GetIO().Fonts->AddFontFromFileTTF(path.c_str(), size);
}
}  // namespace

Fonts load_fonts(float scale) {
    Fonts f;
    // the first font added is the default for every window
    f.body    = try_font("Roboto-Medium.ttf", kBodySize * scale);
    f.heading = try_font("Roboto-Medium.ttf", kHeadingSize * scale);
    f.mono    = try_font("Cousine-Regular.ttf", kBodySize * scale);
    // without the TTF files, enlarge ImGui's built-in bitmap font instead
    if (!f.body) ImGui::GetIO().FontGlobalScale = 1.4f * scale;
    return f;
}

void apply_theme(float scale) {
    ImGui::StyleColorsDark();
    ImGuiStyle& s             = ImGui::GetStyle();
    s.WindowRounding          = 0.0f;
    s.FrameRounding           = 5.0f;
    s.GrabRounding            = 5.0f;
    s.PopupRounding           = 8.0f;
    s.WindowBorderSize        = 1.0f;
    s.WindowPadding           = ImVec2(12, 10);
    s.FramePadding            = ImVec2(8, 5);
    s.ItemSpacing             = ImVec2(10, 8);
    s.SeparatorTextBorderSize = 2.0f;
    s.ScaleAllSizes(scale);

    ImVec4* c                     = s.Colors;
    c[ImGuiCol_WindowBg]          = ImVec4(0.07f, 0.08f, 0.11f, 1.0f);
    c[ImGuiCol_PopupBg]           = ImVec4(0.09f, 0.11f, 0.15f, 0.98f);
    c[ImGuiCol_Border]            = ImVec4(0.20f, 0.25f, 0.34f, 1.0f);
    c[ImGuiCol_TitleBg]           = ImVec4(0.11f, 0.19f, 0.32f, 1.0f);
    c[ImGuiCol_TitleBgActive]     = ImVec4(0.11f, 0.19f, 0.32f, 1.0f);
    c[ImGuiCol_FrameBg]           = ImVec4(0.13f, 0.16f, 0.22f, 1.0f);
    c[ImGuiCol_FrameBgHovered]    = ImVec4(0.18f, 0.23f, 0.32f, 1.0f);
    c[ImGuiCol_FrameBgActive]     = ImVec4(0.22f, 0.29f, 0.40f, 1.0f);
    c[ImGuiCol_Button]            = ImVec4(0.17f, 0.36f, 0.62f, 1.0f);
    c[ImGuiCol_ButtonHovered]     = ImVec4(0.24f, 0.46f, 0.78f, 1.0f);
    c[ImGuiCol_ButtonActive]      = ImVec4(0.14f, 0.30f, 0.54f, 1.0f);
    c[ImGuiCol_Header]            = ImVec4(0.17f, 0.36f, 0.62f, 0.55f);
    c[ImGuiCol_HeaderHovered]     = ImVec4(0.24f, 0.46f, 0.78f, 0.80f);
    c[ImGuiCol_HeaderActive]      = ImVec4(0.24f, 0.46f, 0.78f, 1.0f);
    c[ImGuiCol_SliderGrab]        = color::kAccent;
    c[ImGuiCol_SliderGrabActive]  = ImVec4(0.55f, 0.78f, 1.00f, 1.0f);
    c[ImGuiCol_CheckMark]         = color::kAccent;
    c[ImGuiCol_Separator]         = ImVec4(0.25f, 0.31f, 0.42f, 1.0f);
    c[ImGuiCol_Text]              = ImVec4(0.92f, 0.94f, 0.97f, 1.0f);
    c[ImGuiCol_TextDisabled]      = color::kMuted;
    c[ImGuiCol_TableHeaderBg]     = ImVec4(0.12f, 0.20f, 0.33f, 1.0f);
    c[ImGuiCol_TableBorderStrong] = ImVec4(0.22f, 0.28f, 0.38f, 1.0f);
    c[ImGuiCol_TableBorderLight]  = ImVec4(0.17f, 0.21f, 0.29f, 1.0f);
    c[ImGuiCol_TableRowBgAlt]     = ImVec4(1.0f, 1.0f, 1.0f, 0.03f);
    c[ImGuiCol_ModalWindowDimBg]  = ImVec4(0.0f, 0.0f, 0.0f, 0.55f);
}

namespace color {
ImVec4 for_rate(double percent) {
    if (percent >= 80.0) return kGood;
    if (percent >= 50.0) return kWarn;
    return kBad;
}

ImVec4 for_warp(unsigned warp) {
    static const ImVec4 kWarps[8] = {
        {0.38f, 0.85f, 0.50f, 1.0f}, {0.35f, 0.65f, 1.00f, 1.0f}, {1.00f, 0.75f, 0.30f, 1.0f},
        {0.85f, 0.50f, 0.95f, 1.0f}, {0.30f, 0.85f, 0.85f, 1.0f}, {1.00f, 0.50f, 0.50f, 1.0f},
        {0.80f, 0.85f, 0.35f, 1.0f}, {0.95f, 0.60f, 0.80f, 1.0f},
    };
    return kWarps[warp % 8];
}
}  // namespace color

void place(Panel panel) {
    // left column: config over stats; right column: timeline, warp lanes, cache
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 o          = vp->WorkPos;
    const float w           = vp->WorkSize.x;
    const float h           = vp->WorkSize.y;
    const float left        = w * 0.30f;
    const float right       = w - left;
    // config needs the most height (16 rows of controls); stats fit in the rest
    const float config_h   = h * 0.595f;
    const float timeline_h = h * 0.20f;
    const float lanes_h    = h * 0.30f;
    ImVec2 pos, size;
    switch (panel) {
    case Panel::config:
        pos  = o;
        size = ImVec2(left, config_h);
        break;
    case Panel::stats:
        pos  = ImVec2(o.x, o.y + config_h);
        size = ImVec2(left, h - config_h);
        break;
    case Panel::timeline:
        pos  = ImVec2(o.x + left, o.y);
        size = ImVec2(right, timeline_h);
        break;
    case Panel::lanes:
        pos  = ImVec2(o.x + left, o.y + timeline_h);
        size = ImVec2(right, lanes_h);
        break;
    case Panel::cache:
        pos  = ImVec2(o.x + left, o.y + timeline_h + lanes_h);
        size = ImVec2(right, h - timeline_h - lanes_h);
        break;
    }
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
}

}  // namespace gui
