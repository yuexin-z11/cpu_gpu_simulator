// vecadd_strided: same arithmetic as vecadd, but each thread owns a contiguous chunk,
// so neighbouring lanes are a whole chunk apart (poorly coalesced)
#include "common/socsim.h"

#define N 1024
// warps to launch
#define WARPS 4

typedef struct {
    // input and output arrays
    const uint32_t* a;
    const uint32_t* b;
    uint32_t* c;
    // number of elements
    uint32_t n;
    // warps launched, so a thread can work out the total thread count
    uint32_t warps;
} args_t;

// aligned to the 64 B cache line, same as vecadd
static uint32_t a[N] __attribute__((aligned(64)));
static uint32_t b[N] __attribute__((aligned(64)));
static uint32_t c[N] __attribute__((aligned(64)));

// GPU kernel: runs once per lane
// only touches memory through args (GPU lanes have no gp register set up)
void kernel(void* p) {
    args_t* args = (args_t*)p;
    // this thread's global index
    uint32_t gid = warp_id() * block_size() + lane_id();
    // total threads across all warps
    uint32_t threads = args->warps * block_size();
    // each thread owns a contiguous chunk (1024 / 64 = 16 elements = one 64 B line)
    uint32_t chunk = args->n / threads;
    // pass j: lane k touches element k * chunk + j, so lanes are a chunk apart
    for (uint32_t j = 0; j < chunk; ++j) {
        uint32_t i = gid * chunk + j;
        args->c[i] = args->a[i] + args->b[i];
    }
}

int main(void) {
    static args_t args;
    // inputs: a[i] = i, b[i] = 2i, so c[i] should be 3i
    for (uint32_t i = 0; i < N; ++i) {
        a[i] = i;
        b[i] = 2 * i;
    }
    args.a     = a;
    args.b     = b;
    args.c     = c;
    args.n     = N;
    args.warps = WARPS;
    launch_kernel(kernel, &args, WARPS);

    // check every output; returning 1 makes the run FAIL
    for (uint32_t i = 0; i < N; ++i) {
        if (c[i] != 3 * i) return 1;
    }
    return 0;
}
