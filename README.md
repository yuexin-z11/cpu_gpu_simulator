# SoCSim: A CPU–GPU System Simulator

**Author:** Yuexin Zhang  
**Status:** Under active development. The simulator (with a simple or pipelined CPU), its replay window on the desktop and in the browser, and a CUDA comparison on real GPUs all work today; I am still adding to it (see [Under development](#under-development)).

SoCSim simulates a small chip, cycle by cycle: a RISC-V CPU and a GPU that share caches and memory. The CPU prepares data and launches kernels on the GPU, one at a time or several through a command queue, and the GPU runs each in warps of lanes. SoCSim reports whether the program's answer was right, how many cycles it took, and where the time went. It is built to make GPU effects such as memory coalescing, branch divergence, and cache size easy to measure and to see.

![SoCSim's replay window running branchy.elf](docs/replay_window.png)

*The replay window running `branchy.elf`, mid-kernel: every warp runs only its even lanes, which is branch divergence as it happens.*

## What it does

- **Simulates** an RV32IM CPU and a SIMT GPU that runs the same instruction set, with private L1 caches, a shared L2, and DRAM. The CPU can be timed simply or as a 5-stage pipeline with hazards and branch prediction.
- **Runs real programs**: seven C workloads, compiled for RISC-V and included ready to run.
- **Queues kernels**: the CPU can submit several kernels at once and keep working while the GPU runs them in order.
- **Sweeps** many chip configurations in parallel on `std::thread` workers, with results that are identical at any thread count.
- **Explains** each run: where the cycles went (CPU setup, kernels, waiting, stalls) and hints that name the likely cause, such as poor coalescing or divergence.
- **Replays** a run in a window, on the desktop or in a web browser: the timeline, which warp lanes are active, and cache behaviour, cycle by cycle.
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
| Emscripten | only the browser version of the window | 7.0 |
| RISC-V GCC (`riscv64-unknown-elf-gcc`) | only to rebuild the example programs | 14.2 |

Any multi-core CPU will do; more cores make sweeps faster. nlohmann/json, Dear ImGui, and ImPlot are downloaded by CMake when they are not installed. The window and the CUDA comparison are optional build targets, so the simulator builds and runs without a display or a GPU.

## Build and run

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/socsim_tests                     # 81 checks

# one program on the default chip, then with the pipelined CPU (each ends with a cycle
# breakdown and hints)
./build/socsim run --config configs/default.json --program programs/bin/branchy.elf
./build/socsim run --config configs/pipelined.json --program programs/bin/branchy.elf

# a sweep of L2 sizes, and a 64-configuration benchmark at 1-16 threads
./build/socsim sweep --sweep sweeps/matmul_l2.json --threads 8 --out results/matmul_l2.csv
./build/socsim bench --sweep sweeps/speedup.json --threads 1,2,4,8,16 --out results/speedup.csv

# every program on the simple CPU and on the pipelined CPU with each predictor
python3 tools/compare_cpu.py --out results/cpu_pipeline.csv
```

**Replay window** (needs a display):

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSOCSIM_BUILD_GUI=ON
cmake --build build -j
./build/gui/socsim-gui
```

A welcome page explains each panel and suggests comparisons to try; the **Help** button opens it again.

**Replay window in the browser** (needs [Emscripten](https://emscripten.org/docs/getting_started/downloads.html)):

```sh
bash scripts/web.sh          # builds build-web/ and serves it on http://localhost:8000/socsim-gui.html
```

The same window compiled to WebAssembly: the simulator runs inside the page, with the example programs and fonts packed alongside it (about 1.4 MB), and it fills the browser window. It works in any browser with WebGL 2.

**CUDA comparison** (needs an NVIDIA GPU):

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSOCSIM_BUILD_CUDA=ON
cmake --build build -j
./build/cuda/socsim-cuda --out results/cuda_trends_local.csv
```

## Results

All results use `configs/default.json` (4 warps of 16 lanes). GPU cycles run from each kernel's launch to its completion, added up over kernels.

| Experiment | Result |
| --- | --- |
| Coalescing: `vecadd` vs `vecadd_strided` | 1.00 vs 14.58 cache lines per memory instruction; 2,522 vs 3,299 GPU cycles |
| Divergence: `branchy` vs `branchy_aligned` | 50.6% vs 100% of lanes active; 7,268 vs 4,323 GPU cycles |
| L2 size: `matmul`, 4 KB → 128 KB | L2 misses fall from 17,666 to 770 and level off once the 48 KB of data fits |
| Command queue: `pipeline` vs `pipeline_sync` (3 kernels) | 35,104 vs 42,059 total cycles (about 17% fewer) for the same GPU work, because the CPU keeps working while queued kernels run |
| CPU pipeline: simple vs pipelined with a 2-bit predictor | faster on all seven programs (1.1x on `branchy` to 2.2x on `vecadd`); with no prediction `branchy` is 20% slower than the simple CPU |
| Parallel sweep: 64 configurations | 1.9x faster on 2 threads, 3.6x on 4, 7.0x on 16 |
| Determinism | identical results at every thread count |

Total cycles for each CPU (the GPU side is unchanged):

| Program | Simple | Pipelined, no prediction | Not taken | 2-bit | 2-bit accuracy |
| --- | --- | --- | --- | --- | --- |
| `vecadd` | 33,399 | 21,651 | 19,601 | 15,512 | 99.8% |
| `vecadd_strided` | 34,176 | 22,426 | 20,376 | 16,289 | 99.8% |
| `branchy` | 69,742 | 83,720 | 77,570 | 62,226 | 92.7% |
| `branchy_aligned` | 67,820 | 81,799 | 77,569 | 60,439 | 91.7% |
| `matmul` | 245,026 | 199,101 | 190,903 | 174,410 | 99.7% |
| `pipeline` | 35,104 | 25,063 | 23,011 | 18,923 | 99.6% |
| `pipeline_sync` | 42,059 | 31,196 | 29,140 | 23,012 | 99.8% |

Most of the gain comes from no longer waiting on every memory access: on `vecadd`, memory stall cycles fall from 18,542 to 1,280, because stores go into a store buffer and cache hits overlap with the next instruction. The branch-heavy `branchy` programs gain least, and without prediction they pay 2 cycles on every branch, which makes them slower than the simple CPU.

**Cycle breakdown and hints.** `socsim run` ends with where the cycles went and what stood out; the window shows the same in its **Breakdown** tab. For `vecadd_strided`:

```text
breakdown:
 run:  cpu setup 24079 (70%)  gpu kernels 3299 (10%)  cpu check 6798 (20%)
 cpu:  working 12332 (36%)  waiting for gpu 3303 (10%)  memory stalls 18542 (54%)
 gpu:  issuing 660 (20%)  all warps waiting 2639 (80%)  idle lane slots 0
hints:
  - poor coalescing: each warp memory instruction touched 14.58 cache lines (1.00 is ideal); ...
  - GPU waits on memory: no warp could issue in 80% of kernel cycles (GPU L1 hit rate 7%, L2 94%); ...
  - CPU memory stalls: the CPU stalled on memory for 54% of its cycles (CPU L1 hit rate 94%); ...
```

Each hint fires on the program built to show its problem and not on its fixed twin: poor coalescing on `vecadd_strided`, divergence on `branchy` (none on `branchy_aligned`), and an idle CPU on `matmul`, whose CPU spends 51% of its cycles waiting for the GPU. The breakdown also shows what the command queue buys: `pipeline`'s CPU waits 17 cycles for the GPU, against 7,014 for `pipeline_sync`.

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

- **CPU:** in order, with two timing models (`"model"` in the config). `simple` (the default) runs one instruction at a time, with a fixed cost per instruction class plus memory latency. `pipelined` is a 5-stage pipeline (fetch, decode, execute, memory, writeback) with forwarding: a load's result is usable one cycle late (load-use stall), MUL and DIV hold the execute stage, cache misses block the memory stage, and stores go into a store buffer. Branches resolve in execute, and a wrong guess costs 2 cycles. The predictor is `none`, `not_taken`, or `two_bit` (64 2-bit counters plus a tagged branch target buffer).
- **GPU:** runs RV32IM, the same instruction set as the CPU, in SIMT style. Each lane has its own program counter; a warp issues the lowest one, so lanes that took a different branch wait their turn. A kernel reads its lane and warp IDs from read-only CSRs (`0xCC0`–`0xCC2`).
- **Memory:** set-associative LRU caches that track tags only (all data lives in one flat memory), each moving one 64-byte line per cycle, and DRAM with a fixed latency and a bandwidth limit.
- **Launch:** for one kernel, the CPU writes a launch packet and a doorbell, and waits on a completion fence that the GPU writes. For several, it fills slots in an 8-entry ring of launch packets and raises a tail counter; the GPU runs them in order and raises a done counter, so the CPU can submit and carry on (`enqueue_kernel` and `wait_queue` in `programs/src/common/socsim.h`).
- **Sweeps:** each `std::thread` worker claims the next configuration from an atomic counter, runs its own simulator, and writes only that configuration's result.

## Under development

Planned next, roughly in order:

1. Banked DRAM with request scheduling, and MSHRs so cache misses can overlap.
2. GPU shared memory, barriers, atomics, and more than one GPU core.
3. `matmul` in the CUDA comparison, with Nsight Compute profiling.
4. The browser version of the replay window hosted online, for example on GitHub Pages.

## Repository layout

```text
├── app/main.cpp           # the socsim command: run, sweep, bench
├── include/socsim/, src/  # the simulator, one class per component
├── gui/                   # the replay window (desktop and browser)
├── web/                   # the page around the browser build
├── cuda/                  # the CUDA comparison
├── programs/              # the seven workloads in C (src/) and compiled for RISC-V (bin/)
├── configs/, sweeps/      # the default and pipelined chips, and the sweep definitions
├── tests/                 # 81 checks
├── results/               # CSV files and plots
├── tools/                 # plotting and CPU comparison scripts
├── scripts/web.sh         # builds and serves the browser version
└── docs/                  # screenshots
```

## Third-party libraries

[nlohmann/json](https://github.com/nlohmann/json), [GLFW](https://www.glfw.org), [Dear ImGui](https://github.com/ocornut/imgui), [ImPlot](https://github.com/epezent/implot), the [CUDA Toolkit](https://developer.nvidia.com/cuda-toolkit), and [matplotlib](https://matplotlib.org), all used unmodified. SoCSim itself started as my ECE 6122 final project and is new work, not based on another course's assignment or simulator.
