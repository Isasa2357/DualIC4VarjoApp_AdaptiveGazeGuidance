#pragma once

#include "StereoCalibrationSupport.hpp"

#include <algorithm>
#include <cmath>

namespace DualIC4Varjo::DebugView {

// Coordinates are pixel centers in the rectified image, just like the compute pass.
struct Geometry {
    glm::vec2 center;
    glm::vec2 radii;
    float peakRadius;
};

inline Geometry MakeGeometry(const StereoPostProcessSettings& settings, glm::vec2 size)
{
    const bool wave = settings.mode == StereoPostProcessMode::BlurWave;
    const float shortSide = std::min(size.x, size.y);
    const glm::vec2 uv(settings.centerX01, settings.centerY01);
    const glm::vec2 center = wave ? uv * (size - 1.f) : uv * size - 0.5f;
    const glm::vec2 radii = glm::max(glm::vec2(wave ? 1.f : 1.e-5f * shortSide),
        glm::vec2(settings.radiusXShortAxis01, settings.radiusYShortAxis01) * shortSide);
    float peakRadius = 0.f;
    if (wave) {
        const auto farthest = glm::max(center, size - 1.f - center);
        const float percent = settings.waveMaxSigmaAtCorner ? 0.f : settings.waveMaxSigmaPercent;
        peakRadius = static_cast<float>(WaveMaxSigmaDistance(
            std::hypot(farthest.x, farthest.y), shortSide - 1.f, percent));
    }
    return {center, radii, peakRadius};
}

// The desktop shows raw frames. Map rectified pixels back through the selected
// eye's calibration before placing the guides over the camera image.
struct PreviewMapping {
    glm::vec2 outputSize{};
    glm::vec2 sourceSize{};
    CalibrationHomography left, right;

    std::optional<glm::vec2> sourceUv(VarjoXR::Eye eye, glm::vec2 p) const
    {
        if (sourceSize.x <= 0.f || sourceSize.y <= 0.f ||
            p.x < -0.5f || p.y < -0.5f || p.x > outputSize.x - 0.5f || p.y > outputSize.y - 0.5f)
            return std::nullopt;
        const auto& m = (eye == VarjoXR::Eye::Left ? left : right).rows;
        const double w = m[6]*p.x + m[7]*p.y + m[8];
        if (!std::isfinite(w) || std::abs(w) < 1.e-8) return std::nullopt;
        const double x = (m[0]*p.x + m[1]*p.y + m[2]) / w;
        const double y = (m[3]*p.x + m[4]*p.y + m[5]) / w;
        if (!std::isfinite(x) || !std::isfinite(y) || x < -0.5 || y < -0.5 ||
            x > sourceSize.x - 0.5 || y > sourceSize.y - 0.5) return std::nullopt;
        return (glm::vec2(x, y) + 0.5f) / sourceSize;
    }
};

} // namespace DualIC4Varjo::DebugView
