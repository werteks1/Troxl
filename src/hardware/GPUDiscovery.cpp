#include "engine/hardware/GPUDiscovery.hpp"

#include <spdlog/spdlog.h>

#if defined(ENGINE_HAS_CUDA) && ENGINE_HAS_CUDA
#include <cuda_runtime.h>
#include <nvml.h>
#include <cstdio>
#endif

namespace engine::hardware {

#if defined(ENGINE_HAS_CUDA) && ENGINE_HAS_CUDA
namespace {

bool infer_tensor_cores(int major, const std::string& name) {
    if (major < 7) {
        return false;
    }
    if (name.find("GTX 16") != std::string::npos) {
        return false;
    }
    return true;
}

} // namespace
#endif

std::vector<GpuInfo> GPUDiscovery::discover() {
    std::vector<GpuInfo> gpus;

#if defined(ENGINE_HAS_CUDA) && ENGINE_HAS_CUDA
    int device_count = 0;
    cudaError_t err = cudaGetDeviceCount(&device_count);
    if (err != cudaSuccess || device_count <= 0) {
        spdlog::warn("No CUDA devices detected ({}).", cudaGetErrorString(err));
        return gpus;
    }

    bool nvml_ok = (nvmlInit_v2() == NVML_SUCCESS);
    if (!nvml_ok) {
        spdlog::warn("NVML initialization failed; PCIe link info will be unavailable.");
    }

    for (int i = 0; i < device_count; ++i) {
        cudaDeviceProp prop{};
        if (cudaGetDeviceProperties(&prop, i) != cudaSuccess) {
            continue;
        }

        GpuInfo info;
        info.index = i;
        info.name = prop.name;
        info.backend_device_name = "CUDA" + std::to_string(i);
        info.sm_major = prop.major;
        info.sm_minor = prop.minor;
        info.total_vram_bytes = static_cast<std::uint64_t>(prop.totalGlobalMem);
        info.has_tensor_cores = infer_tensor_cores(prop.major, info.name);

        char pci_buf[32]{};
        if (cudaDeviceGetPCIBusId(pci_buf, sizeof(pci_buf), i) == cudaSuccess) {
            info.pci_bus_id = pci_buf;
        }

        // Format CUDA UUID as GPU-xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx
        char uuid_buf[64]{};
        const auto* b = reinterpret_cast<const unsigned char*>(prop.uuid.bytes);
        std::snprintf(
            uuid_buf, sizeof(uuid_buf),
            "GPU-%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
            b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
            b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
        info.uuid = uuid_buf;

        if (cudaSetDevice(i) == cudaSuccess) {
            std::size_t free_mem = 0;
            std::size_t total_mem = 0;
            if (cudaMemGetInfo(&free_mem, &total_mem) == cudaSuccess) {
                info.free_vram_bytes = static_cast<std::uint64_t>(free_mem);
                info.total_vram_bytes = static_cast<std::uint64_t>(total_mem);
            }
        }

        if (nvml_ok) {
            nvmlDevice_t nvml_dev{};
            if (nvmlDeviceGetHandleByUUID(info.uuid.c_str(), &nvml_dev) == NVML_SUCCESS ||
                nvmlDeviceGetHandleByIndex_v2(static_cast<unsigned int>(i), &nvml_dev) == NVML_SUCCESS) {
                unsigned int gen = 0;
                unsigned int width = 0;
                if (nvmlDeviceGetCurrPcieLinkGeneration(nvml_dev, &gen) == NVML_SUCCESS) {
                    info.pcie_gen = static_cast<int>(gen);
                }
                if (nvmlDeviceGetCurrPcieLinkWidth(nvml_dev, &width) == NVML_SUCCESS) {
                    info.pcie_width = static_cast<int>(width);
                }
            }
        }

        gpus.push_back(std::move(info));
    }

    if (nvml_ok) {
        nvmlShutdown();
    }
#else
    spdlog::warn("Built without CUDA support (ENGINE_WITH_CUDA=OFF); GPU discovery returns empty list.");
#endif

    return gpus;
}

} // namespace engine::hardware
