// pipeline_sync: pipeline's three kernels, but each launch waits for its kernel, so the CPU
// works out the expected answer only after the GPU is done (compare with pipeline)
#include "common/socsim.h"

#define N 1024
// warps to launch per kernel
#define WARPS 4

typedef struct {
    // input and output arrays
    const uint32_t* in0;
    const uint32_t* in1;
    uint32_t* out;
    // number of elements
    uint32_t n;
    // warps launched, so a thread can work out the total thread count
    uint32_t warps;
} args_t;

// aligned to the 64 B cache line, as in vecadd
static uint32_t a[N] __attribute__((aligned(64)));
static uint32_t b[N] __attribute__((aligned(64)));
static uint32_t c[N] __attribute__((aligned(64)));
static uint32_t d[N] __attribute__((aligned(64)));
static uint32_t expect[N];

// this thread's global index
static inline uint32_t gid(void) {
    return warp_id() * block_size() + lane_id();
}

// kernel 1: out[i] = 3 * in0[i]
void scale(void* p) {
    args_t* args     = (args_t*)p;
    uint32_t threads = args->warps * block_size();
    for (uint32_t i = gid(); i < args->n; i += threads) {
        args->out[i] = 3 * args->in0[i];
    }
}

// kernel 2: out[i] = in0[i] + in1[i]
void add(void* p) {
    args_t* args     = (args_t*)p;
    uint32_t threads = args->warps * block_size();
    for (uint32_t i = gid(); i < args->n; i += threads) {
        args->out[i] = args->in0[i] + args->in1[i];
    }
}

// kernel 3: out[i] = in0[n - 1 - i]
void reverse(void* p) {
    args_t* args     = (args_t*)p;
    uint32_t threads = args->warps * block_size();
    for (uint32_t i = gid(); i < args->n; i += threads) {
        args->out[i] = args->in0[args->n - 1 - i];
    }
}

int main(void) {
    static args_t k1, k2, k3;
    // input: a[i] = i
    for (uint32_t i = 0; i < N; ++i) {
        a[i] = i;
    }
    k1 = (args_t){a, 0, b, N, WARPS};
    k2 = (args_t){a, b, c, N, WARPS};
    k3 = (args_t){c, 0, d, N, WARPS};

    // one blocking launch per kernel; the CPU sits idle until each one finishes
    launch_kernel(scale, &k1, WARPS);
    launch_kernel(add, &k2, WARPS);
    launch_kernel(reverse, &k3, WARPS);

    // only now does the CPU work out the answer: d[i] = 4 * (N - 1 - i)
    for (uint32_t i = 0; i < N; ++i) {
        expect[i] = 4 * (N - 1 - i);
    }

    // check every output; returning 1 makes the run FAIL
    for (uint32_t i = 0; i < N; ++i) {
        if (d[i] != expect[i]) return 1;
    }
    return 0;
}
