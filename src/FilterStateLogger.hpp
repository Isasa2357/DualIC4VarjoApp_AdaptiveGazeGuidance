#pragma once

#include "FilterObservation.hpp"

#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

namespace DualIC4Varjo {

struct FilterStateRow {
    std::uint64_t renderRowIndex = 0;
    std::int64_t renderSubmitUnixUs = 0;
    std::uint64_t syncGroupId = 0;
    std::uint64_t leftFrameNumber = 0;
    std::uint64_t rightFrameNumber = 0;
    FilterObservation observed{};
    bool planeVisible = false;
    bool leftActive = false;
    bool rightActive = false;
    bool hasEffectiveParams = false;
    glm::vec4 roi{0.f};
    glm::vec4 params{0.f};
    bool waveRunning = false;
    double phaseRadians = 0;
    std::optional<glm::vec2> gazeUv;
};

FilterStateRow CaptureFilterState(const VarjoXR::XRPlane& plane,
    const BlurWaveAnimation& animation, const std::optional<glm::vec2>& gazeUv) noexcept;

// One producer (render thread), one writer. File failures and queue saturation
// never stop the other loggers or change which frames are submitted.
class FilterStateLogger {
public:
    ~FilterStateLogger() { stop(); }
    void start(const std::filesystem::path& path) noexcept;
    void enqueue(const FilterStateRow& row) noexcept;
    void stop() noexcept;

private:
    void writeLoop() noexcept;

    static constexpr std::size_t capacity = 2048;
    std::ofstream output_;
    std::thread worker_;
    std::mutex mutex_;
    std::condition_variable ready_;
    std::vector<FilterStateRow> pending_;
    std::vector<FilterStateRow> batch_;
    bool stopping_ = true;
    std::uint64_t dropped_ = 0;
};

} // namespace DualIC4Varjo
