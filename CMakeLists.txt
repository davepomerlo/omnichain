cmake_minimum_required(VERSION 3.22)

# macOS: one universal binary for Apple Silicon + Intel, runs on macOS 11+
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
if(APPLE AND NOT CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
endif()

project(OmniChain VERSION 2.10.2 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Path to JUCE 7 (git clone --branch 7.0.12 https://github.com/juce-framework/JUCE.git)
set(JUCE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/JUCE" CACHE PATH "Path to JUCE")
add_subdirectory(${JUCE_PATH} JUCE)

# Neural Amp Modeler core (MIT) and Eigen (MPL2)
#   git clone --depth 1 --branch v0.6.2 https://github.com/sdatkinson/NeuralAmpModelerCore.git ThirdParty/NeuralAmpModelerCore
#   git clone --depth 1 --branch 3.4.1  https://gitlab.com/libeigen/eigen.git ThirdParty/eigen
set(NAM_PATH   "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/NeuralAmpModelerCore" CACHE PATH "Path to NeuralAmpModelerCore")
set(EIGEN_PATH "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/eigen" CACHE PATH "Path to Eigen")
file(GLOB_RECURSE NAM_SOURCES CONFIGURE_DEPENDS "${NAM_PATH}/NAM/*.cpp")
# NAM registers architectures via static initialisers that a linker can drop inside the plugin (JUCE links the
# plugin code as a static library); NamEffect.cpp registers them explicitly too, see ensureArchitectures()
add_library(nam_core OBJECT ${NAM_SOURCES})
target_include_directories(nam_core PUBLIC "${NAM_PATH}" "${EIGEN_PATH}" "${NAM_PATH}/Dependencies/nlohmann")
# NAM_ENABLE_A2_FAST: NAM core's hand-optimised path for A2 captures (A2 Full / Lite), on by default in its own CMake
target_compile_definitions(nam_core PUBLIC NAM_SAMPLE_FLOAT NAM_ENABLE_A2_FAST)
set_target_properties(nam_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(nam_core PUBLIC /bigobj)
else()
    target_compile_options(nam_core PRIVATE -O3)
endif()

# Formats per platform: VST3 + Standalone everywhere, AU on macOS, LV2 on Linux; CLAP added below
set(OMNICHAIN_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND OMNICHAIN_FORMATS AU)
elseif(UNIX)
    list(APPEND OMNICHAIN_FORMATS LV2)
endif()

juce_add_plugin(OmniChain
    COMPANY_NAME "OmniChain"
    BUNDLE_ID "com.omnichain.multifx"
    PLUGIN_MANUFACTURER_CODE Omch
    PLUGIN_CODE Omc1
    FORMATS ${OMNICHAIN_FORMATS}
    PRODUCT_NAME "OmniChain"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES Fx
    AU_MAIN_TYPE kAudioUnitType_Effect
    AU_SANDBOX_SAFE TRUE
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "OmniChain needs audio input to process your guitar or bass."
    LV2URI "https://github.com/davepomerlo/omnichain"
    VST3_AUTO_MANIFEST FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE)

juce_generate_juce_header(OmniChain)

set(OMNICHAIN_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/AudioWatchdog.cpp
    Source/LooperView.cpp
    Source/PracticeView.cpp
    Source/MeterView.cpp
    Source/StageView.cpp
    Source/PackDialog.cpp
    Source/MidiLayoutView.cpp
    Source/PresetPack.cpp
    Source/Presets.cpp
    Source/dsp/EffectInfo.cpp
    Source/dsp/Effects.cpp
    Source/dsp/NamEffect.cpp
    Source/MidiMap.cpp
    Source/I18n.cpp
    Source/Tone3000.cpp
    Source/dsp/Engine.cpp
    Source/dsp/Looper.cpp
    Source/dsp/ToneMatch.cpp
    Source/dsp/MicRoom.cpp
    Source/dsp/IrReverb.cpp
    Source/dsp/SmartPitch.cpp
    Source/dsp/Practice.cpp
    Source/dsp/Meters.cpp)

# Optional "Pick a tone on TONE3000" in NAM / IR slots. It needs a TONE3000 *publishable* key (t3k_pub_..., made in
# tone3000.com > Settings > API). Publishable keys are meant to ship inside apps; never put a secret key (t3k_cs_...)
# here. Empty = the feature is left out and slots only offer the browser link + Downloads inbox. CI passes the
# repository variable TONE3000_CLIENT_ID.
set(OMNICHAIN_TONE3000_CLIENT_ID "" CACHE STRING "TONE3000 publishable key (empty = no in-plugin TONE3000 downloads)")
if(OMNICHAIN_TONE3000_CLIENT_ID MATCHES "^t3k_cs_")
    message(FATAL_ERROR "OMNICHAIN_TONE3000_CLIENT_ID must be the publishable key (t3k_pub_...), not the secret key")
endif()
if(NOT OMNICHAIN_TONE3000_CLIENT_ID MATCHES "^[A-Za-z0-9_.-]*$")
    message(FATAL_ERROR "OMNICHAIN_TONE3000_CLIENT_ID has unexpected characters")
endif()

set(OMNICHAIN_DEFINES
    OMNICHAIN_T3K_CLIENT_ID="${OMNICHAIN_TONE3000_CLIENT_ID}"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0
    JUCE_USE_MP3AUDIOFORMAT=1)   # Tone Match references and Looper imports can be MP3s

target_sources(OmniChain PRIVATE ${OMNICHAIN_SOURCES})
target_compile_definitions(OmniChain PUBLIC ${OMNICHAIN_DEFINES})
target_link_libraries(OmniChain
    PRIVATE juce::juce_audio_utils juce::juce_cryptography nam_core
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags juce::juce_recommended_warning_flags)

# macOS: "OmniChain MIDI", a second Audio Unit registered as a MIDI-controlled effect (aumf), so Logic Pro and
# MainStage send it MIDI and footswitch / pedal mapping works there as in the standalone app.
# Same sound engine and presets; the regular OmniChain AU (aufx) is untouched, so existing projects keep loading it.
if(APPLE)
    juce_add_plugin(OmniChainMIDI
        COMPANY_NAME "OmniChain"
        BUNDLE_ID "com.omnichain.multifx.midi"
        PLUGIN_MANUFACTURER_CODE Omch
        PLUGIN_CODE Omcm
        FORMATS AU
        PRODUCT_NAME "OmniChain MIDI"
        IS_SYNTH FALSE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT FALSE
        IS_MIDI_EFFECT FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS FALSE
        AU_MAIN_TYPE kAudioUnitType_MusicEffect
        AU_SANDBOX_SAFE TRUE
        COPY_PLUGIN_AFTER_BUILD FALSE)
    juce_generate_juce_header(OmniChainMIDI)
    target_sources(OmniChainMIDI PRIVATE ${OMNICHAIN_SOURCES})
    target_compile_definitions(OmniChainMIDI PUBLIC ${OMNICHAIN_DEFINES})
    target_link_libraries(OmniChainMIDI
        PRIVATE juce::juce_audio_utils juce::juce_cryptography nam_core
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags juce::juce_recommended_warning_flags)
endif()

# CLAP (Bitwig, Reaper, FL Studio, Studio One, ...) via clap-juce-extensions (MIT)
#   git clone --recursive https://github.com/free-audio/clap-juce-extensions.git ThirdParty/clap-juce-extensions
#   (pinned in CI to commit 7adee3a, which supports JUCE 7.0.12)
set(CLAP_JUCE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/clap-juce-extensions" CACHE PATH "Path to clap-juce-extensions")
if(EXISTS "${CLAP_JUCE_PATH}/CMakeLists.txt")
    add_subdirectory(${CLAP_JUCE_PATH} clap-juce-extensions EXCLUDE_FROM_ALL)
    clap_juce_extensions_plugin(TARGET OmniChain
        CLAP_ID "com.omnichain.multifx"
        CLAP_FEATURES audio-effect multi-effects distortion delay reverb stereo)
else()
    message(STATUS "clap-juce-extensions not found - skipping the CLAP format")
endif()

# ASIO (Windows standalone app): Steinberg ASIO SDK under its GPLv3 licence option
#   https://download.steinberg.net/sdk_downloads/ASIO-SDK_2.3.4_2025-10-15.zip -> ThirdParty/asiosdk
set(ASIO_SDK_PATH "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/asiosdk" CACHE PATH "Path to the ASIO SDK")
if(WIN32 AND EXISTS "${ASIO_SDK_PATH}/common/iasiodrv.h")
    target_compile_definitions(OmniChain PUBLIC JUCE_ASIO=1)
    target_include_directories(OmniChain PUBLIC "${ASIO_SDK_PATH}/common")
    message(STATUS "ASIO support enabled")
endif()

if(MINGW)
    # Self-contained binaries: no libc++ / pthread DLLs needed on the target machine
    target_link_options(OmniChain_VST3 PRIVATE -static)
    target_link_options(OmniChain_Standalone PRIVATE -static)
    if(TARGET OmniChain_CLAP)
        target_link_options(OmniChain_CLAP PRIVATE -static)
    endif()
endif()

# ---------------------------------------------------------------- optional headless test host
option(OMNICHAIN_TESTS "Build the headless integration test" OFF)
if(OMNICHAIN_TESTS)
    juce_add_console_app(OmniChainHostTest PRODUCT_NAME "OmniChainHostTest")
    juce_generate_juce_header(OmniChainHostTest)
    target_sources(OmniChainHostTest PRIVATE tests/HostTest.cpp
        Source/PluginProcessor.cpp Source/PluginEditor.cpp Source/AudioWatchdog.cpp Source/LooperView.cpp Source/PracticeView.cpp Source/MeterView.cpp Source/StageView.cpp Source/PackDialog.cpp Source/MidiLayoutView.cpp Source/PresetPack.cpp Source/Presets.cpp Source/MidiMap.cpp Source/I18n.cpp Source/Tone3000.cpp
        Source/dsp/EffectInfo.cpp Source/dsp/Effects.cpp Source/dsp/NamEffect.cpp Source/dsp/Engine.cpp Source/dsp/Looper.cpp Source/dsp/ToneMatch.cpp Source/dsp/MicRoom.cpp Source/dsp/IrReverb.cpp Source/dsp/SmartPitch.cpp Source/dsp/Practice.cpp Source/dsp/Meters.cpp)
    target_compile_definitions(OmniChainHostTest PRIVATE JucePlugin_Name="OmniChain"
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_ALSA=0 JUCE_JACK=0 JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_DISPLAY_SPLASH_SCREEN=0 JUCE_USE_MP3AUDIOFORMAT=1)
    target_link_libraries(OmniChainHostTest PRIVATE juce::juce_audio_utils juce::juce_cryptography nam_core juce::juce_recommended_config_flags)

    # draws Latin and Japanese text in both languages and checks the letters have the right shapes
    juce_add_console_app(OmniChainFontTest PRODUCT_NAME "OmniChainFontTest")
    target_sources(OmniChainFontTest PRIVATE tests/FontTest.cpp Source/I18n.cpp)
    target_compile_definitions(OmniChainFontTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
    target_link_libraries(OmniChainFontTest PRIVATE juce::juce_gui_basics juce::juce_recommended_config_flags)

    # loads the real built VST3 like a DAW does and checks a NAM capture and an IR change the sound
    juce_add_console_app(OmniChainPluginTest PRODUCT_NAME "OmniChainPluginTest")
    juce_generate_juce_header(OmniChainPluginTest)
    target_sources(OmniChainPluginTest PRIVATE tests/PluginLoadTest.cpp)
    target_compile_definitions(OmniChainPluginTest PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
        JUCE_ALSA=0 JUCE_JACK=0 JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_DISPLAY_SPLASH_SCREEN=0)
    target_link_libraries(OmniChainPluginTest PRIVATE juce::juce_audio_utils juce::juce_recommended_config_flags)
endif()
