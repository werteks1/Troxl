#include "engine/hardware/HardwareProfiler.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>

#if ENGINE_HAS_CUDA
#include <cuda_runtime.h>
#endif

namespace engine::hardware {

TransferMetrics HardwareProfiler::measure_transfers(int gpu_index) const {
    TransferMetrics metrics;
    metrics.gpu_index = gpu_index;
#if !ENGINE_HAS_CUDA
    spdlog::debug("HardwareProfiler::measure_transfers: built without CUDA support.");
    metrics.p2p_note = "CUDA disabled";
    return metrics;
#else
    int device_count = 0;
    if (cudaGetDeviceCount(&device_count) != cudaSuccess || gpu_index < 0 || gpu_index >= device_count) {
        spdlog::warn("HardwareProfiler: invalid GPU index {} (count={})", gpu_index, device_count);
        metrics.p2p_note = "Invalid GPU index";
        return metrics;
    }

    if (cudaSetDevice(gpu_index) != cudaSuccess) {
        spdlog::warn("HardwareProfiler: cudaSetDevice({}) failed", gpu_index);
        metrics.p2p_note = "cudaSetDevice failed";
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
        metrics.p2p_note = "CUDA allocation failed";
        return metrics;
    }

    auto time_copy_ms = [&](void* dst, const void* src, std::size_t bytes, cudaMemcpyKind kind, int iters) -> double {
        if (cudaMemcpyAsync(dst, src, bytes, kind, stream) != cudaSuccess) {
            cudaGetLastError();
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

    if (device_count < 2) {
        metrics.p2p_supported = false;
        metrics.p2p_measured = false;
        metrics.p2p_note = "Single GPU";
    } else {
        const int peer = (gpu_index == 0) ? 1 : 0;
        int can_access = 0;
        if (cudaDeviceCanAccessPeer(&can_access, gpu_index, peer) == cudaSuccess && can_access) {
            metrics.p2p_supported = true;
            void* d_peer = nullptr;
            if (cudaSetDevice(peer) == cudaSuccess && cudaMalloc(&d_peer, kBulkBytes) == cudaSuccess) {
                cudaSetDevice(gpu_index);
                const cudaError_t peer_err = cudaDeviceEnablePeerAccess(peer, 0);
                if (peer_err != cudaSuccess && peer_err != cudaErrorPeerAccessAlreadyEnabled) {
                    cudaGetLastError();
                    metrics.p2p_note = "Peer access enable failed; host-staged transfer";
                } else {
                    if (peer_err == cudaErrorPeerAccessAlreadyEnabled) {
                        cudaGetLastError();
                    }
                    if (cudaMemcpyPeerAsync(d_peer, peer, d_buf, gpu_index, kBulkBytes, stream) == cudaSuccess) {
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
                            metrics.p2p_measured = true;
                            metrics.p2p_note = "Direct P2P measured";
                        }
                    } else {
                        cudaGetLastError();
                        metrics.p2p_note = "cudaMemcpyPeerAsync failed";
                    }
                }
                cudaSetDevice(peer);
                cudaFree(d_peer);
                cudaSetDevice(gpu_index);
            } else {
                cudaGetLastError();
                cudaSetDevice(gpu_index);
                metrics.p2p_note = "Peer buffer allocation failed";
            }
        } else {
            cudaGetLastError();
            metrics.p2p_supported = false;
            metrics.p2p_measured = false;
            metrics.staged_gpu2gpu_gbps = std::min(metrics.h2d_gbps, metrics.d2h_gbps) * 0.5;
            metrics.p2p_note = "P2P unavailable; host-staged transfer";
        }
    }

    metrics.measured = (metrics.h2d_gbps > 0.0 || metrics.d2h_gbps > 0.0);
    cleanup();
    return metrics;
#endif
}

HardwareProfile HardwareProfiler::profile_all(const std::vector<GpuInfo>& gpus) const {
    HardwareProfile prof;
    prof.gpu_transfers.reserve(gpus.size());
    for (const auto& g : gpus) {
        auto tm = measure_transfers(g.index);
        tm.gpu_uuid = g.uuid;
        prof.gpu_transfers.push_back(std::move(tm));
    }

    if (gpus.size() < 2) {
        return prof;
    }

    for (std::size_t i = 0; i < gpus.size(); ++i) {
        for (std::size_t j = 0; j < gpus.size(); ++j) {
            if (i == j) continue;
            PeerLinkMetrics link;
            link.src_index = gpus[i].index;
            link.dst_index = gpus[j].index;
            link.src_uuid = gpus[i].uuid;
            link.dst_uuid = gpus[j].uuid;

            const auto& src_t = prof.gpu_transfers[i];
            const auto& dst_t = prof.gpu_transfers[j];
#if !ENGINE_HAS_CUDA
            (void)src_t;
            (void)dst_t;
            link.p2p_supported = false;
            link.measured = false;
            link.note = "CUDA disabled";
#else
            int can_access = 0;
            if (cudaDeviceCanAccessPeer(&can_access, link.src_index, link.dst_index) == cudaSuccess &&
                can_access) {
                link.p2p_supported = true;
                constexpr std::size_t kBulkBytes = 64ULL * 1024ULL * 1024ULL;
                constexpr std::size_t kActBytes = 8ULL * 1024ULL;
                constexpr int kBulkIters = 8;
                constexpr int kLatIters = 32;
                void* d_src = nullptr;
                void* d_dst = nullptr;
                cudaStream_t stream = nullptr;
                cudaEvent_t ev_s = nullptr;
                cudaEvent_t ev_e = nullptr;

                if (cudaSetDevice(link.src_index) == cudaSuccess &&
                    cudaMalloc(&d_src, kBulkBytes) == cudaSuccess &&
                    cudaStreamCreate(&stream) == cudaSuccess &&
                    cudaEventCreate(&ev_s) == cudaSuccess &&
                    cudaEventCreate(&ev_e) == cudaSuccess &&
                    cudaSetDevice(link.dst_index) == cudaSuccess &&
                    cudaMalloc(&d_dst, kBulkBytes) == cudaSuccess) {
                    cudaSetDevice(link.src_index);
                    const cudaError_t pe = cudaDeviceEnablePeerAccess(link.dst_index, 0);
                    if (pe == cudaSuccess || pe == cudaErrorPeerAccessAlreadyEnabled) {
                        if (pe == cudaErrorPeerAccessAlreadyEnabled) cudaGetLastError();
                        if (cudaMemcpyPeerAsync(d_dst, link.dst_index, d_src, link.src_index, kBulkBytes, stream) == cudaSuccess) {
                            cudaStreamSynchronize(stream);
                            cudaEventRecord(ev_s, stream);
                            for (int k = 0; k < kBulkIters; ++k) {
                                cudaMemcpyPeerAsync(d_dst, link.dst_index, d_src, link.src_index, kBulkBytes, stream);
                            }
                            cudaEventRecord(ev_e, stream);
                            cudaEventSynchronize(ev_e);
                            float ms = 0.0f;
                            cudaEventElapsedTime(&ms, ev_s, ev_e);
                            if (ms > 0.0f) {
                                link.bandwidth_gbps = (static_cast<double>(kBulkBytes) / 1e9) /
                                                      ((static_cast<double>(ms) / kBulkIters) / 1e3);
                                link.measured = true;
                            }

                            cudaEventRecord(ev_s, stream);
                            for (int k = 0; k < kLatIters; ++k) {
                                cudaMemcpyPeerAsync(d_dst, link.dst_index, d_src, link.src_index, kActBytes, stream);
                            }
                            cudaEventRecord(ev_e, stream);
                            cudaEventSynchronize(ev_e);
                            float lat_ms = 0.0f;
                            cudaEventElapsedTime(&lat_ms, ev_s, ev_e);
                            if (lat_ms > 0.0f) {
                                link.activation_latency_us = (static_cast<double>(lat_ms) / kLatIters) * 1000.0;
                            }
                            link.note = "Direct P2P measured";
                        } else {
                            cudaGetLastError();
                            link.note = "cudaMemcpyPeerAsync failed";
                        }
                    } else {
                        cudaGetLastError();
                        link.note = "Peer access enable failed; host-staged transfer";
                    }
                } else {
                    cudaGetLastError();
                    link.note = "CUDA allocation failed for peer link";
                }
                if (d_dst) { cudaSetDevice(link.dst_index); cudaFree(d_dst); }
                cudaSetDevice(link.src_index);
                if (ev_s) cudaEventDestroy(ev_s);
                if (ev_e) cudaEventDestroy(ev_e);
                if (stream) cudaStreamDestroy(stream);
                if (d_src) cudaFree(d_src);
            } else {
                cudaGetLastError();
                link.p2p_supported = false;
                link.measured = false;
                link.note = "P2P unavailable; host-staged transfer";
            }

            if (!link.measured && src_t.d2h_gbps > 0.0 && dst_t.h2d_gbps > 0.0) {
                link.bandwidth_gbps = std::min(src_t.d2h_gbps, dst_t.h2d_gbps) * 0.5;
                link.activation_latency_us = src_t.activation_latency_us + dst_t.activation_latency_us;
            }
#endif
            prof.peer_links.push_back(std::move(link));
        }
    }

    return prof;
}

} // namespace engine::hardware
