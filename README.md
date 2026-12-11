# SoCSim: A CPU–GPU System Simulator

**Author:** Yuexin Zhang  
**Status:** Must-have tier complete and submitted as the ECE 6122 final project (December 2026). The simulator, the five workloads, and the parallel sweep runner are implemented, 55 checks pass, and all five measurable results are recorded below. Work continues on the should-have tier: the replay window and the CUDA trend check.

SoCSim is a cycle-counting simulator for a small chip with an RV32IM CPU, a SIMT GPU, and shared memory. It is a deterministic C++17 library with a command-line program, a parallel sweep runner, and a desktop window that replays recorded runs. Its cycle counts are intended for comparing configurations, not predicting a commercial chip.

Work is split into 3 tiers so complete results exist even if later parts run long:

| Tier | Contents | Done when |
| --- | --- | --- |
| **Must-have** | CPU, GPU with divergence and coalescing, caches, DRAM, one-packet launch, sweep runner, the five workloads, the three comparisons, the speedup benchmark | All measurable results below are recorded |
| **Should-have** | Desktop replay window (GLFW + OpenGL + Dear ImGui); CUDA trend check on a real NVIDIA GPU | Window replays every example workload; CUDA results recorded next to SoCSim's |
| **Stretch** | Items under [Stretch goals](#stretch-goals) | Only started after the must-have results are recorded |

## Must-have: core simulator

### Model

The CPU runs a host program that prepares data and launches one GPU kernel. The GPU executes groups of threads called warps. Each processor has a private L1 cache, and both share an L2 cache and DRAM. A run reports whether the program produced the correct result, its cycle count, and the main sources of delay.

The must-have model deliberately keeps these simplifications:

- **CPU:** in-order, one instruction at a time, fixed cycle cost per instruction class plus memory latency. No pipeline or branch prediction.
- **Caches model timing only.** All data lives in one flat functional memory, and the caches track tags to decide hit or miss latency. This removes the need for cache coherence between the CPU and GPU L1 caches. Each cache has one port that moves `bytes_per_cycle` bytes per cycle (64 by default, one line), so a warp access that touches 16 lines waits for 16 port slots.
- **DRAM:** fixed latency plus a bandwidth limit in bytes per cycle. No banks or request scheduling.
- **Launch:** a single launch packet at a fixed address, a memory-mapped doorbell, and a completion fence. No multi-entry queue.
- **GPU:** one GPU core with a configurable warp size, round-robin warp scheduling, one instruction per warp per issue. The number of warps comes from the program's launch packet (each example program launches 4).

The example programs are C compiled with a RISC-V GCC. The test suite also loads small hand-assembled programs directly (`Simulator::load_words`), so the CPU-GPU launch path is checked without the toolchain.

### GPU instruction set

The GPU executes the **same RV32IM instruction set as the CPU**, in SIMT style: every lane of a warp runs the same kernel code on its own registers.

- **Thread identity.** A kernel reads its lane ID, warp ID, and block size from read-only CSRs in the RISC-V custom user range (`0xCC0`–`0xCC2`) using the standard `csrr` instruction. The kernel arguments pointer is passed in `a0`. This needs no custom compiler support.
- **Divergence.** Each lane has its own program counter. At each issue the warp executes the instruction at the lowest PC among its unfinished lanes, and only lanes at that PC are active. Lanes reconverge automatically when their PCs meet again after an `if`/`else` or a loop. Divergence efficiency is active lanes divided by warp size, averaged over issued instructions.
- **Coalescing.** For each load or store, the coalescer groups the active lanes' addresses into distinct cache-line requests. The reported metric is cache lines per warp memory instruction.
- **Unsupported on the GPU:** `ecall`, `ebreak`, `fence`, and CSRs other than the three above. A kernel ends when every lane executes `ret` from the kernel entry point.

The CPU host code and the GPU kernel are compiled into one RV32IM ELF file. The launch packet holds the kernel entry address, the argument pointer, and the number of warps.

### Inputs and outputs

- **Chip configuration:** JSON describing cache geometry, GPU warp count and size, and DRAM latency and bandwidth.
- **Program:** an RV32IM ELF binary. Precompiled ELF files for all five workloads are in `programs/bin/`, so no RISC-V compiler is needed to run them.
- **Sweep:** JSON describing a base configuration and parameter values to explore.
- **Single-run output:** PASS/FAIL, total cycles, CPU and GPU statistics, cache hit rates, divergence efficiency, and cache lines per warp memory instruction.
- **Sweep output:** one CSV row per configuration, and a benchmark CSV with elapsed time at each worker count.

```sh
./build/socsim run   --config configs/default.json --program programs/bin/vecadd.elf
./build/socsim sweep --sweep sweeps/matmul_l2.json --threads 8 --out results/matmul_l2.csv
./build/socsim bench --sweep sweeps/speedup.json --threads 1,2,4,8,16 --out results/speedup.csv
```

### Building and reproducing the results

Tested on Ubuntu 26.04 (WSL2) with GCC 14.4 and CMake 4.4 from the `ece4122-6122` conda environment, riscv64-unknown-elf-gcc 14.2, and Python 3.11 with matplotlib 3.11.

```sh
# simulator, CLI, and checks (nlohmann/json is downloaded if it is not installed)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/socsim_tests

# optional: rebuild the ELF files (needs riscv64-unknown-elf-gcc)
make -C programs

# results 3, 4 and 5 (run from the repository root; paths in sweeps/ are relative to it)
./build/socsim sweep --sweep sweeps/matmul_l2.json --threads 8 --out results/matmul_l2.csv
./build/socsim bench --sweep sweeps/speedup.json --threads 1,2,4,8,16 --out results/speedup.csv

# plots
python tools/plot_speedup.py results/speedup.csv --out results/speedup.png
python tools/plot_sweep.py results/matmul_l2.csv --x l2.size_bytes --y l2_misses --out results/matmul_l2_misses.png
python tools/plot_sweep.py results/matmul_l2.csv --x l2.size_bytes --y gpu_cycles --out results/matmul_l2_cycles.png
```

`socsim bench` throws if any configuration's result differs between worker counts, so a finished benchmark also confirms result 5.

### Architecture

```text
RV32IM CpuCore ── CPU L1 ──┐
                           ├── shared L2 ── Dram      (timing)
GpuCore/Warps ── GPU L1 ───┘
       ▲                        FlatMemory            (data)
       │ launch packet, doorbell, completion fence
       └──────────── CpuCore

Simulator:   owns one chip and advances its clock
SweepRunner: runs independent Simulators on std::thread workers
```

The host writes input data and the launch packet into memory, then writes the doorbell address. The GPU reads the packet and runs the kernel. When every warp finishes, the GPU writes a completion value to the fence address. The host polls the fence and then checks the result.

### Components

| Component | Responsibility |
| --- | --- |
| `FlatMemory`, `Cache`, `Dram`, `MemorySystem` | Hold program data; model L1, shared L2, and DRAM timing. |
| `ElfLoader`, `Decoder`, `Executor` | Load static RV32IM ELF files; decode and execute instructions for both processors. |
| `CpuCore` | Run host code and handle the doorbell and fence addresses. |
| `GpuCore`, `Warp`, `Coalescer` | Schedule warps, select active lanes by lowest PC, and combine lane accesses into cache-line requests. |
| `Simulator`, `Stats`, `EventLog` | Own one run, advance cycles, collect results, and optionally record events for replay. |
| `SweepRunner` | Expand configurations and run independent simulations on `std::thread` workers. |

The CPU and GPU share one decoder and executor, which keeps the instruction set implementation in one place. Each sweep worker owns its `Simulator`, and results go into fixed output slots, so the thread count cannot change any result.

### Workloads

| Program | Purpose |
| --- | --- |
| `vecadd` | Basic launch and coalesced GPU memory access. |
| `vecadd_strided` | Same arithmetic with strided, poorly coalesced access. |
| `branchy` | Half of each warp follows a different branch. |
| `branchy_aligned` | Same work grouped by warp so no warp diverges. |
| `matmul` | Small matrix multiplication whose working set exceeds small L2 sizes. |

### Measurable results

1. **Coalescing:** `vecadd_strided` uses more cache lines per warp memory instruction and more cycles than `vecadd`.
2. **Divergence:** `branchy` has about 50% divergence efficiency; `branchy_aligned` stays near 100% and finishes in fewer cycles.
3. **L2 size:** on `matmul`, L2 misses and total cycles fall as L2 size grows until the working set fits.
4. **Parallel sweep:** a sweep of at least 64 configurations is timed with 1, 2, 4, 8, and 16 workers and plotted as a speedup graph.
5. **Determinism:** every per-configuration result is identical across all worker counts.

### Results

All numbers come from `configs/default.json` (4 warps of 16 lanes, 8 KB GPU L1, 64 KB L2 with a 10-cycle hit, DRAM 100 cycles at 16 B/cycle). GPU cycles are from launch to the completion fence; they isolate the kernel from the CPU's setup and checking loops, which dominate total cycles.

**1. Coalescing**

| | `vecadd` | `vecadd_strided` |
| --- | --- | --- |
| Passed | yes | yes |
| Cache lines per warp memory instruction | 1.00 | 14.58 |
| GPU L1 hit rate | 30.1% | 6.8% |
| GPU cycles | 2,522 | 3,299 |

Why: in `vecadd` the 16 lanes of a warp read 16 neighbouring words, which is exactly one 64 B line, so each warp memory instruction is one request. In `vecadd_strided` each lane owns its own 16-element chunk, so neighbouring lanes are a full line apart and one instruction touches 16 different lines (14.58 on average, because the scalar loads of `args` are still one line). Each cache port moves one line per cycle, so those 16 lines queue for 16 port slots, and the extra lines also push useful data out of the 8 KB GPU L1 (6.8% hits instead of 30.1%).

**2. Divergence**

| | `branchy` | `branchy_aligned` |
| --- | --- | --- |
| Passed | yes | yes |
| Divergence efficiency | 50.6% | 100.0% |
| Warp instructions issued | 6,180 | 3,156 |
| GPU cycles | 7,268 | 4,323 |

Why: in `branchy` even and odd elements take different loops, and with the grid-stride loop element parity equals lane parity, so every warp splits in half at the branch. The warp runs the left loop with 8 lanes active and then the right loop with the other 8, which halves the useful work per issue (50.6%, slightly above half because the code around the branch still runs on all 16 lanes) and nearly doubles the warp instructions issued. In `branchy_aligned` the branch depends on `i / 16`, which is the same for every lane of a warp, so all 16 lanes take the same side and the same work finishes in about 40% fewer GPU cycles.

**3. L2 size** (`sweeps/matmul_l2.json`, 64 x 64 matmul, 48 KB working set)

| L2 size | 4 KB | 8 KB | 16 KB | 32 KB | 64 KB | 128 KB |
| --- | --- | --- | --- | --- | --- | --- |
| L2 misses | 17,666 | 17,666 | 6,536 | 1,158 | 770 | 770 |
| GPU cycles | 519,842 | 519,842 | 251,969 | 130,003 | 125,638 | 125,638 |
| Total cycles | 665,853 | 665,853 | 397,668 | 269,359 | 245,026 | 245,026 |

![L2 misses vs L2 size](results/matmul_l2_misses.png)

Why: A, B and C together are 48 KB. While the L2 is smaller than B alone (16 KB), every row of the multiply evicts the B lines the next row needs, so almost every L1 miss also misses in the L2 and goes to DRAM. As the L2 grows, more of the working set stays resident, and from 64 KB everything fits, so doubling again to 128 KB changes nothing. The 770 misses left at that point are cold misses: the first touch of each line, which no cache size can avoid.

**4. Parallel sweep** (`sweeps/speedup.json`: 64 matmul configurations, 4 L2 sizes x 4 DRAM latencies x 4 DRAM bandwidths, all with distinct results)

| Workers | 1 | 2 | 4 | 8 | 16 |
| --- | --- | --- | --- | --- | --- |
| Seconds | 3.140 | 1.641 | 0.870 | 0.562 | 0.447 |
| Speedup | 1.00 | 1.91 | 3.61 | 5.59 | 7.02 |

![Sweep speedup](results/speedup.png)

Why: each configuration is an independent simulation with its own `Simulator`, so the workers share no state and need no locks, and the speedup is close to ideal up to 4 workers. It bends after that because 64 configurations split into only about 4 per worker at 16 workers, so the slowest configuration in each worker's share sets the finish time, and the fixed costs of starting threads and loading the ELF file for every run become a larger fraction of a 0.45 s run.

**5. Determinism.** `socsim bench` compared every CSV row at 1, 2, 4, 8, and 16 workers and found no difference. `tests/test_determinism.cpp` repeats the check for `sweeps/vecadd.json` and `sweeps/matmul_l2.json` on every build.

Why: the thread count only changes which worker runs a configuration and when, never what it computes. Each worker builds its own `Simulator`, which has no shared or global state, and writes only `results[i]` for the index `i` it claimed from the atomic counter, so the output order is the point order rather than the finishing order. Floating-point columns are always printed with exactly 4 decimals, so identical results always produce identical CSV text.

### Limitations

- The number of warps is chosen by each program (`#define WARPS 4`), not by `gpu.num_warps` in the configuration, so sweeping that key has no effect on the example programs.
- Caches track tags only and every write allocates; there is no write-back traffic or coherence.
- Each cache and the DRAM bus serve one request at a time in arrival order. There are no MSHRs, banks, or request scheduling.
- `branchy_aligned` assumes 16 lanes per warp (`WARP_SIZE` in its source must match `gpu.warp_size`).

### Must-have checklist

- [x] CMake targets for the simulator library and the `socsim` executable.
- [x] Configuration, memory request, statistics, and event types.
- [x] Flat memory, caches, DRAM, memory routing, and configuration parsing.
- [x] ELF loading and the shared RV32IM decoder and executor.
- [x] CPU core with the doorbell and fence addresses.
- [x] GPU core with lane CSRs, lowest-PC divergence, and the coalescer.
- [x] The five example sources and precompiled ELF binaries.
- [x] Instruction, cache, coalescer, end-to-end, and determinism checks.
- [x] Parallel sweep runner, CSV output, and plotting script.
- [x] The five measurable results and build instructions.
- [x] Demo video.

## Should-have: desktop replay window

`socsim-gui` is a desktop window built with GLFW, OpenGL, Dear ImGui, and ImPlot. It reuses the dependency approach from my ECE 6122 Lab 3 build: search the active conda environment first, fetch missing libraries with CMake FetchContent, and load OpenGL functions through GLFW instead of linking libGL on Linux.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSOCSIM_BUILD_GUI=ON
cmake --build build -j

./build/gui/socsim-gui                                       # pick a program and chip in the window
./build/gui/socsim-gui --program programs/bin/branchy.elf    # run one straight away
./build/gui/socsim-gui --program programs/bin/branchy.elf --cursor 15105 --screenshot shot.ppm
```

The window runs the program through the same simulator library with event recording turned on, then replays the run. Recording never changes a result (`tests/test_replay.cpp` checks this).

![Replay window on branchy, one third into the kernel](docs/replay_window.png)

| Panel | Shows |
| --- | --- |
| Config | Program picker; GPU L1 size, L2 size, warp size, DRAM latency and bandwidth; Run; jump, step, play, speed, and a cursor slider |
| Timeline | CPU setup, GPU kernel, and CPU check as one bar, with the cursor |
| Warp lanes | For each warp, its latest instruction at the cursor: one box per lane, filled if the lane was active |
| Cache | Hits and misses of each cache up to the cursor, and each cache's cumulative hit rate over the run |
| Stats | PASS/FAIL, total and GPU cycles, divergence efficiency, lines per memory instruction, hit rates, DRAM traffic |

The screenshot above is `branchy`: every warp is running only its even lanes, which is the divergence result as it happens.

The simulator records these events when recording is on (`EventLog`): `warp_issue` with the active-lane mask, `cache_access` for every L1 and L2 lookup, `dram_access`, the kernel launch (`cpu_phase`), and `kernel_done`. `gui/replay.cpp` sorts them per warp and per cache, so each panel can answer "what was happening at cycle X" with a binary search.

The window is a separate CMake target behind `-DSOCSIM_BUILD_GUI=ON`, so the CLI and sweeps still build and run on machines without a display. It runs locally under WSLg (software rendering is enough), and on PACE-ICE from a terminal opened inside an OnDemand Interactive Desktop session (a separate browser VS Code terminal does not share that display). `--screenshot` draws a few frames, saves one as a PPM image, and exits.

- [x] `socsim-gui` target with GLFW, OpenGL, Dear ImGui, and ImPlot.
- [x] Configuration and program panels that start a run.
- [x] Timeline, warp-lane, cache, and statistics panels driven by the event log.
- [x] Step, play, and speed controls.
- [x] Window verified locally under WSLg.
- [ ] Window verified on a PACE-ICE OnDemand Interactive Desktop.

## Should-have: CUDA trend check

To check that SoCSim's trends are realistic, the four GPU comparison workloads are also written as CUDA kernels and run on real NVIDIA GPUs in two places: a local RTX 3080 Ti Laptop GPU (compute capability 8.6, CUDA 12.9 under WSL2) and a PACE-ICE GPU node. The report lists the GPU model, driver, and CUDA version for each machine, and the trends must hold on both. The comparison is about direction, not cycle counts: the strided kernel should be slower than the coalesced one, and the divergent kernel slower than the aligned one.

| CUDA kernel | Matches SoCSim workload |
| --- | --- |
| `vecadd` | `vecadd` |
| `vecadd_strided` | `vecadd_strided` |
| `branchy` | `branchy` |
| `branchy_aligned` | `branchy_aligned` |

Each kernel runs one thread per element on 16M-element arrays (64 MB each, far bigger than the GPU's L2), and its output is checked against a CPU reference. Timing uses `cudaEvent`: after a warm-up, each kernel is timed over 50 launches, 5 times, with the four kernels interleaved so they all see the same mix of GPU clock speeds; the fastest trial is kept. A laptop GPU's clock drifts with temperature, and without interleaving the kernel timed right after `branchy` was always measured on a hotter, slower GPU. One CSV is written per machine (`results/cuda_trends_local.csv` and `results/cuda_trends_pace.csv`), and `socsim-cuda` exits with an error if any kernel's output is wrong.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSOCSIM_BUILD_CUDA=ON
cmake --build build -j
./build/cuda/socsim-cuda --out results/cuda_trends_local.csv   # or cuda_trends_pace.csv on PACE-ICE
```

`socsim-cuda` is a separate target behind `-DSOCSIM_BUILD_CUDA=ON`, so the simulator, sweeps, and window build without a GPU or the CUDA Toolkit. It never links into or changes the simulator library.

### CUDA results

Local GPU: NVIDIA GeForce RTX 3080 Ti Laptop GPU (sm_86), CUDA runtime 12.9, driver 13.0 (WSL2).

| Kernel | ms per launch | Correct |
| --- | --- | --- |
| `vecadd` | 0.479 | yes |
| `vecadd_strided` | 5.339 | yes |
| `branchy` | 1.416 | yes |
| `branchy_aligned` | 0.842 | yes |

| Comparison | SoCSim (GPU cycles) | RTX 3080 Ti (time) | Same direction |
| --- | --- | --- | --- |
| strided vs coalesced | 1.31x slower (3,299 vs 2,522) | 11.15x slower | yes |
| divergent vs aligned | 1.68x slower (7,268 vs 4,323) | 1.68x slower | yes |

Both trends hold on real hardware. The divergence slowdown matches SoCSim closely, because both run the same two equal-length loops one after the other. The coalescing slowdown is much larger on the real GPU: its 16M-element arrays stream from DRAM, where every strided warp access moves 32 separate lines, while SoCSim's 1024-element vectors mostly fit in its caches, where the extra cost is only the cache port time.

- [x] `socsim-cuda` target with the four kernels and CPU result checks.
- [x] Timing harness and CSV output.
- [x] Run recorded on the local GPU.
- [ ] Run recorded on a PACE-ICE GPU node.
- [x] Side-by-side table of CUDA and SoCSim trends.

## Stretch goals

These start only after the must-have results are recorded, roughly in this order:

1. Multi-entry command queue and several kernel launches per program.
2. Banked DRAM with request scheduling, and MSHRs for overlapping misses.
3. Pipelined CPU with hazards and branch prediction.
4. GPU shared memory, barriers, atomics, and multiple GPU cores.
5. CPI and warp-stall breakdown, and an advisor that flags poor coalescing, divergence, and memory stalls.
6. Extend the CUDA trend check with `matmul` and Nsight Compute profiling, comparing memory sectors per request and branch efficiency with SoCSim's coalescing and divergence metrics.
7. Local web interface or a WebAssembly build of the library.

## Originality

SoCSim is new work written for this course. It is not based on an assignment or simulator from another course, and it does not copy code from existing simulators. Published tools such as Spike (RISC-V ISA simulator), GPGPU-Sim, and Vortex (a RISC-V GPGPU) are background reading only. Their ideas will be cited in the report where they influenced a design choice. The only reused material is the build approach from my own ECE 6122 Lab 3 for the optional window. The CUDA kernels are written new for this comparison. Third-party libraries (GLFW, Dear ImGui, ImPlot, nlohmann/json) are used unmodified under their licenses.

## Repository layout

```text
cpu_gpu_simulator/
├── CMakeLists.txt         # Library, CLI, tests; GUI and CUDA options
├── README.md              # Plan, scope tiers, and current status
├── app/main.cpp           # CLI entry point: run, sweep, bench
├── configs/default.json   # Default chip configuration
├── cuda/                  # Should-have CUDA trend check (trends.cu)
├── docs/                  # Design notes, report, and demo materials
├── gui/                   # Should-have replay window (main, replay, panels)
├── include/socsim/        # Public headers, one per component
├── phase2/                # Stretch: local server and web interface
│   ├── server/
│   └── web/
├── programs/
│   ├── Makefile           # Rebuilds bin/*.elf with a RISC-V GCC
│   ├── src/               # Five workloads; common/ has crt0, linker script, socsim.h
│   └── bin/               # Precompiled RV32IM ELF files for the five workloads
├── results/               # Reports, CSV files, and plots
├── src/                   # Component implementations
├── sweeps/                # Experiment definitions (vecadd, matmul_l2, speedup)
├── tests/                 # Checks using a small built-in framework (check.hpp)
└── tools/                 # plot_sweep.py, plot_speedup.py
```

## Tools and dependencies

The core targets Linux, C++17, CMake, and the C++ standard library, plus nlohmann/json for configuration files. Python 3 with matplotlib generates plots. A RISC-V GCC toolchain is needed to build the example ELF files. The window adds GLFW, OpenGL 3.3, Dear ImGui, and ImPlot, and is run on PACE-ICE. The CUDA trend check adds the CUDA Toolkit (12.9 from the `ece4122-6122` environment) and an NVIDIA GPU; locally on WSL2 it uses the Windows NVIDIA driver, with no Linux driver installed inside WSL, and on PACE-ICE it runs on an allocated GPU node.
