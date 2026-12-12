#!/usr/bin/env bash
# builds the replay window and opens it; run from a terminal inside a PACE-ICE OnDemand
# Interactive Desktop (a VS Code or SSH terminal cannot see the desktop's display)
# usage: bash scripts/pace/gui.sh [program.elf]    (default: programs/bin/branchy.elf)
#   SOCSIM_BUILD_ONLY=1 builds without opening anything, so it also works in a plain terminal
set -euo pipefail

# work from the repository root, wherever the script is called from
cd "$(dirname "$0")/../.."
PROGRAM="${1:-programs/bin/branchy.elf}"

if [ "${SOCSIM_BUILD_ONLY:-0}" != 1 ] && [ -z "${DISPLAY:-}" ]; then
    echo "error: no DISPLAY; open this terminal inside the OnDemand Interactive Desktop" >&2
    echo "       (or build only, from any terminal: SOCSIM_BUILD_ONLY=1 bash $0)" >&2
    exit 1
fi

# PACE's g++, conda's CMake and GLFW
# shellcheck source=env.sh
source scripts/pace/env.sh

# configure once with PACE's g++; later runs only rebuild what changed
if ! grep -qs "CMAKE_CXX_COMPILER:.*=$SOCSIM_CXX\$" build-gui/CMakeCache.txt; then
    rm -rf build-gui
    cmake -S . -B build-gui -DCMAKE_BUILD_TYPE=Release -DSOCSIM_BUILD_GUI=ON \
        -DCMAKE_CXX_COMPILER="$SOCSIM_CXX"
fi
cmake --build build-gui -j 4
if [ "${SOCSIM_BUILD_ONLY:-0}" = 1 ]; then
    echo "built build-gui/gui/socsim-gui; open it from the OnDemand desktop with: bash $0"
    exit 0
fi

# a screenshot first, so there is a record even if the window is closed straight away
./build-gui/gui/socsim-gui --program "$PROGRAM" --cursor 15105 --screenshot replay_pace.ppm
echo "saved replay_pace.ppm; opening the window (close it to finish)"
./build-gui/gui/socsim-gui --program "$PROGRAM"
