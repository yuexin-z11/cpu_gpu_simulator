#include "check.hpp"
#include "socsim/event_log.hpp"
#include "socsim/gpu_core.hpp"

using namespace socsim;

// kernel: out[gid] = gid, where gid = warp_id * block_size + lane_id and out = a0
TEST(gpu_runs_kernel_and_writes_fence) {
    MemorySystem mem(ChipConfig{});
    EventLog log;
    // 2 warps of 4 lanes = 8 threads
    GpuConfig cfg;
    cfg.num_warps = 2;
    cfg.warp_size = 4;
    GpuCore gpu(cfg, mem, log);

    // csrr t0, lane_id / csrr t1, warp_id / csrr t2, block_size
    // mul t1, t1, t2 / add t0, t0, t1 / slli t3, t0, 2 / add t3, t3, a0
    // sw t0, 0(t3) / ret
    const Word kernel[] = {0xCC0022F3, 0xCC102373, 0xCC2023F3, 0x02730333, 0x006282B3,
                           0x00229E13, 0x00AE0E33, 0x005E2023, 0x00008067};
    // write the kernel at 0x100
    for (Addr i = 0; i < 9; ++i)
        mem.data().write32(0x100 + i * 4, kernel[i]);

    // launch packet: entry, args (the output array), number of warps
    mem.data().write32(mmio::kLaunchPacket + 0, 0x100);
    mem.data().write32(mmio::kLaunchPacket + 4, 0x3000);
    mem.data().write32(mmio::kLaunchPacket + 8, 2);

    // run until the kernel finishes (with a safety stop)
    gpu.launch(0);
    for (Cycle now = 0; gpu.busy() && now < 10000; ++now)
        gpu.step(now);

    // the kernel finished and told the CPU
    EXPECT_EQ(gpu.busy(), false);
    EXPECT_EQ(mem.data().read32(mmio::kFence), mmio::kFenceDone);

    // every thread wrote its own global index
    EXPECT_EQ(mem.data().read32(0x3000), 0u);
    EXPECT_EQ(mem.data().read32(0x3004), 1u);
    // warp 1, lane 0
    EXPECT_EQ(mem.data().read32(0x3010), 4u);
    // warp 1, lane 3 (the last thread)
    EXPECT_EQ(mem.data().read32(0x301C), 7u);

    // 9 instructions per warp, no divergence
    EXPECT_EQ(gpu.stats().warp_instructions, 18u);
    EXPECT_EQ(gpu.stats().active_lane_sum, 72u);  // 8 threads * 9 instructions
    // one sw per warp, and each warp's 4 words fit in one 64 B line
    EXPECT_EQ(gpu.stats().warp_mem_instructions, 2u);
    EXPECT_EQ(gpu.stats().cache_line_requests, 2u);
}

// kernel at 0x100 for the queue tests: out[gid] = gid, with out = a0
static void write_gid_kernel(MemorySystem& mem) {
    const Word kernel[] = {0xCC0022F3, 0xCC102373, 0xCC2023F3, 0x02730333, 0x006282B3,
                           0x00229E13, 0x00AE0E33, 0x005E2023, 0x00008067};
    for (Addr i = 0; i < 9; ++i)
        mem.data().write32(0x100 + i * 4, kernel[i]);
}

// writes queue slot `slot`: kernel at 0x100, output at `out`, `warps` warps
static void write_slot(MemorySystem& mem, std::uint32_t slot, Addr out, Word warps) {
    const Addr at = mmio::kQueue + slot * mmio::kQueueSlotBytes;
    mem.data().write32(at + 0, 0x100);
    mem.data().write32(at + 4, out);
    mem.data().write32(at + 8, warps);
}

// steps an idle-or-busy GPU from `now` until the queue's done count reaches `done`
static Cycle run_queue(GpuCore& gpu, MemorySystem& mem, Cycle now, Word done) {
    for (; mem.data().read32(mmio::kQueueDone) != done && now < 100000; ++now)
        gpu.step(now);
    return now;
}

// queue: kernels run one after another in submit order; stats add up over kernels
TEST(gpu_queue_runs_kernels_in_order) {
    MemorySystem mem(ChipConfig{});
    EventLog log;
    GpuConfig cfg;
    cfg.warp_size = 4;
    GpuCore gpu(cfg, mem, log);
    write_gid_kernel(mem);

    // nothing queued: stepping does nothing
    gpu.step(0);
    EXPECT_EQ(gpu.busy(), false);

    // kernel 0: 2 warps -> 0x3000; kernel 1: 1 warp -> 0x4000; then raise the tail to 2
    write_slot(mem, 0, 0x3000, 2);
    write_slot(mem, 1, 0x4000, 1);
    mem.data().write32(mmio::kQueueTail, 2);
    run_queue(gpu, mem, 1, 2);

    EXPECT_EQ(gpu.busy(), false);
    EXPECT_EQ(mem.data().read32(mmio::kQueueDone), 2u);
    // the queue path leaves the single-launch fence alone
    EXPECT_EQ(mem.data().read32(mmio::kFence), 0u);
    // kernel 0's last thread (warp 1, lane 3) and kernel 1's last thread (warp 0, lane 3)
    EXPECT_EQ(mem.data().read32(0x301C), 7u);
    EXPECT_EQ(mem.data().read32(0x400C), 3u);
    // kernel 1 has one warp, so nothing past its 4 threads
    EXPECT_EQ(mem.data().read32(0x4010), 0u);

    // 9 instructions x (2 + 1) warps
    EXPECT_EQ(gpu.stats().kernels, 2u);
    EXPECT_EQ(gpu.stats().warp_instructions, 27u);
}

// queue: kernel k sits in slot k % 8, so the 9th kernel reuses slot 0
TEST(gpu_queue_wraps_round_the_ring) {
    MemorySystem mem(ChipConfig{});
    EventLog log;
    GpuConfig cfg;
    cfg.warp_size = 4;
    GpuCore gpu(cfg, mem, log);
    write_gid_kernel(mem);

    // 8 kernels of 1 warp, each writing its own 16 B block from 0x3000
    for (std::uint32_t k = 0; k < 8; ++k)
        write_slot(mem, k, 0x3000 + k * 0x10, 1);
    mem.data().write32(mmio::kQueueTail, 8);
    Cycle now = run_queue(gpu, mem, 0, 8);

    // the 9th kernel goes back into slot 0, writing to 0x5000
    write_slot(mem, 0, 0x5000, 1);
    mem.data().write32(mmio::kQueueTail, 9);
    run_queue(gpu, mem, now, 9);

    EXPECT_EQ(mem.data().read32(mmio::kQueueDone), 9u);
    // kernel 7's lane 3, and the 9th kernel's lane 3
    EXPECT_EQ(mem.data().read32(0x307C), 3u);
    EXPECT_EQ(mem.data().read32(0x500C), 3u);
    EXPECT_EQ(gpu.stats().kernels, 9u);
}

// queue: a kernel with 0 warps still counts as done, so the host never hangs
TEST(gpu_queue_empty_kernel_completes) {
    MemorySystem mem(ChipConfig{});
    EventLog log;
    GpuCore gpu(GpuConfig{}, mem, log);
    write_slot(mem, 0, 0x3000, 0);
    mem.data().write32(mmio::kQueueTail, 1);
    gpu.step(5);
    EXPECT_EQ(gpu.busy(), false);
    EXPECT_EQ(mem.data().read32(mmio::kQueueDone), 1u);
    EXPECT_EQ(gpu.stats().kernels, 1u);
    EXPECT_EQ(gpu.stats().cycles, 0u);
}
