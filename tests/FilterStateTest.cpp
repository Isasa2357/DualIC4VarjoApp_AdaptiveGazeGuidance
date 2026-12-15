// Standalone C++17 test. No camera, D3D device or headset needed.
#include "FilterParameterTraits.hpp"
#include "FilterStateLogger.hpp"

#include <cassert>
#include <chrono>
#include <cmath>
#include <map>
#include <sstream>

using namespace DualIC4Varjo;
using Mode = StereoPostProcessMode;
using Eye = VarjoXR::Eye;

static std::vector<std::string> Split(std::string line)
{
    if (!line.empty() && line.back() == '\r') line.pop_back();
    std::istringstream stream(line);
    std::vector<std::string> values;
    while (std::getline(stream, line, ',')) values.push_back(line);
    return values;
}

int main()
{
    const auto path = std::filesystem::temp_directory_path() /
        ("filter_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".csv");
    FilterStateLogger logger;
    logger.start(path);
    std::vector<std::string> conditions;
    auto emit = [&](const std::string& name, FilterStateRow row) {
        row.renderRowIndex = conditions.size();
        row.renderSubmitUnixUs = 1700000000000000LL + row.renderRowIndex;
        row.syncGroupId = 17;
        row.leftFrameNumber = 42;
        row.rightFrameNumber = 41;
        logger.enqueue(row);
        conditions.push_back(name);
    };
    for (auto mode : {Mode::None, Mode::Darken, Mode::Blur, Mode::BlurWave}) {
        for (int side : {0, 1, 2}) {
            if (mode == Mode::None && side) continue;
            auto& s = filterObservation.settings;
            s = {};
            s.mode = (side && mode == Mode::Blur) ? Mode::OutsideBlur : mode;
            if (side) {
                s.eyeModes.emplace();
                (*s.eyeModes)[side - 1] = s.mode;
            }
            s.centerX01 = 0.f;
            s.blurStrength01 = 0.5f;
            const auto p = FilterParameters(s.mode);
            assert(p.usesRoi == (mode != Mode::None));
            assert(p.usesBlurRadius == (mode == Mode::Blur));
            assert(p.usesDarkenStrength == (mode == Mode::Darken));
            assert(p.usesEdgeSoftness == (mode == Mode::Darken || mode == Mode::Blur));
            assert(p.usesBlurStrength == (mode == Mode::Blur || mode == Mode::BlurWave));
            const std::string name = std::string(mode == Mode::None ? "none" :
                mode == Mode::Darken ? "highlight" : mode == Mode::Blur ? "blur" : "blur-wave")
                + (side == 1 ? "-left" : side == 2 ? "-right" : "");
            VarjoXR::XRPlane plane;
            plane.setTexture(std::make_shared<VarjoXR::XRTexture>(
                VarjoXR::BackendType::D3D12, 1536, 864, VarjoXR::TextureOwnership::External));
            plane.setPixelShaderHLSL("test");
            BlurWaveAnimation animation;
            for (int step = 0; step < 4; ++step) {
                s.enabled = step == 1 || step == 2;
                const std::optional<glm::vec2> gaze = step == 2 ?
                    std::optional<glm::vec2>({0.9f, 0.5f}) : std::nullopt;
                UpdatePlanePostProcessState(plane, s, 0.f);
                UpdateBlurWaveFrame(plane, animation, gaze, 5.);
                auto row = CaptureFilterState(plane, animation, gaze);
                assert(row.leftActive == (s.enabled && mode != Mode::None && side != 2));
                assert(row.rightActive == (s.enabled && mode != Mode::None && side != 1));
                emit(name, row);
            }
        }
    }

    // During removal the checkbox is already off, but the material still runs.
    auto& s = filterObservation.settings;
    s = {};
    s.mode = Mode::Blur;
    s.blurStrength01 = 0.25f;
    filterObservation.transitionActive = true;
    VarjoXR::XRPlane plane;
    plane.setTexture(std::make_shared<VarjoXR::XRTexture>(
        VarjoXR::BackendType::D3D12, 640, 480, VarjoXR::TextureOwnership::External));
    plane.setPixelShaderHLSL("test");
    auto previous = s;
    previous.enabled = true;
    UpdatePlanePostProcessReveal(plane, previous, 0.5f, 4.f);
    emit("blur", CaptureFilterState(plane, {}, {}));
    plane.setTint({1.f, 1.f, 1.f, 0.f});
    emit("blur", CaptureFilterState(plane, {}, {}));
    logger.stop();

    std::ifstream csv(path, std::ios::binary);
    std::string line;
    std::getline(csv, line);
    assert(line.substr(0, 3) == "\xEF\xBB\xBF");
    const auto columns = Split(line.substr(3));
    assert(columns.size() == 47);
    std::size_t i = 0;
    while (std::getline(csv, line)) {
        const auto values = Split(line);
        assert(values.size() == columns.size());
        std::map<std::string, std::string> row;
        for (std::size_t j = 0; j < columns.size(); ++j) row.emplace(columns[j], values[j]);
        assert(row.size() == columns.size());
        assert(row.at("render_row_index") == std::to_string(i));
        assert(row.at("render_submit_unix_us") == std::to_string(1700000000000000LL + i));
        assert(row.at("left_frame_number") == "42" && row.at("right_frame_number") == "41");
        const auto& name = conditions.at(i);
        assert(row.at("filter_name") == name);
        const bool highlight = name.find("highlight") == 0;
        const bool wave = name.find("blur-wave") == 0;
        assert((row.at("darken_strength") == "0.75") == highlight);
        assert((row.at("blur_radius_px") == "NaN") == (name == "none" || highlight || wave));
        assert((row.at("edge_softness") == "NaN") == (name == "none" || wave));
        assert(row.at("wave_max_sigma_percent") == (wave ? "20" : "NaN"));
        if (i < 40) {
            const bool on = name != "none" && (i % 4 == 1 || i % 4 == 2);
            assert(row.at("apply") == (on ? "1" : "0"));
            assert(row.at("roi_center_x") == (name == "none" ? "NaN" : "0"));
            assert(row.at("effective_roi_center_x") == (on ? "0" : "NaN"));
            if (wave && on) {
                const bool valid = i % 4 == 2;
                assert(row.at("base_blur_sigma_px") == "3");
                assert(row.at("effective_wave_max_sigma_distance_px") == "172.6");
                assert(row.at("wave_sigma_px") == (valid ? "13" : "NaN"));
                assert(row.at("wave_gaze_valid") == (valid ? "1" : "0"));
                if (valid) {
                    assert(std::stod(row.at("wave_speed_deg_s")) >= 5.);
                    assert(std::stod(row.at("wave_ring_3_radius_px")) > 0.);
                } else {
                    assert(row.at("wave_speed_deg_s") == "0");
                    assert(row.at("wave_phase_rad") == "0");
                    assert(row.at("wave_ring_3_radius_px") == "NaN");
                }
            } else {
                assert(row.at("effective_wave_max_sigma_distance_px") == "NaN");
                assert(row.at("wave_sigma_px") == "NaN");
            }
        } else {
            assert(row.at("transition_active") == "1" && row.at("apply") == "0");
            assert(row.at("left_active") == (i == 40 ? "1" : "0"));
            assert(row.at("blur_strength") == "0.25");
            assert(std::abs(std::stod(row.at("effective_blur_strength")) - 0.5) < 1.e-5);
        }
        ++i;
    }
    assert(i == conditions.size());
    csv.close();
    std::filesystem::remove(path);
}
