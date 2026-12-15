#pragma once

#include <VarjoXR/Core/XRPlane.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>

namespace DualIC4Varjo {

struct CalibrationImageSize {
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    bool valid() const noexcept
    {
        return width != 0 && height != 0;
    }
};

struct CalibrationHomography {
    std::array<double, 9> rows{
        1.0, 0.0, 0.0,
        0.0, 1.0, 0.0,
        0.0, 0.0, 1.0,
    };
};

struct CalibrationProfile {
    std::string method;
    CalibrationHomography leftInverse;
    CalibrationHomography rightInverse;
};

enum class StereoPostProcessMode : std::uint32_t {
    None = 0,
    Darken = 1,
    Blur = 2,
    BlurWave = 3,
    OutsideBlur = 4,
};

inline constexpr float kDefaultRoiRadiusShortAxis01 = 0.10f;
inline constexpr float kDefaultWaveMaxSigmaPercent = 20.f;

// Zero selects the farthest corner. Both rendering and the guides use the
// same pixel-center span and clamp the requested distance to the image.
double WaveMaxSigmaDistance(float corner, float shortSpan, float percent) noexcept;

enum class DisplayMethod { Exposure, Gamma, Highlights, Contrast, WhiteLevel, Combined };

struct DisplayCorrection {
    bool enabled = false;
    DisplayMethod method = DisplayMethod::Highlights;
    // Mild starting points for comparing each method with the unmodified image.
    float exposureEv = -0.5f;
    float gammaExponent = 1.2f;
    float threshold = 0.8f;
    float strength = 0.5f;
    float contrast = 0.9f;
    float whiteLevel = 0.9f;
};

struct StereoPostProcessSettings {
    DisplayCorrection displayCorrection{};
    StereoPostProcessMode mode = StereoPostProcessMode::None;
    bool enabled = false;
    float centerX01 = 0.5f;
    float centerY01 = 0.5f;

    // Legacy circular clear radius. Older integration hooks still write this.
    // The renderer now uses radiusXShortAxis01/radiusYShortAxis01.
    float radiusShortAxis01 = kDefaultRoiRadiusShortAxis01;

    // Clear ellipse radii measured against the output image short axis.
    // X/Y are independent so the non-postprocessed area can be stretched.
    float radiusXShortAxis01 = kDefaultRoiRadiusShortAxis01;
    float radiusYShortAxis01 = kDefaultRoiRadiusShortAxis01;

    float edgeSoftnessShortAxis01 = 0.03f;
    float outsideBrightness = 0.25f;
    float blurRadiusPixels = 6.0f;
    float blurSigmaPixels = 3.0f;
    float blurStrength01 = 1.0f;

    // Peak sigma distance from the ROI center as a percentage of the short image span.
    bool waveMaxSigmaAtCorner = false;
    float waveMaxSigmaPercent = kDefaultWaveMaxSigmaPercent;

    // When unset, both eyes follow the shared mode selected by the caller.
    std::optional<VarjoXR::EyeArray<StereoPostProcessMode>> eyeModes;

    StereoPostProcessMode modeForEye(VarjoXR::Eye eye) const noexcept
    {
        return eyeModes ? (*eyeModes)[VarjoXR::EyeIndex(eye)] : mode;
    }

    bool isMonocular() const noexcept
    {
        const bool left = modeForEye(VarjoXR::Eye::Left) != StereoPostProcessMode::None;
        const bool right = modeForEye(VarjoXR::Eye::Right) != StereoPostProcessMode::None;
        return left != right;
    }

    bool hasFilter() const noexcept
    {
        return modeForEye(VarjoXR::Eye::Left) != StereoPostProcessMode::None ||
               modeForEye(VarjoXR::Eye::Right) != StereoPostProcessMode::None;
    }
};

struct StereoCalibrationDocument {
    std::string format;
    int version = 0;
    std::string defaultProfile;

    CalibrationImageSize sourceSize;
    CalibrationImageSize calibrationInputSize;
    CalibrationImageSize rectifiedOutputSize;

    std::string resizeMode;
    std::string rightOrder;
    std::string samplingFilter;
    std::string borderMode;
    std::array<float, 4> borderRgba{0.0f, 0.0f, 0.0f, 1.0f};

    std::map<std::string, CalibrationProfile> profiles;

    bool hasProfile(const std::string& name) const noexcept;
    const CalibrationProfile& profile(const std::string& name) const;
};

StereoCalibrationDocument LoadStereoCalibrationJson(
    const std::filesystem::path& path);

void SaveStereoCalibrationJson(
    const std::filesystem::path& path,
    const StereoCalibrationDocument& document);

void ValidateCalibrationInputGeometry(
    const StereoCalibrationDocument& document,
    std::uint32_t inputWidth,
    std::uint32_t inputHeight);

void ApplyCalibrationToPlane(
    VarjoXR::XRPlane& plane,
    const StereoCalibrationDocument& document,
    const std::string& profileName,
    const StereoPostProcessSettings& postProcessSettings = {});

void UpdatePlanePostProcessState(
    VarjoXR::XRPlane& plane,
    const StereoPostProcessSettings& settings,
    float dynamicAmount01);

void UpdatePlanePostProcessReveal(
    VarjoXR::XRPlane& plane,
    const StereoPostProcessSettings& settings,
    float revealAmount01,
    float expandedRadiusShortAxis01);

// Advance the inward rings once per submitted frame on the render thread.
struct BlurWaveAnimation {
    VarjoXR::EyeArray<double> phaseRadians{};
    VarjoXR::EyeArray<bool> active{};
};

bool PlaneUsesBlurWave(const VarjoXR::XRPlane& plane) noexcept;
void UpdateBlurWaveFrame(
    VarjoXR::XRPlane& plane,
    BlurWaveAnimation& animation,
    const std::optional<glm::vec2>& gazeUv,
    double elapsedSeconds);

void UpdatePlaneAspectFromCalibration(
    VarjoXR::XRPlane& plane,
    const StereoCalibrationDocument& document);

} // namespace DualIC4Varjo
