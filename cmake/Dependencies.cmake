# Third-party dependencies, pinned to release tags (commit for stb, which has no tags).
# Keep docs/deps.md and THIRD_PARTY_LICENSES.md in sync with this file.
include(FetchContent)
set(FETCHCONTENT_QUIET ON)

# nlohmann/json — MIT
FetchContent_Declare(nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
    URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
set(JSON_BuildTests OFF CACHE INTERNAL "")
set(JSON_Install OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(nlohmann_json)

# stb (stb_image, stb_image_write) — public domain / MIT
FetchContent_Declare(stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG 6b5799bae8a1fe3792691ef4b72ae26434c3e799)
FetchContent_MakeAvailable(stb)
add_library(stb STATIC ${CMAKE_SOURCE_DIR}/thirdparty/stb_impl.c)
target_include_directories(stb SYSTEM PUBLIC ${stb_SOURCE_DIR})

# miniaudio — Public Domain (Unlicense) or MIT-0; stb_vorbis (bundled in its extras/) — MIT or Public Domain. Single header; its own CMakeLists is skipped
# (SOURCE_SUBDIR points at a directory that does not exist) and the implementation is compiled
# from thirdparty/miniaudio_impl.c.
FetchContent_Declare(miniaudio
    GIT_REPOSITORY https://github.com/mackron/miniaudio.git
    GIT_TAG 0.11.26
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR phos-header-only)
FetchContent_MakeAvailable(miniaudio)
add_library(miniaudio STATIC ${CMAKE_SOURCE_DIR}/thirdparty/miniaudio_impl.c)
target_include_directories(miniaudio SYSTEM PUBLIC ${miniaudio_SOURCE_DIR})
# Decoders (WAV/AIFF via dr_wav, FLAC, MP3, Ogg Vorbis via the bundled extras/stb_vorbis.c) are used
# by sample import in phosphor_core; device I/O by phosphor_platform.
target_compile_definitions(miniaudio PUBLIC MA_NO_ENCODING MA_NO_GENERATION MA_NO_RESOURCE_MANAGER
                                            MA_NO_NODE_GRAPH MA_NO_ENGINE)
find_package(Threads REQUIRED)
if(APPLE)
    target_link_libraries(miniaudio PUBLIC "-framework CoreAudio" "-framework AudioToolbox"
                                           "-framework CoreFoundation")
elseif(UNIX)
    # Linux: ALSA / PulseAudio / JACK are loaded at run time with dlopen.
    target_link_libraries(miniaudio PUBLIC Threads::Threads ${CMAKE_DL_LIBS} m)
endif()

# r8brain-free-src — MIT (built-in Ooura FFT: permissive, see THIRD_PARTY_LICENSES.md). High-quality
# offline resampling for sample import. No CMakeLists upstream: compiled here.
FetchContent_Declare(r8brain
    GIT_REPOSITORY https://github.com/avaneev/r8brain-free-src.git
    GIT_TAG version-6.5
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(r8brain)
add_library(r8brain STATIC ${r8brain_SOURCE_DIR}/r8bbase.cpp)
target_include_directories(r8brain SYSTEM PUBLIC ${r8brain_SOURCE_DIR})
set_target_properties(r8brain PROPERTIES CXX_STANDARD 20)

# Signalsmith Stretch — MIT, with Signalsmith Linear (MIT: FFT / STFT; Apple's Accelerate framework on
# macOS). Time-stretch for loop STRETCH mode (M7), used offline on a worker thread only. Linear is
# declared first so Stretch's own CMakeLists does not fetch a second copy; no submodules (Stretch's
# cmd/util is the command-line demo). Header-only; included as SYSTEM headers.
FetchContent_Declare(signalsmith-linear
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/linear.git
    GIT_TAG 0.6.4
    GIT_SHALLOW TRUE
    GIT_SUBMODULES "")
FetchContent_Declare(signalsmith-stretch
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/signalsmith-stretch.git
    GIT_TAG 1.4.0
    GIT_SHALLOW TRUE
    GIT_SUBMODULES "")
FetchContent_MakeAvailable(signalsmith-linear signalsmith-stretch)
# Their headers are marked SYSTEM on the targets, not with FetchContent_Declare(... SYSTEM): CMake 3.25
# (Debian bookworm, the Pi) drops the empty GIT_SUBMODULES "" when it forwards the arguments, so SYSTEM
# was taken as a submodule path and the clone failed. Keep GIT_SUBMODULES "" the last argument.
foreach(target IN ITEMS signalsmith-linear signalsmith-stretch)
    get_target_property(dirs ${target} INTERFACE_INCLUDE_DIRECTORIES)
    set_target_properties(${target} PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${dirs}")
endforeach()

if(PHOS_BUILD_APP)
    # GLFW — zlib
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(glfw
        GIT_REPOSITORY https://github.com/glfw/glfw.git
        GIT_TAG 3.5.1
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(glfw)

    # libremidi — BSD-2-Clause (parts derived from RtMidi, MIT, and ModernMidi, BSD-2-Clause).
    # Static library, MIDI 1 backends only: CoreMIDI on macOS, WinMM on Windows (Windows MIDI
    # Services / UWP need downloaded NuGet packages; revisit in M9). No Boost, no JACK, PipeWire,
    # network or computer-keyboard backends.
    set(LIBREMIDI_NO_BOOST ON CACHE BOOL "" FORCE)
    set(LIBREMIDI_NO_JACK ON CACHE BOOL "" FORCE)
    set(LIBREMIDI_NO_PIPEWIRE ON CACHE BOOL "" FORCE)
    set(LIBREMIDI_NO_NETWORK ON CACHE BOOL "" FORCE)
    set(LIBREMIDI_NO_KEYBOARD ON CACHE BOOL "" FORCE)
    set(LIBREMIDI_NO_WINUWP ON CACHE BOOL "" FORCE)
    set(LIBREMIDI_NO_WINMIDI ON CACHE BOOL "" FORCE)
    set(LIBREMIDI_DOWNLOAD_CPPWINRT OFF CACHE BOOL "" FORCE)
    set(LIBREMIDI_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(LIBREMIDI_TESTS OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(libremidi
        GIT_REPOSITORY https://github.com/celtera/libremidi.git
        GIT_TAG v5.4.3
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(libremidi)

    # glad — generated once with glad2 2.0.8 (gl:core=3.3, no extensions), vendored.
    add_library(glad STATIC ${CMAKE_SOURCE_DIR}/thirdparty/glad/src/gl.c)
    target_include_directories(glad SYSTEM PUBLIC ${CMAKE_SOURCE_DIR}/thirdparty/glad/include)
endif()

# VST3 SDK 3.8.1 — MIT (since 3.8), for hosting external plugins (M10, ADR 0002). Only the two
# submodules hosting needs (pluginterfaces, public.sdk); no VSTGUI, no base. The SDK's own CMakeLists
# is skipped (SOURCE_SUBDIR points at a directory that does not exist); the hosting sources are built
# here. PHOS_VST3_POSIX_LOADER builds the Linux module loader on any host (the GCC check builds).
if(PHOS_PLUGINS)
    FetchContent_Declare(vst3sdk
        GIT_REPOSITORY https://github.com/steinbergmedia/vst3sdk.git
        GIT_TAG v3.8.1_build_84
        GIT_SHALLOW TRUE
        GIT_SUBMODULES pluginterfaces public.sdk
        SOURCE_SUBDIR phos-none)
    FetchContent_MakeAvailable(vst3sdk)
    set(PHOS_VST3 ${vst3sdk_SOURCE_DIR})
    add_library(vst3_hosting STATIC
        ${PHOS_VST3}/pluginterfaces/base/funknown.cpp
        ${PHOS_VST3}/pluginterfaces/base/coreiids.cpp
        ${PHOS_VST3}/public.sdk/source/vst/vstinitiids.cpp
        ${PHOS_VST3}/public.sdk/source/vst/hosting/module.cpp
        ${PHOS_VST3}/public.sdk/source/vst/hosting/hostclasses.cpp
        ${PHOS_VST3}/public.sdk/source/vst/hosting/pluginterfacesupport.cpp
        ${PHOS_VST3}/public.sdk/source/vst/hosting/eventlist.cpp
        ${PHOS_VST3}/public.sdk/source/vst/hosting/connectionproxy.cpp
        ${PHOS_VST3}/public.sdk/source/common/memorystream.cpp
        ${PHOS_VST3}/public.sdk/source/common/commonstringconvert.cpp
        ${PHOS_VST3}/public.sdk/source/vst/utility/stringconvert.cpp)
    if(APPLE AND NOT PHOS_VST3_POSIX_LOADER)
        target_sources(vst3_hosting PRIVATE ${PHOS_VST3}/public.sdk/source/vst/hosting/module_mac.mm)
        set_source_files_properties(${PHOS_VST3}/public.sdk/source/vst/hosting/module_mac.mm
                                    PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        target_link_libraries(vst3_hosting PUBLIC "-framework Cocoa")
    elseif(WIN32 AND NOT PHOS_VST3_POSIX_LOADER)
        target_sources(vst3_hosting PRIVATE ${PHOS_VST3}/public.sdk/source/vst/hosting/module_win32.cpp)
    else()
        target_sources(vst3_hosting PRIVATE ${PHOS_VST3}/public.sdk/source/vst/hosting/module_linux.cpp)
        target_link_libraries(vst3_hosting PUBLIC ${CMAKE_DL_LIBS})
    endif()
    target_include_directories(vst3_hosting SYSTEM PUBLIC ${PHOS_VST3})
    target_compile_definitions(vst3_hosting PUBLIC RELEASE=1)
    set_target_properties(vst3_hosting PROPERTIES CXX_STANDARD 20)
endif()

# LV2 hosting (M10 P4, ADR 0002): the LV2 headers and lilv with serd, sord, sratom, zix — all ISC.
# Their meson builds are skipped (SOURCE_SUBDIR phos-none); the sources configure themselves through
# __has_include, so each is one static library here. Not on Windows yet (M11).
if(PHOS_PLUGINS AND NOT WIN32)
    set(PHOS_LV2 ON)
    foreach(dep IN ITEMS "lv2 lv2/lv2 v1.18.10" "zix drobilla/zix v0.8.2" "serd drobilla/serd v0.32.10"
                         "sord drobilla/sord v0.16.22" "sratom lv2/sratom v0.6.22" "lilv lv2/lilv v0.28.0")
        separate_arguments(dep)
        list(GET dep 0 dep_name)
        list(GET dep 1 dep_repo)
        list(GET dep 2 dep_tag)
        FetchContent_Declare(${dep_name}
            GIT_REPOSITORY https://github.com/${dep_repo}.git
            GIT_TAG ${dep_tag}
            GIT_SHALLOW TRUE
            SOURCE_SUBDIR phos-none)
    endforeach()
    FetchContent_MakeAvailable(lv2 zix serd sord sratom lilv)

    add_library(lv2_headers INTERFACE)
    target_include_directories(lv2_headers SYSTEM INTERFACE ${lv2_SOURCE_DIR}/include)

    if(APPLE)
        set(phos_lv2_posix _DARWIN_C_SOURCE)
    else()
        set(phos_lv2_posix _GNU_SOURCE _POSIX_C_SOURCE=200809L _XOPEN_SOURCE=600)
    endif()
    # name, source dir, sources (relative to src/), private defines
    function(phos_lv2_lib name dir)
        cmake_parse_arguments(ARG "" "" "SOURCES;DEFINES;LINK" ${ARGN})
        list(TRANSFORM ARG_SOURCES PREPEND ${dir}/src/)
        add_library(${name} STATIC ${ARG_SOURCES})
        string(TOUPPER ${name} upper)
        target_include_directories(${name} SYSTEM PUBLIC ${dir}/include)
        target_include_directories(${name} PRIVATE ${dir}/src)
        target_compile_definitions(${name} PUBLIC ${upper}_STATIC PRIVATE ${upper}_INTERNAL ${ARG_DEFINES})
        target_link_libraries(${name} PUBLIC ${ARG_LINK})
        set_target_properties(${name} PROPERTIES C_STANDARD 99 POSITION_INDEPENDENT_CODE ON)
    endfunction()

    phos_lv2_lib(zix ${zix_SOURCE_DIR}
        SOURCES allocator.c btree.c bump_allocator.c digest.c errno_status.c filesystem.c hash.c path.c
                ring.c status.c string_view.c system.c tree.c
                posix/environment_posix.c posix/filesystem_posix.c posix/system_posix.c
        DEFINES ${phos_lv2_posix})
    phos_lv2_lib(serd ${serd_SOURCE_DIR}
        SOURCES base64.c byte_source.c env.c n3.c node.c read_utf8.c reader.c string.c system.c uri.c writer.c
        DEFINES ${phos_lv2_posix})
    phos_lv2_lib(sord ${sord_SOURCE_DIR}
        SOURCES sord.c syntax.c
        DEFINES SORD_VERSION="0.16.22"
        LINK zix serd)
    phos_lv2_lib(sratom ${sratom_SOURCE_DIR}
        SOURCES sratom.c
        LINK serd sord lv2_headers)
    # The folders lilv searches when LV2_PATH is not set; PHOSPHOR's bundle finder uses the same list.
    if(APPLE)
        set(PHOS_LV2_DEFAULT_PATH
            "~/.lv2:~/Library/Audio/Plug-Ins/LV2:/usr/local/lib/lv2:/usr/lib/lv2:/Library/Audio/Plug-Ins/LV2")
    else()
        set(PHOS_LV2_DEFAULT_PATH "~/.lv2:/usr/local/lib/lv2:/usr/lib/lv2")
        if(CMAKE_LIBRARY_ARCHITECTURE) # Debian multiarch: /usr/lib/aarch64-linux-gnu/lv2
            string(APPEND PHOS_LV2_DEFAULT_PATH
                   ":/usr/local/lib/${CMAKE_LIBRARY_ARCHITECTURE}/lv2:/usr/lib/${CMAKE_LIBRARY_ARCHITECTURE}/lv2")
        endif()
    endif()
    phos_lv2_lib(lilv ${lilv_SOURCE_DIR}
        SOURCES collections.c dylib.c instance.c lib.c load_skimmer.c node.c node_hash.c node_skimmer.c
                plugin.c pluginclass.c port.c query.c scalepoint.c state.c string_util.c syntax_skimmer.c
                sys_util.c type_skimmer.c ui.c uris.c world.c
        DEFINES LILV_VERSION="0.28.0" LILV_DEFAULT_LV2_PATH="${PHOS_LV2_DEFAULT_PATH}" ${phos_lv2_posix}
        LINK zix serd sord sratom lv2_headers ${CMAKE_DL_LIBS} m)
endif()

if(PHOS_BUILD_TESTS)
    # Catch2 v3 — BSL-1.0
    FetchContent_Declare(Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG v3.16.1
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(Catch2)
    list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
endif()
