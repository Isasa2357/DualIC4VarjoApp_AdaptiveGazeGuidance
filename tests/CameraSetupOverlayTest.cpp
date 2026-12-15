#include "CameraSetupOverlay.hpp"

#include <iostream>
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

    for (int side = 0; side < 2; ++side) {
        const auto eye = image.colRange(side * half, (side + 1) * half);
        // On uniform inputs all changed pixels must fit the centered L/R box.
        const auto background = cv::Scalar::all(side == 0 ? 40 : 90);
        cv::Mat mask;
        cv::inRange(eye, background, background, mask);
        cv::bitwise_not(mask, mask);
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
