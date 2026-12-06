cmake_minimum_required(VERSION 3.22)
project(VoxDeck VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_subdirectory(libs/JUCE)

# ---- plugin bridge helper: hosts ONE plugin in its own process (Source/BridgeHelper.cpp, Source/Bridge.h).
# A 32-bit configure (build32\, x86 MSVC env - see build.bat) builds only VoxDeckBridge32.exe for 32-bit plugins;
# the normal 64-bit build adds VoxDeckBridge64.exe for "Run in sandbox".
function(voxdeck_add_bridge target)
    juce_add_gui_app(${target}
        PRODUCT_NAME "${target}"
        COMPANY_NAME "VoxDeck"
        ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/Resources/icon-256.png"
        ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/Resources/icon-32.png"
        VERSION 1.2.4)
    juce_generate_juce_header(${target})
    target_sources(${target} PRIVATE Source/BridgeHelper.cpp)
    target_include_directories(${target} PRIVATE Source libs/vst2compat libs/FST)
    target_compile_definitions(${target} PRIVATE
        JUCE_PLUGINHOST_VST3=1
        JUCE_PLUGINHOST_VST=1
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:${target},JUCE_PRODUCT_NAME>"
        JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:${target},JUCE_VERSION>"
        JUCE_DISPLAY_SPLASH_SCREEN=0)
    target_link_libraries(${target} PRIVATE
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_gui_extra
        avrt
        PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)
endfunction()

if(CMAKE_SIZEOF_VOID_P EQUAL 4 OR VOXDECK_BRIDGE_ONLY)
    voxdeck_add_bridge(VoxDeckBridge32)
    return()
endif()

juce_add_gui_app(VoxDeck
    PRODUCT_NAME "VoxDeck"
    COMPANY_NAME "VoxDeck"
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/Resources/icon-256.png"
    ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/Resources/icon-32.png"
    VERSION 1.2.4)

juce_generate_juce_header(VoxDeck)

# The exe icon: JUCE turns the PNGs into icon.ico at configure time and nothing rebuilt the .res when that changed,
# so builds kept an old icon. Re-configure when the PNGs change, and rebuild the resources when the icon or the
# version info changes.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Resources/icon-256.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/Resources/icon-32.png")
set(VOXDECK_RC "${CMAKE_CURRENT_BINARY_DIR}/VoxDeck_artefacts/JuceLibraryCode/VoxDeck_resources.rc")
set_source_files_properties("${VOXDECK_RC}" PROPERTIES OBJECT_DEPENDS
    "${CMAKE_CURRENT_BINARY_DIR}/VoxDeck_artefacts/JuceLibraryCode/icon.ico;${CMAKE_CURRENT_SOURCE_DIR}/Source/VoxDeckVersion.rc")
target_compile_definitions(VoxDeck PRIVATE "JUCE_USER_DEFINED_RC_FILE=\"VoxDeckVersion.rc\"")

juce_add_binary_data(VoxDeckData SOURCES Resources/easter-egg/bird.png)

target_sources(VoxDeck PRIVATE
    Source/Main.cpp
    Source/SplashWindow.cpp
    Source/WinFrame.cpp
    Source/Engine.cpp
    Source/DeviceIO.cpp
    Source/AppCapture.cpp
    Source/AppCaptureTest.cpp
    Source/AppPicker.cpp
    Source/AppMixer.cpp
    Source/EngineApps.cpp
    Source/EngineFix.cpp
    Source/FxChain.cpp
    Source/EffectorLite.cpp
    Source/Soundboard.cpp
    Source/FlpImport.cpp
    Source/FstImport.cpp
    Source/MicPresets.cpp
    Source/MicPresetsUi.cpp
    Source/PresetTest.cpp
    Source/Hotkeys.cpp
    Source/Lab.cpp
    Source/Playlist.cpp
    Source/Mashup.cpp
    Source/MashupUi.cpp
    Source/MashupTest.cpp
    Source/FlUi.cpp
    Source/PlayArea.cpp
    Source/Style.cpp
    Source/Anim.cpp
    Source/VoiceFx.cpp
    Source/SoundFx.cpp
    Source/ProcStats.cpp
    Source/Metronome.cpp
    Source/MainComponent.cpp
    Source/SelfTest.cpp
    Source/CrashHandler.cpp
    Source/Tips.cpp
    Source/Bridge.cpp
    Source/Normalize.cpp
    Source/ClipThat.cpp
    Source/Scenes.cpp
    Source/MicSafety.cpp
    Source/ExtrasUi.cpp
    Source/ExtrasTest.cpp
    Source/QuickFx.cpp
    Source/QuickFxUi.cpp
    Source/QuickFxTest.cpp
    Source/Actions.cpp
    Source/MidiControl.cpp
    Source/RemoteApi.cpp
    Source/ControlUi.cpp
    Source/ControlTest.cpp
    Source/SetupWizard.cpp
    Source/Tour.cpp
    Source/Storage.cpp
    Source/StorageUi.cpp
    Source/VxCore.cpp
    Source/VxUi.cpp
    Source/VxEq.cpp
    Source/VxDynamics.cpp
    Source/VxSpace.cpp
    Source/VxSaturate.cpp
    Source/VxPitch.cpp
    Source/VxDenoise.cpp
    Source/VxVocode.cpp
    Source/MicStarters.cpp
    Source/MicStartersUi.cpp
    Source/MicStartersTest.cpp
    Source/VxSelfTest.cpp
    Source/PluginManager.cpp
    Source/Stems.cpp
    Source/StemsUi.cpp
    Source/CropUi.cpp
    Source/StemsTest.cpp
    Source/Updater.cpp
    Source/UpdaterTest.cpp
    Source/HotkeyTest.cpp)

target_include_directories(VoxDeck PRIVATE Source libs/vst2compat libs/FST)

# RNNoise 0.2 (Xiph, BSD-3-Clause, libs/rnnoise/COPYING) for VX Denoise: portable C + SSE2, built-in model
add_library(rnnoise STATIC
    libs/rnnoise/src/denoise.c
    libs/rnnoise/src/rnn.c
    libs/rnnoise/src/pitch.c
    libs/rnnoise/src/kiss_fft.c
    libs/rnnoise/src/celt_lpc.c
    libs/rnnoise/src/nnet.c
    libs/rnnoise/src/nnet_default.c
    libs/rnnoise/src/parse_lpcnet_weights.c
    libs/rnnoise/src/rnnoise_data.c
    libs/rnnoise/src/rnnoise_tables.c)
target_include_directories(rnnoise PUBLIC libs/rnnoise/include PRIVATE libs/rnnoise/src)
target_compile_definitions(rnnoise PRIVATE OPUS_X86_MAY_HAVE_SSE OPUS_X86_MAY_HAVE_SSE2 _USE_MATH_DEFINES)
set_target_properties(rnnoise PROPERTIES C_STANDARD 11)
if(MSVC)
    target_compile_options(rnnoise PRIVATE /W0)
endif()

# ASIO (Steinberg ASIO SDK 2.3.4, dual-licensed Steinberg / GPLv3 - see libs/asiosdk/common/LICENSE.txt)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/libs/asiosdk/common/iasiodrv.h")
    target_include_directories(VoxDeck PRIVATE libs/asiosdk/common)
    target_compile_definitions(VoxDeck PRIVATE JUCE_ASIO=1)
else()
    target_compile_definitions(VoxDeck PRIVATE JUCE_ASIO=0)
endif()

target_compile_definitions(VoxDeck PRIVATE
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_VST=1
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_USE_WINDOWS_MEDIA_FORMAT=1
    JUCE_USE_FLAC=1
    JUCE_USE_OGGVORBIS=1
    JUCE_WASAPI=1
    JUCE_DIRECTSOUND=0
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:VoxDeck,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:VoxDeck,JUCE_VERSION>"
    JUCE_DISPLAY_SPLASH_SCREEN=0
    VOXDECK_UPDATE_REPO="Cuppaxx/VoxDeck")   # Menu > Check for updates reads this repo's GitHub Releases

target_link_libraries(VoxDeck PRIVATE
    juce::juce_audio_utils
    juce::juce_cryptography
    juce::juce_audio_processors
    juce::juce_audio_formats
    juce::juce_audio_devices
    juce::juce_dsp
    juce::juce_gui_extra
    VoxDeckData
    rnnoise
    ole32 avrt dbghelp winmm
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# ONNX Runtime 1.30.0 (Microsoft, MIT - libs/onnxruntime/LICENSE, ThirdPartyNotices.txt) for the stem separator (Source/Stems.cpp).
# Delay-loaded: VoxDeck starts without the DLL, and Stems.cpp loads ours by full path before first use (System32 has an
# older onnxruntime.dll for Windows ML). Both DLLs are copied next to VoxDeck.exe.
set(VOXDECK_ORT "${CMAKE_CURRENT_SOURCE_DIR}/libs/onnxruntime")
target_include_directories(VoxDeck PRIVATE "${VOXDECK_ORT}/include")
target_link_libraries(VoxDeck PRIVATE "${VOXDECK_ORT}/lib/onnxruntime.lib" delayimp bcrypt)
target_link_options(VoxDeck PRIVATE "/DELAYLOAD:onnxruntime.dll")
add_custom_command(TARGET VoxDeck POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${VOXDECK_ORT}/lib/onnxruntime.dll" "$<TARGET_FILE_DIR:VoxDeck>/onnxruntime.dll"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${VOXDECK_ORT}/lib/onnxruntime_providers_shared.dll" "$<TARGET_FILE_DIR:VoxDeck>/onnxruntime_providers_shared.dll")

# x64 build of the bridge helper ("Run in sandbox"); copied next to VoxDeck.exe so --selftest finds it
voxdeck_add_bridge(VoxDeckBridge64)
add_dependencies(VoxDeck VoxDeckBridge64)
add_custom_command(TARGET VoxDeckBridge64 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:VoxDeck>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:VoxDeckBridge64>" "$<TARGET_FILE_DIR:VoxDeck>/VoxDeckBridge64.exe")

# ---- "VoxDeck Fixer" (tools/fixer/fixer.cpp): a tiny plain-Win32 exe (no JUCE, static CRT) to send to a friend. One
# double-click closes Voicemeeter (asks first), closes VoxDeck (VoxDeck.exe --quit) and restarts it with --fix-setup,
# which runs Menu > Fix my setup automatically without asking again. Output: build\fixer\VoxDeck Fixer.exe;
# -DVOXDECK_EXTRA_FIXER="<Name> Fixer" also builds a renamed copy. Guarded: the source zip the installer ships has no tools\ folder.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/fixer/fixer.cpp")
    set(VOXDECK_FIXER_RC "${CMAKE_CURRENT_BINARY_DIR}/fixer/fixer_icon.rc")
    file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/installer/VoxDeck.ico" VOXDECK_FIXER_ICO)
    file(CONFIGURE OUTPUT "${VOXDECK_FIXER_RC}" CONTENT "1 ICON \"${VOXDECK_FIXER_ICO}\"\n")   # rewritten only when it changes
    function(voxdeck_add_fixer target display_name output_name)
        add_executable(${target} WIN32 tools/fixer/fixer.cpp tools/fixer/fixer.manifest "${VOXDECK_FIXER_RC}")
        target_compile_definitions(${target} PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
            "FIXER_NAME=\"${display_name}\""
            "FIXER_MIN_VERSION=\"1.2.4\"")   # the first VoxDeck with --quit / --fix-setup
        target_link_libraries(${target} PRIVATE user32 shell32 advapi32 version urlmon)
        set_target_properties(${target} PROPERTIES
            OUTPUT_NAME "${output_name}"
            MSVC_RUNTIME_LIBRARY "MultiThreaded"   # /MT: one exe, nothing to install
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/fixer")
        if(MSVC)
            target_compile_options(${target} PRIVATE /W4 /O1)
        endif()
    endfunction()
    voxdeck_add_fixer(VoxDeckFixer "VoxDeck Fixer" "VoxDeck Fixer")
    if(VOXDECK_EXTRA_FIXER)
        string(MAKE_C_IDENTIFIER "${VOXDECK_EXTRA_FIXER}" VOXDECK_EXTRA_FIXER_TARGET)
        voxdeck_add_fixer(${VOXDECK_EXTRA_FIXER_TARGET} "${VOXDECK_EXTRA_FIXER}" "${VOXDECK_EXTRA_FIXER}")
    endif()
endif()

# "VoxDeck Audio Doctor": double-click to see the Windows audio defaults VoxDeck can't see (default playback + the
# separate communication default, default microphone, what every program plays on, and whether VB-CABLE / Voicemeeter /
# VoxDeck are present), write a plain-English report to the Desktop + clipboard, and - only if asked, one step at a
# time - set the Windows default output/mic back to a REAL device (never a virtual cable) via IPolicyConfig.
# --dryrun = change nothing (prints "WOULD set ..."); --report-only = just write the report. Output:
# build\doctor\VoxDeck Audio Doctor.exe; -DVOXDECK_EXTRA_DOCTOR="<Name>" also builds a renamed copy. Guarded the same
# way as the fixer: the source zip the installer ships has no tools\ folder.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/doctor/doctor.cpp")
    set(VOXDECK_DOCTOR_RC "${CMAKE_CURRENT_BINARY_DIR}/doctor/doctor_icon.rc")
    file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/installer/VoxDeck.ico" VOXDECK_DOCTOR_ICO)
    file(CONFIGURE OUTPUT "${VOXDECK_DOCTOR_RC}" CONTENT "1 ICON \"${VOXDECK_DOCTOR_ICO}\"\n")   # rewritten only when it changes
    function(voxdeck_add_doctor target display_name output_name)
        add_executable(${target} WIN32 tools/doctor/doctor.cpp tools/doctor/doctor.manifest "${VOXDECK_DOCTOR_RC}")
        target_compile_definitions(${target} PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
            "DOCTOR_NAME=\"${display_name}\"")
        target_link_libraries(${target} PRIVATE ole32 oleaut32 user32 shell32 advapi32 version)
        set_target_properties(${target} PROPERTIES
            OUTPUT_NAME "${output_name}"
            MSVC_RUNTIME_LIBRARY "MultiThreaded"   # /MT: one exe, nothing to install
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/doctor")
        if(MSVC)
            target_compile_options(${target} PRIVATE /W4 /O1)
        endif()
    endfunction()
    voxdeck_add_doctor(VoxDeckAudioDoctor "VoxDeck Audio Doctor" "VoxDeck Audio Doctor")
    if(VOXDECK_EXTRA_DOCTOR)
        string(MAKE_C_IDENTIFIER "${VOXDECK_EXTRA_DOCTOR}" VOXDECK_EXTRA_DOCTOR_TARGET)
        voxdeck_add_doctor(${VOXDECK_EXTRA_DOCTOR_TARGET} "${VOXDECK_EXTRA_DOCTOR}" "${VOXDECK_EXTRA_DOCTOR}")
    endif()
endif()
