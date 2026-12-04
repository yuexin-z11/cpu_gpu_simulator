// branchy_aligned: same work as branchy, but the branch depends on warp_id(), so no warp diverges
#include "common/socsim.h"

#define N 1024
// warps to launch
#define WARPS 4
// loop rounds in each branch, so both sides cost about the same
#define ROUNDS 8
// lanes per warp; must match gpu.warp_size in the config (16 by default)
#define WARP_SIZE 16

typedef struct {
    // input and output arrays
    const uint32_t* a;
    uint32_t* c;
    // number of elements
    uint32_t n;
    // warps launched, so a thread can work out the total thread count
    uint32_t warps;
} args_t;

// aligned to the 64 B cache line, same as vecadd
static uint32_t a[N] __attribute__((aligned(64)));
static uint32_t c[N] __attribute__((aligned(64)));

// which branch element i takes; the only difference from branchy
// one warp pass covers WARP_SIZE consecutive elements, so i / WARP_SIZE is the
// same for all lanes in it (even warps go left, odd warps go right)
static inline uint32_t takes_left(uint32_t i) {
    return ((i / WARP_SIZE) & 1) == 0;
}

// left and right do different work of about the same length
static inline uint32_t left(uint32_t x, uint32_t i) {
    for (uint32_t r = 0; r < ROUNDS; ++r)
        x = x * 3 + i;
    return x;
}
static inline uint32_t right(uint32_t x, uint32_t i) {
    for (uint32_t r = 0; r < ROUNDS; ++r)
        x = (x ^ i) + 5;
    return x;
}

// GPU kernel: runs once per lane
// only touches memory through args (GPU lanes have no gp register set up)
void kernel(void* p) {
    args_t* args = (args_t*)p;
    // this thread's global index
    uint32_t gid = warp_id() * block_size() + lane_id();
    // total threads across all warps
    uint32_t threads = args->warps * block_size();
    for (uint32_t i = gid; i < args->n; i += threads) {
        // the branch: here every lane of a warp agrees
        if (takes_left(i)) {
            args->c[i] = left(args->a[i], i);
        } else {
            args->c[i] = right(args->a[i], i);
        }
    }
}

int main(void) {
    static args_t args;
    // inputs
    for (uint32_t i = 0; i < N; ++i)
        a[i] = i;
    args.a     = a;
    args.c     = c;
    args.n     = N;
    args.warps = WARPS;
    launch_kernel(kernel, &args, WARPS);

    // check every output against the same branch rule on the CPU
    for (uint32_t i = 0; i < N; ++i) {
        uint32_t expected = takes_left(i) ? left(a[i], i) : right(a[i], i);
        if (c[i] != expected) return 1;
    }
    return 0;
}
