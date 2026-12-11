#!/usr/bin/env bash
# runs the CUDA trend check on a PACE-ICE GPU node and writes results/cuda_trends_pace.csv
# usage (from the repository root): sbatch scripts/pace/cuda.sbatch
#   to ask for a GPU type: sbatch --gres=gpu:V100:1 scripts/pace/cuda.sbatch
#   then watch it with: squeue -u $USER, and read socsim-cuda-<job id>.out when it finishes
#SBATCH --job-name=socsim-cuda
#SBATCH --gres=gpu:1
#SBATCH --cpus-per-task=4
#SBATCH --mem=8G
#SBATCH --time=00:30:00
#SBATCH --output=socsim-cuda-%j.out
set -euo pipefail

# sbatch starts in the directory it was submitted from, which must be the repository root
cd "${SLURM_SUBMIT_DIR:-.}"
if [ ! -f cuda/trends.cu ]; then
    echo "error: submit this from the repository root (cuda/trends.cu not found)" >&2
    exit 1
fi
ENV_NAME="${SOCSIM_ENV:-socsim}"

# compiler, nvcc, and build tools all come from the conda environment (setup.sh)
if ! command -v conda >/dev/null 2>&1; then
    module load anaconda3 2>/dev/null || module load miniforge3 2>/dev/null || true
fi
# conda's scripts read unset variables, so pause "set -u" around them
set +u
eval "$(conda shell.bash hook)"
conda activate "$ENV_NAME"
set -u
# PACE's own CUDA module pairs nvcc with a system gcc that has no C++ compiler, so it is not used
if ! command -v nvcc >/dev/null 2>&1; then
    echo "error: no nvcc in '$ENV_NAME'; run: bash scripts/pace/setup.sh" >&2
    exit 1
fi

echo "== node $(hostname), job ${SLURM_JOB_ID:-?}"
nvidia-smi --query-gpu=name,driver_version,memory.total --format=csv
nvcc --version | tail -1
"$CXX" --version | head -1

# configured on this node, so CMake builds for the GPU it actually has
# nvcc must use the conda C++ compiler, never whatever gcc is first on PATH
cmake -S . -B build-cuda -DCMAKE_BUILD_TYPE=Release -DSOCSIM_BUILD_CUDA=ON \
    -DCMAKE_CXX_COMPILER="$(command -v "$CXX")" -DCMAKE_CUDA_HOST_COMPILER="$(command -v "$CXX")"
cmake --build build-cuda -j "${SLURM_CPUS_PER_TASK:-4}"

./build-cuda/cuda/socsim-cuda --out results/cuda_trends_pace.csv
echo "== done: results/cuda_trends_pace.csv"
cat results/cuda_trends_pace.csv
