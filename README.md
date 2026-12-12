# SoCSim: A CPU–GPU System Simulator

**Author:** Yuexin Zhang  
**Status:** The simulator, its five workloads, the parallel sweep runner, the replay window, and the CUDA trend check are complete, and 61 checks pass. The core was submitted as the ECE 6122 final project in December 2026. Still to do: verify the window and record the CUDA run on PACE-ICE (see [Running on PACE-ICE](#running-on-pace-ice)).

SoCSim is a cycle-counting simulator of a small chip: an RV32IM CPU and a SIMT GPU, each with a private L1 cache, sharing an L2 cache and DRAM. The CPU runs a host program that prepares data and launches a kernel on the GPU; a run reports whether the program's result was correct, how many cycles it took, and where the time went. It is a deterministic C++17 library with a command-line program, a parallel sweep runner, and a window that replays a run. Its cycle counts are for comparing configurations, not for predicting a real chip.

## Quick start

Tested on Ubuntu 26.04 (WSL2) with GCC 14.4 and CMake 4.4 from the `ece4122-6122` conda environment, and Python 3.11 with matplotlib.

```sh
# simulator, CLI, and the 61 checks (nlohmann/json is downloaded if it is not installed)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/socsim_tests

# run one program on the default chip
./build/socsim run --config configs/default.json --program programs/bin/vecadd.elf

# L2 size sweep, and the 64-configuration speedup benchmark at 1-16 threads
./build/socsim sweep --sweep sweeps/matmul_l2.json --threads 8 --out results/matmul_l2.csv
./build/socsim bench --sweep sweeps/speedup.json --threads 1,2,4,8,16 --out results/speedup.csv

# plots
python tools/plot_sweep.py results/matmul_l2.csv --x l2.size_bytes --y l2_misses --out results/matmul_l2_misses.png
python tools/plot_speedup.py results/speedup.csv --out results/speedup.png
```

The five example programs are already compiled in `programs/bin/`. To rebuild them, install `riscv64-unknown-elf-gcc` and run `make -C programs`. Run every command from the repository root: the paths in `sweeps/` are relative to it.

## Design

### Model

- **CPU:** in order, one instruction at a time, with a fixed cost per instruction class (1 cycle for ALU, 3 for multiply, 20 for divide) plus memory latency.
- **GPU:** one core running warps (4 warps of 16 lanes by default), round-robin warp scheduling, one instruction per warp per issue.
- **Caches:** private CPU and GPU L1s and a shared L2, set-associative with LRU. They track tags only: all data lives in one flat memory, so no coherence is needed. Each cache has one port that moves one 64 B line per cycle, so a warp access that touches 16 lines waits for 16 port slots.
- **DRAM:** 100 cycles of latency and a 16 B/cycle bus; requests queue on the bus.
- **Launch:** the CPU writes a launch packet (kernel address, arguments pointer, warp count), writes a doorbell address, and polls a completion fence that the GPU writes when every warp has finished.

### GPU instruction set

The GPU executes **RV32IM, the same instruction set as the CPU**, in SIMT style: every lane of a warp runs the same kernel code on its own registers, so the CPU and GPU share one decoder and executor.

- **Thread identity.** A kernel reads its lane ID, warp ID, and block size from read-only CSRs `0xCC0`–`0xCC2` with `csrr`, gets its arguments pointer in `a0`, and ends when every lane returns.
- **Divergence.** Each lane has its own program counter. A warp issues the instruction at the lowest program counter among its unfinished lanes, and only lanes at that address are active; lanes rejoin when their addresses meet again. Divergence efficiency is active lanes divided by warp size, averaged over issued instructions.
- **Coalescing.** For each load or store, the active lanes' addresses are merged into distinct cache-line requests. The metric is cache lines per warp memory instruction.

The host code and the kernel are written in C and compiled together into one RV32IM ELF file.

### Components

| Component | Responsibility |
| --- | --- |
| `FlatMemory`, `Cache`, `Dram`, `MemorySystem` | Hold program data; model L1, shared L2, and DRAM timing |
| `ElfLoader`, `Decoder`, `Executor` | Load RV32IM ELF files; decode and execute instructions for both processors |
| `CpuCore` | Run host code; handle the doorbell, fence, and exit |
| `GpuCore`, `Warp`, `Coalescer` | Schedule warps, pick active lanes by lowest program counter, merge lane accesses into cache lines |
| `Simulator`, `Stats`, `EventLog` | Own one run, advance the clock, collect results, and optionally record events for the replay window |
| `SweepRunner` | Expand a sweep into configurations and run them on `std::thread` workers |

### Workloads

| Program | Purpose |
| --- | --- |
| `vecadd` | Coalesced GPU memory access: neighbouring lanes read neighbouring words |
| `vecadd_strided` | The same additions, but neighbouring lanes are a whole cache line apart |
| `branchy` | Even and odd lanes take different branches, so every warp splits in half |
| `branchy_aligned` | The same work, with the branch chosen per warp so no warp diverges |
| `matmul` | A 64 × 64 matrix multiply whose 48 KB working set exceeds small L2 sizes |

## Results

All results use `configs/default.json`. GPU cycles run from the kernel launch to the completion fence, which isolates the kernel from the CPU's setup and checking loops. Every program checks its own output and passed in every run.

### 1. Coalescing

| | `vecadd` | `vecadd_strided` |
| --- | --- | --- |
| Cache lines per warp memory instruction | 1.00 | 14.58 |
| GPU L1 hit rate | 30.1% | 6.8% |
| GPU cycles | 2,522 | 3,299 |

In `vecadd` a warp's 16 lanes read 16 neighbouring words, exactly one 64 B line per instruction. In `vecadd_strided` each lane owns its own chunk, so one instruction touches 16 lines (14.58 on average, because the loads of the argument structure are still one line). Those lines queue for the cache port and push useful data out of the GPU L1.

### 2. Divergence

| | `branchy` | `branchy_aligned` |
| --- | --- | --- |
| Divergence efficiency | 50.6% | 100.0% |
| Warp instructions issued | 6,180 | 3,156 |
| GPU cycles | 7,268 | 4,323 |

In `branchy` every warp runs one loop with 8 lanes and then the other loop with the other 8, which halves the useful work per issue and nearly doubles the instructions issued. `branchy_aligned` picks the branch by `i / 16`, the same for every lane of a warp, and finishes in about 40% fewer cycles.

### 3. L2 size

`sweeps/matmul_l2.json`: the 64 × 64 matrix multiply at six L2 sizes.

| L2 size | 4 KB | 8 KB | 16 KB | 32 KB | 64 KB | 128 KB |
| --- | --- | --- | --- | --- | --- | --- |
| L2 misses | 17,666 | 17,666 | 6,536 | 1,158 | 770 | 770 |
| GPU cycles | 519,842 | 519,842 | 251,969 | 130,003 | 125,638 | 125,638 |

![L2 misses vs L2 size](results/matmul_l2_misses.png)

While the L2 is smaller than matrix B alone (16 KB), each row of the multiply evicts the lines the next row needs. From 64 KB the whole 48 KB fits, so 128 KB changes nothing. The 770 misses that remain are the first touch of each line.

### 4. Parallel speedup

`sweeps/speedup.json`: 64 matmul configurations (4 L2 sizes × 4 DRAM latencies × 4 DRAM bandwidths).

| Threads | 1 | 2 | 4 | 8 | 16 |
| --- | --- | --- | --- | --- | --- |
| Seconds | 3.140 | 1.641 | 0.870 | 0.562 | 0.447 |
| Speedup | 1.00 | 1.91 | 3.61 | 5.59 | 7.02 |

![Sweep speedup](results/speedup.png)

Each configuration is an independent simulation, so the speedup is close to ideal up to 4 threads. With 16 threads each thread gets only about 4 configurations, so the slowest one sets the finish time and thread start-up starts to matter. Timings vary slightly between runs; every other number here is exact.

### 5. Determinism

`socsim bench` compares every result at 1, 2, 4, 8, and 16 threads and stops with an error if any differs; it found none, and `tests/test_determinism.cpp` repeats the check on every build. Each worker thread claims the next configuration from a `std::atomic` counter, runs its own `Simulator`, and writes only that configuration's result slot, so the thread count changes which thread runs a configuration, never what it computes.

## Replay window

`socsim-gui` runs a program with event recording on, then replays the run: a timeline of the CPU setup, GPU kernel, and CPU check; each warp's active lanes at the cursor; cache hits and misses over time; and the run's statistics. Recording never changes a result (`tests/test_replay.cpp` checks this).

![Replay window on branchy, one third into the kernel](docs/replay_window.png)

In the screenshot every warp of `branchy` is running only its even lanes (mask `0x5555`): the divergence result as it happens. The five panels are fixed in place and fill the window, each warp has its own colour, and rates are coloured green, amber, or red by how good they are.

A welcome page opens at start-up and explains what SoCSim is, what each panel shows, and a few comparisons to try; the **Help** button opens it again.

![Welcome page](docs/replay_welcome.png)

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSOCSIM_BUILD_GUI=ON
cmake --build build -j
./build/gui/socsim-gui                                      # pick a program and chip in the window
./build/gui/socsim-gui --program programs/bin/branchy.elf   # run one straight away
./build/gui/socsim-gui --program programs/bin/branchy.elf --cursor 15105 --screenshot shot.ppm
```

`--screenshot` draws a few frames, saves one as a PPM image, and exits (add `--intro` to include the welcome page). The window uses GLFW, Dear ImGui, and ImPlot, with the Roboto and Cousine fonts that ship with Dear ImGui, and loads OpenGL through GLFW instead of linking libGL, the same approach as my ECE 6122 Lab 3 build. It runs locally under WSLg (software rendering is enough) and in a PACE-ICE OnDemand desktop.

## CUDA trend check

`socsim-cuda` runs the four GPU comparison workloads as CUDA kernels on a real NVIDIA GPU, to check that SoCSim's trends point the same way. Each kernel runs one thread per element on 16M-element arrays (64 MB each, far larger than the GPU's L2), and its output is checked against a CPU reference. Timing uses `cudaEvent`: after a warm-up, 5 trials of 50 launches with the four kernels interleaved, so a laptop GPU's clock drift affects them all equally; the fastest trial is kept.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSOCSIM_BUILD_CUDA=ON
cmake --build build -j
./build/cuda/socsim-cuda --out results/cuda_trends_local.csv
```

Local GPU: NVIDIA GeForce RTX 3080 Ti Laptop GPU (sm_86), CUDA 12.9 under WSL2.

| Comparison | SoCSim (GPU cycles) | RTX 3080 Ti (time) |
| --- | --- | --- |
| strided vs coalesced | 1.31x slower (3,299 vs 2,522) | 11.15x slower (5.339 vs 0.479 ms) |
| divergent vs aligned | 1.68x slower (7,268 vs 4,323) | 1.68x slower (1.416 vs 0.842 ms) |

Both trends hold on real hardware. Divergence matches closely, because both run the same two loops one after the other. Coalescing costs far more on the real GPU: its large arrays stream from DRAM, while SoCSim's small vectors mostly fit in its caches.

## Running on PACE-ICE

Two things are left to check on PACE-ICE: the replay window in an OnDemand desktop, and the CUDA run on a PACE GPU. The scripts in `scripts/pace/` do every step; run them from the repository root.

```sh
# in any PACE-ICE terminal (SSH, or OnDemand -> Clusters -> Shell)
git clone https://github.com/yuexin-z11/cpu_gpu_simulator.git
cd cpu_gpu_simulator
bash scripts/pace/setup.sh                      # conda environment with CMake and GLFW
sbatch scripts/pace/cuda.sbatch                 # CUDA run as a batch job on a GPU node
SOCSIM_BUILD_ONLY=1 bash scripts/pace/gui.sh    # build the window now, open it later
squeue -u $USER                                 # the CUDA job is done when it is no longer listed
cat $(ls -t socsim-cuda-*.out | head -1)        # its log: GPU, kernel times, and the CSV

# in a terminal INSIDE an OnDemand Interactive Desktop
# (https://ondemand-ice.pace.gatech.edu -> Interactive Apps -> Interactive Desktop)
cd ~/cpu_gpu_simulator && bash scripts/pace/gui.sh   # saves replay_pace.ppm, then opens the window
```

| Script | Does |
| --- | --- |
| `env.sh` | Shared by the others: takes PACE's `g++` (and `nvcc`) from its modules, then activates the `socsim` conda environment for CMake and GLFW |
| `setup.sh` | Creates the `socsim` environment (CMake, GLFW, matplotlib); safe to run again |
| `cuda.sbatch` | Slurm job: one GPU for 30 minutes; builds on the GPU node with PACE's `g++` as `nvcc`'s host compiler, runs `socsim-cuda`, writes `results/cuda_trends_pace.csv`, and logs to `socsim-cuda-<job id>.out` |
| `gui.sh` | Builds the window with PACE's `g++`, saves a screenshot, then opens it; with `SOCSIM_BUILD_ONLY=1` it only builds, from any terminal |

The compilers come from PACE's modules because conda's C++ compiler cannot find its own helper program (`cc1plus`) on PACE. Module and GPU names change between semesters: if a `module load` fails, run `module avail` and load the right name. A GPU type can be requested with `sbatch --gres=gpu:V100:1 scripts/pace/cuda.sbatch`.

## Limitations

- Each example program chooses its own warp count (`#define WARPS 4`), so the `gpu.num_warps` configuration key has no effect on them, and `branchy_aligned` assumes 16 lanes per warp.
- Caches model timing only; every write allocates, and there is no write-back traffic or coherence.
- Each cache and the DRAM bus serve one request at a time in arrival order; there are no MSHRs, banks, or request scheduling.

## Future work

1. A multi-entry command queue and several kernel launches per program.
2. Banked DRAM with request scheduling, and MSHRs for overlapping misses.
3. A pipelined CPU with hazards and branch prediction.
4. GPU shared memory, barriers, atomics, and multiple GPU cores.
5. CPI and warp-stall breakdowns, and an advisor that flags poor coalescing, divergence, and memory stalls.
6. `matmul` in the CUDA check, and Nsight Compute profiling next to SoCSim's coalescing and divergence metrics.
7. A local web interface or a WebAssembly build of the library.

## Third-party libraries

| Library or tool | Used for | Link |
| --- | --- | --- |
| nlohmann/json 3.11.3 | configuration and sweep files (downloaded by CMake if not installed) | https://github.com/nlohmann/json |
| GLFW, Dear ImGui, ImPlot | the replay window (`-DSOCSIM_BUILD_GUI=ON`) | https://www.glfw.org, https://github.com/ocornut/imgui, https://github.com/epezent/implot |
| CUDA Toolkit | the CUDA trend check (`-DSOCSIM_BUILD_CUDA=ON`) | https://developer.nvidia.com/cuda-toolkit |
| matplotlib | the plots in `results/` | https://matplotlib.org |
| RISC-V GNU toolchain | optional: rebuilding the example programs | https://github.com/riscv-collab/riscv-gnu-toolchain |

All are used unmodified under their licenses.

## Originality

SoCSim is new work written for ECE 6122. It is not based on an assignment or simulator from another course, and it does not copy code from existing simulators. Spike (a RISC-V ISA simulator), GPGPU-Sim, and Vortex (a RISC-V GPGPU) were background reading only. The window's build approach comes from my own ECE 6122 Lab 3.

## Repository layout

```text
├── CMakeLists.txt         # library, CLI, tests; -DSOCSIM_BUILD_GUI and -DSOCSIM_BUILD_CUDA
├── app/main.cpp           # CLI: run, sweep, bench
├── include/socsim/        # one header per component
├── src/                   # component implementations
├── tests/                 # the 61 checks (built-in framework, check.hpp)
├── gui/                   # replay window: replay logic, panels, theme, main
├── cuda/                  # CUDA trend check (trends.cu)
├── programs/              # the five workloads in C (src/), precompiled (bin/), Makefile
├── configs/default.json   # the chip used for every result
├── sweeps/                # sweep definitions
├── results/               # CSV files and plots
├── tools/                 # plotting scripts
├── scripts/pace/          # PACE-ICE environment, CUDA batch job, and window scripts
├── docs/                  # README images
└── phase2/                # placeholder for a future web interface
```
