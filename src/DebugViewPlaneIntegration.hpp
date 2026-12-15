#pragma once

#include "DebugView.hpp"
#include "GuiControlBridge.hpp"

namespace DualIC4Varjo::DebugView {

// VarjoXR draws planes in creation order with depth disabled. The overlay uses
// the video transform exactly, so there is no depth-induced stereo offset.
inline constexpr char kPixelShader[] = R"hlsl(
float4 main(float2 uv : TEXCOORD0) : SV_TARGET
{
    float2 delta = uv * params1.xy - 0.5f - params0.xy;
    float r = length(delta);
    float ellipse = length(delta / params0.zw);
    float roiDist = abs(ellipse - 1.0f) / max(fwidth(ellipse), 1.e-6f);
    float pixel = max(fwidth(r), 1.e-5f);
    float peakDist = params1.z > 0.0f ? abs(r - params1.z) / pixel : 1.e6f;

    float roi = 1.0f - smoothstep(0.7f, 1.5f, roiDist);
    float peak = 1.0f - smoothstep(0.7f, 1.5f, peakDist);
    float outline = 1.0f - smoothstep(1.6f, 2.4f, min(roiDist, peakDist));
    float3 color = lerp(float3(0,0,0), float3(0.15f,1,0.35f), roi);
    color = lerp(color, float3(1,0.55f,0.05f), peak);
    float dotDist = (r - params1.w) / pixel;
    color = lerp(color, float3(0,0,0), 1.0f - smoothstep(1.0f, 2.0f, dotDist));
    color = lerp(color, float3(1,0.05f,0.05f), 1.0f - smoothstep(-0.5f, 0.5f, dotDist));
    return float4(color, max(outline, 1.0f - smoothstep(1.0f, 2.0f, dotDist)) * tint.a);
}
)hlsl";

template<class Space>
VarjoXR::XRPlane& CreateOverlay(Space& space)
{
    auto& overlay = space.createPlane({0.f, 0.f});
    overlay.setPixelShaderHLSL(kPixelShader);
    overlay.setTint({1.f, 1.f, 1.f, 0.f});
    return overlay;
}

inline bool SyncOverlay(const VarjoXR::XRPlane& video, VarjoXR::XRPlane& overlay,
    const StereoPostProcessSettings& settings, bool show)
{
    if (!show || !settings.hasFilter() || !GuiControlBridge::PlaneVisible() ||
        GuiControlBridge::ApplicationExitRequested()) {
        overlay.setSize({0.f, 0.f});
        overlay.setTint({1.f, 1.f, 1.f, 0.f});
        return false;
    }
    const auto meters = video.size();
    const float shortSide = std::min(meters.x, meters.y);
    // Preserve the old center marker's 8 to 50 mm diameter limits.
    const float dotRatio = 0.5f * std::clamp(0.035f * shortSide, 0.008f, 0.050f) /
                           std::max(1.e-6f, shortSide);
    overlay.setPlacementMode(video.placementMode());
    overlay.setSize(video.size());
    overlay.transform() = video.transform();
    bool visible = false;
    // Intentionally use the shared filter selection for BOTH eyes, even when
    // Apply is off or one eye bypasses texture processing.
    for (auto eye : {VarjoXR::Eye::Left, VarjoXR::Eye::Right}) {
        const auto& src = video.material(eye);
        auto& dst = overlay.material(eye);
        dst.tint.a = 0.f;
        if (!src.texture || src.tint.a <= 0.001f) continue;
        const glm::vec2 size = src.processing.outputSize == glm::uvec2(0)
            ? glm::vec2(src.texture->width(), src.texture->height())
            : glm::vec2(src.processing.outputSize);
        const auto g = MakeGeometry(settings, size);
        dst.params0 = {g.center, g.radii};
        dst.params1 = {size, g.peakRadius, dotRatio * std::min(size.x, size.y)};
        dst.tint.a = src.tint.a;
        visible = true;
    }
    return visible;
}

} // namespace DualIC4Varjo::DebugView
