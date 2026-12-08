cmake_minimum_required(VERSION 3.22)

# The version. Release builds pass the release tag (e.g. -DLIVEDAW_VERSION=v0.1.1-beta.2):
# its numeric part becomes the CMake/JUCE version (Windows version info, Info.plist), and
# the full string is what the app shows (about box, SETUP, log) as JUCE_APPLICATION_VERSION_STRING.
set(LIVEDAW_DEFAULT_VERSION 0.4.0)
set(LIVEDAW_VERSION "" CACHE STRING "Version to stamp, e.g. 0.1.1-beta.2 or v0.1.1-beta.2 (default: ${LIVEDAW_DEFAULT_VERSION})")
if(LIVEDAW_VERSION)
    string(REGEX REPLACE "^[vV]" "" LIVEDAW_VERSION_STRING "${LIVEDAW_VERSION}")
    if(NOT LIVEDAW_VERSION_STRING MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)([-+][0-9A-Za-z.+-]*)?$")
        message(FATAL_ERROR "LIVEDAW_VERSION '${LIVEDAW_VERSION}' is not MAJOR.MINOR.PATCH[-suffix]")
    endif()
    set(LIVEDAW_VERSION_NUMBER "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.${CMAKE_MATCH_3}")
else()
    set(LIVEDAW_VERSION_STRING ${LIVEDAW_DEFAULT_VERSION})
    set(LIVEDAW_VERSION_NUMBER ${LIVEDAW_DEFAULT_VERSION})
endif()

# std::atomic::wait (used by the realtime worker pool) needs macOS 11+. Set before
# project() so the toolchain picks it up.
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
endif()

project(LiveDAW VERSION ${LIVEDAW_VERSION_NUMBER} LANGUAGES C CXX)
message(STATUS "Sidecar version ${LIVEDAW_VERSION_STRING}")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(MSVC)
    # Static runtime: the .exe runs on any Windows PC without the VC++ redistributable.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

#-------------------------------------------------------------------------------
# Options
#-------------------------------------------------------------------------------
option(LIVEDAW_BUILD_TESTS "Build the unit test runner" ON)
set(LIVEDAW_JUCE_DIR "" CACHE PATH "Path to a local JUCE checkout (otherwise JUCE is fetched)")
set(LIVEDAW_JUCE_TAG "8.0.15" CACHE STRING "JUCE git tag to fetch when LIVEDAW_JUCE_DIR is empty")
# Precompiled JUCE and standard headers: a change to a widely used header of ours rebuilds
# far faster. On for Visual Studio; off elsewhere until it's been tried on those compilers.
if(MSVC)
    option(LIVEDAW_PCH "Precompile the JUCE and standard library headers" ON)
else()
    option(LIVEDAW_PCH "Precompile the JUCE and standard library headers" OFF)
endif()
# Link-time optimisation: what releases want, and by far the slowest part of a build. The
# "dev" preset (CMakePresets.json) turns it off for building and testing while working.
option(LIVEDAW_LTO "Link-time optimisation in Release builds" ON)
if(MSVC AND LIVEDAW_LTO)
    add_link_options("$<$<CONFIG:Release>:/CGTHREADS:8>") # the link's code generation: as many threads as it takes
endif()
option(LIVEDAW_ASIO "Windows only: enable ASIO (uses the ASIO SDK bundled with JUCE, GPLv3)" ON)
set(LIVEDAW_ASIO_SDK_DIR "" CACHE PATH "Windows only, optional: use this ASIO SDK instead of JUCE's bundled copy")
set(LIVEDAW_VST2_SDK_DIR "" CACHE PATH "Optional: path to a legacy VST2 SDK (enables VST2 hosting)")
set(LIVEDAW_SANITIZE "" CACHE STRING "Build with sanitizers (GCC/Clang), e.g. 'address,undefined' or 'thread'")

if(LIVEDAW_SANITIZE AND NOT MSVC)
    add_compile_options(-fsanitize=${LIVEDAW_SANITIZE} -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
    add_link_options(-fsanitize=${LIVEDAW_SANITIZE})
endif()

#-------------------------------------------------------------------------------
# JUCE
#-------------------------------------------------------------------------------
if(LIVEDAW_JUCE_DIR)
    add_subdirectory(${LIVEDAW_JUCE_DIR} ${CMAKE_BINARY_DIR}/JUCE EXCLUDE_FROM_ALL)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        ${LIVEDAW_JUCE_TAG}
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()
if(WIN32)
    # The web remote's clicks reach a covered or minimised window (cmake/PatchJuce.cmake).
    # A local JUCE checkout is left as it is unless it already has the change.
    include(cmake/PatchJuce.cmake)
    if(LIVEDAW_JUCE_DIR)
        file(STRINGS "${LIVEDAW_JUCE_DIR}/modules/juce_gui_basics/native/juce_Windowing_windows.cpp" sidecar_marker REGEX "sidecarIgnoreWindowOverlap")
        if(sidecar_marker)
            set(LIVEDAW_JUCE_OVERLAP_PATCH TRUE)
        endif()
    else()
        sidecar_patch_juce("${juce_SOURCE_DIR}" LIVEDAW_JUCE_OVERLAP_PATCH)
    endif()
    if(LIVEDAW_JUCE_OVERLAP_PATCH)
        add_compile_definitions(LIVEDAW_JUCE_OVERLAP_PATCH=1)
    endif()
endif()

#-------------------------------------------------------------------------------
# Rust engine (rust/): DSP, mixing, routing and stability core, linked as a
# static library through a C ABI (rust/crates/livedaw-ffi/include/livedaw_engine.h)
#-------------------------------------------------------------------------------
include(FetchContent)
FetchContent_Declare(Corrosion
    GIT_REPOSITORY https://github.com/corrosion-rs/corrosion.git
    GIT_TAG        v0.6.1
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(Corrosion)

corrosion_import_crate(MANIFEST_PATH rust/Cargo.toml CRATES livedaw-ffi CRATE_TYPES staticlib)
target_include_directories(livedaw_ffi INTERFACE ${CMAKE_SOURCE_DIR}/rust/crates/livedaw-ffi/include)

if(MSVC)
    # Match the app's static C runtime (portable .exe).
    corrosion_add_target_rustflags(livedaw_ffi -Ctarget-feature=+crt-static)
endif()

if(APPLE)
    # The Rust library asks for -lSystem, which the toolchain links anyway, and Xcode 15's
    # linker warns about the duplicate: quiet that where the linker knows the flag.
    include(CheckLinkerFlag)
    check_linker_flag(CXX "LINKER:-no_warn_duplicate_libraries" LIVEDAW_LD_NO_WARN_DUPLICATES)
    if(LIVEDAW_LD_NO_WARN_DUPLICATES)
        target_link_options(livedaw_ffi INTERFACE "LINKER:-no_warn_duplicate_libraries")
    endif()
endif()

#-------------------------------------------------------------------------------
# Shared engine sources + JUCE configuration (used by the app and the tests)
#-------------------------------------------------------------------------------
set(LIVEDAW_ENGINE_SOURCES
    src/engine/FxSlots.cpp
    src/engine/usbaudio/UsbAndroid.cpp
    src/engine/usbaudio/UsbDescriptors.cpp
    src/engine/usbaudio/UsbFs.cpp
    src/engine/usbaudio/UsbPlayer.cpp
    src/engine/usbaudio/UsbStream.cpp
    src/engine/InterfacePatch.cpp
    src/engine/Models.cpp
    src/engine/Strip.cpp
    src/engine/MixerEngine.cpp
    src/engine/PluginChain.cpp
    src/engine/PluginHost.cpp
    src/engine/PluginScanner.cpp
    src/engine/SandboxedPlugin.cpp
    src/sandbox/SandboxShared.cpp
    src/engine/ConsoleState.cpp
    src/engine/Layers.cpp
    src/engine/Show.cpp
    src/engine/Benchmark.cpp
    src/engine/AudioFileFormat.cpp
    src/engine/Recorder.cpp
    src/engine/UsbRecorder.cpp
    src/engine/VirtualAudioDevice.cpp
    src/engine/VirgilAudioDevice.cpp
    src/engine/VirgilPlusDevice.cpp
    src/engine/WingRemote.cpp
    src/engine/WebRemote.cpp
    src/engine/Updater.cpp)

# MIDI remote control and DAW remote control (MCU / HUI).
list(APPEND LIVEDAW_ENGINE_SOURCES
    src/engine/DawRemote.cpp
    src/engine/FaderLaw.cpp
    src/engine/MidiPorts.cpp
    src/engine/MidiProtocol.cpp
    src/engine/MidiRemote.cpp
    src/engine/ProMixMidi.cpp
    src/engine/Y02RMidi.cpp
    src/engine/SqMidi.cpp
    src/engine/Y01VMidi.cpp
    src/engine/Dm2000Midi.cpp
    src/engine/X32Midi.cpp)

# The multitrack project model (no UI), shared by the app and the tests.
set(LIVEDAW_DAW_SOURCES
    src/daw/Project.cpp
    src/daw/TimeGrid.cpp
    src/daw/AudioFiles.cpp
    src/daw/Session.cpp)

# Linked after JUCE's recommended warnings so these flags come last on the command line.
add_library(livedaw_warning_overrides INTERFACE)
if(NOT MSVC)
    # Exact float comparisons are intentional (e.g. skipping unity/zero gain ramps).
    target_compile_options(livedaw_warning_overrides INTERFACE -Wno-float-equal)
endif()

#-------------------------------------------------------------------------------
# Virgil's client library (third_party/virgil, see its README.md): the Virgil network
# soundcard as an audio device type of Sidecar's own (src/engine/VirgilAudioDevice.cpp),
# no ASIO in between. Windows, macOS and Linux.
#-------------------------------------------------------------------------------
if(NOT ANDROID AND NOT IOS)
    find_package(Threads REQUIRED)
    add_library(sidecar_virgil STATIC
        third_party/virgil/src/client.cpp
        third_party/virgil/src/platform.cpp
        third_party/virgil/src/resampler.cpp
        third_party/virgil/src/shm.cpp)
    target_include_directories(sidecar_virgil PUBLIC ${CMAKE_SOURCE_DIR}/third_party/virgil/include)
    target_compile_features(sidecar_virgil PUBLIC cxx_std_17)
    target_link_libraries(sidecar_virgil PUBLIC Threads::Threads)
    if(WIN32)
        target_compile_definitions(sidecar_virgil PRIVATE NOMINMAX _WIN32_WINNT=0x0A00 _CRT_SECURE_NO_WARNINGS)
        target_link_libraries(sidecar_virgil PUBLIC avrt winmm advapi32)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_libraries(sidecar_virgil PUBLIC rt)
    endif()
endif()

function(livedaw_configure_juce_target target)
    target_include_directories(${target} PRIVATE ${CMAKE_SOURCE_DIR}/src)
    if(TARGET sidecar_virgil)
        target_link_libraries(${target} PRIVATE sidecar_virgil)
        target_compile_definitions(${target} PRIVATE LIVEDAW_VIRGIL=1)
    endif()

    target_compile_definitions(${target} PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_STRICT_REFCOUNTEDPOINTER=1
        # Android has no VST3 or LV2 plugins: the console's own processing only.
        JUCE_PLUGINHOST_VST3=$<IF:$<PLATFORM_ID:Android>,0,1>
        JUCE_PLUGINHOST_LV2=$<IF:$<PLATFORM_ID:Android>,0,1>
        JUCE_USE_FLAC=1                 # imported into recording projects
        JUCE_USE_MP3AUDIOFORMAT=1
        JUCE_USE_OGGVORBIS=0
        JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:${target},JUCE_PRODUCT_NAME>"
        JUCE_APPLICATION_VERSION_STRING="${LIVEDAW_VERSION_STRING}")

    if(APPLE)
        target_compile_definitions(${target} PRIVATE JUCE_PLUGINHOST_AU=1)
    endif()

    if(UNIX AND NOT APPLE)
        # ALSA is on by default in JUCE; JACK is enabled as a bonus for pro Linux setups.
        target_compile_definitions(${target} PRIVATE JUCE_ALSA=1 JUCE_JACK=1)
    endif()

    if(WIN32)
        target_compile_definitions(${target} PRIVATE JUCE_WASAPI=1 JUCE_DIRECTSOUND=1)

        if(LIVEDAW_ASIO)
            # JUCE 8.0.11+ ships the ASIO SDK headers (Steinberg relicensed them under GPLv3).
            target_compile_definitions(${target} PRIVATE JUCE_ASIO=1)

            if(LIVEDAW_ASIO_SDK_DIR)
                target_compile_definitions(${target} PRIVATE JUCE_ASIO_USE_EXTERNAL_SDK=1)
                target_include_directories(${target} PRIVATE
                    "${LIVEDAW_ASIO_SDK_DIR}/common"
                    "${LIVEDAW_ASIO_SDK_DIR}/host"
                    "${LIVEDAW_ASIO_SDK_DIR}/host/pc")
            endif()
        endif()
    endif()

    if(LIVEDAW_VST2_SDK_DIR)
        juce_set_vst2_sdk_path(${LIVEDAW_VST2_SDK_DIR})
        target_compile_definitions(${target} PRIVATE JUCE_PLUGINHOST_VST=1)
    endif()

    target_link_libraries(${target}
        PRIVATE
            livedaw_ffi
            juce::juce_audio_utils
            juce::juce_audio_devices
            juce::juce_audio_processors
            juce::juce_dsp
            juce::juce_cryptography     # the updater's SHA-256 check of a download (src/engine/Updater.cpp)
        PUBLIC
            juce::juce_recommended_config_flags
            $<$<BOOL:${LIVEDAW_LTO}>:juce::juce_recommended_lto_flags>
            juce::juce_recommended_warning_flags
            livedaw_warning_overrides)

    if(LIVEDAW_PCH)
        target_precompile_headers(${target} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:${CMAKE_SOURCE_DIR}/src/PrecompiledHeader.h>")
        # JUCE's own module files set macros before their headers: they can't start from it.
        if(LIVEDAW_JUCE_DIR)
            set(juce_modules "${LIVEDAW_JUCE_DIR}/modules")
        else()
            set(juce_modules "${juce_SOURCE_DIR}/modules")
        endif()
        file(GLOB juce_module_sources "${juce_modules}/*/*.cpp" "${juce_modules}/*/*.mm")
        set_source_files_properties(${juce_module_sources} TARGET_DIRECTORY ${target} PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
        # The USB driver's Android side asks for JUCE's JNI helpers before juce_core.h.
        set_source_files_properties(src/engine/usbaudio/UsbAndroid.cpp TARGET_DIRECTORY ${target} PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
    endif()
endfunction()

# Debug symbols on a test program. Without link-time optimisation it's for speed: symbols in
# the object files, no PDB server to queue for, an incremental link.
function(livedaw_add_symbols target)
    if(NOT MSVC)
        return()
    endif()
    if(LIVEDAW_LTO)
        target_compile_options(${target} PRIVATE /Zi)
        target_link_options(${target} PRIVATE /DEBUG /OPT:REF /OPT:ICF)
    else()
        target_compile_options(${target} PRIVATE /Z7)
        target_link_options(${target} PRIVATE /DEBUG:FASTLINK /INCREMENTAL /OPT:NOREF /OPT:NOICF)
    endif()
endfunction()

#-------------------------------------------------------------------------------
# Application
#-------------------------------------------------------------------------------
set(LIVEDAW_PLIST_EXTRAS "<plist version=\"1.0\"><dict>
<key>LSMinimumSystemVersion</key><string>${CMAKE_OSX_DEPLOYMENT_TARGET}</string>
<key>LSApplicationCategoryType</key><string>public.app-category.music</string>
</dict></plist>")

# The icon (resources/icon, made by packaging/make_icon.py): JUCE turns
# ICON_BIG/ICON_SMALL into the .icns (macOS) and the .exe icon (Windows).
juce_add_gui_app(LiveDAW
    PRODUCT_NAME "Sidecar"
    COMPANY_NAME "Sidecar"
    COMPANY_COPYRIGHT "Copyright (C) Sidecar contributors. Licensed under the GNU AGPLv3."
    BUNDLE_ID "org.sidecar.app"
    VERSION ${PROJECT_VERSION}
    ICON_BIG ${CMAKE_SOURCE_DIR}/resources/icon/sidecar-1024.png
    ICON_SMALL ${CMAKE_SOURCE_DIR}/resources/icon/sidecar-256.png
    PLIST_TO_MERGE "${LIVEDAW_PLIST_EXTRAS}"
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Sidecar needs access to your audio inputs to mix them.")

# The UI (the app and the monkey test, SidecarMonkey, build it).
set(LIVEDAW_UI_SOURCES
    src/ui/LookAndFeel.cpp
    src/ui/Icons.cpp
    src/ui/Knobs.cpp
    src/ui/ModelParams.cpp
    src/ui/Faceplate.cpp
    src/ui/FaceplateDraw.cpp
    src/ui/FaceplateDesigns.cpp
    src/ui/FaceplateDevices.cpp
    src/ui/MeterComponent.cpp
    src/ui/PluginMenu.cpp
    src/ui/PluginChainView.cpp
    src/ui/PluginChainWindow.cpp
    src/ui/PluginOverviewWindow.cpp
    src/ui/PluginPictures.cpp
    src/ui/FaderStrip.cpp
    src/ui/Scribble.cpp
    src/ui/FaderSection.cpp
    src/ui/ResponseGraph.cpp
    src/ui/DynamicsGraph.cpp
    src/ui/ChainSummary.cpp
    src/ui/HomeScreens.cpp
    src/ui/HomePage.cpp
    src/ui/EffectsPage.cpp
    src/ui/MetersPage.cpp
    src/ui/RoutingPage.cpp
    src/ui/SetupPage.cpp
    src/ui/LibraryPage.cpp
    src/ui/UtilityPage.cpp
    src/ui/ShowPanel.cpp
    src/ui/ScopeWindow.cpp
    src/ui/ViewPages.cpp
    src/ui/PaintHash.cpp
    src/ui/MainDisplay.cpp
    src/ui/SurfaceSections.cpp
    src/ui/daw/DawCommon.cpp
    src/ui/daw/DawTimeline.cpp
    src/ui/daw/DawTracks.cpp
    src/ui/daw/DawEditor.cpp
    src/ui/daw/RecorderPage.cpp
    src/ui/UsbRecorderPage.cpp
    src/ui/WingPopups.cpp
    src/ui/SurfaceParts.cpp
    src/ui/StartupNotice.cpp
    src/ui/UpdateFlow.cpp
    src/ui/MixerChooser.cpp
    src/ui/CustomControlsPage.cpp
    src/ui/MonitorsPage.cpp
    src/ui/FourChannelSection.cpp
    src/ui/CompactSection.cpp
    src/ui/RackSection.cpp
    src/ui/WebMirror.cpp
    src/ui/MainComponent.cpp
    src/ui/WingSurface.cpp
    src/ui/UniversalSkin.cpp
    src/ui/X32ChannelSection.cpp
    src/ui/X32MonitorSection.cpp
    src/ui/X32AssignSection.cpp
    src/ui/X32Display.cpp
    src/ui/X32SceneFiles.cpp
    src/ui/X32Surface.cpp
    src/ui/ProMixSurface.cpp
    src/ui/Y02RSurface.cpp
    src/ui/Y01VSurface.cpp
    src/ui/DLiveSurface.cpp
    src/ui/DLiveC3500Surface.cpp
    src/ui/DLiveScreens.cpp
    src/ui/DLivePages.cpp
    src/ui/DLiveSetupPages.cpp
    src/ui/Pro2Surface.cpp
    src/ui/Pro2Screen.cpp
    src/ui/PaintSignature.cpp
    src/ui/Dm2000Surface.cpp
    src/ui/AnalogSurface.cpp
    src/ui/Xenyx1202Surface.cpp
    src/ui/PluginHostSurface.cpp
    src/ui/PluginHostRack.cpp
    src/ui/PluginHostRouting.cpp
    src/ui/PluginHostScenes.cpp
    src/ui/PluginHostControl.cpp
    src/ui/PluginHostControlPage.cpp
    src/ui/PluginHostOverview.cpp
    src/ui/PluginHostBrowser.cpp
    src/ui/PluginHostSystem.cpp
    src/ui/ConsoleTape.cpp
    src/ui/Dm2000Display.cpp
    src/ui/Sq5Surface.cpp
    src/ui/Sq5Display.cpp
    src/ui/Sq5Screens.cpp
    src/ui/HardwareLook.cpp
    src/ui/universal/Theme.cpp
    src/ui/universal/Widgets.cpp
    src/ui/universal/MixerView.cpp
    src/ui/universal/ChannelPanel.cpp
    src/ui/universal/ValueControls.cpp
    src/ui/universal/BlockEditor.cpp
    src/ui/universal/BlockPicture.cpp
    src/ui/universal/LayerEditor.cpp
    src/ui/universal/ChainList.cpp
    src/ui/universal/PluginBlockCard.cpp
    src/ui/universal/HostRackPanel.cpp
    src/ui/universal/SendsPanel.cpp
    src/ui/universal/Groups.cpp
    src/ui/universal/StripPanel.cpp
    src/ui/universal/ControlsView.cpp
    src/ui/universal/RemotePanel.cpp
    src/ui/universal/Inspector.cpp
    src/ui/universal/PatchGrid.cpp
    src/ui/universal/RoutingView.cpp
    src/ui/universal/FxRackView.cpp
    src/ui/universal/MonitorView.cpp
    src/ui/universal/ScenesView.cpp
    src/ui/universal/ScopeEditor.cpp
    src/ui/universal/LibraryView.cpp
    src/ui/universal/RecorderView.cpp
    src/ui/universal/ScreenTheme.cpp
    src/ui/universal/SetupView.cpp
    src/ui/universal/CopyFromPanel.cpp
    src/ui/universal/BenchmarkPanel.cpp
    src/ui/universal/MixerConfigPanel.cpp
    src/ui/MidiRemoteUi.cpp
    src/ui/AudioDeviceChooser.cpp
    src/ui/DawSurface.cpp)

target_sources(LiveDAW PRIVATE src/Main.cpp ${LIVEDAW_ENGINE_SOURCES} ${LIVEDAW_DAW_SOURCES} ${LIVEDAW_UI_SOURCES})

livedaw_configure_juce_target(LiveDAW)

# Barlow Condensed and Barlow Semi Condensed (SIL Open Font License,
# resources/fonts/OFL.txt): DIN-style faces like the WING's. The semi-condensed
# cut matches the width of the console's screen font; the surface print stays
# condensed.
juce_add_binary_data(LiveDAWResources SOURCES
    resources/fonts/BarlowCondensed-Medium.ttf
    resources/fonts/BarlowCondensed-SemiBold.ttf
    resources/fonts/BarlowSemiCondensed-Medium.ttf
    resources/fonts/BarlowSemiCondensed-SemiBold.ttf
    resources/fonts/PatrickHand-Regular.ttf
    resources/chooser/wing.png
    resources/chooser/universal.png
    resources/chooser/x32.png
    resources/chooser/promix.png
    resources/chooser/y02r.png
    resources/chooser/sq5.png
    resources/chooser/y01v.png
    resources/chooser/dlive.png
    resources/chooser/dm2000.png
    resources/chooser/pro2.png
    resources/chooser/xenyx1202.png
    resources/chooser/pluginhost.png
    resources/icon/sidecar-256.png)   # the window icon on Linux; chooser/: the start-up tiles (scripts/make_chooser_pictures.py)
target_link_libraries(LiveDAW PRIVATE LiveDAWResources)

if(ANDROID)
    # JUCE's Java side (com.rmsl.juce.Java) loads the app as libjuce_jni.so;
    # packaging/android/build-android.ps1 puts it in the APK.
    set_target_properties(LiveDAW PROPERTIES OUTPUT_NAME juce_jni)
    # JUCE's activity calls appOnResume and appNewIntent, which JUCE registers only for the
    # activity named here and only with its notification code built in (as the Projucer
    # sets them). Sidecar sends no notifications.
    target_compile_definitions(LiveDAW PRIVATE
        JUCE_PUSH_NOTIFICATIONS=1
        JUCE_PUSH_NOTIFICATIONS_ACTIVITY="com/rmsl/juce/JuceActivity")
    # The window draws through OpenGL ES (src/Main.cpp): a tablet's CPU can't fill its screen.
    # AAudio: the USB driver's real-time callback (src/engine/usbaudio/UsbPlayer.cpp).
    target_link_libraries(LiveDAW PRIVATE juce::juce_opengl aaudio)
endif()

#-------------------------------------------------------------------------------
# Plugin sandbox helper (src/sandbox): Sidecar starts one SidecarPluginHost per
# sandboxed plugin. It ships next to the app's executable (Linux, Windows) or in
# Sidecar.app/Contents/Helpers (macOS); the build copies it there. Android has no
# plugins and can't start a helper program, so it has no helper.
#-------------------------------------------------------------------------------
if(NOT ANDROID)
set(LIVEDAW_HELPER_PLIST_EXTRAS "<plist version=\"1.0\"><dict>
<key>LSMinimumSystemVersion</key><string>${CMAKE_OSX_DEPLOYMENT_TARGET}</string>
<key>LSUIElement</key><true/>
</dict></plist>")

juce_add_gui_app(SidecarPluginHost
    PRODUCT_NAME "SidecarPluginHost"
    COMPANY_NAME "Sidecar"
    COMPANY_COPYRIGHT "Copyright (C) Sidecar contributors. Licensed under the GNU AGPLv3."
    BUNDLE_ID "org.sidecar.pluginhost"
    VERSION ${PROJECT_VERSION}
    PLIST_TO_MERGE "${LIVEDAW_HELPER_PLIST_EXTRAS}")

target_sources(SidecarPluginHost PRIVATE
    src/sandbox/HostProcess.cpp
    src/sandbox/SandboxShared.cpp
    src/sandbox/TestPlugins.cpp)
target_include_directories(SidecarPluginHost PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(SidecarPluginHost PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_LV2=1
    JUCE_APPLICATION_NAME_STRING="SidecarPluginHost"
    JUCE_APPLICATION_VERSION_STRING="${LIVEDAW_VERSION_STRING}")
if(APPLE)
    target_compile_definitions(SidecarPluginHost PRIVATE JUCE_PLUGINHOST_AU=1)
endif()
if(LIVEDAW_VST2_SDK_DIR)
    target_compile_definitions(SidecarPluginHost PRIVATE JUCE_PLUGINHOST_VST=1)
endif()
target_link_libraries(SidecarPluginHost
    PRIVATE
        juce::juce_audio_processors
    PUBLIC
        juce::juce_recommended_config_flags
        $<$<BOOL:${LIVEDAW_LTO}>:juce::juce_recommended_lto_flags>
        juce::juce_recommended_warning_flags
        livedaw_warning_overrides)
if(APPLE)
    # AU plugin editors (AUGenericView); the app gets it through juce_audio_utils.
    target_link_libraries(SidecarPluginHost PRIVATE "-framework CoreAudioKit")
endif()

add_dependencies(LiveDAW SidecarPluginHost)
if(APPLE)
    add_custom_command(TARGET SidecarPluginHost POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:LiveDAW>/Helpers"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "$<TARGET_BUNDLE_DIR:SidecarPluginHost>"
                "$<TARGET_BUNDLE_CONTENT_DIR:LiveDAW>/Helpers/SidecarPluginHost.app"
        VERBATIM)
else()
    add_custom_command(TARGET SidecarPluginHost POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:LiveDAW>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:SidecarPluginHost>" "$<TARGET_FILE_DIR:LiveDAW>"
        VERBATIM)
endif()
endif() # NOT ANDROID

#-------------------------------------------------------------------------------
# Tests
#-------------------------------------------------------------------------------
if(LIVEDAW_BUILD_TESTS)
    enable_testing()

    juce_add_console_app(LiveDAWTests PRODUCT_NAME "LiveDAW Tests")
    target_sources(LiveDAWTests PRIVATE
        tests/TestMain.cpp
        tests/EngineTests.cpp
        tests/ConsoleTests.cpp
        tests/ShowTests.cpp
        tests/StabilityTests.cpp
        tests/PluginHostingTests.cpp
        tests/PluginChainTests.cpp
        tests/LayerTests.cpp
        tests/DeviceTests.cpp
        tests/RecorderTests.cpp
        tests/UsbRecorderTests.cpp
        tests/UsbAudioTests.cpp
        tests/VirgilDeviceTests.cpp
        tests/DawTests.cpp
        tests/WingTests.cpp
        tests/WebTests.cpp
        tests/RoutingTests.cpp
        tests/HoldToSwitchTests.cpp
        tests/MeterTests.cpp
        tests/SurfaceLayoutTests.cpp
        tests/ConsoleRulesTests.cpp
        tests/SandboxTests.cpp
        tests/RealPluginTests.cpp
        tests/WindowTests.cpp
        tests/UpdaterTests.cpp
        src/sandbox/TestPlugins.cpp
        ${LIVEDAW_ENGINE_SOURCES}
        ${LIVEDAW_DAW_SOURCES}
        ${LIVEDAW_UI_SOURCES}) # the whole UI, as the app has it: every screen can be tested
    livedaw_configure_juce_target(LiveDAWTests)
    target_link_libraries(LiveDAWTests PRIVATE LiveDAWResources) # the screen fonts (the plugin chain view)
    # Symbols, so the stack a crash prints (tests/TestMain.cpp) names the functions.
    livedaw_add_symbols(LiveDAWTests)
    if(MSVC)
        # UniversalUiTests::runTest is one very long function: its frame wants more than the default 1 MB
        target_link_options(LiveDAWTests PRIVATE /STACK:16777216)
    endif()

    # The sandbox tests start the real helper (with its test plugins).
    add_dependencies(LiveDAWTests SidecarPluginHost)
    target_compile_definitions(LiveDAWTests PRIVATE LIVEDAW_TEST_PLUGIN_HOST="$<TARGET_FILE:SidecarPluginHost>")

    add_test(NAME LiveDAWTests COMMAND LiveDAWTests)

    # MIDI remote control and DAW remote control.
    target_sources(LiveDAWTests PRIVATE tests/MidiTests.cpp)

    # The processing models' front panels (FX rack devices, dynamics, EQs).
    target_sources(LiveDAWTests PRIVATE tests/FaceplateTests.cpp)

    # The WING surface's screens and pages.
    target_sources(LiveDAWTests PRIVATE tests/WingUiTests.cpp)

    # The SQ-5's touchscreen.
    target_sources(LiveDAWTests PRIVATE tests/Sq5Tests.cpp)

    # The X32 surface's display (SETUP > global, the USB recorder).
    target_sources(LiveDAWTests PRIVATE tests/X32UiTests.cpp)

    # The Universal Mixer's interface (src/ui/universal).
    target_sources(LiveDAWTests PRIVATE
        tests/UniversalUiTests.cpp
        tests/PluginHostTests.cpp
        tests/BenchmarkTests.cpp
        tests/PaintBenchTests.cpp
        tests/StartupBenchTests.cpp
        tests/ScreenshotTests.cpp)

    # The surface's scribble strip LCDs.
    target_sources(LiveDAWTests PRIVATE tests/SurfaceTests.cpp)

    # A PRO2's events, crossfades, scene lock and safe scene (src/ui/Pro2Screen.cpp).
    target_sources(LiveDAWTests PRIVATE tests/Pro2Tests.cpp)

    # The monkey test of the whole program (tests/MonkeyMain.cpp): the real UI on the
    # virtual audio device, sent random input for a while. Run by hand (it opens
    # windows): SidecarMonkey --seed N --seconds S.
    juce_add_gui_app(SidecarMonkey
        PRODUCT_NAME "SidecarMonkey"
        COMPANY_NAME "Sidecar"
        VERSION ${PROJECT_VERSION})
    target_sources(SidecarMonkey PRIVATE
        tests/MonkeyMain.cpp
        src/sandbox/TestPlugins.cpp
        ${LIVEDAW_ENGINE_SOURCES}
        ${LIVEDAW_DAW_SOURCES}
        ${LIVEDAW_UI_SOURCES})
    livedaw_configure_juce_target(SidecarMonkey)
    target_link_libraries(SidecarMonkey PRIVATE LiveDAWResources)
    # Symbols, so a crash's stack in the monkey's log names the functions.
    livedaw_add_symbols(SidecarMonkey)
    if(NOT MSVC)
        target_compile_options(SidecarMonkey PRIVATE -g)
    endif()
endif()
