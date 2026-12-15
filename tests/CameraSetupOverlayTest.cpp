#include "CameraSetupOverlay.hpp"

#include <iostream>
#include <set>
#include <stdexcept>

namespace {
void Check(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

void CheckPreview(DualIC4Varjo::CameraSetupOverlay& overlay, cv::Size input, cv::Size expected)
{
    const cv::Mat left(input, CV_8UC3, cv::Scalar::all(40));
    const cv::Mat right(input, CV_8UC3, cv::Scalar::all(90));
    const auto& image = overlay.compose(left, right);
    Check(image.size() == expected, "wrong preview geometry");
    const int half = image.cols / 2;
    Check(image.at<cv::Vec3b>(0, 0)[0] == 40 &&
          image.at<cv::Vec3b>(0, half)[0] == 90, "swapped camera feeds");

    std::set<int> colors;
    for (int i = 1; i <= 10; ++i) {
        const int y = cvRound(i * image.rows / 11.0);
        const auto color = image.at<cv::Vec3b>(y, 16);
        Check(color[0] != color[2], "missing colored guide");
        for (int x : {half / 2, half - 1, half, half + half / 2, image.cols - 17}) {
            Check(image.at<cv::Vec3b>(y, x) == color, "guide interrupted or tilted");
        }
        colors.insert((color[0] << 16) | (color[1] << 8) | color[2]);
    }
    Check(colors.size() == 10, "duplicate guide colors");

    for (int side = 0; side < 2; ++side) {
        const auto eye = image.colRange(side * half, (side + 1) * half);
        cv::Mat mask;
        // Isolate the white fill and its dark stroke, excluding the guide rows.
        cv::inRange(eye, cv::Scalar::all(160), cv::Scalar::all(250), mask);
        cv::Mat outline;
        cv::inRange(eye, cv::Scalar::all(12), cv::Scalar::all(12), outline);
        cv::bitwise_or(mask, outline, mask);
        for (int i = 1; i <= 10; ++i) {
            const int y = cvRound(i * image.rows / 11.0);
            mask.rowRange(y - 5, y + 6).setTo(0);
        }
        const auto box = cv::boundingRect(mask);
        Check(std::abs(box.width - half / 2) <= 3 &&
              std::abs(box.height - image.rows / 2) <= 3, "wrong label size");
        Check(std::abs(2 * box.x + box.width - half) < 20 &&
              std::abs(2 * box.y + box.height - image.rows) < 20, "label not centered");
        // The upper right quadrant of the L is empty. R has a bowl there.
        const cv::Rect upperRight(half / 2, image.rows / 4, half / 4, image.rows / 4);
        Check((cv::countNonZero(mask(upperRight)) > 0) == (side == 1), "wrong L/R label");
    }
    Check(cv::norm(left, cv::NORM_INF) == 40 && cv::norm(right, cv::NORM_INF) == 90,
          "input was overwritten");
}
} // namespace

int main()
{
    DualIC4Varjo::CameraSetupOverlay overlay;
    CheckPreview(overlay, {1536, 1536}, {1800, 900});
    CheckPreview(overlay, {1280, 720}, {1800, 506});
    CheckPreview(overlay, {864, 1536}, {1126, 1000});
    CheckPreview(overlay, {640, 480}, {1280, 480});
    CheckPreview(overlay, {640, 480}, {1280, 480});
    std::cout << "Camera setup overlay checks passed\n";
}
