#pragma once

#include "StereoCalibrationSupport.hpp"

#include <stdexcept>

namespace DualIC4Varjo {

// Load once, before opening the cameras. The profile override belongs to this
// recording only. Both rendering and gaze mapping use the same in-memory copy.
inline StereoCalibrationDocument LoadRecordingCalibration(
    const std::filesystem::path& path, const std::string& profile)
{
    if (!std::filesystem::is_regular_file(path)) {
        throw std::invalid_argument(
            "Missing calibration JSON: " + path.string() + ". Run --mode calibration first.");
    }
    auto document = LoadStereoCalibrationJson(path);
    if (!profile.empty()) {
        if (!document.hasProfile(profile)) {
            throw std::invalid_argument("Unknown calibration profile: " + profile);
        }
        document.defaultProfile = profile;
    }
    return document;
}

} // namespace DualIC4Varjo
