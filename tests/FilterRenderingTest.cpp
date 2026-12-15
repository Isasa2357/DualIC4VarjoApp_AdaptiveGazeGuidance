// Exercise the actual Plane setup without cameras or a headset.
#include "StereoCalibrationSupport.hpp"

#include "FilterObservation.hpp"
#include "DebugViewPlaneIntegration.hpp"

#include <cmath>
#include <cstring>
#include <iostream>
#include <memory>
#include <stdexcept>

#ifdef _WIN32
#include <d3dcompiler.h>
#include <wrl/client.h>
#endif

namespace {
using namespace DualIC4Varjo;
using Mode = StereoPostProcessMode;
using Eye = VarjoXR::Eye;

void Check(bool ok, const char* message)
{
    if (!ok) throw std::runtime_error(message);
}

template<class T>
T ReadConstant(const VarjoXR::XRMaterial& material, std::size_t offset)
{
    const auto& bytes = material.processing.userConstants.data;
    Check(bytes.size() == 352 && offset + sizeof(T) <= bytes.size(), "Unexpected b0 layout");
    T result{};
    std::memcpy(&result, bytes.data() + offset, sizeof(T));
    return result;
}

void CheckShader(const VarjoXR::TextureProcessingDesc& processing)
{
    Check(!processing.hlsl.empty() && processing.userConstants.registerIndex == 0 &&
        processing.frameConstants.enabled && processing.frameConstants.registerIndex == 1,
        "Missing shader or constant buffer binding");
#ifdef _WIN32
    Microsoft::WRL::ComPtr<ID3DBlob> code, errors;
    const auto hr = D3DCompile(processing.hlsl.data(), processing.hlsl.size(),
        processing.sourceName.c_str(), nullptr, nullptr, processing.entryPoint.c_str(),
        processing.target.c_str(), D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &errors);
    if (errors) std::cerr << static_cast<const char*>(errors->GetBufferPointer());
    Check(SUCCEEDED(hr), "D3DCompile failed");
#endif
}

void CheckMaxSigmaDistance()
{
    VarjoXR::XRPlane plane;
    plane.setTexture(std::make_shared<VarjoXR::XRTexture>(
        VarjoXR::BackendType::D3D12, 2049, 1025, VarjoXR::TextureOwnership::External));
    StereoPostProcessSettings s;
    s.mode = Mode::BlurWave;
    s.enabled = true;
    s.centerX01 = 0.25f;
    s.radiusShortAxis01 = s.radiusXShortAxis01 = s.radiusYShortAxis01 = 128.f / 1025.f;
    BlurWaveAnimation animation;
    auto sample = [&](float x) {
        UpdatePlanePostProcessState(plane, s, 0.f);
        UpdateBlurWaveFrame(plane, animation, glm::vec2(x, 0.5f), 0.);
        return filterObservation;
    };
    const auto initial = sample(0.375f);
    Check(!s.waveMaxSigmaAtCorner && s.waveMaxSigmaPercent == 20.f &&
        std::abs(initial.maxSigmaDistancePx - 204.8) < 1.e-6 && initial.sigmaPx == 13.,
        "Expected the 20 percent default");
    Check(sample(0.34f).sigmaPx < 13., "Wave saturated too soon");
    s.waveMaxSigmaAtCorner = true;
    const auto original = sample(0.375f); // 256 pixels right of the ROI center.
    s.waveMaxSigmaAtCorner = false;
    s.waveMaxSigmaPercent = 50.f;
    const auto middle = sample(0.375f);
    Check(middle.maxSigmaDistancePx == 512. && original.sigmaPx < middle.sigmaPx &&
        middle.sigmaPx < 13., "Wrong short-side distance or intermediate sigma");
    Check(sample(0.5f).sigmaPx == 13., "Sigma did not reach the target at 50 percent");
    s.waveMaxSigmaPercent = 25.f;
    const auto peak = sample(0.375f);
    Check(peak.maxSigmaDistancePx == 256. && peak.sigmaPx == 13., "Slider did not move the peak");
    Check(peak.speedDegS == original.speedDegS && peak.ringRadiiPx == original.ringRadiiPx,
        "Changing sigma distance changed wave motion");
    Check(sample(0.75f).sigmaPx == 13., "Sigma must stay saturated beyond the target");
    s.waveMaxSigmaPercent = 10.f;
    Check(sample(0.3125f).sigmaPx == 0. && sample(0.313f).sigmaPx == 13.,
        "A target inside the ROI must preserve the clear area and saturate just outside");
    UpdateBlurWaveFrame(plane, animation, glm::vec2(0.75f, 0.5f), 0.01);
    const auto start = animation.phaseRadians;
    Check(start[0] > 0. && start[0] == start[1], "Both eyes must move together");
    for (auto gaze : {std::optional<glm::vec2>{}, std::optional<glm::vec2>{{0.25f, 0.5f}}}) {
        UpdateBlurWaveFrame(plane, animation, gaze, 1.);
        for (auto eye : {Eye::Left, Eye::Right}) {
            const auto& mat = plane.material(eye);
            Check(ReadConstant<float>(mat, 92) == 0.f && ReadConstant<float>(mat, 96) > 0.99f &&
                animation.phaseRadians[VarjoXR::EyeIndex(eye)] == 0., "Expected only base blur");
        }
        UpdateBlurWaveFrame(plane, animation, glm::vec2(0.75f, 0.5f), 0.01);
        Check(animation.phaseRadians == start, "Wave did not restart from zero");
    }
    s.waveMaxSigmaAtCorner = true;
    Check(sample(0.375f).sigmaPx == original.sigmaPx, "Corner mode did not restore the original curve");
}

void CheckDebugView()
{
    struct TestSpace {
        VarjoXR::XRPlane plane;
        VarjoXR::XRPlane& createPlane(glm::vec2 size) { plane.setSize(size); return plane; }
    } space;
    auto& overlay = DebugView::CreateOverlay(space);
#ifdef _WIN32
    const std::string shader = std::string(
        "cbuffer PlaneConstants : register(b0) { float4x4 world, view, projection; "
        "float4 tint, params0, params1, frameParams; };\n") + DebugView::kPixelShader;
    Microsoft::WRL::ComPtr<ID3DBlob> code, errors;
    const auto hr = D3DCompile(shader.data(), shader.size(), "DebugView.hlsl", nullptr, nullptr,
        "main", "ps_5_1", D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &errors);
    if (errors) std::cerr << static_cast<const char*>(errors->GetBufferPointer());
    Check(SUCCEEDED(hr), "Debug view shader compilation failed");
#endif
    VarjoXR::XRPlane video({1.f, 0.5f});
    video.setPlacementMode(VarjoXR::PlacementMode::HeadRelative);
    video.transform().position = {0.1f, -0.2f, -1.7f};
    video.setTexture(std::make_shared<VarjoXR::XRTexture>(
        VarjoXR::BackendType::D3D12, 1536, 864, VarjoXR::TextureOwnership::External));
    for (auto eye : {Eye::Left, Eye::Right}) video.material(eye).processing.outputSize = {901, 501};
    StereoPostProcessSettings s;
    // Use the shared startup ROI without overriding either radius.
    for (auto mode : {Mode::Darken, Mode::Blur, Mode::OutsideBlur, Mode::BlurWave}) {
        for (auto selected : {Eye::Left, Eye::Right}) {
            s.mode = mode;
            s.eyeModes.emplace();
            (*s.eyeModes)[VarjoXR::EyeIndex(selected)] = mode;
            for (bool apply : {false, true}) {
                s.enabled = apply;
                Check(DebugView::SyncOverlay(video, overlay, s, true), "Debug view not visible");
                Check(overlay.placementMode() == video.placementMode() && overlay.size() == video.size()
                    && overlay.transform().position == video.transform().position, "Overlay not aligned");
                for (auto eye : {Eye::Left, Eye::Right}) {
                    const auto& m = overlay.material(eye);
                    Check(m.tint.a > 0.f && !m.planePixelShaderHlsl.empty(), "Missing guide on one eye");
                    Check(m.params1.x == 901.f && m.params1.y == 501.f, "Wrong output size");
                    Check(m.params0.x == 450.f && m.params0.y == 250.f, "Wrong initial ROI center");
                    Check(std::abs(m.params0.z - 50.1f) < 1.e-4f && std::abs(m.params0.w - 50.1f) < 1.e-4f,
                          "Expected a circular ROI with a 10 percent short-side radius");
                    Check(m.params1.z == (mode == Mode::BlurWave ? 100.f : 0.f), "Wrong peak guide");
                }
            }
        }
    }
    s.centerX01 = 0.25f;
    s.radiusYShortAxis01 = 0.15f;
    Check(DebugView::SyncOverlay(video, overlay, s, true) &&
        std::abs(overlay.material(Eye::Right).params0.w - 75.15f) < 1.e-4f &&
        overlay.material(Eye::Right).params0.x == 225.f, "Custom ROI not applied");
    s.waveMaxSigmaPercent = 30.f;
    Check(DebugView::SyncOverlay(video, overlay, s, true) &&
        overlay.material(Eye::Left).params1.z == 150.f, "Distance slider did not move guide");
    Check(!DebugView::SyncOverlay(video, overlay, s, false) &&
        overlay.material(Eye::Left).tint.a == 0.f && overlay.material(Eye::Right).tint.a == 0.f,
        "Stale overlay");
    DebugView::PreviewMapping mapping;
    mapping.outputSize = mapping.sourceSize = {1000.f, 500.f};
    mapping.right.rows[2] = 20.;
    const auto left = mapping.sourceUv(Eye::Left, {249.5f, 249.5f});
    const auto right = mapping.sourceUv(Eye::Right, {249.5f, 249.5f});
    Check(left && right && left->x == .25f && right->x == .27f, "Wrong preview calibration");
    mapping.right.rows[8] = 0.;
    Check(!mapping.sourceUv(Eye::Right, {0.f, 0.f}), "Invalid projective mapping");
}

void CheckVarjoDisplay(const StereoCalibrationDocument& doc)
{
    VarjoXR::XRPlane plane;
    auto source = std::make_shared<VarjoXR::XRTexture>(
        VarjoXR::BackendType::D3D12, 1536, 864, VarjoXR::TextureOwnership::External);
    plane.setTexture(source);
    StereoPostProcessSettings s;
    UpdatePlanePostProcessState(plane, s, 0.f);
    Check(!plane.material(Eye::Left).processing.enabled, "Expected original raw bypass");
    auto& c = s.displayCorrection;
    using Method = DisplayMethod;
    c.enabled = true;
    for (auto method : {Method::Exposure, Method::Gamma, Method::Highlights,
                        Method::Contrast, Method::WhiteLevel, Method::Combined}) {
        c.method = method;
        UpdatePlanePostProcessState(plane, s, 0.f);
        const auto& mat = plane.material(Eye::Right);
        auto uses = [&](Method m) { return method == Method::Combined || method == m; };
        Check(ReadConstant<float>(mat, 320) == (uses(Method::Exposure) ? std::exp2(c.exposureEv) : 1.f)
              && ReadConstant<float>(mat, 324) == (uses(Method::Gamma) ? c.gammaExponent : 1.f)
              && ReadConstant<float>(mat, 328) == (uses(Method::Contrast) ? c.contrast : 1.f)
              && ReadConstant<float>(mat, 332) == (uses(Method::WhiteLevel) ? c.whiteLevel : 1.f),
              "Display method leaked a different adjustment");
        Check((ReadConstant<float>(mat, 340) > 0.f) == uses(Method::Highlights),
              "Wrong highlight compression");
    }
    c.method = Method::Highlights;
    c.threshold = 1.f;
    UpdatePlanePostProcessState(plane, s, 0.f);
    Check(!plane.material(Eye::Left).processing.enabled, "Neutral knee should bypass");
    c.threshold = 0.8f;
    for (bool calibrated : {false, true}) {
        if (calibrated) ApplyCalibrationToPlane(plane, doc, "test", s);
        for (auto mode : {Mode::None, Mode::Darken, Mode::Blur, Mode::OutsideBlur, Mode::BlurWave}) {
            s.mode = mode;
            s.eyeModes.emplace();
            (*s.eyeModes)[0] = mode;
            for (bool apply : {false, true}) {
                s.enabled = apply;
                for (bool correct : {true, false, true}) {
                    s.displayCorrection.enabled = correct;
                    UpdatePlanePostProcessReveal(plane, s, 0.25f, 4.f);
                    for (auto eye : {Eye::Left, Eye::Right}) {
                        const auto& m = plane.material(eye);
                        const auto selected = apply && eye == Eye::Left ? mode : Mode::None;
                        Check(m.texture == source, "Replaced shared camera source");
                        Check(m.processing.enabled == (correct || calibrated || selected != Mode::None),
                              "Wrong display processing bypass");
                        Check(ReadConstant<std::uint32_t>(m, 344) == (correct ? 1u : 0u),
                              "Display correction must follow both eyes independently of Apply");
                        Check(ReadConstant<std::uint32_t>(m, 304) == static_cast<std::uint32_t>(selected),
                              "Display switch changed gaze mode");
                    }
                }
            }
        }
    }
}

void Run()
{
    StereoCalibrationDocument doc;
    doc.format = "vdca.stereo_rectification";
    doc.version = 1;
    doc.defaultProfile = "test";
    doc.sourceSize = doc.calibrationInputSize = {1536, 864};
    doc.rectifiedOutputSize = {901, 507};
    doc.resizeMode = "none";
    doc.rightOrder = "same";
    doc.samplingFilter = "linear";
    doc.borderMode = "constant";
    auto& profile = doc.profiles["test"];
    profile.leftInverse.rows[2] = -2.;
    profile.rightInverse.rows[2] = 3.;
    CheckVarjoDisplay(doc);

    VarjoXR::XRPlane plane;
    auto source = std::make_shared<VarjoXR::XRTexture>(
        VarjoXR::BackendType::D3D12, 1536, 864, VarjoXR::TextureOwnership::External);
    plane.setTexture(source);
    BlurWaveAnimation animation;
    std::string shader;
    for (bool calibrated : {false, true}) {
        if (calibrated) ApplyCalibrationToPlane(plane, doc, "test");
        for (auto mode : {Mode::None, Mode::Darken, Mode::Blur, Mode::OutsideBlur, Mode::BlurWave}) {
            for (int side : {0, 1, 2}) {
                StereoPostProcessSettings s;
                s.mode = mode;
                if (side) {
                    s.eyeModes.emplace();
                    (*s.eyeModes)[side - 1] = mode;
                }
                s.centerX01 = 0.25f;
                s.blurRadiusPixels = 12.5f;
                s.blurStrength01 = 0.75f;
                for (bool apply : {false, true, true, false}) {
                    s.enabled = apply;
                    UpdatePlanePostProcessState(plane, s, 0.f);
                    UpdateBlurWaveFrame(plane, animation, glm::vec2(0.8f, 0.7f), 5.);
                    for (auto eye : {Eye::Left, Eye::Right}) {
                        const auto& mat = plane.material(eye);
                        const auto& pass = mat.processing;
                        const auto selected = apply ? s.modeForEye(eye) : Mode::None;
                        const bool wave = selected == Mode::BlurWave;
                        Check(pass.enabled == (calibrated || selected != Mode::None), "Wrong bypass");
                        Check(animation.active[VarjoXR::EyeIndex(eye)] == wave, "Wrong wave eye");
                        if (pass.hlsl.empty()) {
                            Check(!pass.enabled, "Missing processing shader");
                            continue;
                        }
                        if (shader.empty()) {
                            CheckShader(pass);
                            shader = pass.hlsl;
                        }
                        Check(pass.hlsl == shader && pass.timing == VarjoXR::ProcessingTiming::BeforeRenderEachFrame,
                            "Shader changed during a parameter update");
                        Check(mat.planePixelShaderHlsl.find("xrTexture.Sample(xrSampler, uv) * tint") != std::string::npos &&
                              mat.planePixelShaderHlsl.find("params") == std::string::npos, "Plane must only present the result");
                        Check(ReadConstant<std::uint32_t>(mat, 304) == static_cast<std::uint32_t>(selected), "Wrong mode");
                        Check(ReadConstant<std::uint32_t>(mat, 308) == (calibrated ? 0u : 1u), "Wrong input geometry");
                        Check(ReadConstant<float>(mat, 272) == s.centerX01 && ReadConstant<float>(mat, 296) == 12.5f &&
                              ReadConstant<float>(mat, 300) == 0.75f, "Incorrect ROI or blur parameters");
                        Check((ReadConstant<float>(mat, 96) > 0.f) == wave, "Stale wave strength");
                        if (calibrated) {
                            Check(ReadConstant<float>(mat, 8) == (eye == Eye::Left ? -2.f : 3.f), "Lost homography");
                        }
                        if (wave) {
                            Check(ReadConstant<float>(mat, 64) == 0.25f * (calibrated ? 900.f : 1535.f),
                                  "Wave center must use output dimensions");
                        }
                    }
                }
            }
        }
    }
    StereoPostProcessSettings s;
    s.mode = Mode::Blur;
    s.enabled = true;
    UpdatePlanePostProcessReveal(plane, s, 0.25f, 4.f);
    Check(ReadConstant<float>(plane.material(Eye::Right), 300) == 0.75f, "Reveal was not uploaded");
}
} // namespace

int main()
{
    try {
        Run();
        CheckMaxSigmaDistance();
        CheckDebugView();
        std::cout << "Filter rendering checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
