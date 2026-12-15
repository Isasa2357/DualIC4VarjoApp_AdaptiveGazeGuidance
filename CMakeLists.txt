cmake_minimum_required(VERSION 3.25)

# vcpkg must be selected before project() so its toolchain participates in the
# first CMake configure. Merely having vcpkg.exe on PATH is not enough for
# find_package(OpenCV) to see packages installed by vcpkg.
if(CMAKE_HOST_WIN32 AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    set(_dual_ic4_vcpkg_toolchain "")

    if(DEFINED ENV{VCPKG_ROOT} AND
       NOT "$ENV{VCPKG_ROOT}" STREQUAL "")
        file(TO_CMAKE_PATH "$ENV{VCPKG_ROOT}" _dual_ic4_vcpkg_root)
        if(EXISTS "${_dual_ic4_vcpkg_root}/scripts/buildsystems/vcpkg.cmake")
            set(_dual_ic4_vcpkg_toolchain
                "${_dual_ic4_vcpkg_root}/scripts/buildsystems/vcpkg.cmake")
        endif()
    endif()

    if(NOT _dual_ic4_vcpkg_toolchain)
        find_program(_dual_ic4_vcpkg_executable
            NAMES vcpkg vcpkg.exe)
        if(_dual_ic4_vcpkg_executable)
            get_filename_component(
                _dual_ic4_vcpkg_root
                "${_dual_ic4_vcpkg_executable}"
                DIRECTORY)
            if(EXISTS "${_dual_ic4_vcpkg_root}/scripts/buildsystems/vcpkg.cmake")
                set(_dual_ic4_vcpkg_toolchain
                    "${_dual_ic4_vcpkg_root}/scripts/buildsystems/vcpkg.cmake")
            endif()
        endif()
    endif()

    if(_dual_ic4_vcpkg_toolchain)
        set(CMAKE_TOOLCHAIN_FILE
            "${_dual_ic4_vcpkg_toolchain}"
            CACHE FILEPATH
            "vcpkg CMake toolchain file")
        message(STATUS
            "DualIC4VarjoApp: auto-detected vcpkg toolchain = ${CMAKE_TOOLCHAIN_FILE}")
    else()
        message(STATUS
            "DualIC4VarjoApp: vcpkg toolchain was not auto-detected; "
            "pass -DCMAKE_TOOLCHAIN_FILE=<vcpkg-root>/scripts/buildsystems/vcpkg.cmake")
    endif()
endif()

# The project copies runtime DLLs explicitly below. Disable vcpkg's injected
# z-applocal post-build step because it can fail when antivirus or another
# process temporarily locks the freshly linked executable.
if(CMAKE_HOST_WIN32)
    set(X_VCPKG_APPLOCAL_DEPS OFF CACHE BOOL
        "Disable vcpkg app-local dependency deployment" FORCE)
endif()

project(DualIC4VarjoApp_AdaptiveGazeGuidance
    VERSION 0.21.4
    LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR
        "This application requires Windows, Direct3D 12, IC Imaging Control 4, and Varjo Runtime.")
endif()

include(FetchContent)
set(FETCHCONTENT_UPDATES_DISCONNECTED ON CACHE BOOL
    "Do not update populated dependencies automatically" FORCE)

# Latest IC4Ext main checked 2026-08-16. This is the v2.0.0 shared ReadOnly
# pipeline: one camera ingress, one central FrameSyncThread, and reference-only
# fan-out to consumer queues.
set(DUAL_IC4_VARJO_IC4EXT_TAG
    "abb4488eeb63a06464a5859e1d488092f7e71789")
set(DUAL_IC4_VARJO_VARJOXR_TAG
    "d8ee031f7ecfea9d92c2b00d8e4b9d47880db5e4")
set(DUAL_IC4_VARJO_VARJOTOOLKIT_TAG
    "8512ba418dc0e63c67b6e0518ef84dc2b53fb39d")
set(DUAL_IC4_VARJO_D3D12HELPER_TAG "v1.13.1")
set(DUAL_IC4_VARJO_D3DVIDEOENCODER_TAG
    "0acbc462b9f4ccda662c6c9483ce20b2ade4bbf4")
set(DUAL_IC4_VARJO_IMGUI_TAG "v1.92.5")

set(IC4_SDK_ROOT "" CACHE PATH "Path to the IC Imaging Control 4 SDK root")
set(VIDEO_CODEC_SDK_ROOT "" CACHE PATH
    "Path to the NVIDIA Video Codec SDK root, e.g. Video_Codec_SDK_13.1.15")

function(dual_ic4_varjo_normalize_ic4_root candidate out_root)
    if(NOT candidate)
        set(${out_root} "" PARENT_SCOPE)
        return()
    endif()

    file(TO_CMAKE_PATH "${candidate}" normalized)
    string(REGEX REPLACE "/+$" "" normalized "${normalized}")

    if(EXISTS "${normalized}/include/ic4/ic4.h")
        set(${out_root} "${normalized}" PARENT_SCOPE)
        return()
    endif()

    if(EXISTS "${normalized}/ic4/ic4.h")
        get_filename_component(parent "${normalized}" DIRECTORY)
        set(${out_root} "${parent}" PARENT_SCOPE)
        return()
    endif()

    set(${out_root} "" PARENT_SCOPE)
endfunction()

set(_dual_ic4_sdk_candidates)
if(IC4_SDK_ROOT)
    list(APPEND _dual_ic4_sdk_candidates "${IC4_SDK_ROOT}")
endif()
if(DEFINED ENV{IC4_SDK_ROOT} AND NOT "$ENV{IC4_SDK_ROOT}" STREQUAL "")
    list(APPEND _dual_ic4_sdk_candidates "$ENV{IC4_SDK_ROOT}")
endif()
if(DEFINED ENV{IC4PATH} AND NOT "$ENV{IC4PATH}" STREQUAL "")
    list(APPEND _dual_ic4_sdk_candidates "$ENV{IC4PATH}")
endif()
if(DEFINED ENV{LOCALAPPDATA} AND NOT "$ENV{LOCALAPPDATA}" STREQUAL "")
    list(APPEND _dual_ic4_sdk_candidates
        "$ENV{LOCALAPPDATA}/Programs/The Imaging Source Europe GmbH/IC Imaging Control 4")
endif()
if(DEFINED ENV{ProgramFiles} AND NOT "$ENV{ProgramFiles}" STREQUAL "")
    list(APPEND _dual_ic4_sdk_candidates
        "$ENV{ProgramFiles}/The Imaging Source Europe GmbH/IC Imaging Control 4")
endif()
list(APPEND _dual_ic4_sdk_candidates
    "C:/Program Files/The Imaging Source Europe GmbH/IC Imaging Control 4")
list(REMOVE_DUPLICATES _dual_ic4_sdk_candidates)

set(_dual_ic4_resolved_sdk_root "")
foreach(candidate IN LISTS _dual_ic4_sdk_candidates)
    dual_ic4_varjo_normalize_ic4_root("${candidate}" normalized_candidate)
    if(normalized_candidate)
        set(_dual_ic4_resolved_sdk_root "${normalized_candidate}")
        break()
    endif()
endforeach()

if(NOT _dual_ic4_resolved_sdk_root)
    string(JOIN "\n  - " _dual_ic4_candidate_text ${_dual_ic4_sdk_candidates})
    message(FATAL_ERROR
        "IC Imaging Control 4 SDK was not found.\n"
        "Expected: <root>/include/ic4/ic4.h and <root>/lib/x64/ic4core.lib\n"
        "Checked candidates:\n  - ${_dual_ic4_candidate_text}\n"
        "Configure with -DIC4_SDK_ROOT=<IC Imaging Control 4 root>.")
endif()

if(NOT EXISTS "${_dual_ic4_resolved_sdk_root}/lib/x64/ic4core.lib")
    message(FATAL_ERROR
        "IC4 headers were found, but ic4core.lib is missing: "
        "${_dual_ic4_resolved_sdk_root}/lib/x64/ic4core.lib")
endif()

set(IC4_SDK_ROOT "${_dual_ic4_resolved_sdk_root}"
    CACHE PATH "Path to IC Imaging Control 4 SDK root" FORCE)
message(STATUS "DualIC4VarjoApp: IC4 SDK root = ${IC4_SDK_ROOT}")

if(VARJOXR_VARJO_SDK_ROOT)
    set(VARJO_SDK_ROOT "${VARJOXR_VARJO_SDK_ROOT}"
        CACHE PATH "Path to Varjo Native SDK" FORCE)
endif()

set(VARJOTOOLKIT_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
set(VARJOTOOLKIT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(VARJOTOOLKIT_BUILD_HMD_TESTS OFF CACHE BOOL "" FORCE)
set(VARJOTOOLKIT_ENABLE_EXPERIMENTAL_MR_POSTPROCESS ON CACHE BOOL "" FORCE)
if(NOT TARGET VarjoToolkit::VarjoToolkit)
    FetchContent_Declare(
        VarjoToolkit
        GIT_REPOSITORY https://github.com/Isasa2357/VarjoToolkit.git
        GIT_TAG        ${DUAL_IC4_VARJO_VARJOTOOLKIT_TAG}
        GIT_SHALLOW    FALSE)
    FetchContent_MakeAvailable(VarjoToolkit)
endif()

set(VARJOXR_ENABLE_D3D11 OFF CACHE BOOL "" FORCE)
set(VARJOXR_ENABLE_D3D12 ON CACHE BOOL "" FORCE)
set(VARJOXR_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
set(VARJOXR_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(VARJOXR_VARJOTOOLKIT_GIT_TAG
    "${DUAL_IC4_VARJO_VARJOTOOLKIT_TAG}" CACHE STRING "" FORCE)
set(VARJOXR_D3D12HELPER_GIT_TAG
    "${DUAL_IC4_VARJO_D3D12HELPER_TAG}" CACHE STRING "" FORCE)
set(D3D12HELPER_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
set(D3D12HELPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(D3D12HELPER_INSTALL OFF CACHE BOOL "" FORCE)
set(D3D12HELPER_ENABLE_PACKAGE_SMOKE_TESTS OFF CACHE BOOL "" FORCE)

# Provide one source-built target before VarjoXR can find an installed helper.
block(PROPAGATE d3d12helper_SOURCE_DIR d3d12helper_BINARY_DIR)
    # An existing build may still have the previous tag in its checkout.
    set(FETCHCONTENT_UPDATES_DISCONNECTED OFF)
    set(FETCHCONTENT_TRY_FIND_PACKAGE_MODE NEVER)
    FetchContent_Declare(D3D12Helper
        GIT_REPOSITORY https://github.com/Isasa2357/D3D12Helper.git
        GIT_TAG        ${DUAL_IC4_VARJO_D3D12HELPER_TAG})
    FetchContent_MakeAvailable(D3D12Helper)
endblock()

# Refresh an existing per-view backend checkout when switching branches.
block(PROPAGATE varjoxr_SOURCE_DIR varjoxr_BINARY_DIR)
    set(FETCHCONTENT_UPDATES_DISCONNECTED OFF)
    set(FETCHCONTENT_TRY_FIND_PACKAGE_MODE NEVER)
    FetchContent_Declare(VarjoXR
        GIT_REPOSITORY https://github.com/Isasa2357/VarjoXR.git
        GIT_TAG        ${DUAL_IC4_VARJO_VARJOXR_TAG}
        GIT_SHALLOW    FALSE)
    FetchContent_MakeAvailable(VarjoXR)
endblock()

set(IC4EXT_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
set(IC4EXT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(IC4EXT_ENABLE_D3D11 OFF CACHE BOOL "" FORCE)
set(IC4EXT_ENABLE_D3D12 ON CACHE BOOL "" FORCE)
set(IC4EXT_D3D12HELPER_GIT_TAG
    "${DUAL_IC4_VARJO_D3D12HELPER_TAG}" CACHE STRING "" FORCE)

FetchContent_Declare(
    IC4Ext
    GIT_REPOSITORY https://github.com/Isasa2357/IC4Ext.git
    GIT_TAG        ${DUAL_IC4_VARJO_IC4EXT_TAG}
    GIT_SHALLOW    FALSE)
FetchContent_MakeAvailable(IC4Ext)

find_package(OpenCV CONFIG REQUIRED COMPONENTS core imgproc calib3d highgui)
message(STATUS "DualIC4VarjoApp: OpenCV version = ${OpenCV_VERSION}")
message(STATUS "DualIC4VarjoApp: OpenCV directory = ${OpenCV_DIR}")

if(NOT VIDEO_CODEC_SDK_ROOT AND
   DEFINED ENV{VIDEO_CODEC_SDK_ROOT} AND
   NOT "$ENV{VIDEO_CODEC_SDK_ROOT}" STREQUAL "")
    file(TO_CMAKE_PATH "$ENV{VIDEO_CODEC_SDK_ROOT}" VIDEO_CODEC_SDK_ROOT)
endif()
if(NOT VIDEO_CODEC_SDK_ROOT AND
   DEFINED ENV{NV_CODEC_SDK_ROOT} AND
   NOT "$ENV{NV_CODEC_SDK_ROOT}" STREQUAL "")
    file(TO_CMAKE_PATH "$ENV{NV_CODEC_SDK_ROOT}" VIDEO_CODEC_SDK_ROOT)
endif()

set(_dual_ic4_nvenc_include_dir "")
if(VIDEO_CODEC_SDK_ROOT AND EXISTS "${VIDEO_CODEC_SDK_ROOT}/Interface/nvEncodeAPI.h")
    set(_dual_ic4_nvenc_include_dir "${VIDEO_CODEC_SDK_ROOT}/Interface")
elseif(VIDEO_CODEC_SDK_ROOT AND EXISTS "${VIDEO_CODEC_SDK_ROOT}/nvEncodeAPI.h")
    set(_dual_ic4_nvenc_include_dir "${VIDEO_CODEC_SDK_ROOT}")
endif()
if(NOT _dual_ic4_nvenc_include_dir)
    message(FATAL_ERROR
        "VIDEO_CODEC_SDK_ROOT is invalid. Expected Interface/nvEncodeAPI.h under the NVIDIA Video Codec SDK root. "
        "Configure with -DVIDEO_CODEC_SDK_ROOT=<path>/Video_Codec_SDK_13.1.15 or set VIDEO_CODEC_SDK_ROOT/NV_CODEC_SDK_ROOT.")
endif()
message(STATUS "DualIC4VarjoApp: Video Codec SDK include = ${_dual_ic4_nvenc_include_dir}")

set(D3DVIDEOENCODER_BUILD_SAMPLE OFF CACHE BOOL "" FORCE)
set(D3DVIDEOENCODER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(D3DVIDEOENCODER_ENABLE_WARNINGS OFF CACHE BOOL "" FORCE)
set(D3DVIDEOENCODER_ENABLE_NVENC ON CACHE BOOL "" FORCE)
set(D3DVIDEOENCODER_ENABLE_D3D12_VIDEO_ENCODE OFF CACHE BOOL "" FORCE)
set(D3DVIDEOENCODER_D3D12HELPER_GIT_TAG
    "${DUAL_IC4_VARJO_D3D12HELPER_TAG}" CACHE STRING "" FORCE)
set(D3DVIDEOENCODER_NVENC_INCLUDE_DIR
    "${_dual_ic4_nvenc_include_dir}" CACHE PATH "" FORCE)
FetchContent_Declare(
    D3DVideoEncoder
    GIT_REPOSITORY https://github.com/Isasa2357/D3DVideoEncoder.git
    GIT_TAG        ${DUAL_IC4_VARJO_D3DVIDEOENCODER_TAG}
    GIT_SHALLOW    FALSE)
FetchContent_MakeAvailable(D3DVideoEncoder)

FetchContent_Declare(
    DearImGui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        ${DUAL_IC4_VARJO_IMGUI_TAG}
    GIT_SHALLOW    TRUE)
FetchContent_GetProperties(DearImGui)
if(NOT dearimgui_POPULATED)
    FetchContent_Populate(DearImGui)
endif()

add_library(DualIC4VarjoImGui STATIC
    "${dearimgui_SOURCE_DIR}/imgui.cpp"
    "${dearimgui_SOURCE_DIR}/imgui_draw.cpp"
    "${dearimgui_SOURCE_DIR}/imgui_tables.cpp"
    "${dearimgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${dearimgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp"
    "${dearimgui_SOURCE_DIR}/backends/imgui_impl_dx12.cpp")
add_library(DualIC4Varjo::ImGui ALIAS DualIC4VarjoImGui)

target_compile_features(DualIC4VarjoImGui PUBLIC cxx_std_17)
target_include_directories(DualIC4VarjoImGui
    PUBLIC
        "${dearimgui_SOURCE_DIR}"
        "${dearimgui_SOURCE_DIR}/backends")
target_compile_definitions(DualIC4VarjoImGui
    PRIVATE
        WIN32_LEAN_AND_MEAN
        NOMINMAX)
target_link_libraries(DualIC4VarjoImGui
    PUBLIC
        d3d12
        dxgi
        dxguid
        imm32)
if(MSVC)
    target_compile_options(DualIC4VarjoImGui PRIVATE
        /W4 /permissive- /utf-8 /EHsc)
endif()

add_executable(DualIC4VarjoApp
    src/AppConfig.cpp
    src/AppConfig.hpp
    src/ApplicationMainRealtimeCalibrationCoordinated.cpp
    src/BlurWaveGaze.hpp
    src/BlurWaveShader.hpp
    src/CalibrationRuntimeBridge.hpp
    src/CameraSetup.cpp
    src/CameraSetup.hpp
    src/CameraSetupOverlay.hpp
    src/CheckerboardStereoCalibration.cpp
    src/CheckerboardStereoCalibration.hpp
    src/CoordinatedCameraCaptureThread.hpp
    src/ExperimentOutput.cpp
    src/ExperimentOutput.hpp
    src/EyeTrackerLoadServiceHook.cpp
    src/EyeTrackerLoadServiceHook.hpp
    src/FadeOutPostProcessIntegration.hpp
    src/FilterObservation.hpp
    src/FilterParameterTraits.hpp
    src/FilterStateLogger.cpp
    src/FilterStateLogger.hpp
    src/GazeOnCameraFrameService.cpp
    src/GazeOnCameraFrameService.hpp
    src/IC4ExtV2SharedPipeline.hpp
    src/ImGuiStereoPreviewGazeOverlay.cpp
    src/ImGuiStereoPreview.hpp
    src/ImuLoadServiceHook.cpp
    src/ImuLoadServiceHook.hpp
    src/KeyInputService.cpp
    src/KeyInputService.hpp
    src/PostProcessDefaultOverrides.hpp
    src/RawStereoNvencRecorder.cpp
    src/RawStereoNvencRecorder.hpp
    src/RawStereoNvencRecordingIntegration.hpp
    src/RenderedFrameMetadataLogger.cpp
    src/RenderedFrameMetadataLogger.hpp
    src/StereoCalibrationSave.cpp
    src/StereoCalibrationSupport.cpp
    src/StereoCalibrationSupport.hpp
    src/StereoFilterShader.hpp
    src/StereoDisplayTextureRing.cpp
    src/StereoDisplayTextureRing.hpp
    src/TimeUtil.cpp
    src/TimeUtil.hpp
    src/TimestampLoadService.cpp
    src/TimestampLoadService.hpp
    src/VarjoFadeOutPostProcess.hpp
    src/VstLoadServiceHook.cpp
    src/VstLoadServiceHook.hpp)

target_compile_features(DualIC4VarjoApp PRIVATE cxx_std_17)
# VarjoVideoPostProcessShader.hpp includes the experimental SDK headers, but
# the pinned VarjoToolkit only adds their directory to its own compilation.
target_include_directories(DualIC4VarjoApp PRIVATE
    ${OpenCV_INCLUDE_DIRS}
    "${VARJO_EXPERIMENTAL_INCLUDE_DIR}")
target_link_libraries(DualIC4VarjoApp PRIVATE
    IC4Ext::IC4Ext
    VarjoXR::VarjoXR
    VarjoToolkit::VarjoToolkit
    DualIC4Varjo::ImGui
    D3DVideoEncoder::D3DVideoEncoder
    nlohmann_json::nlohmann_json
    d3dcompiler
    shell32
    ${OpenCV_LIBS})

if(MSVC)
    target_compile_options(DualIC4VarjoApp PRIVATE
        /W4 /permissive- /utf-8 /EHsc)
    set_source_files_properties(
        src/RawStereoNvencRecorder.cpp
        PROPERTIES
            COMPILE_OPTIONS "/UWIN32_LEAN_AND_MEAN;/UNOMINMAX;/wd4005")
endif()

if(COMMAND varjoxr_copy_dxc_runtime)
    varjoxr_copy_dxc_runtime(DualIC4VarjoApp)
endif()
if(COMMAND varjoxr_copy_varjo_runtime)
    varjoxr_copy_varjo_runtime(DualIC4VarjoApp)
endif()

set(_dual_ic4_d3d12helper_shader_candidates
    "${d3d12helper_SOURCE_DIR}/shaders"
    "${D3D12Helper_SOURCE_DIR}/shaders"
    "${CMAKE_BINARY_DIR}/_deps/d3d12helper-src/shaders")
set(_dual_ic4_d3d12helper_shader_root "")
foreach(candidate IN LISTS _dual_ic4_d3d12helper_shader_candidates)
    if(candidate AND EXISTS "${candidate}/D3D12Processing")
        set(_dual_ic4_d3d12helper_shader_root "${candidate}")
        break()
    endif()
endforeach()
if(_dual_ic4_d3d12helper_shader_root)
    add_custom_command(TARGET DualIC4VarjoApp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${_dual_ic4_d3d12helper_shader_root}"
            "$<TARGET_FILE_DIR:DualIC4VarjoApp>/shaders"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${_dual_ic4_d3d12helper_shader_root}"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders"
        COMMENT "Copying D3D12Helper processing shaders for raw camera recording"
        VERBATIM)
else()
    message(WARNING
        "D3D12Helper shader directory was not found. The raw camera recorder requires "
        "shaders/D3D12Processing next to DualIC4VarjoApp.exe or in the working directory.")
endif()

add_custom_command(TARGET DualIC4VarjoApp POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_RUNTIME_DLLS:DualIC4VarjoApp>
        $<TARGET_FILE_DIR:DualIC4VarjoApp>
    COMMAND_EXPAND_LISTS
    COMMENT "Copying dependent runtime DLLs"
    VERBATIM)

find_file(DUAL_IC4_VARJO_IC4CORE_DLL
    NAMES ic4core.dll
    PATHS "${IC4_SDK_ROOT}/bin/x64" "${IC4_SDK_ROOT}/bin"
    NO_DEFAULT_PATH)
if(DUAL_IC4_VARJO_IC4CORE_DLL)
    add_custom_command(TARGET DualIC4VarjoApp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${DUAL_IC4_VARJO_IC4CORE_DLL}"
                "$<TARGET_FILE_DIR:DualIC4VarjoApp>"
        VERBATIM)
else()
    message(WARNING
        "ic4core.dll was not found under IC4_SDK_ROOT. "
        "Ensure its bin/x64 directory is on PATH.")
endif()

# Pixel checks run without camera acquisition or a Varjo session.
add_executable(CameraSetupOverlayTest EXCLUDE_FROM_ALL tests/CameraSetupOverlayTest.cpp)
target_compile_features(CameraSetupOverlayTest PRIVATE cxx_std_17)
target_include_directories(CameraSetupOverlayTest PRIVATE src ${OpenCV_INCLUDE_DIRS})
target_link_libraries(CameraSetupOverlayTest PRIVATE opencv_core opencv_imgproc)
add_custom_command(TARGET CameraSetupOverlayTest POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_RUNTIME_DLLS:CameraSetupOverlayTest>
        $<TARGET_FILE_DIR:CameraSetupOverlayTest>
    COMMAND_EXPAND_LISTS VERBATIM)

# Optional regression target. Compiles the submitted HLSL without a GPU or HMD.
add_executable(FilterRenderingTest EXCLUDE_FROM_ALL
    tests/FilterRenderingTest.cpp
    src/StereoCalibrationSupport.cpp)
target_compile_features(FilterRenderingTest PRIVATE cxx_std_17)
target_include_directories(FilterRenderingTest PRIVATE src)
target_link_libraries(FilterRenderingTest PRIVATE
    VarjoXR::VarjoXR nlohmann_json::nlohmann_json d3dcompiler)
if(MSVC)
    target_compile_options(FilterRenderingTest PRIVATE /W4 /permissive- /utf-8 /EHsc)
endif()
