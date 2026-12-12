#!/usr/bin/env bash
# PACE-ICE setup: creates the "socsim" conda environment with CMake, GLFW, and matplotlib
# (compilers and CUDA come from PACE's modules; see env.sh)
# usage: bash scripts/pace/setup.sh
set -euo pipefail

ENV_NAME="${SOCSIM_ENV:-socsim}"
PACKAGES=(cmake glfw matplotlib)

# PACE provides conda through a module; the name changes between semesters
if ! command -v conda >/dev/null 2>&1; then
    module load anaconda3 2>/dev/null || module load miniforge3 2>/dev/null || {
        echo "error: no conda found; run 'module avail' and load an anaconda or miniforge module" >&2
        exit 1
    }
fi

# conda's scripts read unset variables, so pause "set -u" around them
set +u
eval "$(conda shell.bash hook)"
set -u

# an older version of this script put conda's compilers and CUDA in the environment;
# they break on PACE, so such an environment is rebuilt without them
if conda env list | awk '{print $1}' | grep -qx "$ENV_NAME"; then
    if conda list -n "$ENV_NAME" | grep -qE "^(gxx|gcc|cuda-nvcc) "; then
        echo "removing the old '$ENV_NAME' environment (it has conda compilers)..."
        conda env remove -y -n "$ENV_NAME"
    fi
fi

if conda env list | awk '{print $1}' | grep -qx "$ENV_NAME"; then
    echo "updating conda environment '$ENV_NAME'..."
    conda install -y -n "$ENV_NAME" -c conda-forge "${PACKAGES[@]}"
else
    echo "creating conda environment '$ENV_NAME' (a few minutes)..."
    conda create -y -n "$ENV_NAME" -c conda-forge "${PACKAGES[@]}"
fi

echo
# shellcheck source=env.sh
source "$(dirname "$0")/env.sh"
echo "cmake:        $(command -v cmake) ($(cmake --version | head -1))"
echo "next: sbatch scripts/pace/cuda.sbatch, or scripts/pace/gui.sh inside an OnDemand desktop"
