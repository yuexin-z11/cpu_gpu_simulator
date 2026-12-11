// socsim-cuda: times the four comparison workloads on a real GPU and writes
// one CSV row per kernel. only the direction of each comparison matters:
// strided slower than coalesced, divergent slower than aligned

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

#include <cuda_runtime.h>

#define CUDA_CHECK(call)                                                                       \
    do {                                                                                       \
        cudaError_t err_ = (call);                                                             \
        if (err_ != cudaSuccess) {                                                             \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, cudaGetErrorString(err_)); \
            std::exit(1);                                                                      \
        }                                                                                      \
    } while (0)

// 16M elements, 64 MB per array: far bigger than any GPU's L2, so memory traffic is real
constexpr int kN = 1 << 24;
// elements between neighbouring threads in the strided kernel (32 ints = one 128 B line)
constexpr int kStride = 32;
// loop rounds in each branch, so the branch body dominates the kernel
constexpr int kRounds          = 64;
constexpr int kThreadsPerBlock = 256;
// launches per timing trial, and trials per kernel (the fastest trial is kept)
constexpr int kReps   = 50;
constexpr int kTrials = 5;

// ------------------------------------------------------------ kernels -----

// left and right branch bodies: different work of the same length, same as programs/src/branchy.c
__host__ __device__ inline unsigned left(unsigned x, unsigned i) {
#pragma unroll 1
    for (int r = 0; r < kRounds; ++r)
        x = x * 3u + i;
    return x;
}
__host__ __device__ inline unsigned right(unsigned x, unsigned i) {
#pragma unroll 1
    for (int r = 0; r < kRounds; ++r)
        x = (x ^ i) + 5u;
    return x;
}

// vecadd: c[i] = a[i] + b[i]; neighbouring threads touch neighbouring words (coalesced)
__global__ void vecadd(const int* a, const int* b, int* c, int n) {
    const int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i < n) c[i] = a[i] + b[i];
}

// vecadd_strided: the same additions, but neighbouring threads are `stride` elements apart,
// so each thread of a warp touches its own cache line
// thread i handles element (i % rows) * stride + i / rows, a permutation of 0..n-1
__global__ void vecadd_strided(const int* a, const int* b, int* c, int n, int stride) {
    const int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= n) return;
    const int rows = n / stride;
    const int e    = (i % rows) * stride + i / rows;
    c[e]           = a[e] + b[e];
}

// branchy: even and odd threads take different, equally long branches, so every warp splits
__global__ void branchy(const unsigned* in, unsigned* out, int n) {
    const int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= n) return;
    const unsigned x = in[i];
    out[i]           = (i & 1) == 0 ? left(x, i) : right(x, i);
}

// branchy_aligned: the same work, but the branch is chosen per warp, so no warp diverges
__global__ void branchy_aligned(const unsigned* in, unsigned* out, int n) {
    const int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= n) return;
    const unsigned x = in[i];
    out[i]           = ((i / warpSize) & 1) == 0 ? left(x, i) : right(x, i);
}

// ------------------------------------------------------------ harness -----

struct Row {
    std::string kernel;
    double ms_per_launch = 0.0;
    bool correct         = false;
};

// times each of `launches` over kReps launches, kTrials times, interleaved so every kernel
// sees the same mix of GPU clock speeds; returns each one's fastest trial in ms per launch
std::vector<double> time_ms(const std::vector<std::function<void()>>& launches) {
    cudaEvent_t start, stop;
    CUDA_CHECK(cudaEventCreate(&start));
    CUDA_CHECK(cudaEventCreate(&stop));
    // warm-up
    for (const auto& launch : launches)
        launch();
    CUDA_CHECK(cudaDeviceSynchronize());
    CUDA_CHECK(cudaGetLastError());
    std::vector<double> best(launches.size(), 0.0);
    for (int t = 0; t < kTrials; ++t) {
        for (std::size_t k = 0; k < launches.size(); ++k) {
            CUDA_CHECK(cudaEventRecord(start));
            for (int i = 0; i < kReps; ++i)
                launches[k]();
            CUDA_CHECK(cudaEventRecord(stop));
            CUDA_CHECK(cudaEventSynchronize(stop));
            CUDA_CHECK(cudaGetLastError());
            float ms = 0.0f;
            CUDA_CHECK(cudaEventElapsedTime(&ms, start, stop));
            const double per_launch = static_cast<double>(ms) / kReps;
            if (t == 0 || per_launch < best[k]) best[k] = per_launch;
        }
    }
    CUDA_CHECK(cudaEventDestroy(start));
    CUDA_CHECK(cudaEventDestroy(stop));
    return best;
}

// copies `count` elements back from the device
template <typename T>
std::vector<T> download(const T* dev, int count) {
    std::vector<T> host(count);
    CUDA_CHECK(cudaMemcpy(host.data(), dev, sizeof(T) * count, cudaMemcpyDeviceToHost));
    return host;
}

int main(int argc, char** argv) {
    std::string out_path = "results/cuda_trends.csv";
    for (int i = 1; i + 1 < argc; ++i)
        if (std::strcmp(argv[i], "--out") == 0) out_path = argv[++i];

    cudaDeviceProp prop{};
    CUDA_CHECK(cudaGetDeviceProperties(&prop, 0));
    int runtime = 0, driver = 0;
    CUDA_CHECK(cudaRuntimeGetVersion(&runtime));
    CUDA_CHECK(cudaDriverGetVersion(&driver));
    std::printf("GPU: %s (sm_%d%d), runtime %d, driver %d\n", prop.name, prop.major, prop.minor,
                runtime, driver);

    // inputs: a[i] = i, b[i] = 2i (so c[i] = 3i), and in[i] = i for the branch kernels
    std::vector<int> a(kN), b(kN);
    std::vector<unsigned> in(kN);
    for (int i = 0; i < kN; ++i) {
        a[i]  = i;
        b[i]  = 2 * i;
        in[i] = static_cast<unsigned>(i);
    }
    int *d_a, *d_b, *d_c;
    unsigned *d_in, *d_out;
    CUDA_CHECK(cudaMalloc(&d_a, sizeof(int) * kN));
    CUDA_CHECK(cudaMalloc(&d_b, sizeof(int) * kN));
    CUDA_CHECK(cudaMalloc(&d_c, sizeof(int) * kN));
    CUDA_CHECK(cudaMalloc(&d_in, sizeof(unsigned) * kN));
    CUDA_CHECK(cudaMalloc(&d_out, sizeof(unsigned) * kN));
    CUDA_CHECK(cudaMemcpy(d_a, a.data(), sizeof(int) * kN, cudaMemcpyHostToDevice));
    CUDA_CHECK(cudaMemcpy(d_b, b.data(), sizeof(int) * kN, cudaMemcpyHostToDevice));
    CUDA_CHECK(cudaMemcpy(d_in, in.data(), sizeof(unsigned) * kN, cudaMemcpyHostToDevice));

    // one thread per element for every kernel
    const int blocks                     = (kN + kThreadsPerBlock - 1) / kThreadsPerBlock;
    const std::vector<std::string> names = {"vecadd", "vecadd_strided", "branchy",
                                            "branchy_aligned"};
    const std::vector<std::function<void()>> launches = {
        [&] { vecadd<<<blocks, kThreadsPerBlock>>>(d_a, d_b, d_c, kN); },
        [&] { vecadd_strided<<<blocks, kThreadsPerBlock>>>(d_a, d_b, d_c, kN, kStride); },
        [&] { branchy<<<blocks, kThreadsPerBlock>>>(d_in, d_out, kN); },
        [&] { branchy_aligned<<<blocks, kThreadsPerBlock>>>(d_in, d_out, kN); },
    };
    const std::vector<double> ms = time_ms(launches);

    // vecadd and vecadd_strided compute the same c, so both are checked against 3i
    const auto check_vecadd = [&]() {
        const std::vector<int> c = download(d_c, kN);
        for (int i = 0; i < kN; ++i)
            if (c[i] != 3 * i) return false;
        return true;
    };
    // the branch kernels are checked against the same rule run on the CPU
    const auto check_branch = [&](bool by_warp) {
        const std::vector<unsigned> out = download(d_out, kN);
        for (int i = 0; i < kN; ++i) {
            const bool go_left = by_warp ? ((i / prop.warpSize) & 1) == 0 : (i & 1) == 0;
            const unsigned u   = static_cast<unsigned>(i);
            if (out[i] != (go_left ? left(u, u) : right(u, u))) return false;
        }
        return true;
    };
    // kernels share output buffers, so each one runs alone on cleared outputs before its check
    std::vector<Row> rows;
    for (std::size_t k = 0; k < launches.size(); ++k) {
        CUDA_CHECK(cudaMemset(d_c, 0, sizeof(int) * kN));
        CUDA_CHECK(cudaMemset(d_out, 0, sizeof(unsigned) * kN));
        launches[k]();
        CUDA_CHECK(cudaDeviceSynchronize());
        const bool ok = k < 2 ? check_vecadd() : check_branch(k == 3);
        rows.push_back({names[k], ms[k], ok});
    }

    CUDA_CHECK(cudaFree(d_a));
    CUDA_CHECK(cudaFree(d_b));
    CUDA_CHECK(cudaFree(d_c));
    CUDA_CHECK(cudaFree(d_in));
    CUDA_CHECK(cudaFree(d_out));

    // the two comparisons, as slowdown factors
    bool all_correct = true;
    for (const Row& r : rows) {
        std::printf("  %-16s %8.3f ms  %s\n", r.kernel.c_str(), r.ms_per_launch,
                    r.correct ? "correct" : "WRONG");
        all_correct = all_correct && r.correct;
    }
    std::printf("strided / coalesced: %.2fx slower\n",
                rows[1].ms_per_launch / rows[0].ms_per_launch);
    std::printf("divergent / aligned: %.2fx slower\n",
                rows[2].ms_per_launch / rows[3].ms_per_launch);

    std::ofstream out(out_path);
    if (!out) {
        std::fprintf(stderr, "error: cannot write %s\n", out_path.c_str());
        return 1;
    }
    out << "gpu,sm,cuda_runtime,driver,kernel,ms_per_launch,correct\n";
    for (const Row& r : rows)
        out << prop.name << ",sm_" << prop.major << prop.minor << ',' << runtime << ',' << driver
            << ',' << r.kernel << ',' << r.ms_per_launch << ',' << (r.correct ? 1 : 0) << '\n';
    std::printf("wrote %s\n", out_path.c_str());
    // a wrong result makes the run fail, so a script can tell
    return all_correct ? 0 : 1;
}
