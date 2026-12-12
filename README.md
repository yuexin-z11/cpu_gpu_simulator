# SoCSim: A CPU–GPU System Simulator

**Author:** Yuexin Zhang  
**Status:** Under active development. The simulator, its replay window, and a CUDA comparison on real GPUs all work today; I am still adding to it (see [Under development](#under-development)).

SoCSim simulates a small chip, cycle by cycle: a RISC-V CPU and a GPU that share caches and memory. The CPU prepares data and launches a kernel on the GPU, which runs it in warps of lanes, and SoCSim reports whether the program's answer was right, how many cycles it took, and where the time went. It is built to make GPU effects such as memory coalescing, branch divergence, and cache size easy to measure and to see.

![SoCSim's replay window running branchy.elf](docs/replay_screenshot.png)

*The replay window running `branchy.elf`.*

## What it does

- **Simulates** an RV32IM CPU and a SIMT GPU that runs the same instruction set, with private L1 caches, a shared L2, and DRAM.
- **Runs real programs**: five C workloads, compiled for RISC-V and included ready to run.
- **Sweeps** many chip configurations in parallel on `std::thread` workers, with results that are identical at any thread count.
- **Replays** a run in a window: the timeline, which warp lanes are active, and cache behaviour, cycle by cycle.
- **Checks itself against real GPUs**: the same comparisons as CUDA kernels on an NVIDIA GPU.

## Requirements

| | Needed for | Tested with |
| --- | --- | --- |
| Linux, x86-64 | everything | Ubuntu 26.04 (also under WSL2) and RHEL 9 |
| C++17 compiler | everything | GCC 12.3, 12.4, and 14.4 |
| CMake 3.16 or newer | everything | CMake 4.4 and 4.5 |
| Python 3 with matplotlib | the plots | Python 3.11 |
| A display with OpenGL 3.3, and GLFW | the replay window | a Linux desktop or WSLg (software rendering is enough) |
| NVIDIA GPU with CUDA 12 | the CUDA comparison | RTX 3080 Ti Laptop GPU (sm_86); H100 80GB (sm_90) |
| RISC-V GCC (`riscv64-unknown-elf-gcc`) | only to rebuild the example programs | 14.2 |

Any multi-core CPU will do; more cores make sweeps faster. nlohmann/json, Dear ImGui, and ImPlot are downloaded by CMake when they are not installed. The window and the CUDA comparison are optional build targets, so the simulator builds and runs without a display or a GPU.

## Build and run

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/socsim_tests                     # 61 checks

# one program on the default chip
./build/socsim run --config configs/default.json --program programs/bin/branchy.elf

# a sweep of L2 sizes, and a 64-configuration benchmark at 1-16 threads
./build/socsim sweep --sweep sweeps/matmul_l2.json --threads 8 --out results/matmul_l2.csv
./build/socsim bench --sweep sweeps/speedup.json --threads 1,2,4,8,16 --out results/speedup.csv
```

**Replay window** (needs a display):

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSOCSIM_BUILD_GUI=ON
cmake --build build -j
./build/gui/socsim-gui
```

A welcome page explains each panel and suggests comparisons to try; the **Help** button opens it again.

![Replay window mid-kernel: every warp of branchy runs only its even lanes](docs/replay_window.png)

*Mid-kernel in `branchy.elf`: every warp runs only its even lanes (mask `0x5555`), which is branch divergence as it happens.*

**CUDA comparison** (needs an NVIDIA GPU):

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSOCSIM_BUILD_CUDA=ON
cmake --build build -j
./build/cuda/socsim-cuda --out results/cuda_trends_local.csv
```

## Results

All results use `configs/default.json` (4 warps of 16 lanes). GPU cycles run from the kernel launch to its completion.

| Experiment | Result |
| --- | --- |
| Coalescing: `vecadd` vs `vecadd_strided` | 1.00 vs 14.58 cache lines per memory instruction; 2,522 vs 3,299 GPU cycles |
| Divergence: `branchy` vs `branchy_aligned` | 50.6% vs 100% of lanes active; 7,268 vs 4,323 GPU cycles |
| L2 size: `matmul`, 4 KB → 128 KB | L2 misses fall from 17,666 to 770 and level off once the 48 KB of data fits |
| Parallel sweep: 64 configurations | 1.9x faster on 2 threads, 3.6x on 4, 7.0x on 16 |
| Determinism | identical results at every thread count |

The same two GPU comparisons on real hardware point the same way:

| Comparison | SoCSim | RTX 3080 Ti | H100 |
| --- | --- | --- | --- |
| strided vs coalesced | 1.31x slower | 11.15x slower | 22.42x slower |
| divergent vs aligned | 1.68x slower | 1.68x slower | 1.77x slower |

<p>
  <img src="results/matmul_l2_misses.png" alt="L2 misses vs L2 size" width="49%">
  <img src="results/speedup.png" alt="Sweep speedup" width="49%">
</p>

The raw numbers are in `results/`.

## How it works

- **CPU:** in order, one instruction at a time, with a fixed cost per instruction class plus memory latency.
- **GPU:** runs RV32IM, the same instruction set as the CPU, in SIMT style. Each lane has its own program counter; a warp issues the lowest one, so lanes that took a different branch wait their turn. A kernel reads its lane and warp IDs from read-only CSRs (`0xCC0`–`0xCC2`).
- **Memory:** set-associative LRU caches that track tags only (all data lives in one flat memory), each moving one 64-byte line per cycle, and DRAM with a fixed latency and a bandwidth limit.
- **Launch:** the CPU writes a launch packet and a doorbell, and waits on a completion fence that the GPU writes.
- **Sweeps:** each `std::thread` worker claims the next configuration from an atomic counter, runs its own simulator, and writes only that configuration's result.

## Under development

Planned next, roughly in order:

1. Several kernel launches per program through a command queue.
2. Banked DRAM with request scheduling, and MSHRs so cache misses can overlap.
3. A pipelined CPU with hazards and branch prediction.
4. GPU shared memory, barriers, atomics, and more than one GPU core.
5. Breakdowns of where cycles go, and hints that point at poor coalescing or divergence.
6. `matmul` in the CUDA comparison, with Nsight Compute profiling.
7. A web or WebAssembly version of the replay window.

## Repository layout

```text
├── app/main.cpp           # the socsim command: run, sweep, bench
├── include/socsim/, src/  # the simulator, one class per component
├── gui/                   # the replay window
├── cuda/                  # the CUDA comparison
├── programs/              # the five workloads in C (src/) and compiled for RISC-V (bin/)
├── configs/, sweeps/      # the default chip and the sweep definitions
├── tests/                 # 61 checks
├── results/               # CSV files and plots
├── tools/                 # plotting scripts
└── docs/                  # screenshots
```

## Third-party libraries

[nlohmann/json](https://github.com/nlohmann/json), [GLFW](https://www.glfw.org), [Dear ImGui](https://github.com/ocornut/imgui), [ImPlot](https://github.com/epezent/implot), the [CUDA Toolkit](https://developer.nvidia.com/cuda-toolkit), and [matplotlib](https://matplotlib.org), all used unmodified. SoCSim itself started as my ECE 6122 final project and is new work, not based on another course's assignment or simulator.
