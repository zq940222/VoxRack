cmake_minimum_required(VERSION 3.22)

if(APPLE AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING "Minimum macOS deployment version")
endif()

project(VoxRack VERSION 3.5.1)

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

if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

# Header-only dependencies. Skip their example projects and nested git fetch.
FetchContent_Declare(vrstretch
    URL https://codeload.github.com/Signalsmith-Audio/signalsmith-stretch/tar.gz/refs/tags/1.4.0
    URL_HASH SHA256=077235709ecf2a358545e3ca7bdf32859f70f5c9afb4493e078bd753c9aff284
    SOURCE_SUBDIR include)
FetchContent_Declare(vrlinear
    URL https://codeload.github.com/Signalsmith-Audio/linear/tar.gz/refs/tags/0.6.4
    URL_HASH SHA256=2cb10d84b96c626255ab46c4aa4c80f64ae532be487063cff6a08903c1445a56
    SOURCE_SUBDIR include)
FetchContent_MakeAvailable(vrstretch vrlinear)

# ------------------------------------------------------------------------------
# VoxRackCore (static library shared by VoxRack GUI app and VoxRackTests)
# ------------------------------------------------------------------------------
set(AAF_WHEEL "${CMAKE_CURRENT_SOURCE_DIR}/third_party/pyaaf2/pyaaf2-1.7.1-py2.py3-none-any.whl")
file(SHA256 "${AAF_WHEEL}" AAF_DIGEST)
if(NOT AAF_DIGEST STREQUAL "67870dcce5239f463767f7acedcfab50f0a1e193525e3b6fa0889ebbeb0c55e6")
    message(FATAL_ERROR "Unexpected pyaaf2 wheel checksum")
endif()
juce_add_binary_data(VoxRackExchange NAMESPACE ExchangeData HEADER_NAME ExchangeData.h
    SOURCES src/audio/exchange.py "${AAF_WHEEL}")

juce_add_binary_data(VoxRackSeparation NAMESPACE SeparationData HEADER_NAME SeparationData.h
    SOURCES src/audio/separate.py)

add_library(VoxRackCore STATIC
    src/audio/Separation.cpp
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
    src/audio/LoopbackProbe.cpp
    src/audio/MultiStemRecorder.h
    src/audio/MultiStemRecorder.cpp
    src/audio/MusicMap.cpp
    src/audio/MidiPattern.cpp
    src/audio/Instrument.cpp
    src/audio/VideoTrack.cpp
    src/audio/ProjectExchange.cpp
    src/audio/SpatialPost.cpp
    src/audio/ChordTrack.cpp
    src/audio/TakeLayers.cpp
    src/audio/BackingTrackPlayer.h
    src/audio/BackingTrackPlayer.cpp
    src/audio/Soundboard.cpp
    src/audio/RecordingStudio.cpp
    src/audio/StudioTimeline.cpp
    src/audio/VocalScore.cpp
    src/audio/VocalEdit.cpp
    src/audio/StudioJob.cpp
    src/audio/StudioMixer.cpp
    src/audio/Production.cpp
    src/audio/ProductionWorkflow.cpp
    src/audio/SmartProduction.cpp
    src/audio/MixConsole.cpp
    src/audio/MixPlan.cpp
    src/audio/ConsoleLinks.cpp
    src/audio/VoxRackEngine.h
    src/audio/VoxRackEngine.cpp
    src/dsp/VocalDspParams.h
    src/dsp/VocalDspParams.cpp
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
    src/dsp/Pitch.cpp
    src/dsp/Singing.cpp
    src/dsp/LiveAnalysis.cpp
    src/hosting/PluginIsolation.h
    src/hosting/PluginIsolation.cpp
    src/hosting/PluginProtocol.h
    src/hosting/PluginWake.h
    src/hosting/RackSchedule.h
    src/hosting/PluginWorker.cpp
    src/hosting/PluginManager.h
    src/hosting/PluginManager.cpp
    src/hosting/PluginRack.h
    src/hosting/PluginRack.cpp
    src/state/SceneManager.h
    src/state/SceneManager.cpp
    src/state/Setlist.cpp
    src/state/VoxProject.cpp
    src/state/LiveControl.cpp
    src/state/ReleaseSupport.cpp
    src/agent/PhoneRemote.cpp
    src/ui/GlobalHotkeys.cpp
    src/update/SemVer.h
    src/update/SemVer.cpp
    src/update/UpdateManager.h
    src/update/UpdateManager.cpp
    src/update/UpdateInstaller.h
    src/update/UpdateInstaller.cpp
)

set(VOXRACK_SITE_ORIGIN "https://voxrack.pages.dev" CACHE STRING "HTTPS origin serving VoxRack release mirrors")
if(VOXRACK_SITE_ORIGIN)
    if(NOT VOXRACK_SITE_ORIGIN MATCHES "^https://[a-z0-9-]+([.][a-z0-9-]+)+$")
        message(FATAL_ERROR "VOXRACK_SITE_ORIGIN must be an HTTPS domain without a path or trailing slash")
    endif()
    set_source_files_properties(src/update/UpdateManager.cpp PROPERTIES
        COMPILE_DEFINITIONS VOXRACK_SITE_ORIGIN="${VOXRACK_SITE_ORIGIN}")
endif()

if(MSVC)
    set_source_files_properties(src/audio/BackingTrackPlayer.cpp src/audio/VocalScore.cpp PROPERTIES COMPILE_OPTIONS "/bigobj")
endif()
target_include_directories(VoxRackCore SYSTEM PRIVATE
    "${vrstretch_SOURCE_DIR}/include" "${vrlinear_SOURCE_DIR}/include")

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
    target_sources(VoxRackCore PRIVATE src/audio/DesktopCapture_mac.mm src/audio/AudioPower_mac.mm)
    set_source_files_properties(src/audio/DesktopCapture_mac.mm src/audio/AudioPower_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(VoxRackCore PUBLIC "-framework Carbon" "-framework ScreenCaptureKit" "-framework CoreMedia")
elseif(WIN32)
    target_sources(VoxRackCore PRIVATE src/audio/DesktopCapture_win.cpp)
    target_link_libraries(VoxRackCore PUBLIC ole32 uuid)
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
    PRIVATE VoxRackSeparation VoxRackExchange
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
    PLIST_TO_MERGE "<plist><dict><key>NSLocalNetworkUsageDescription</key><string>开启手机遥控时，允许同一局域网内已配对的手机控制演出。</string><key>NSAudioCaptureUsageDescription</key><string>仅在你开启系统采集后，将其他应用的声音接入混音台。</string></dict></plist>"
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "VoxRack 需要访问麦克风以进行实时调音、监听和录音。"
)

target_sources(VoxRack
    PRIVATE
        src/Main.cpp
        src/ui/VoxRackLookAndFeel.h
        src/ui/VoxRackLookAndFeel.cpp
        src/ui/TopBarComponent.h
        src/ui/WorkstationBar.cpp
        src/ui/RackWorkspace.cpp
        src/ui/PluginBrowser.cpp
        src/ui/TopBarComponent.cpp
        src/ui/FeedbackPanel.cpp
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
        src/ui/ProjectControls.cpp
        src/ui/LearningControls.cpp
        src/ui/LivePanels.cpp
        src/ui/StageComponent.cpp
        src/ui/BackingPanel.cpp
        src/ui/ProfessionalChannel.cpp
        src/ui/ConsoleComponent.cpp
        src/ui/BusPanel.cpp
        src/ui/ProductionPanel.cpp
        src/ui/WorkspacePanel.cpp
        src/ui/PianoRoll.cpp
        src/ui/InstrumentPanel.cpp
        src/ui/VideoPanel.cpp
        src/ui/ExchangePanel.cpp
        src/ui/SpatialPanel.cpp
        src/ui/SeparationPanel.cpp
        src/ui/StudioComponent.cpp
        src/ui/TrackMixerPanel.cpp
        src/ui/StudioMusic.cpp
        src/ui/ChordPanel.cpp
        src/ui/TempoPanel.cpp
        src/ui/LayerPanel.cpp
        src/ui/StudioTimelineUI.cpp
        src/ui/VocalEditor.cpp
        src/ui/SingingComponent.cpp
        src/ui/LiveDesk.cpp
        src/ui/MacroPanel.cpp
        src/ui/GuideComponent.cpp
        src/ui/LessonBar.cpp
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
    set(vr_notice_dir "$<TARGET_BUNDLE_DIR:VoxRack>/Contents/Resources")
else()
    set(vr_notice_dir "$<TARGET_FILE_DIR:VoxRack>")
endif()
foreach(dep vrstretch vrlinear)
    add_custom_command(TARGET VoxRack POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${${dep}_SOURCE_DIR}/LICENSE.txt" "${vr_notice_dir}/${dep}-LICENSE.txt")
endforeach()

if(APPLE)
    target_sources(VoxRackCLI PRIVATE src/cli/PluginWorker_mac.mm)
    target_sources(VoxRack PRIVATE src/ui/MacMenuBar.h src/ui/MacMenuBar.mm)
    set_source_files_properties(src/ui/MacMenuBar.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    add_custom_command(TARGET VoxRack POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:VoxRackCLI>"
            "$<TARGET_BUNDLE_DIR:VoxRack>/Contents/MacOS/voxrack-cli"
        # Signal bundle changes to Launch Services even when only files inside Contents changed.
        COMMAND ${CMAKE_COMMAND} -E touch_nocreate "$<TARGET_BUNDLE_DIR:VoxRack>"
        COMMENT "Bundling voxrack-cli and refreshing VoxRack.app metadata"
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
        tests/StudioTests.cpp
        tests/LayerTests.cpp
        tests/SeparationTests.cpp
        tests/MusicTimeTests.cpp
        tests/MidiTests.cpp
        tests/InstrumentTests.cpp
        tests/VideoTests.cpp
        tests/ExchangeTests.cpp
        tests/SpatialTests.cpp
        tests/ProductionTests.cpp
        tests/VocalScoreTests.cpp
        src/ui/ProductionPanel.cpp
        src/ui/WorkspacePanel.cpp
        src/ui/PianoRoll.cpp
        src/ui/InstrumentPanel.cpp
        src/ui/VideoPanel.cpp
        src/ui/ExchangePanel.cpp
        src/ui/SpatialPanel.cpp
        src/ui/SeparationPanel.cpp
        src/ui/StudioComponent.cpp
        src/ui/TrackMixerPanel.cpp
        src/ui/StudioMusic.cpp
        src/ui/ChordPanel.cpp
        src/ui/TempoPanel.cpp
        src/ui/LayerPanel.cpp
        src/ui/StudioTimelineUI.cpp
        src/ui/VocalEditor.cpp
        tests/SingingTests.cpp
        tests/LiveControlTests.cpp
        src/ui/LiveDesk.cpp
        src/ui/MacroPanel.cpp
        tests/ReleaseTests.cpp
        tests/LearningTests.cpp
        src/ui/GuideComponent.cpp
        src/ui/LessonBar.cpp
        tests/InterfaceTests.cpp
        src/ui/ConsoleComponent.cpp
        src/ui/BusPanel.cpp
        src/ui/WorkstationBar.cpp
        src/ui/RackWorkspace.cpp
        src/ui/PluginBrowser.cpp
        src/ui/TopBarComponent.cpp
        src/ui/FeedbackPanel.cpp
        src/ui/ChannelStripComponents.cpp
        tests/ConsoleTests.cpp
        tests/WorkflowTests.cpp
        tests/VocalDspTests.cpp
        tests/FxAndDuckerTests.cpp
        tests/DriftFifoTests.cpp
        tests/RecorderTests.cpp
        tests/BackingTrackTests.cpp
        src/ui/StageComponent.cpp
        src/ui/BackingPanel.cpp
        src/ui/LivePanels.cpp
        src/ui/VoxRackLookAndFeel.cpp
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

# The signed CLI doubles as the isolated plug-in host. Keep local builds,
# tests and the Windows staging layout in sync even on CLI-only relinks.
foreach(host VoxRack VoxRackTests)
    add_dependencies(${host} VoxRackCLI)
    set_property(TARGET ${host} APPEND PROPERTY LINK_DEPENDS "$<TARGET_FILE:VoxRackCLI>")
    if(NOT APPLE OR host STREQUAL "VoxRackTests")
        add_custom_command(TARGET ${host} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:VoxRackCLI>" "$<TARGET_FILE_DIR:${host}>")
    endif()
endforeach()

# Local-only fault injection. Never bundled, installed or copied to the user's plug-in folders.
juce_add_plugin(VoxRackTestEffect
    COMPANY_NAME VoxRack
    PLUGIN_MANUFACTURER_CODE VxRk
    PLUGIN_CODE VrTe
    FORMATS VST3
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_AUTO_MANIFEST FALSE)
target_sources(VoxRackTestEffect PRIVATE tests/IsolationEffect.cpp)
target_compile_definitions(VoxRackTestEffect PUBLIC
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(VoxRackTestEffect PRIVATE juce::juce_audio_processors)
add_dependencies(VoxRackTests VoxRackTestEffect_VST3)
target_sources(VoxRackTests PRIVATE tests/PluginIsolationTests.cpp)
if(APPLE)
    target_sources(VoxRackTests PRIVATE tests/CoreAudioSoak_mac.mm)
    target_link_libraries(VoxRackTests PRIVATE "-framework AVFoundation")
    set_source_files_properties(tests/CoreAudioSoak_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
endif()
set_source_files_properties(tests/PluginIsolationTests.cpp tests/CoreAudioSoak_mac.mm tests/StudioTests.cpp PROPERTIES
    COMPILE_DEFINITIONS "VR_TEST_EFFECT=\"$<GENEX_EVAL:$<TARGET_PROPERTY:VoxRackTestEffect_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>\"")
