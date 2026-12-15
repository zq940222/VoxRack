cmake_minimum_required(VERSION 3.22)

if(APPLE AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING "Minimum macOS deployment version")
endif()

project(VoxRack VERSION 0.1.1)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(VOXRACK_ASIO_SDK_DIR "" CACHE PATH "Optional path to Steinberg ASIO SDK root directory on Windows")

include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.11
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(JUCE)

# ------------------------------------------------------------------------------
# VoxRackCore (static library shared by VoxRack GUI app and VoxRackTests)
# ------------------------------------------------------------------------------
add_library(VoxRackCore STATIC
    src/VoxRackVersion.h
    src/VoxRackVersion.cpp
    src/agent/VocalPatchProtocol.h
    src/agent/VocalPatchProtocol.cpp
    src/agent/LocalControlClient.h
    src/agent/LocalControlClient.cpp
    src/agent/LocalControlServer.h
    src/agent/LocalControlServer.cpp
    src/agent/SkillInstaller.h
    src/agent/SkillInstaller.cpp
    src/agent/McpStdioServer.h
    src/agent/McpStdioServer.cpp
    src/cli/CliRunner.h
    src/cli/CliRunner.cpp
    src/audio/DriftCompensatedFifo.h
    src/audio/DriftCompensatedFifo.cpp
    src/audio/MultiStemRecorder.h
    src/audio/MultiStemRecorder.cpp
    src/audio/BackingTrackPlayer.h
    src/audio/BackingTrackPlayer.cpp
    src/audio/VoxRackEngine.h
    src/audio/VoxRackEngine.cpp
    src/dsp/VocalDspParams.h
    src/dsp/VocalChannelDsp.h
    src/dsp/VocalChannelDsp.cpp
    src/dsp/MasterLimiter.h
    src/dsp/MasterLimiter.cpp
    src/dsp/VocalFxBus.h
    src/dsp/VocalFxBus.cpp
    src/dsp/AutoDucker.h
    src/dsp/AutoDucker.cpp
    src/dsp/VoiceAnalyzer.h
    src/dsp/VoiceAnalyzer.cpp
    src/hosting/PluginManager.h
    src/hosting/PluginManager.cpp
    src/hosting/PluginRack.h
    src/hosting/PluginRack.cpp
    src/state/SceneManager.h
    src/state/SceneManager.cpp
    src/update/SemVer.h
    src/update/SemVer.cpp
    src/update/UpdateManager.h
    src/update/UpdateManager.cpp
    src/update/UpdateInstaller.h
    src/update/UpdateInstaller.cpp
)

target_include_directories(VoxRackCore
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_definitions(VoxRackCore
    PUBLIC
        VOXRACK_VERSION_STRING="${PROJECT_VERSION}"
        JUCE_PLUGINHOST_VST3=1
        JUCE_WASAPI=1
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_USE_MP3AUDIOFORMAT=1
        JUCE_USE_FLAC=1
)

if(APPLE)
    target_compile_definitions(VoxRackCore PUBLIC JUCE_PLUGINHOST_AU=1)
endif()

if(WIN32 AND NOT VOXRACK_ASIO_SDK_DIR STREQUAL "")
    target_compile_definitions(VoxRackCore PUBLIC JUCE_ASIO=1)
    target_include_directories(VoxRackCore
        PUBLIC
            "${VOXRACK_ASIO_SDK_DIR}"
            "${VOXRACK_ASIO_SDK_DIR}/common"
    )
endif()

target_compile_options(VoxRackCore
    PUBLIC
        $<$<CXX_COMPILER_ID:MSVC>:/utf-8>
)

target_link_libraries(VoxRackCore
    PUBLIC
        juce::juce_audio_basics
        juce::juce_audio_devices
        juce::juce_audio_formats
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_data_structures
        juce::juce_events
        juce::juce_cryptography
    PRIVATE
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    set_source_files_properties(
        "${juce_SOURCE_DIR}/modules/juce_audio_processors_headless/juce_audio_processors_headless.mm"
        "${juce_SOURCE_DIR}/modules/juce_audio_processors_headless/juce_audio_processors_headless.cpp"
        PROPERTIES COMPILE_OPTIONS "-Wno-deprecated-declarations"
    )
endif()

# ------------------------------------------------------------------------------
# VoxRack (GUI application)
# ------------------------------------------------------------------------------
juce_add_gui_app(VoxRack
    PRODUCT_NAME "VoxRack"
    COMPANY_NAME "VoxRack"
    BUNDLE_ID "com.voxrack.app"
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/VoxRack_1024.png"
    ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/VoxRack_128.png"
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "VoxRack 需要访问麦克风以进行实时调音、监听和录音。"
)

target_sources(VoxRack
    PRIVATE
        src/Main.cpp
        src/ui/VoxRackLookAndFeel.h
        src/ui/VoxRackLookAndFeel.cpp
        src/ui/TopBarComponent.h
        src/ui/TopBarComponent.cpp
        src/ui/ChannelStripComponents.h
        src/ui/ChannelStripComponents.cpp
        src/ui/EffectInspectorComponent.h
        src/ui/EffectInspectorComponent.cpp
        src/ui/AiTuningDialog.h
        src/ui/AiTuningDialog.cpp
        src/ui/UpdateDialog.h
        src/ui/UpdateDialog.cpp
        src/ui/SettingsDialog.h
        src/ui/SettingsDialog.cpp
        src/ui/MainComponent.h
        src/ui/MainComponent.cpp
)

target_link_libraries(VoxRack
    PRIVATE
        VoxRackCore
        juce::juce_gui_basics
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

# ------------------------------------------------------------------------------
# VoxRackCLI (companion CLI & MCP stdio server)
# ------------------------------------------------------------------------------
juce_add_console_app(VoxRackCLI
    PRODUCT_NAME "voxrack-cli"
)

set_target_properties(VoxRackCLI PROPERTIES
    OUTPUT_NAME "voxrack-cli"
)

target_sources(VoxRackCLI
    PRIVATE
        src/cli/CliMain.cpp
)

target_link_libraries(VoxRackCLI
    PRIVATE
        VoxRackCore
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

if(APPLE)
    add_dependencies(VoxRack VoxRackCLI)
    add_custom_command(TARGET VoxRack POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:VoxRackCLI>"
            "$<TARGET_BUNDLE_DIR:VoxRack>/Contents/MacOS/voxrack-cli"
        COMMENT "Copying voxrack-cli into VoxRack.app/Contents/MacOS"
    )
endif()

# ------------------------------------------------------------------------------
# VoxRackTests (console test runner)
# ------------------------------------------------------------------------------
juce_add_console_app(VoxRackTests
    PRODUCT_NAME "VoxRackTests"
)

target_sources(VoxRackTests
    PRIVATE
        tests/TestMain.cpp
        tests/VocalDspTests.cpp
        tests/FxAndDuckerTests.cpp
        tests/DriftFifoTests.cpp
        tests/RecorderTests.cpp
        tests/BackingTrackTests.cpp
        tests/PluginRackTests.cpp
        tests/EngineAndSceneTests.cpp
        tests/VoiceAnalyzerTests.cpp
        tests/VocalPatchProtocolTests.cpp
        tests/LocalControlServerTests.cpp
        tests/CliAndMcpTests.cpp
        tests/UpdaterTests.cpp
)

target_link_libraries(VoxRackTests
    PRIVATE
        VoxRackCore
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)
