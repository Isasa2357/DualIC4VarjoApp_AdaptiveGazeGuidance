// Standalone C++17 test. Run with stereo_calibration.json as the first argument.
#include "PreCalibrationDisplayCalibration.hpp"

#include <cassert>
#include <chrono>
#include <fstream>
#include <iterator>
#include <limits>

using namespace DualIC4Varjo;
namespace fs = std::filesystem;

static std::string Read(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

template<class F>
static void ExpectFailure(F action)
{
    try { action(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error("expected operation to fail");
}

int main(int argc, char** argv)
{
    assert(argc == 2);
    const auto dir = fs::temp_directory_path() /
        ("dual_ic4_calibration_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto path = dir / "saved alignment.json";
    ExpectFailure([&] { LoadRecordingCalibration(path, ""); });
    assert(!fs::exists(dir));

    auto doc = LoadStereoCalibrationJson(argv[1]);
    SaveStereoCalibrationJson(path, doc);
    const auto original = Read(path);
    assert(LoadRecordingCalibration(path, "").defaultProfile == doc.defaultProfile);
    for (const auto& entry : doc.profiles) {
        const auto selected = LoadRecordingCalibration(path, entry.first);
        assert(selected.defaultProfile == entry.first);
        const auto size = doc.sourceSize;
        ValidateCalibrationInputGeometry(selected, size.width, size.height);
        ExpectFailure([&] { ValidateCalibrationInputGeometry(selected, size.width + 1, size.height); });
        VarjoXR::XRPlane plane;
        ApplyCalibrationToPlane(plane, selected, selected.defaultProfile);
        for (auto eye : {VarjoXR::Eye::Left, VarjoXR::Eye::Right}) {
            assert(plane.material(eye).processing.enabled);
        }
    }
    ExpectFailure([&] { LoadRecordingCalibration(path, "unknown"); });
    assert(Read(path) == original);

    // An invalid estimate must never replace a previously usable calibration.
    auto invalid = doc;
    invalid.profiles.at(doc.defaultProfile).leftInverse.rows[0] =
        std::numeric_limits<double>::quiet_NaN();
    ExpectFailure([&] { SaveStereoCalibrationJson(path, invalid); });
    assert(Read(path) == original);
    doc.profiles.at(doc.defaultProfile).rightInverse.rows[2] += 1.0;
    SaveStereoCalibrationJson(path, doc);
    assert(Read(path) != original);
    assert(LoadRecordingCalibration(path, "").profile(doc.defaultProfile).rightInverse.rows ==
        doc.profile(doc.defaultProfile).rightInverse.rows);
    std::ofstream(path) << "{broken";
    ExpectFailure([&] { LoadRecordingCalibration(path, ""); });
    fs::remove(path);
    assert(fs::is_empty(dir));
    fs::remove(dir);
}
