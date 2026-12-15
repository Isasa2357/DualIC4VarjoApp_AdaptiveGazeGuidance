#include "CheckerboardStereoCalibration.hpp"
#include "CameraSetup.hpp"
#include "PreCalibrationDisplayCalibration.hpp"
#include "GuiControlBridge.hpp"
#include "GracefulShutdownIntegration.hpp"
#include "ExperimentOutput.hpp"
#include "EyeTrackerLoadServiceHook.hpp"
#include "GazeOnCameraFrameService.hpp"
#include "FilterStateLogger.hpp"
#include "BlurWaveGaze.hpp"
#include "DebugViewPlaneIntegration.hpp"
#include "CalibrationRuntimeBridge.hpp"
#include "ImuLoadServiceHook.hpp"
#include "KeyInputService.hpp"
#include "TimestampLoadService.hpp"
#include "VstLoadServiceHook.hpp"

#define main DualIC4VarjoLegacyMain
#include "ApplicationMainPlaneControl.cpp"
#undef main

namespace DualIC4Varjo::RealtimeApp {
namespace {

struct ParsedArguments {
    std::vector<std::string> appArguments;
    std::filesystem::path calibrationPath;
    std::string profile;
    bool srgbSwapchain = false;
    CheckerboardCalibrationOptions checkerboard;
};

int ParseInt(const std::string& value, const char* option)
{
    try {
        std::size_t consumed = 0;
        const int result = std::stoi(value, &consumed, 10);
        if (consumed != value.size()) throw std::invalid_argument("trailing");
        return result;
    } catch (...) {
        throw std::invalid_argument(
            std::string("invalid integer for ") + option + ": " + value);
    }
}

double ParseDouble(const std::string& value, const char* option)
{
    try {
        std::size_t consumed = 0;
        const double result = std::stod(value, &consumed);
        if (consumed != value.size() || !std::isfinite(result)) {
            throw std::invalid_argument("invalid");
        }
        return result;
    } catch (...) {
        throw std::invalid_argument(
            std::string("invalid number for ") + option + ": " + value);
    }
}

ParsedArguments ParseRealtimeArguments(int argc, char** argv)
{
    ParsedArguments result;
    result.appArguments.reserve(static_cast<std::size_t>(argc));
    if (argc > 0 && argv[0]) result.appArguments.emplace_back(argv[0]);

    auto requireValue = [&](int& index, const std::string& option) {
        if (index + 1 >= argc || !argv[index + 1]) {
            throw std::invalid_argument("missing value for " + option);
        }
        return std::string(argv[++index]);
    };

    for (int index = 1; index < argc; ++index) {
        const std::string option = argv[index] ? argv[index] : "";
        if (option == "--varjo-swapchain") {
            const auto format = requireValue(index, option);
            if (format != "unorm" && format != "srgb") {
                throw std::invalid_argument("--varjo-swapchain must be unorm or srgb");
            }
            result.srgbSwapchain = format == "srgb";
        } else if (option == "--calib") {
            if (!result.calibrationPath.empty()) {
                throw std::invalid_argument("--calib may be specified only once");
            }
            result.calibrationPath = requireValue(index, option);
            if (result.calibrationPath.empty() || result.calibrationPath == "-") {
                throw std::invalid_argument("--calib requires an explicit JSON path");
            }
        } else if (option == "--calib-profile") {
            if (!result.profile.empty()) {
                throw std::invalid_argument("--calib-profile may be specified only once");
            }
            result.profile = requireValue(index, option);
            if (result.profile.empty()) throw std::invalid_argument("empty --calib-profile");
        } else if (option == "--calib-board-cols") {
            result.checkerboard.innerCornersColumns =
                ParseInt(requireValue(index, option), option.c_str());
        } else if (option == "--calib-board-rows") {
            result.checkerboard.innerCornersRows =
                ParseInt(requireValue(index, option), option.c_str());
        } else if (option == "--calib-min-samples") {
            const int value = ParseInt(requireValue(index, option), option.c_str());
            if (value < 3 || value > 30) {
                throw std::invalid_argument("--calib-min-samples must be between 3 and 30");
            }
            result.checkerboard.minimumSamplePairs =
                static_cast<std::size_t>(value);
        } else if (option == "--calib-capture-interval-ms") {
            result.checkerboard.captureIntervalMs =
                ParseInt(requireValue(index, option), option.c_str());
        } else if (option == "--calib-min-motion-px") {
            result.checkerboard.minimumCornerMotionPixels =
                ParseDouble(requireValue(index, option), option.c_str());
        } else {
            result.appArguments.push_back(option);
        }
    }
    return result;
}

std::vector<char*> MutableArguments(std::vector<std::string>& values)
{
    std::vector<char*> result;
    result.reserve(values.size());
    for (auto& value : values) result.push_back(value.data());
    return result;
}

void PrintRealtimeUsage(std::ostream& output)
{
    output
        << "\nCamera setup: --mode camera-setup (no Varjo or --calib). Q or Esc exits.\n"
        << "  --varjo-swapchain unorm|srgb      Varjo output (default unorm)\n"
        << "\nStereo alignment:\n"
        << "  --calib PATH                      Output in calibration, input in record\n"
        << "  --calib-profile NAME              Record only. Default: JSON default_profile\n"
        << "  Calibration: Q saves and exits, R resets, Esc cancels. No experiment recording.\n"
        << "  --calib-board-cols N              Inner corners horizontally (default 9)\n"
        << "  --calib-board-rows N              Inner corners vertically (default 6)\n"
        << "  --calib-min-samples N             Required stereo pairs (default 12)\n"
        << "  --calib-capture-interval-ms N     Auto-capture interval (default 500)\n"
        << "  --calib-min-motion-px N           Required checkerboard motion (default 20)\n";
}

// A startup or shutdown failure must not destroy a still-joinable thread.
struct StopAndJoin {
    std::thread& worker;
    std::atomic<bool>& stop;
    ~StopAndJoin()
    {
        if (worker.joinable()) {
            stop.store(true, std::memory_order_release);
            worker.join();
        }
    }
};

void ReorderOutputWithVarjoLast(
    IC4Ext::D3D12CameraCaptureThread& camera,
    std::uint32_t cameraIndex,
    const std::shared_ptr<IC4Ext::D3D12IndexedFrameQueue>& varjoQueue,
    const std::shared_ptr<IC4Ext::D3D12IndexedFrameQueue>& addedQueue)
{
    camera.removeOutputQueue(cameraIndex, varjoQueue);
    camera.addOutputQueue(cameraIndex, addedQueue);
    camera.addOutputQueue(cameraIndex, varjoQueue);
}

void PrintOneSyncStats(
    const char* name,
    const IC4Ext::D3D12FrameSyncThread& thread,
    const IC4Ext::D3D12SyncedFrameQueue& queue)
{
    const auto sync = thread.stats();
    const auto output = queue.stats();
    std::cout
        << "[SYNC " << name << "] input=" << sync.inputFrames
        << " emitted=" << sync.emittedSets
        << " dropped=" << sync.droppedFrames
        << " pushFailures=" << sync.pushFailures
        << " outputDroppedOldest=" << output.droppedOldest
        << " outputDroppedByPopLatest=" << output.droppedByPopLatest
        << '\n';
}

std::shared_ptr<D3D12CoreLib::D3D12Core> CreateCaptureCore(const AppConfig& config)
{
    D3D12CoreLib::D3D12CoreConfig coreConfig{};
    coreConfig.enableDebugLayer = config.enableD3D12DebugLayer;
    coreConfig.enableInfoQueue = config.enableD3D12DebugLayer;
    coreConfig.enableDred = true;
    coreConfig.createDirectQueue = true;
    coreConfig.createCopyQueue = true;
    return D3D12CoreLib::D3D12Core::CreateShared(coreConfig);
}

IC4Ext::FrameSyncOptions MakeSyncOptions(const AppConfig& config)
{
    IC4Ext::FrameSyncOptions syncOptions;
    syncOptions.policy = IC4Ext::FrameSyncPolicy::TimestampNearest;
    syncOptions.cameraIndices = {0, 1};
    syncOptions.maxTimestampDiffNs = static_cast<std::uint64_t>(
        std::llround(config.syncToleranceMs * 1'000'000.0));
    syncOptions.maxBufferedFramesPerCamera =
        config.syncBufferedFramesPerCamera;
    syncOptions.timestampSource = config.timestampSource;
    return syncOptions;
}

IC4Ext::CameraThreadOptions MakeCameraOptions(const AppConfig& config)
{
    IC4Ext::CameraThreadOptions cameraOptions;
    cameraOptions.readTimeoutMs = config.cameraReadTimeoutMs;
    cameraOptions.copyPerOutputQueue = true;
    cameraOptions.stopOnReadError = false;
    cameraOptions.copiedOutputFrameStride = 1;
    cameraOptions.copiedOutputFrameBurst = 1;
    return cameraOptions;
}

void StartCameraPair(
    const AppConfig& config,
    IC4Ext::D3D12CameraCaptureThread& leftCamera,
    IC4Ext::D3D12CameraCaptureThread& rightCamera)
{
    if (!leftCamera.start()) {
        throw std::runtime_error(
            "left camera failed: " + leftCamera.lastError().message);
    }
    if (config.cameraStartDelayMs > 0) {
        std::this_thread::sleep_for(
            std::chrono::milliseconds(config.cameraStartDelayMs));
    }
    if (!rightCamera.start()) {
        leftCamera.stopAndJoin();
        throw std::runtime_error(
            "right camera failed: " + rightCamera.lastError().message);
    }
}

void RunCameraSetup(const AppConfig& config)
{
    std::cout << "[SETUP] L=" << config.left.selector.serial
              << " R=" << config.right.selector.serial
              << " | Q/Esc: exit | no Varjo or recording\n";
    const auto core = CreateCaptureCore(config);
    const auto backend = IC4Ext::D3D12BackendContext::FromCore(core);
    auto input = std::make_shared<IC4Ext::D3D12IndexedFrameQueue>(
        MakeQueueOptions(config.inputQueueSize));
    auto output = std::make_shared<IC4Ext::D3D12SyncedFrameQueue>(MakeQueueOptions(1));

    // Only one consumer. The cameras stop before the sync registration is retired.
    IC4Ext::D3D12FrameSyncThread sync(input, output, MakeSyncOptions(config));
    if (!sync.start()) {
        throw std::runtime_error("camera sync failed: " + sync.lastError().message);
    }
    const auto options = MakeCameraOptions(config);
    IC4Ext::D3D12CameraCaptureThread leftCamera(
        config.left.selector, MakeCaptureConfig(config, config.left), backend, options);
    IC4Ext::D3D12CameraCaptureThread rightCamera(
        config.right.selector, MakeCaptureConfig(config, config.right), backend, options);
    leftCamera.addOutputQueue(0, input);
    rightCamera.addOutputQueue(1, input);
    StartCameraPair(config, leftCamera, rightCamera);
    try {
        RunCameraSetupPreview(*output, backend, config.initialFrameTimeoutMs,
                              config.maxRuntimeSeconds, GuiControlBridge::ApplicationExitRequestedStorage());
    } catch (...) {
        leftCamera.printStartupStats("left");
        rightCamera.printStartupStats("right");
        PrintOneSyncStats("setup", sync, *output);
        throw;
    }
}

} // namespace
} // namespace DualIC4Varjo::RealtimeApp

int main(int argc, char** argv)
{
    using namespace DualIC4Varjo;
    using namespace DualIC4Varjo::RealtimeApp;

    gStopRequested.store(false, std::memory_order_release);
    SetConsoleCtrlHandler(ConsoleControlHandler, TRUE);

    ParsedArguments parsed;
    AppConfig config;
    std::string argumentError;
    try {
        parsed = ParseRealtimeArguments(argc, argv);
        auto appPointers = MutableArguments(parsed.appArguments);
        if (!ParseArguments(
                static_cast<int>(appPointers.size()),
                appPointers.data(),
                config,
                argumentError)) {
            throw std::invalid_argument(argumentError);
        }
    } catch (const std::exception& exception) {
        std::cerr << "Argument error: " << exception.what() << "\n\n";
        PrintUsage(std::cerr);
        PrintRealtimeUsage(std::cerr);
        return 2;
    }

    if (config.showHelp) {
        PrintUsage(std::cout);
        PrintRealtimeUsage(std::cout);
        return 0;
    }

    // Exit here before calibration I/O, VarjoSession, the renderer and experiment services.
    if (config.mode == RunMode::CameraSetup) {
        try {
            RunCameraSetup(config);
            return 0;
        } catch (const std::exception& exception) {
            std::cerr << "[SETUP] " << exception.what() << '\n';
            return 1;
        }
    }

    const bool calibrating = config.mode == RunMode::Calibration;
    std::optional<StereoCalibrationDocument> savedCalibration;
    try {
        if (parsed.calibrationPath.empty()) {
            throw std::invalid_argument("Specify --calib PATH for the stereo calibration JSON");
        }
        parsed.calibrationPath = std::filesystem::absolute(parsed.calibrationPath);
        if (calibrating) {
            if (!parsed.profile.empty()) {
                throw std::invalid_argument("--calib-profile is only used in record mode");
            }
            if (std::filesystem::is_directory(parsed.calibrationPath)) {
                throw std::invalid_argument("--calib must name a JSON file, not a directory");
            }
            for (const auto& input : {config.left.stateJson, config.right.stateJson}) {
                if (!input.empty() && std::filesystem::exists(input) &&
                    std::filesystem::exists(parsed.calibrationPath) &&
                    std::filesystem::equivalent(input, parsed.calibrationPath)) {
                    throw std::invalid_argument("--calib cannot overwrite camera configuration");
                }
            }
            std::cout << "[MODE] calibration, output=" << parsed.calibrationPath.string()
                      << " (no experiment recording)\n";
        } else {
            savedCalibration = LoadRecordingCalibration(parsed.calibrationPath, parsed.profile);
            std::cout << "[MODE] record, input=" << parsed.calibrationPath.string()
                      << ", profile=" << savedCalibration->defaultProfile << '\n';
        }
    } catch (const std::exception& exception) {
        std::cerr << "[CALIB] " << exception.what() << '\n';
        return 2;
    }

    RenderedFrameMetadataLogger logger;
    FilterStateLogger filterLogger;
    std::shared_ptr<D3D12CoreLib::D3D12Core> core;
    std::shared_ptr<VarjoSession> session;
    std::unique_ptr<ImGuiStereoPreview> pcPreview;

    try {
        core = CreateCaptureCore(config);

        session = std::make_shared<VarjoSession>();
        if (!session->valid() && !session->initialize()) {
            throw std::runtime_error(
                "Varjo session initialization failed: " + session->lastError());
        }

        VarjoXR::Backends::D3D12::D3D12BackendDesc backendDesc{};
        backendDesc.varjoTextureFormat = parsed.srgbSwapchain
            ? varjo_TextureFormat_R8G8B8A8_SRGB : varjo_TextureFormat_R8G8B8A8_UNORM;
        auto displayConfig = CalibrationRuntimeBridge::GetPostProcessRuntimeConfig();
        displayConfig.srgbSwapchain = parsed.srgbSwapchain;
        displayConfig.settings.decodeSrgb = parsed.srgbSwapchain;
        displayConfig.settings.enabled = false; // Apply starts unchecked, including the first frame.
        CalibrationRuntimeBridge::SetPostProcessRuntimeConfig(displayConfig);
        std::cout << "[DISPLAY] Varjo swapchain=R8G8B8A8_"
                  << (parsed.srgbSwapchain ? "SRGB" : "UNORM")
                  << " initial decode_srgb=" << displayConfig.settings.decodeSrgb << '\n';
        auto backend = VarjoXR::Backends::D3D12::CreateBackend(core, backendDesc);
        VarjoXR::XRSpace space({session, std::move(backend)});
        auto& d3dBackend =
            static_cast<VarjoXR::Backends::D3D12::D3D12Backend&>(
                space.backend());
        auto& plane = space.createPlane(
            {config.planeWidthMeters, config.planeWidthMeters});
        auto& debugOverlay = DebugView::CreateOverlay(space);
        plane.setPlacementMode(config.placementMode);
        plane.transform().position = {
            config.planeX,
            config.planeY,
            -config.planeDistanceMeters};

        const auto syncOptions = MakeSyncOptions(config);

        auto varjoInput =
            std::make_shared<IC4Ext::D3D12IndexedFrameQueue>(
                MakeQueueOptions(config.inputQueueSize));
        auto imguiInput =
            std::make_shared<IC4Ext::D3D12IndexedFrameQueue>(
                MakeQueueOptions(config.inputQueueSize));
        auto varjoOutput =
            std::make_shared<IC4Ext::D3D12SyncedFrameQueue>(
                MakeQueueOptions(config.outputQueueSize));
        auto imguiOutput =
            std::make_shared<IC4Ext::D3D12SyncedFrameQueue>(
                MakeQueueOptions(1));

        IC4Ext::D3D12FrameSyncThread varjoSync(
            varjoInput, varjoOutput, syncOptions);
        IC4Ext::D3D12FrameSyncThread imguiSync(
            imguiInput, imguiOutput, syncOptions);
        if (!varjoSync.start()) {
            throw std::runtime_error(
                "Varjo FrameSyncThread failed: " +
                varjoSync.lastError().message);
        }
        if (!imguiSync.start()) {
            varjoSync.stopAndJoin();
            throw std::runtime_error(
                "ImGui FrameSyncThread failed: " +
                imguiSync.lastError().message);
        }

        const auto captureBackend =
            IC4Ext::D3D12BackendContext::FromCore(core);
        const auto cameraOptions = MakeCameraOptions(config);

        IC4Ext::D3D12CameraCaptureThread leftCamera(
            config.left.selector,
            MakeCaptureConfig(config, config.left),
            captureBackend,
            cameraOptions);
        IC4Ext::D3D12CameraCaptureThread rightCamera(
            config.right.selector,
            MakeCaptureConfig(config, config.right),
            captureBackend,
            cameraOptions);

        // ImGui copy first, Varjo original last.
        leftCamera.addOutputQueue(0, imguiInput);
        leftCamera.addOutputQueue(0, varjoInput);
        rightCamera.addOutputQueue(1, imguiInput);
        rightCamera.addOutputQueue(1, varjoInput);

        StartCameraPair(config, leftCamera, rightCamera);

        auto initialSet = varjoOutput->waitPopLatestFor(
            std::chrono::milliseconds(config.initialFrameTimeoutMs));
        if (!initialSet) {
            leftCamera.printStartupStats("left");
            rightCamera.printStartupStats("right");
            PrintOneSyncStats("varjo", varjoSync, *varjoOutput);
            throw std::runtime_error(
                "timed out waiting for initial Varjo synchronized pair");
        }

        ClockMapper clock;
        StereoDisplayTextureRing displayRing(
            core,
            d3dBackend,
            config.displayRingSize);
        auto currentSet = std::make_shared<IC4Ext::D3D12SyncedFrameSet>(
            std::move(*initialSet));
        DisplayedPairMetadata displayedMetadata;
        std::size_t activeSlot = 0;
        std::uint32_t inputWidth = 0;
        std::uint32_t inputHeight = 0;
        bool planeSizeInitialized = false;

        auto applySet = [&](const std::shared_ptr<
                                IC4Ext::D3D12SyncedFrameSet>& owner) {
            const auto* left = FindCamera(*owner, 0);
            const auto* right = FindCamera(*owner, 1);
            if (!left || !right) {
                throw std::runtime_error("incomplete synchronized camera pair");
            }
            const auto upload = displayRing.upload(left->frame, right->frame);
            activeSlot = upload.slotIndex;
            plane.setTexture(VarjoXR::Eye::Left, upload.left);
            plane.setTexture(VarjoXR::Eye::Right, upload.right);

            const int width = std::max(0, left->frame.format.width);
            const int height = std::max(0, left->frame.format.height);
            if (width == 0 || height == 0 ||
                right->frame.format.width != width ||
                right->frame.format.height != height) {
                throw std::runtime_error("invalid stereo camera geometry");
            }
            inputWidth = static_cast<std::uint32_t>(width);
            inputHeight = static_cast<std::uint32_t>(height);
            if (!planeSizeInitialized) {
                const float aspect = static_cast<float>(inputWidth) /
                    static_cast<float>(inputHeight);
                const float planeHeight = config.planeHeightMeters > 0.0f
                    ? config.planeHeightMeters
                    : config.planeWidthMeters / std::max(0.001f, aspect);
                plane.setSize({config.planeWidthMeters, planeHeight});
                planeSizeInitialized = true;
            }
            displayedMetadata = BuildPairMetadata(
                *owner,
                left->frame,
                right->frame,
                config.timestampSource,
                clock);
        };
        applySet(currentSet);

        // The first synchronized pair supplies the actual input geometry.
        // Resolve correction once before the first render or any experiment IO.
        ActiveCalibrationInfo renderCalibrationInfo;
        ExperimentOutputLayout outputLayout;
        if (savedCalibration) {
            const auto& document = *savedCalibration;
            ValidateCalibrationInputGeometry(document, inputWidth, inputHeight);
            ApplyCalibrationToPlane(plane, document, document.defaultProfile, displayConfig.settings);
            UpdatePlaneAspectFromCalibration(plane, document);
            renderCalibrationInfo = {"json", document.defaultProfile, 1};

            outputLayout = ReserveExperimentOutputLayout(
                config.outputBaseDirectory, config.projectName, config.metadataCsv);
            config.metadataCsv = outputLayout.renderedFramesCsv;
            std::cout << "[OUTPUT] directory: " << outputLayout.directory.string() << '\n';
        }

        // The third shared output has exactly one consumer for this process.
        auto modeInput = std::make_shared<IC4Ext::D3D12IndexedFrameQueue>(
            MakeQueueOptions(config.inputQueueSize));
        auto modeOutput = std::make_shared<IC4Ext::D3D12SyncedFrameQueue>(
            MakeQueueOptions(calibrating ? 4 : 1));
        ReorderOutputWithVarjoLast(leftCamera, 0, varjoInput, modeInput);
        ReorderOutputWithVarjoLast(rightCamera, 1, varjoInput, modeInput);
        IC4Ext::D3D12FrameSyncThread modeSync(modeInput, modeOutput, syncOptions);
        if (!modeSync.start()) {
            throw std::runtime_error("shared output registration failed: " +
                modeSync.lastError().message);
        }
        std::cout << "[LIFECYCLE] outputs: Varjo + ImGui + "
                  << (calibrating ? "checkerboard" : "raw recording") << '\n';

        ImGuiStereoPreviewConfig previewConfig;
        previewConfig.mapping.sourceSize = glm::vec2(inputWidth, inputHeight);
        previewConfig.mapping.outputSize = previewConfig.mapping.sourceSize;
        if (savedCalibration) {
            const auto& doc = *savedCalibration;
            const auto& profile = doc.profile(doc.defaultProfile);
            previewConfig.mapping.outputSize = glm::vec2(
                doc.rectifiedOutputSize.width, doc.rectifiedOutputSize.height);
            previewConfig.mapping.left = profile.leftInverse;
            previewConfig.mapping.right = profile.rightInverse;
        }
        previewConfig.windowWidth = config.pcPreviewWidth;
        previewConfig.windowHeight = config.pcPreviewHeight;
        previewConfig.vsync = config.pcPreviewVsync;
        previewConfig.windowTitle = calibrating
            ? "Dual IC4 - Calibration (Q: save, R: reset, Esc: cancel)"
            : "Dual IC4 - Recording";
        pcPreview = std::make_unique<ImGuiStereoPreview>(
            core,
            imguiOutput,
            previewConfig);
        if (!pcPreview->start()) {
            throw std::runtime_error(
                "PC ImGui preview failed: " + pcPreview->lastError());
        }

        std::atomic<bool> loggingEnabled{false};
        std::atomic<bool> renderRunning{true};
        std::exception_ptr renderException;
        std::uint64_t renderRowIndex = 0;
        const auto renderStart = std::chrono::steady_clock::now();

        const bool monocularFilter =
            CalibrationRuntimeBridge::GetPostProcessRuntimeConfig().settings.isMonocular();
        BlurWaveGaze blurWaveGaze;
        std::thread renderThread([&]() noexcept {
            BlurWaveAnimation blurWaveAnimation;
            auto previousRenderTime = renderStart;
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
            std::cout << "[THREAD] Varjo render thread id="
                      << GetCurrentThreadId() << '\n';
            ArrowKeyEdgeTracker planeKeys;
            try {
                while (!gStopRequested.load(std::memory_order_acquire)) {
                    bool frameBegun = false;
                    try {
                        space.beginFrame();
                        frameBegun = true;
                        bool newFrameFromQueue = false;
                        if (auto latest = varjoOutput->tryPopLatest()) {
                            currentSet = std::make_shared<
                                IC4Ext::D3D12SyncedFrameSet>(
                                    std::move(*latest));
                            applySet(currentSet);
                            newFrameFromQueue = true;
                        }

                        PlaneKeyboardUpdate planeUpdate;
                        if (loggingEnabled.load(std::memory_order_acquire)) {
                            planeUpdate = UpdatePlaneFromKeyboard(plane, planeKeys);
                        }

                        const auto frameSnapshotTime =
                            std::chrono::steady_clock::now();
                        space.frameContext().timeSeconds =
                            std::chrono::duration<double>(
                                frameSnapshotTime - renderStart).count();
                        space.frameContext().frameNumber =
                            static_cast<std::int64_t>(renderRowIndex + 1u);

                        if (monocularFilter) {
                            const auto filter = CalibrationRuntimeBridge::GetPostProcessRuntimeConfig();
                            filterObservation.settings = filter.settings;
                            UpdatePlanePostProcessState(plane, filter.settings, 0.f);
                        }
                        std::optional<glm::vec2> gazeUv;
                        if (PlaneUsesBlurWave(plane)) {
                            gazeUv = blurWaveGaze.planeUv(plane, d3dBackend.frameInfoSnapshot());
                            space.frameContext().gazeUv = gazeUv.value_or(glm::vec2(-1.f));
                        }
                        UpdateBlurWaveFrame(plane, blurWaveAnimation, gazeUv,
                            std::chrono::duration<double>(frameSnapshotTime - previousRenderTime).count());
                        previousRenderTime = frameSnapshotTime;
                        // The coordinated render() hook changes the material for
                        // the next frame. Snapshot before it, publish after submit.
                        filterObservation.debugViewVisible = DebugView::SyncOverlay(
                            plane, debugOverlay, filterObservation.settings,
                            GuiControlBridge::PostProcessDebugViewVisible());
                        auto filterRow = CaptureFilterState(plane, blurWaveAnimation, gazeUv);
                        space.render();
                        frameBegun = false;
                        space.endFrame();
                        displayRing.markRendered(activeSlot);

                        if (loggingEnabled.load(std::memory_order_acquire)) {
                            const auto snapshot = d3dBackend.frameInfoSnapshot();
                            const auto planeSize = plane.size();
                            const auto& planePosition = plane.transform().position;
                            GazeCameraPlaneSnapshot gazePlane{};
                            gazePlane.x = planePosition.x;
                            gazePlane.y = planePosition.y;
                            gazePlane.z = planePosition.z;
                            gazePlane.width = planeSize.x;
                            gazePlane.height = planeSize.y;
                            gazePlane.leftFrameWidth = inputWidth;
                            gazePlane.leftFrameHeight = inputHeight;
                            gazePlane.rightFrameWidth = inputWidth;
                            gazePlane.rightFrameHeight = inputHeight;
                            gazePlane.placementMode = config.placementMode;
                            ImuLoadServiceHook::submit(snapshot, session->shared());
                            EyeTrackerLoadServiceHook::submit(snapshot, session->shared());
                            GazeOnCameraFrameHook::submitFrameInfo(
                                snapshot,
                                gazePlane,
                                session->shared());
                            VstLoadServiceHook::ensureStarted(session->shared());

                            RenderedFrameMetadataRow row;
                            row.renderRowIndex = renderRowIndex++;
                            row.renderSubmitUnixUs =
                                clock.unixMicroseconds(frameSnapshotTime);
                            row.renderSubmitLocalIso8601 =
                                clock.localIso8601(row.renderSubmitUnixUs);
                            row.newFrameFromQueue = newFrameFromQueue;
                            row.submitOk = true;
                            row.calibrationSource = renderCalibrationInfo.source;
                            row.calibrationProfile = renderCalibrationInfo.profile;
                            row.calibrationRevision = renderCalibrationInfo.revision;
                            row.planeMoved = planeUpdate.moved;
                            row.planeResized = planeUpdate.resized;
                            row.planePlacementMode =
                                PlacementModeName(config.placementMode);
                            row.planeX = planePosition.x;
                            row.planeY = planePosition.y;
                            row.planeZ = planePosition.z;
                            row.planeWidth = planeSize.x;
                            row.planeHeight = planeSize.y;
                            row.syncGroupId = displayedMetadata.syncGroupId;
                            row.syncEmittedUnixUs =
                                clock.unixMicroseconds(
                                    displayedMetadata.emittedTime);
                            row.syncTimestampSource =
                                TimestampSourceName(config.timestampSource);
                            row.syncTimestampDiffNs =
                                displayedMetadata.syncTimestampDiffNs;
                            row.hostReceivedDiffUs =
                                displayedMetadata.hostReceivedDiffUs;
                            row.left = displayedMetadata.left;
                            row.right = displayedMetadata.right;
                            row.displaySlotIndex = activeSlot;
                            row.syncStats = varjoSync.stats();
                            row.syncedQueueStats = varjoOutput->stats();
                            row.leftCameraStats = leftCamera.stats();
                            row.rightCameraStats = rightCamera.stats();
                            filterRow.renderRowIndex = row.renderRowIndex;
                            filterRow.renderSubmitUnixUs = row.renderSubmitUnixUs;
                            filterRow.syncGroupId = row.syncGroupId;
                            filterRow.leftFrameNumber = row.left.frameNumber;
                            filterRow.rightFrameNumber = row.right.frameNumber;
                            if (!logger.enqueue(std::move(row))) {
                                throw std::runtime_error(
                                    "metadata logger failed: " + logger.lastError());
                            }
                            filterLogger.enqueue(filterRow);
                        }
                    } catch (...) {
                        if (frameBegun) {
                            try { space.endFrame(); } catch (...) {}
                        }
                        throw;
                    }
                }
            } catch (...) {
                renderException = std::current_exception();
                if (calibrating) GuiControlBridge::RequestApplicationExit();
                gStopRequested.store(true, std::memory_order_release);
            }
            renderRunning.store(false, std::memory_order_release);
        });

        StopAndJoin renderGuard{renderThread, gStopRequested};

        auto stopPreviewAndCapture = [&] {
            pcPreview->stopAndJoin();
            displayRing.waitIdle();
            leftCamera.stopAndJoin();
            rightCamera.stopAndJoin();
            modeInput->close();
            modeOutput->close();
            modeSync.stopAndJoin();
            varjoInput->close();
            imguiInput->close();
            varjoOutput->close();
            imguiOutput->close();
            varjoSync.stopAndJoin();
            imguiSync.stopAndJoin();
        };

        if (calibrating) {
            const auto result = GracefulShutdownIntegration::RunCalibration(
                *modeOutput, captureBackend, parsed.checkerboard);
            // Programmatic preview shutdown also publishes a GUI exit request.
            // Sample user cancellation before closing the preview ourselves.
            const bool cancelled = result.aborted || GuiControlBridge::ApplicationExitRequested();
            gStopRequested.store(true, std::memory_order_release);
            renderThread.join();
            logger.stop(); // also releases the coordinated Plane/VST mask
            stopPreviewAndCapture();
            if (renderException) std::rethrow_exception(renderException);
            pcPreview->rethrowWorkerExceptionIfAny();
            if (cancelled) {
                std::cout << "[CALIB] cancelled, existing JSON left unchanged\n";
                return 3;
            }
            if (!result.ok) {
                throw std::runtime_error("checkerboard calibration failed: " + result.error);
            }
            SaveStereoCalibrationJson(parsed.calibrationPath, result.document);
            std::cout << "[CALIB] saved " << result.capturedSamplePairs
                      << " samples, avg vertical error " << result.averageEpipolarErrorPixels
                      << " px: " << parsed.calibrationPath.string() << '\n';
            return 0;
        }

        // Only recording reaches the logger and experiment services.
        ImuLoadServiceHook::configure(argc, argv);
        VstLoadServiceHook::configure(argc, argv);
        EyeTrackerLoadServiceHook::configure(argc, argv);
        const auto gazeCameraPath = outputLayout.directory /
            (outputLayout.resolvedProjectName + "_gaze_on_camera_frame.csv");
        if (!GazeOnCameraFrameHook::configure(
                gazeCameraPath,
                &savedCalibration.value())) {
            throw std::runtime_error(
                "gaze-on-camera-frame service failed: " +
                GazeOnCameraFrameHook::lastError());
        }

        KeyInputService keyInputService(
            outputLayout.directory /
            (outputLayout.resolvedProjectName + "_key_input.csv"));
        if (!keyInputService.start()) {
            throw std::runtime_error(
                "key input service failed: " + keyInputService.lastError());
        }

        TimestampLoadService timestampService(argc, argv);
        if (!timestampService.start()) {
            throw std::runtime_error(
                "timestamp service failed: " + timestampService.lastError());
        }

        if (!logger.start(config.metadataCsv)) {
            throw std::runtime_error(logger.lastError());
        }

        filterLogger.start(outputLayout.directory /
            (outputLayout.resolvedProjectName + "_filter_state.csv"));

        std::atomic<bool> gazeBridgeStop{false};
        std::thread gazeBridge([&]() {
            while (!gazeBridgeStop.load(std::memory_order_acquire)) {
                auto data = EyeTrackerLoadServiceHook::requestData();
                if (!data.empty()) {
                    blurWaveGaze.publish(data.back().gaze);
                    GazeOnCameraFrameHook::submitGazeData(std::move(data));
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            auto remaining = EyeTrackerLoadServiceHook::requestData();
            if (!remaining.empty()) {
                GazeOnCameraFrameHook::submitGazeData(std::move(remaining));
            }
        });

        StopAndJoin gazeGuard{gazeBridge, gazeBridgeStop};
        loggingEnabled.store(true, std::memory_order_release);
        std::cout
            << "[RUN] CSV and raw stereo recording started\n";
        const auto runtimeStart = std::chrono::steady_clock::now();

        while (renderRunning.load(std::memory_order_acquire) &&
               !gStopRequested.load(std::memory_order_acquire)) {
            if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0) {
                gStopRequested.store(true, std::memory_order_release);
                break;
            }
            pcPreview->rethrowWorkerExceptionIfAny();
            if (config.maxRuntimeSeconds > 0.0) {
                const double elapsed = std::chrono::duration<double>(
                    std::chrono::steady_clock::now() - runtimeStart).count();
                if (elapsed >= config.maxRuntimeSeconds) {
                    gStopRequested.store(true, std::memory_order_release);
                    break;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        loggingEnabled.store(false, std::memory_order_release);
        gStopRequested.store(true, std::memory_order_release);
        if (renderThread.joinable()) renderThread.join();
        gazeBridgeStop.store(true, std::memory_order_release);
        if (gazeBridge.joinable()) gazeBridge.join();

        EyeTrackerLoadServiceHook::stop();
        GazeOnCameraFrameHook::stop();
        VstLoadServiceHook::stop();
        ImuLoadServiceHook::stop();
        timestampService.stop();
        keyInputService.stop();
        logger.stop();
        filterLogger.stop();

        stopPreviewAndCapture();

        PrintOneSyncStats("varjo", varjoSync, *varjoOutput);
        PrintOneSyncStats("imgui", imguiSync, *imguiOutput);
        PrintOneSyncStats("record", modeSync, *modeOutput);

        if (renderException) std::rethrow_exception(renderException);

        std::cout
            << "[TIMESTAMP] samples=" << timestampService.sampleCount()
            << " failed=" << timestampService.failedSampleCount()
            << " CSV=" << timestampService.outputPath().string() << '\n'
            << "[IMU] received=" << ImuLoadServiceHook::receivedCount()
            << " processed=" << ImuLoadServiceHook::processedCount()
            << " written=" << ImuLoadServiceHook::writtenCount()
            << " dropped=" << ImuLoadServiceHook::droppedCount()
            << " CSV=" << ImuLoadServiceHook::outputPath().string() << '\n'
            << "[VST] leftReceived=" << VstLoadServiceHook::leftReceivedCount()
            << " rightReceived=" << VstLoadServiceHook::rightReceivedCount()
            << " leftProcessed=" << VstLoadServiceHook::leftProcessedCount()
            << " rightProcessed=" << VstLoadServiceHook::rightProcessedCount()
            << " dropped=" << VstLoadServiceHook::droppedCount()
            << " writeFailures=" << VstLoadServiceHook::writeFailureCount()
            << '\n'
            << "[EYETRACKER] received="
            << EyeTrackerLoadServiceHook::receivedSampleCount()
            << " written=" << EyeTrackerLoadServiceHook::writtenSampleCount()
            << " dropped=" << EyeTrackerLoadServiceHook::droppedSampleCount()
            << '\n'
            << "[GAZE_CAMERA] received="
            << GazeOnCameraFrameHook::receivedGazeCount()
            << " written=" << GazeOnCameraFrameHook::writtenRowCount()
            << " dropped=" << GazeOnCameraFrameHook::droppedGazeCount()
            << '\n'
            << "[KEYINPUT] events=" << keyInputService.eventCount()
            << " CSV=" << keyInputService.outputPath().string() << '\n';

        std::cout << "Stopped cleanly.\n";
        return 0;
    } catch (const std::exception& exception) {
        gStopRequested.store(true, std::memory_order_release);
        if (pcPreview) pcPreview->stopAndJoin();
        logger.stop();
        if (core) {
            try { core->WaitIdle(); } catch (...) {}
        }
        std::cerr << "Fatal error: " << exception.what() << '\n';
        return 1;
    }
}
