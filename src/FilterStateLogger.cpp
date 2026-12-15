#include "FilterStateLogger.hpp"
#include "FilterParameterTraits.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <iomanip>
#include <locale>

namespace DualIC4Varjo {
namespace {

constexpr char header[] =
    "render_row_index,render_submit_unix_us,sync_group_id,left_frame_number,right_frame_number,"
    "filter_name,left_filter,right_filter,apply,left_active,right_active,plane_visible,debug_dot_visible,"
    "transition_active,reveal_active,"
    "roi_center_x,roi_center_y,roi_radius_x,roi_radius_y,edge_softness,darken_strength,blur_radius_px,blur_strength,"
    "effective_roi_center_x,effective_roi_center_y,effective_roi_radius_x,effective_roi_radius_y,"
    "effective_edge_softness,effective_darken_strength,effective_blur_radius_px,effective_blur_strength,"
    "base_blur_sigma_px,wave_sigma_px,wave_speed_deg_s,wave_phase_rad,"
    "wave_ring_1_radius_px,wave_ring_2_radius_px,wave_ring_3_radius_px,"
    "wave_gaze_valid,wave_gaze_x,wave_gaze_y,"
    "wave_roi_center_x_px,wave_roi_center_y_px,wave_roi_radius_x_px,wave_roi_radius_y_px,"
    "wave_max_sigma_percent,effective_wave_max_sigma_distance_px\r\n";

float BlurStrength(float encoded) noexcept
{
    return std::clamp((encoded - std::floor(encoded)) * 10.f, 0.f, 1.f);
}

void WriteRow(std::ostream& out, const FilterStateRow& row)
{
    const auto& obs = row.observed;
    const auto& s = obs.settings;
    const auto p = FilterParameters(s.mode);
    out << row.renderRowIndex << ',' << row.renderSubmitUnixUs << ',' << row.syncGroupId
        << ',' << row.leftFrameNumber << ',' << row.rightFrameNumber
        << ',' << p.name << FilterEyeSuffix(s)
        << ',' << FilterParameters(s.modeForEye(VarjoXR::Eye::Left)).name
        << ',' << FilterParameters(s.modeForEye(VarjoXR::Eye::Right)).name
        << ',' << (s.enabled && s.hasFilter()) << ',' << row.leftActive << ',' << row.rightActive
        << ',' << row.planeVisible << ',' << obs.debugViewVisible
        << ',' << obs.transitionActive << ',' << obs.revealActive;

    auto number = [&](bool used, double value) {
        out << ',';
        if (used && std::isfinite(value)) out << value;
        else out << "NaN";
    };
    number(p.usesRoi, s.centerX01);
    number(p.usesRoi, s.centerY01);
    number(p.usesRoi, s.radiusXShortAxis01);
    number(p.usesRoi, s.radiusYShortAxis01);
    number(p.usesEdgeSoftness, s.edgeSoftnessShortAxis01);
    number(p.usesDarkenStrength, 1.f - s.outsideBrightness);
    number(p.usesBlurRadius, s.blurRadiusPixels);
    number(p.usesBlurStrength, s.blurStrength01);

    const bool effective = row.hasEffectiveParams;
    number(effective, row.roi.x);
    number(effective, row.roi.y);
    number(effective, row.roi.z);
    number(effective, row.roi.w);
    number(effective && p.usesEdgeSoftness, row.params.y);
    number(effective && p.usesDarkenStrength, 1.f - row.params.x);
    number(effective && p.usesBlurRadius, row.params.z);
    number(effective && p.usesBlurStrength, BlurStrength(row.params.w));

    const bool wave = p.usesWave && row.waveRunning;
    number(p.usesWave, 3.0); // fixed base kernel in BlurWaveShader.hpp
    const bool rings = wave && obs.sigmaPx > 0.0;
    number(rings, obs.sigmaPx);
    number(wave, obs.speedDegS);
    number(wave, row.phaseRadians);
    for (float radius : obs.ringRadiiPx) number(rings, radius);
    number(wave, row.gazeUv.has_value());
    const auto gaze = row.gazeUv.value_or(glm::vec2(0.f));
    number(wave && row.gazeUv, gaze.x);
    number(wave && row.gazeUv, gaze.y);
    for (float value : obs.waveRoiPx) number(wave, value);
    number(p.usesWave, s.waveMaxSigmaAtCorner ? 0.f : s.waveMaxSigmaPercent);
    number(wave, obs.maxSigmaDistancePx);
    out << "\r\n";
}

} // namespace

FilterStateRow CaptureFilterState(const VarjoXR::XRPlane& plane,
    const BlurWaveAnimation& animation, const std::optional<glm::vec2>& gazeUv) noexcept
{
    FilterStateRow row;
    row.observed = filterObservation;
    const auto& settings = row.observed.settings;
    for (const auto eye : {VarjoXR::Eye::Left, VarjoXR::Eye::Right}) {
        const auto& material = plane.material(eye);
        const auto index = VarjoXR::EyeIndex(eye);
        const bool visible = material.tint.a > 0.f && material.texture != nullptr;
        row.planeVisible |= visible;
        const auto mode = settings.modeForEye(eye);
        if (mode == StereoPostProcessMode::None ||
            static_cast<int>(material.params1.w) != static_cast<int>(mode)) continue;

        if (mode == StereoPostProcessMode::BlurWave) {
            if (!animation.active[index] || !material.processing.enabled) continue;
            row.waveRunning = true;
            row.phaseRadians = animation.phaseRadians[index];
            row.gazeUv = gazeUv;
        } else if (material.planePixelShaderHlsl.empty()) {
            continue;
        }
        // Both eyes use the same controls. A fixed-eye mode skips the other eye.
        row.hasEffectiveParams = true;
        row.roi = material.params0;
        row.params = material.params1;
        const bool active = visible && (mode == StereoPostProcessMode::Darken
            ? material.params1.x < 1.f : BlurStrength(material.params1.w) > 0.f);
        if (eye == VarjoXR::Eye::Left) row.leftActive = active;
        else row.rightActive = active;
    }
    return row;
}

void FilterStateLogger::start(const std::filesystem::path& path) noexcept
{
    if (worker_.joinable()) return;
    try {
        pending_.reserve(capacity);
        batch_.reserve(capacity);
        output_.imbue(std::locale::classic());
        output_.open(path, std::ios::binary | std::ios::trunc);
        output_ << "\xEF\xBB\xBF" << header << std::setprecision(9) << std::flush;
        if (!output_) {
            std::fprintf(stderr, "[FILTER] Cannot create %s\n", path.string().c_str());
            return;
        }
        stopping_ = false;
        dropped_ = 0;
        worker_ = std::thread(&FilterStateLogger::writeLoop, this);
    } catch (const std::exception& e) {
        stopping_ = true;
        std::fprintf(stderr, "[FILTER] Cannot start CSV logger: %s\n", e.what());
    }
}

void FilterStateLogger::enqueue(const FilterStateRow& row) noexcept
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_ || pending_.size() >= capacity) {
            ++dropped_;
            return;
        }
        pending_.push_back(row);
    }
    ready_.notify_one();
}

void FilterStateLogger::writeLoop() noexcept
{
    try {
        for (;;) {
            {
                std::unique_lock<std::mutex> lock(mutex_);
                ready_.wait(lock, [this] { return stopping_ || !pending_.empty(); });
                if (pending_.empty()) return;
                pending_.swap(batch_);
            }
            for (const auto& row : batch_) WriteRow(output_, row);
            output_.flush();
            if (!output_) break;
            batch_.clear();
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "[FILTER] %s\n", e.what());
    }
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
    std::fprintf(stderr, "[FILTER] CSV write failed; log is incomplete.\n");
}

void FilterStateLogger::stop() noexcept
{
    if (!worker_.joinable()) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    ready_.notify_one();
    worker_.join();
    output_.close();
    if (dropped_) {
        std::fprintf(stderr, "[FILTER] Dropped %llu rows\n",
            static_cast<unsigned long long>(dropped_));
    }
}

} // namespace DualIC4Varjo
