#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "CameraSetup.hpp"
#include "CameraSetupOverlay.hpp"

#include <opencv2/highgui.hpp>

#include <chrono>
#include <iostream>
#include <stdexcept>

namespace DualIC4Varjo {
namespace {

const IC4Ext::D3D12CameraFrame& CameraFrame(
    const IC4Ext::D3D12SyncedFrameSet& pair, std::uint32_t index)
{
    for (const auto& item : pair.frames) {
        if (item.cameraIndex == index) return item.frame;
    }
    throw std::runtime_error("Incomplete camera setup pair");
}

cv::Mat BgrView(IC4Ext::CpuFrame& frame)
{
    if (frame.empty()) throw std::runtime_error("Empty camera setup frame");
    return cv::Mat(static_cast<int>(frame.height), static_cast<int>(frame.width),
                   CV_8UC3, frame.data.data(), frame.rowPitch);
}

} // namespace

void RunCameraSetupPreview(
    IC4Ext::D3D12SyncedFrameQueue& input,
    const IC4Ext::D3D12BackendContext& backend,
    std::uint32_t frameTimeoutMs,
    double maxRuntimeSeconds,
    const std::atomic<bool>& stopRequested)
{
    IC4Ext::D3D12FrameReadback leftReadback, rightReadback;
    if (!leftReadback.initialize(backend) || !rightReadback.initialize(backend)) {
        throw std::runtime_error("Failed to initialize camera setup D3D12 readback");
    }

    constexpr const char* title = "Camera setup  |  L / R  |  Q or Esc to exit";
    using Clock = std::chrono::steady_clock;
    CameraSetupOverlay overlay;
    IC4Ext::CpuFrame left, right;
    cv::Size displaySize;
    const auto start = Clock::now();
    auto lastPair = start;
    while (!stopRequested.load(std::memory_order_acquire)) {
        if (maxRuntimeSeconds > 0 &&
            std::chrono::duration<double>(Clock::now() - start).count() >= maxRuntimeSeconds) {
            break;
        }

        auto pair = input.waitPopLatestFor(std::chrono::milliseconds(30));
        if (pair) {
            if (!leftReadback.readback(CameraFrame(*pair, 0), IC4Ext::CpuFrameFormat::BGR8, left) ||
                !rightReadback.readback(CameraFrame(*pair, 1), IC4Ext::CpuFrameFormat::BGR8, right)) {
                throw std::runtime_error("Camera setup GPU readback failed");
            }
            lastPair = Clock::now();
            const auto& display = overlay.compose(BgrView(left), BgrView(right));
            if (displaySize.empty()) cv::namedWindow(title, cv::WINDOW_NORMAL);
            if (displaySize != display.size()) {
                displaySize = display.size();
                cv::resizeWindow(title, display.cols, display.rows);
                std::cout << "[SETUP] camera " << left.width << "x" << left.height
                          << ", preview " << display.cols << "x" << display.rows << '\n';
            }
            cv::imshow(title, display);
        } else if (Clock::now() - lastPair >= std::chrono::milliseconds(frameTimeoutMs)) {
            throw std::runtime_error("No synchronized frames. Check both serial IDs and the Line1 trigger.");
        }

        // Pump the window during capture stalls as well as on successful reads.
        if (!displaySize.empty()) {
            const int key = cv::waitKey(1) & 0xff;
            if (cv::getWindowProperty(title, cv::WND_PROP_VISIBLE) < 1.0) return;
            if (key == 27 || key == 'q' || key == 'Q') break;
        }
    }
    if (!displaySize.empty()) cv::destroyWindow(title);
}

} // namespace DualIC4Varjo
