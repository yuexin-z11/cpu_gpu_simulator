# shared PACE-ICE environment for the other scripts; source it, do not run it
# picks PACE's own g++ (and nvcc when SOCSIM_NEED_CUDA=1) and activates the "socsim"
# conda environment for CMake and GLFW only
# conda's C++ compiler cannot find its own helper programs on PACE, so it is never used
# sets: SOCSIM_CXX (and SOCSIM_NVCC); either can be preset to override the choice

ENV_NAME="${SOCSIM_ENV:-socsim}"

# PACE's compiler and CUDA come from modules; gcc is usually loaded already
if ! command -v module >/dev/null 2>&1; then
    echo "note: no 'module' command; using the compilers already on PATH" >&2
elif [ -z "${SOCSIM_CXX:-}" ] && ! command -v g++ >/dev/null 2>&1; then
    module load gcc
fi
if [ "${SOCSIM_NEED_CUDA:-0}" = 1 ] && [ -z "${SOCSIM_NVCC:-}" ] && command -v module >/dev/null 2>&1; then
    module load cuda
fi

# remember the full paths now, before conda puts its own (broken) compilers first on PATH
SOCSIM_CXX="${SOCSIM_CXX:-$(command -v g++ || true)}"
if [ -z "$SOCSIM_CXX" ]; then
    echo "error: no g++ found; run 'module avail gcc' and load one" >&2
    exit 1
fi
if [ "${SOCSIM_NEED_CUDA:-0}" = 1 ]; then
    SOCSIM_NVCC="${SOCSIM_NVCC:-$(command -v nvcc || true)}"
    if [ -z "$SOCSIM_NVCC" ]; then
        echo "error: no nvcc found; run 'module avail cuda' and load one" >&2
        exit 1
    fi
fi

# conda itself also comes from a module on PACE
if ! command -v conda >/dev/null 2>&1; then
    module load anaconda3 2>/dev/null || module load miniforge3 2>/dev/null || true
fi
# conda's scripts read unset variables, so pause "set -u" around them
set +u
eval "$(conda shell.bash hook)"
conda activate "$ENV_NAME"
set -u
# a leftover conda nvcc package would point nvcc at conda's compiler through these
unset NVCC_PREPEND_FLAGS NVCC_APPEND_FLAGS CUDAHOSTCXX

echo "C++ compiler: $SOCSIM_CXX ($("$SOCSIM_CXX" --version | head -1))"
if [ "${SOCSIM_NEED_CUDA:-0}" = 1 ]; then
    echo "nvcc:         $SOCSIM_NVCC ($("$SOCSIM_NVCC" --version | tail -1))"
fi
