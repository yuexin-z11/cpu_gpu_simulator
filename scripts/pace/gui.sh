#!/usr/bin/env bash
# builds the replay window and opens it; run from a terminal inside a PACE-ICE OnDemand
# Interactive Desktop (a VS Code or SSH terminal cannot see the desktop's display)
# usage: bash scripts/pace/gui.sh [program.elf]    (default: programs/bin/branchy.elf)
set -euo pipefail

# work from the repository root, wherever the script is called from
cd "$(dirname "$0")/../.."
ENV_NAME="${SOCSIM_ENV:-socsim}"
PROGRAM="${1:-programs/bin/branchy.elf}"

if [ -z "${DISPLAY:-}" ]; then
    echo "error: no DISPLAY; open this terminal inside the OnDemand Interactive Desktop" >&2
    exit 1
fi

if ! command -v conda >/dev/null 2>&1; then
    module load anaconda3 2>/dev/null || module load miniforge3 2>/dev/null || true
fi
# conda's scripts read unset variables, so pause "set -u" around them
set +u
eval "$(conda shell.bash hook)"
conda activate "$ENV_NAME"
set -u

# configure once; later runs only rebuild what changed
if [ ! -f build-gui/CMakeCache.txt ]; then
    cmake -S . -B build-gui -DCMAKE_BUILD_TYPE=Release -DSOCSIM_BUILD_GUI=ON
fi
cmake --build build-gui -j

# a screenshot first, so there is a record even if the window is closed straight away
./build-gui/gui/socsim-gui --program "$PROGRAM" --cursor 15105 --screenshot replay_pace.ppm
echo "saved replay_pace.ppm; opening the window (close it to finish)"
./build-gui/gui/socsim-gui --program "$PROGRAM"
