#pragma once

#include "StereoCalibrationSupport.hpp"

namespace DualIC4Varjo {

// Render-thread observations only. The GUI/keyboard hooks normally prepare the
// NEXT frame after render(), whereas fixed-eye modes update just before render().
// Keep the settings sampled by those hooks, never re-read ImGui from the writer.
struct FilterObservation {
    StereoPostProcessSettings settings{};
    bool transitionActive = false;
    bool revealActive = false;
    bool debugViewVisible = false;

    // One binocular gaze and synchronized rings, or the selected eye only.
    double sigmaPx = 0;
    double maxSigmaDistancePx = 0;
    double speedDegS = 0;
    std::array<float, 3> ringRadiiPx{};
    std::array<float, 4> waveRoiPx{};
};

inline thread_local FilterObservation filterObservation;

} // namespace DualIC4Varjo
