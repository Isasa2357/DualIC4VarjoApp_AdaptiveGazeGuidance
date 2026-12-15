#pragma once

#include "IC4ExtV2SharedPipeline.hpp"

#include <atomic>
#include <cstdint>

namespace DualIC4Varjo {

void RunCameraSetupPreview(
    IC4Ext::D3D12SyncedFrameQueue& input,
    const IC4Ext::D3D12BackendContext& backend,
    std::uint32_t frameTimeoutMs,
    double maxRuntimeSeconds,
    const std::atomic<bool>& stopRequested);

} // namespace DualIC4Varjo
