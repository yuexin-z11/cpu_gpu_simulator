#pragma once
// one function per window panel; each only reads from the Replay, except
// draw_controls, which may start a new run or move the cursor

#include <string>
#include <vector>

#include "replay.hpp"
#include "socsim/config.hpp"
#include "theme.hpp"

namespace gui {

struct UiState {
    // the chip the next Run uses, edited in the Config panel
    socsim::ChipConfig config;
    // full paths of the ELF files offered in the program picker
    std::vector<std::string> programs;
    int program_index = 0;
    // last load or validation error, shown in red
    std::string error;
    // set to open the welcome / how-to popup on the next frame
    bool show_help = false;
    Fonts fonts;
};

// program, chip settings, run, playback, and the Help button
void draw_controls(UiState& ui, Replay& replay);
// CPU setup / GPU kernel / CPU check bar with the cursor
void draw_timeline(const UiState& ui, const Replay& replay);
// active lanes per warp at the cursor
void draw_warp_lanes(const UiState& ui, const Replay& replay);
// cumulative hit rate per cache over the run, and counts up to the cursor
void draw_cache(const UiState& ui, const Replay& replay);
// PASS, cycles, divergence, coalescing, hit rates
void draw_stats(const UiState& ui, const Replay& replay);
// the welcome / how-to popup, opened at start-up and by the Help button
void draw_help(UiState& ui);

}  // namespace gui
