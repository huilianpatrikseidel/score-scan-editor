#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "engine/EngineExport.h"
#include "engine/ScanTypes.h"
#include "io/ImageBuffer.h"

namespace sss {

struct GpuAdapterInfo {
    std::string id;   // "auto", "luid:<high>:<low>", or "cpu"
    std::string name; // Human-readable adapter name
    uint64_t dedicated_vram_mb{0};
    bool is_software{false};
    bool is_cpu_fallback{false};
};

/// Enumerates processing backends: "auto" first, detected hardware GPUs sorted by VRAM, "cpu" last.
SSSENGINE_EXPORT std::vector<GpuAdapterInfo> enumerateProcessingAdapters();

/// Sets the preferred processing backend ID ("auto", "luid:...", or "cpu").
SSSENGINE_EXPORT void setPreferredProcessingGpu(std::string_view adapterId);

/// Returns the currently configured preferred backend ID.
SSSENGINE_EXPORT std::string preferredProcessingGpu();

/// Returns a short display label for the currently active backend.
SSSENGINE_EXPORT std::string activeProcessingBackendName();

/// Attempts GPU-accelerated bicubic Coons-patch dewarping using D3D11 Compute Shader (cs_5_0).
/// Returns false if GPU is disabled ("cpu"), unavailable, or execution failed (caller falls back to CPU).
SSSENGINE_EXPORT bool tryGpuDewarpCoons(
    const ImageBuffer& graySrc,
    std::span<const Vec2f> colTop,
    std::span<const Vec2f> colBot,
    std::span<const float> colUe,
    std::span<const float> rowV,
    std::span<const Vec2f> rowDeltaL,
    std::span<const Vec2f> rowDeltaR,
    int32_t padL,
    int32_t padT,
    ImageBuffer& outGray);

} // namespace sss
