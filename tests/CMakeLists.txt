include(Catch)

set(PHOS_GOLDEN_DIR ${CMAKE_CURRENT_SOURCE_DIR}/golden/images)

add_executable(phosphor_tests
    unit/test_canvas.cpp
    unit/test_chip.cpp
    unit/test_brr.cpp
    unit/test_spectrum.cpp
    unit/test_commands.cpp
    unit/test_display_profile.cpp
    unit/test_dsp.cpp
    unit/test_engine.cpp
    unit/test_font.cpp
    unit/test_fx.cpp
    unit/test_gate_reverb.cpp
    unit/test_key_map.cpp
    unit/test_library.cpp
    unit/test_m8.cpp
    unit/test_midi.cpp
    unit/test_midi_learn.cpp
    unit/test_plugins.cpp
    unit/test_plugin_timing.cpp
    unit/test_plugin_ui.cpp
    unit/test_realtime.cpp
    unit/test_sampler.cpp
    unit/test_sequencer.cpp
    unit/test_settings.cpp
    unit/test_side_keys.cpp
    unit/test_synthesis.cpp
    unit/test_keys.cpp
    unit/test_piano.cpp
    unit/test_piano_resonance.cpp
    unit/test_polyphony.cpp
    unit/test_ui.cpp
    unit/test_vapor.cpp
    unit/test_viewport.cpp
    unit/test_wav.cpp
    unit/test_wave_slices.cpp
    unit/test_waveform_page.cpp
    golden/test_golden.cpp
)
target_include_directories(phosphor_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(phosphor_tests PRIVATE phosphor_core phosphor_ui Catch2::Catch2WithMain)
target_compile_definitions(phosphor_tests PRIVATE
    PHOS_ASSET_DIR="${PHOS_ASSET_DIR}"
    PHOS_GOLDEN_DIR="${PHOS_GOLDEN_DIR}"
    PHOS_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
    PHOS_EXAMPLES_DIR="${CMAKE_SOURCE_DIR}/examples")
phos_set_warnings(phosphor_tests)
# libremidi's SMF reader cross-checks the SMF writer (only where the app, and so libremidi, is built).
if(TARGET libremidi)
    target_link_libraries(phosphor_tests PRIVATE libremidi)
    target_compile_definitions(phosphor_tests PRIVATE PHOS_HAVE_LIBREMIDI=1)
endif()
# VST3 hosting (M10 P1): a test module (gain effect, sine instrument), a module that crashes the
# scan, and the scan's child process, all built next to the tests.
if(PHOS_PLUGINS)
    set(PHOS_TEST_VST3_DIR ${CMAKE_CURRENT_BINARY_DIR}/vst3)
    if(APPLE AND NOT PHOS_VST3_POSIX_LOADER)
        set(PHOS_VST3_BUNDLE_ARCH "")
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64" AND APPLE)
        set(PHOS_VST3_BUNDLE_ARCH arm64-linux) # uname -m on macOS, which the Linux loader asks
    else()
        set(PHOS_VST3_BUNDLE_ARCH ${CMAKE_SYSTEM_PROCESSOR}-linux)
    endif()
    function(phos_test_vst3 name)
        add_library(${name} MODULE plugins/phos_test_vst3.cpp
            ${PHOS_VST3}/pluginterfaces/base/funknown.cpp
            ${PHOS_VST3}/pluginterfaces/base/coreiids.cpp
            ${PHOS_VST3}/public.sdk/source/vst/vstinitiids.cpp)
        target_include_directories(${name} SYSTEM PRIVATE ${PHOS_VST3})
        target_compile_definitions(${name} PRIVATE RELEASE=1 ${ARGN})
        set_target_properties(${name} PROPERTIES CXX_VISIBILITY_PRESET hidden)
        if(APPLE)
            target_link_libraries(${name} PRIVATE "-framework CoreFoundation") # FUID::generate
        endif()
        if(PHOS_VST3_BUNDLE_ARCH STREQUAL "")
            set_target_properties(${name} PROPERTIES BUNDLE TRUE BUNDLE_EXTENSION vst3
                LIBRARY_OUTPUT_DIRECTORY ${PHOS_TEST_VST3_DIR})
        else()
            set_target_properties(${name} PROPERTIES PREFIX "" SUFFIX ".so"
                LIBRARY_OUTPUT_DIRECTORY ${PHOS_TEST_VST3_DIR}/${name}.vst3/Contents/${PHOS_VST3_BUNDLE_ARCH})
        endif()
        add_dependencies(phosphor_tests ${name})
    endfunction()
    phos_test_vst3(phos_test)
    phos_test_vst3(phos_crash PHOS_TEST_CRASH=1)

    add_executable(phos_scan_child plugins/phos_scan_child.cpp)
    target_link_libraries(phos_scan_child PRIVATE phosphor_plugins)
    phos_set_warnings(phos_scan_child)

    target_sources(phosphor_tests PRIVATE unit/test_vst3.cpp)
    target_link_libraries(phosphor_tests PRIVATE phosphor_plugins)
    add_dependencies(phosphor_tests phos_scan_child)
    target_compile_definitions(phosphor_tests PRIVATE
        PHOS_TEST_VST3_DIR="${PHOS_TEST_VST3_DIR}"
        PHOS_SCAN_CHILD="$<TARGET_FILE:phos_scan_child>")
endif()
# LV2 hosting (M10 P4): a test bundle (gain effect, sine instrument with worker and state), a bundle
# that crashes the scan and one whose cleanup never returns; each a folder with its manifest.
if(PHOS_LV2)
    set(PHOS_TEST_LV2_DIR ${CMAKE_CURRENT_BINARY_DIR}/lv2)
    function(phos_test_lv2 name manifest)
        set(bundle ${PHOS_TEST_LV2_DIR}/${name}.lv2)
        add_library(${name}_lv2 MODULE plugins/phos_test_lv2.cpp)
        target_link_libraries(${name}_lv2 PRIVATE lv2_headers)
        target_compile_definitions(${name}_lv2 PRIVATE ${ARGN})
        set_target_properties(${name}_lv2 PROPERTIES PREFIX "" OUTPUT_NAME ${name} CXX_VISIBILITY_PRESET hidden
                                                     LIBRARY_OUTPUT_DIRECTORY ${bundle})
        set(BINARY ${name}${CMAKE_SHARED_MODULE_SUFFIX})
        configure_file(plugins/lv2/${manifest} ${bundle}/manifest.ttl @ONLY)
        add_dependencies(phosphor_tests ${name}_lv2)
    endfunction()
    phos_test_lv2(phos_test manifest.ttl.in)
    configure_file(plugins/lv2/phos_test.ttl ${PHOS_TEST_LV2_DIR}/phos_test.lv2/phos_test.ttl COPYONLY)
    phos_test_lv2(phos_crash crash_manifest.ttl.in PHOS_TEST_CRASH=1)
    phos_test_lv2(phos_hang hang_manifest.ttl.in PHOS_TEST_HANG=1)

    target_sources(phosphor_tests PRIVATE unit/test_lv2.cpp)
    target_compile_definitions(phosphor_tests PRIVATE PHOS_TEST_LV2_DIR="${PHOS_TEST_LV2_DIR}")
endif()
catch_discover_tests(phosphor_tests DISCOVERY_MODE PRE_TEST)

# Golden images: rewritten only on purpose (`cmake --build <preset> --target update_goldens`).
add_executable(golden_update golden/update_goldens.cpp)
target_include_directories(golden_update PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(golden_update PRIVATE phosphor_ui)
target_compile_definitions(golden_update PRIVATE PHOS_ASSET_DIR="${PHOS_ASSET_DIR}"
    PHOS_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
phos_set_warnings(golden_update)
add_custom_target(update_goldens
    COMMAND golden_update ${PHOS_GOLDEN_DIR}
    DEPENDS golden_update
    COMMENT "Rewriting golden page renders in tests/golden/images"
    VERBATIM)
