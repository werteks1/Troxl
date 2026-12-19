#include "engine/hardware/HardwareProfiler.hpp"

#include <spdlog/spdlog.h>

#if ENGINE_HAS_CUDA
#include <cuda_runtime.h>
#endif

namespace engine::hardware {

TransferMetrics HardwareProfiler::measure_transfers(int gpu_index) const {
    TransferMetrics metrics;
#if !ENGINE_HAS_CUDA
    (void) gpu_index;
    spdlog::debug("HardwareProfiler::measure_transfers: built without CUDA support.");
    return metrics;
#else
    int device_count = 0;
    if (cudaGetDeviceCount(&device_count) != cudaSuccess || gpu_index < 0 || gpu_index >= device_count) {
        spdlog::warn("HardwareProfiler: invalid GPU index {} (count={})", gpu_index, device_count);
        return metrics;
    }

    if (cudaSetDevice(gpu_index) != cudaSuccess) {
        spdlog::warn("HardwareProfiler: cudaSetDevice({}) failed", gpu_index);
        return metrics;
    }

    constexpr std::size_t kBulkBytes = 64ULL * 1024ULL * 1024ULL; // 64 MiB for PCIe bandwidth
    constexpr std::size_t kAct1Bytes = 8ULL * 1024ULL;            // ~batch=1 hidden state (2048 x fp32)
    constexpr std::size_t kAct512Bytes = 512ULL * 4096ULL;        // ~batch=512 hidden state (2048 x fp16)
    constexpr int kBulkIters = 10;
    constexpr int kLatIters = 50;

    void* h_buf = nullptr;
    void* d_buf = nullptr;
    cudaStream_t stream = nullptr;
    cudaEvent_t ev_start = nullptr;
    cudaEvent_t ev_stop = nullptr;

    auto cleanup = [&]() {
        if (ev_start) cudaEventDestroy(ev_start);
        if (ev_stop) cudaEventDestroy(ev_stop);
        if (stream) cudaStreamDestroy(stream);
        if (d_buf) cudaFree(d_buf);
        if (h_buf) cudaFreeHost(h_buf);
    };

    if (cudaHostAlloc(&h_buf, kBulkBytes, cudaHostAllocDefault) != cudaSuccess ||
        cudaMalloc(&d_buf, kBulkBytes) != cudaSuccess ||
        cudaStreamCreate(&stream) != cudaSuccess ||
        cudaEventCreate(&ev_start) != cudaSuccess ||
        cudaEventCreate(&ev_stop) != cudaSuccess) {
        spdlog::warn("HardwareProfiler: CUDA allocation failed on GPU {}", gpu_index);
        cleanup();
        return metrics;
    }

    auto time_copy_ms = [&](void* dst, const void* src, std::size_t bytes, cudaMemcpyKind kind, int iters) -> double {
        // Warmup
        if (cudaMemcpyAsync(dst, src, bytes, kind, stream) != cudaSuccess) {
            return 0.0;
        }
        cudaStreamSynchronize(stream);

        cudaEventRecord(ev_start, stream);
        for (int i = 0; i < iters; ++i) {
            cudaMemcpyAsync(dst, src, bytes, kind, stream);
        }
        cudaEventRecord(ev_stop, stream);
        cudaEventSynchronize(ev_stop);

        float ms = 0.0f;
        cudaEventElapsedTime(&ms, ev_start, ev_stop);
        return static_cast<double>(ms) / static_cast<double>(iters);
    };

    const double h2d_ms = time_copy_ms(d_buf, h_buf, kBulkBytes, cudaMemcpyHostToDevice, kBulkIters);
    const double d2h_ms = time_copy_ms(h_buf, d_buf, kBulkBytes, cudaMemcpyDeviceToHost, kBulkIters);
    const double act1_ms = time_copy_ms(d_buf, h_buf, kAct1Bytes, cudaMemcpyHostToDevice, kLatIters);
    const double act512_ms = time_copy_ms(d_buf, h_buf, kAct512Bytes, cudaMemcpyHostToDevice, kLatIters);

    if (h2d_ms > 0.0) {
        metrics.h2d_gbps = (static_cast<double>(kBulkBytes) / 1e9) / (h2d_ms / 1e3);
    }
    if (d2h_ms > 0.0) {
        metrics.d2h_gbps = (static_cast<double>(kBulkBytes) / 1e9) / (d2h_ms / 1e3);
    }
    metrics.activation_latency_us = act1_ms * 1000.0;
    metrics.activation_batch512_us = act512_ms * 1000.0;

    // P2P bandwidth if a second GPU is installed
    if (device_count > 1) {
        const int peer = (gpu_index == 0) ? 1 : 0;
        int can_access = 0;
        if (cudaDeviceCanAccessPeer(&can_access, gpu_index, peer) == cudaSuccess) {
            void* d_peer = nullptr;
            if (cudaSetDevice(peer) == cudaSuccess && cudaMalloc(&d_peer, kBulkBytes) == cudaSuccess) {
                cudaSetDevice(gpu_index);
                if (can_access) {
                    cudaDeviceEnablePeerAccess(peer, 0);
                }
                cudaMemcpyPeerAsync(d_peer, peer, d_buf, gpu_index, kBulkBytes, stream);
                cudaStreamSynchronize(stream);

                cudaEventRecord(ev_start, stream);
                for (int i = 0; i < kBulkIters; ++i) {
                    cudaMemcpyPeerAsync(d_peer, peer, d_buf, gpu_index, kBulkBytes, stream);
                }
                cudaEventRecord(ev_stop, stream);
                cudaEventSynchronize(ev_stop);

                float p2p_ms = 0.0f;
                cudaEventElapsedTime(&p2p_ms, ev_start, ev_stop);
                if (p2p_ms > 0.0f) {
                    const double avg_ms = static_cast<double>(p2p_ms) / static_cast<double>(kBulkIters);
                    metrics.p2p_gbps = (static_cast<double>(kBulkBytes) / 1e9) / (avg_ms / 1e3);
                }
                cudaSetDevice(peer);
                cudaFree(d_peer);
                cudaSetDevice(gpu_index);
            }
        }
    }

    metrics.measured = (metrics.h2d_gbps > 0.0 || metrics.d2h_gbps > 0.0);
    cleanup();
    return metrics;
#endif
}

} // namespace engine::hardware
