#pragma once

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace DualIC4Varjo {

// L/R identify the configured camera serials on the uncorrected preview.
class CameraSetupOverlay {
public:
    const cv::Mat& compose(const cv::Mat& left, const cv::Mat& right)
    {
        if (left.empty() || left.size() != right.size() ||
            left.type() != CV_8UC3 || right.type() != CV_8UC3) {
            throw std::invalid_argument("Camera setup requires equal, nonempty BGR camera frames");
        }
        if (left.size() != sourceSize_) {
            const double scale = std::min({1.0, 900.0 / left.cols, 1000.0 / left.rows});
            const int w = std::max(1, static_cast<int>(std::lround(left.cols * scale)));
            const int h = std::max(1, static_cast<int>(std::lround(left.rows * scale)));
            display_.create(h, 2 * w, CV_8UC3);
            leftLabel_.prepare("L", w, h);
            rightLabel_.prepare("R", w, h);
            sourceSize_ = left.size();
        }

        const int half = display_.cols / 2;
        drawEye(left, display_.colRange(0, half), leftLabel_);
        drawEye(right, display_.colRange(half, display_.cols), rightLabel_);
        return display_;
    }

private:
    struct Label {
        cv::Rect box;
        cv::Mat outline;
        cv::Mat fill;

        void prepare(const char* text, int width, int height)
        {
            // Normalize actual ink bounds, not font advance or baseline.
            const int w = std::max(1, width / 2);
            const int h = std::max(1, height / 2);
            box = cv::Rect((width - w) / 2, (height - h) / 2, w, h);
            cv::Mat ink = cv::Mat::zeros(640, 640, CV_8U);
            cv::putText(ink, text, {80, 540}, cv::FONT_HERSHEY_SIMPLEX, 20, 255, 94);
            const auto bounds = cv::boundingRect(ink);
            cv::resize(ink(bounds), fill, box.size(), 0, 0, cv::INTER_NEAREST);
            cv::putText(ink, text, {80, 540}, cv::FONT_HERSHEY_SIMPLEX, 20, 0, 78);
            cv::resize(ink(bounds), outline, box.size(), 0, 0, cv::INTER_NEAREST);
        }
    };

    void drawEye(const cv::Mat& source, cv::Mat eye, const Label& label)
    {
        cv::resize(source, eye, eye.size(), 0, 0, cv::INTER_LINEAR);
        cv::Mat region = eye(label.box);
        region.convertTo(bright_, -1, 0.28, 0.72 * 255);
        bright_.copyTo(region, label.fill);
        region.setTo(cv::Scalar::all(12), label.outline);
    }

    cv::Size sourceSize_;
    cv::Mat display_, bright_;
    Label leftLabel_, rightLabel_;
};

} // namespace DualIC4Varjo
