#pragma once

#include "StereoCalibrationSupport.hpp"

namespace DualIC4Varjo {

// Both the controls and CSV use the startup selection, even when Apply is off.
struct FilterParameterTraits {
    const char* name;
    bool usesRoi;
    bool usesEdgeSoftness;
    bool usesDarkenStrength;
    bool usesBlurRadius;
    bool usesBlurStrength;
    bool usesWave;
};

constexpr FilterParameterTraits FilterParameters(StereoPostProcessMode mode) noexcept
{
    switch (mode) {
    case StereoPostProcessMode::Darken:
        return {"highlight", true, true, true, false, false, false};
    case StereoPostProcessMode::Blur:
    case StereoPostProcessMode::OutsideBlur:
        return {"blur", true, true, false, true, true, false};
    case StereoPostProcessMode::BlurWave:
        return {"blur-wave", true, false, false, false, true, true};
    case StereoPostProcessMode::None:
    default:
        return {"none", false, false, false, false, false, false};
    }
}

inline const char* FilterEyeSuffix(const StereoPostProcessSettings& settings) noexcept
{
    if (!settings.isMonocular()) return "";
    return settings.modeForEye(VarjoXR::Eye::Left) == StereoPostProcessMode::None
        ? "-right" : "-left";
}

} // namespace DualIC4Varjo
