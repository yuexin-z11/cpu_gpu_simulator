#!/usr/bin/env bash
# PACE-ICE setup: creates (or updates) the "socsim" conda environment with every build tool,
# including CUDA, so nvcc and the C++ compiler always come from the same place
# usage: bash scripts/pace/setup.sh
set -euo pipefail

ENV_NAME="${SOCSIM_ENV:-socsim}"
# the same versions as the tested local setup: CUDA 12.9 needs GCC 14 or older
PACKAGES=(cmake "gxx=14" glfw matplotlib "cuda-version=12.9" cuda-nvcc cuda-cudart-dev)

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

if conda env list | awk '{print $1}' | grep -qx "$ENV_NAME"; then
    echo "updating conda environment '$ENV_NAME' (adds anything missing)..."
    conda install -y -n "$ENV_NAME" -c conda-forge "${PACKAGES[@]}"
else
    echo "creating conda environment '$ENV_NAME' (a few minutes)..."
    conda create -y -n "$ENV_NAME" -c conda-forge "${PACKAGES[@]}"
fi

set +u
conda activate "$ENV_NAME"
set -u
echo
echo "ready: $(cmake --version | head -1)"
echo "       $("$CXX" --version | head -1)"
echo "       $(nvcc --version | tail -1)"
echo "next: sbatch scripts/pace/cuda.sbatch, or scripts/pace/gui.sh inside an OnDemand desktop"
