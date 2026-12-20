#!/usr/bin/env bash
# web: builds the replay window for the browser with Emscripten and serves it on localhost
# usage: bash scripts/web.sh [port]   (needs emsdk; set EMSDK_DIR if it is not in ~/emsdk)
set -euo pipefail

PORT="${1:-8000}"
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
EMSDK_DIR="${EMSDK_DIR:-$HOME/emsdk}"

# emcc on the PATH, from an activated emsdk or the default install folder
if ! command -v emcc >/dev/null 2>&1; then
    if [ ! -f "$EMSDK_DIR/emsdk_env.sh" ]; then
        echo "error: Emscripten not found. Install it once with:" >&2
        echo "  git clone https://github.com/emscripten-core/emsdk.git ~/emsdk" >&2
        echo "  ~/emsdk/emsdk install latest && ~/emsdk/emsdk activate latest" >&2
        exit 1
    fi
    # shellcheck disable=SC1091
    source "$EMSDK_DIR/emsdk_env.sh" >/dev/null 2>&1
fi

cd "$ROOT"
emcmake cmake -S . -B build-web -DCMAKE_BUILD_TYPE=Release -DSOCSIM_BUILD_GUI=ON \
    -DSOCSIM_BUILD_TESTS=OFF >/dev/null
cmake --build build-web -j 4

# the page loads socsim-gui.wasm and .data with fetch, so it must come from a server
echo "== open http://localhost:$PORT/socsim-gui.html  (Ctrl+C stops the server)"
python3 -m http.server "$PORT" --bind 127.0.0.1 --directory build-web/gui
