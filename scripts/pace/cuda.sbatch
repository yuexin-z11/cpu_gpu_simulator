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

# PACE's g++ and nvcc, conda's CMake
SOCSIM_NEED_CUDA=1
# shellcheck source=env.sh
source scripts/pace/env.sh

echo "== node $(hostname), job ${SLURM_JOB_ID:-?}"
nvidia-smi --query-gpu=name,driver_version,memory.total --format=csv

# configured on this node, so CMake builds for the GPU it actually has; a fresh folder each
# time, since a cache from another compiler would otherwise be reused
rm -rf build-cuda
cmake -S . -B build-cuda -DCMAKE_BUILD_TYPE=Release -DSOCSIM_BUILD_CUDA=ON \
    -DCMAKE_CXX_COMPILER="$SOCSIM_CXX" -DCMAKE_CUDA_COMPILER="$SOCSIM_NVCC" \
    -DCMAKE_CUDA_HOST_COMPILER="$SOCSIM_CXX"
cmake --build build-cuda -j "${SLURM_CPUS_PER_TASK:-4}"

./build-cuda/cuda/socsim-cuda --out results/cuda_trends_pace.csv
echo "== done: results/cuda_trends_pace.csv"
cat results/cuda_trends_pace.csv
