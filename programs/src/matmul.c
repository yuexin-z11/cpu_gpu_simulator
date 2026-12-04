// matmul: C = A * B for N x N matrices; the 48 KB working set exceeds small L2 sizes
#include "common/socsim.h"

// 64 x 64 words = 16 KB per matrix, 48 KB for A, B and C together
#define N 64
// warps to launch
#define WARPS 4

typedef struct {
    // input and output matrices, row-major
    const uint32_t* a;
    const uint32_t* b;
    uint32_t* c;
    // matrices are n x n
    uint32_t n;
    // warps launched, so a thread can work out the total thread count
    uint32_t warps;
} args_t;

// aligned to the 64 B cache line, same as vecadd
static uint32_t a[N * N] __attribute__((aligned(64)));
static uint32_t b[N * N] __attribute__((aligned(64)));
static uint32_t c[N * N] __attribute__((aligned(64)));

// GPU kernel: runs once per lane
// only touches memory through args (GPU lanes have no gp register set up)
void kernel(void* p) {
    args_t* args = (args_t*)p;
    uint32_t n   = args->n;
    // this thread's global index
    uint32_t gid = warp_id() * block_size() + lane_id();
    // total threads across all warps
    uint32_t threads = args->warps * block_size();
    // grid-stride over the n * n outputs; neighbouring lanes get neighbouring columns
    for (uint32_t e = gid; e < n * n; e += threads) {
        // element e of row-major C is at (row, col)
        uint32_t row = e / n;
        uint32_t col = e % n;
        // dot product of A's row and B's column
        uint32_t sum = 0;
        for (uint32_t k = 0; k < n; ++k) {
            // A[row][k] * B[k][col]
            sum += args->a[row * n + k] * args->b[k * n + col];
        }
        args->c[e] = sum;
    }
}

int main(void) {
    static args_t args;
    // inputs: A is all ones and B[k][j] = j + 1,
    // so C[i][j] = sum over k of 1 * (j + 1) = n * (j + 1)
    for (uint32_t i = 0; i < N; ++i) {
        for (uint32_t j = 0; j < N; ++j) {
            a[i * N + j] = 1;
            b[i * N + j] = j + 1;
        }
    }
    args.a     = a;
    args.b     = b;
    args.c     = c;
    args.n     = N;
    args.warps = WARPS;
    launch_kernel(kernel, &args, WARPS);

    // check every output against the closed form, so the CPU never redoes the multiply
    for (uint32_t i = 0; i < N; ++i) {
        for (uint32_t j = 0; j < N; ++j) {
            if (c[i * N + j] != N * (j + 1)) return 1;
        }
    }
    return 0;
}
