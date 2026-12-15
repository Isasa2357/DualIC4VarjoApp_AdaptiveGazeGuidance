#pragma once

#include "DebugView.hpp"
#include <imgui.h>
#include <array>

namespace DualIC4Varjo::DebugView {

inline void DrawPreview(ImDrawList& draw, ImVec2 origin, ImVec2 extent, const PreviewMapping& mapping,
    VarjoXR::Eye eye, const StereoPostProcessSettings& settings)
{
    if (mapping.outputSize.x <= 0 || mapping.outputSize.y <= 0 || !settings.hasFilter()) return;
    const auto g = MakeGeometry(settings, mapping.outputSize);
    const auto project = [&](glm::vec2 p) -> std::optional<ImVec2> {
        const auto uv = mapping.sourceUv(eye, p);
        if (!uv) return std::nullopt;
        return ImVec2(origin.x + uv->x * extent.x, origin.y + uv->y * extent.y);
    };
    draw.PushClipRect(origin, ImVec2(origin.x + extent.x, origin.y + extent.y), true);
    constexpr ImU32 border = IM_COL32(0, 0, 0, 215);
    // Project individual points, since the inverse homography can rotate or
    // skew either boundary. Never join arcs across a clipped section.
    const auto ring = [&](glm::vec2 radii, ImU32 color) {
        constexpr int segments = 256;
        std::array<ImVec2, segments + 1> points;
        int count = 0;
        const auto flush = [&] {
            if (count >= 2) {
                draw.AddPolyline(points.data(), count, border, ImDrawFlags_None, 4.f);
                draw.AddPolyline(points.data(), count, color, ImDrawFlags_None, 2.f);
            }
            count = 0;
        };
        for (int i = 0; i <= segments; ++i) {
            const float angle = 6.28318530718f * i / segments;
            const glm::vec2 p = g.center + radii * glm::vec2(std::cos(angle), std::sin(angle));
            const auto projected = project(p);
            if (projected) points[count++] = *projected;
            else flush();
        }
        flush();
    };
    ring(g.radii, IM_COL32(38, 255, 89, 255));
    if (g.peakRadius > 0.f) ring(glm::vec2(g.peakRadius), IM_COL32(255, 140, 13, 255));
    if (const auto center = project(g.center)) {
        const float radius = std::max(3.f, 0.0175f * std::min(extent.x, extent.y));
        draw.AddCircleFilled(*center, radius + 1.5f, border);
        draw.AddCircleFilled(*center, radius, IM_COL32(255, 13, 13, 255));
    }
    draw.PopClipRect();
}

} // namespace DualIC4Varjo::DebugView
