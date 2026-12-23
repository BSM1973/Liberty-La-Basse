cmake_minimum_required(VERSION 3.22)
project(LibertyLaBasse VERSION 0.1.6.26 LANGUAGES C CXX)
option(LIBERTY_AT_HYBRID_PREVIEW "Opt-in offline Audio Tracker hybrid preview; never enable for standard distribution" OFF)
if(LIBERTY_AT_HYBRID_PREVIEW)
  message(STATUS "Audio Tracker experimental hybrid preview enabled (no short-note recovery)")
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
  add_compile_options(/utf-8)
endif()
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.6 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)
set(formats VST3 Standalone)
if(APPLE)
  list(APPEND formats AU)
endif()
juce_add_plugin(LaBasse
  COMPANY_NAME "Liberty Music Software"
  BUNDLE_ID com.libertymusicsoftware.labasse
  PLUGIN_MANUFACTURER_CODE Lbty
  PLUGIN_CODE LaBs
  PRODUCT_NAME "LA BASSE"
  IS_SYNTH TRUE NEEDS_MIDI_INPUT TRUE NEEDS_MIDI_OUTPUT TRUE
  COPY_PLUGIN_AFTER_BUILD FALSE
  FORMATS ${formats})
target_sources(LaBasse PRIVATE Source/Plugin.cpp)
target_compile_definitions(LaBasse PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(LaBasse PRIVATE juce::juce_audio_utils juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
# G5.1: original CC0 factory recordings, verified and embedded in each binary.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(BASS_FACTORY_DIR "${CMAKE_BINARY_DIR}/bass-factory")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/prepare_bass_factory.py"
  --out "${BASS_FACTORY_DIR}" --cache "${CMAKE_BINARY_DIR}/bass-factory-cache"
  RESULT_VARIABLE BASS_FACTORY_RESULT)
if(NOT BASS_FACTORY_RESULT EQUAL 0)
  message(FATAL_ERROR "G5.1 factory recordings not verified. Install py7zr==1.0.0 and retry.")
endif()
file(GLOB BASS_FACTORY_SAMPLES CONFIGURE_DEPENDS "${BASS_FACTORY_DIR}/*.wav")
list(LENGTH BASS_FACTORY_SAMPLES BASS_FACTORY_COUNT)
if(NOT BASS_FACTORY_COUNT EQUAL 25)
  message(FATAL_ERROR "G5.1 factory bank must have exactly 25 recordings")
endif()
juce_add_binary_data(BassFactorySamples HEADER_NAME BassFactoryData.h NAMESPACE BassFactoryData
  SOURCES ${BASS_FACTORY_SAMPLES} "${BASS_FACTORY_DIR}/LICENSE-finger.txt" "${BASS_FACTORY_DIR}/README-finger.txt" "${BASS_FACTORY_DIR}/README-pick.txt" "${BASS_FACTORY_DIR}/manifest.json")
target_link_libraries(LaBasse PRIVATE BassFactorySamples)
# G5.2: pinned distinct performed finger/pick velocity layers and round robins.
set(BASS_MULTISAMPLE_DIR "${CMAKE_BINARY_DIR}/bass-multisample")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/prepare_bass_multisample.py"
  --out "${BASS_MULTISAMPLE_DIR}" --cache "${CMAKE_BINARY_DIR}/bass-multisample-cache"
  RESULT_VARIABLE BASS_MULTISAMPLE_RESULT)
if(NOT BASS_MULTISAMPLE_RESULT EQUAL 0)
  message(FATAL_ERROR "G5.2 multisample bank not verified")
endif()
file(GLOB BASS_MULTISAMPLE_FILES CONFIGURE_DEPENDS "${BASS_MULTISAMPLE_DIR}/*.wav")
list(LENGTH BASS_MULTISAMPLE_FILES BASS_MULTISAMPLE_COUNT)
if(NOT BASS_MULTISAMPLE_COUNT EQUAL 96)
  message(FATAL_ERROR "G5.2 bank must contain exactly 96 recordings")
endif()
juce_add_binary_data(BassMultisampleData HEADER_NAME BassMultisampleData.h NAMESPACE BassMultisampleData
  SOURCES ${BASS_MULTISAMPLE_FILES} "${BASS_MULTISAMPLE_DIR}/LICENSE-multisample.txt" "${BASS_MULTISAMPLE_DIR}/manifest-multisample.json")
target_link_libraries(LaBasse PRIVATE BassMultisampleData)

# G5.3 real articulation bank (ghost, staccato, release noise).
set(BASS_ARTICULATION_DIR "${CMAKE_BINARY_DIR}/bass-articulation")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/prepare_bass_articulation.py"
  --out "${BASS_ARTICULATION_DIR}" --cache "${CMAKE_BINARY_DIR}/bass-articulation-cache"
  RESULT_VARIABLE BASS_ARTICULATION_RESULT)
if(NOT BASS_ARTICULATION_RESULT EQUAL 0)
  message(FATAL_ERROR "G5.3 articulation bank not verified")
endif()
file(GLOB BASS_ARTICULATION_FILES CONFIGURE_DEPENDS "${BASS_ARTICULATION_DIR}/*.wav")
list(LENGTH BASS_ARTICULATION_FILES BASS_ARTICULATION_COUNT)
if(NOT BASS_ARTICULATION_COUNT EQUAL 64)
  message(FATAL_ERROR "G5.3 bank must contain exactly 64 recordings")
endif()
juce_add_binary_data(BassArticulationData HEADER_NAME BassArticulationData.h NAMESPACE BassArticulationData
  SOURCES ${BASS_ARTICULATION_FILES} "${BASS_ARTICULATION_DIR}/LICENSE-articulation.txt" "${BASS_ARTICULATION_DIR}/manifest-articulation.json")
target_link_libraries(LaBasse PRIVATE BassArticulationData)

# G5.4: original public-domain slap/pop and CC0 muted bass.
set(BASS_PERFORMANCE_DIR "${CMAKE_BINARY_DIR}/bass-performance")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/prepare_bass_performance.py"
  --out "${BASS_PERFORMANCE_DIR}" --cache "${CMAKE_BINARY_DIR}/bass-performance-cache"
  RESULT_VARIABLE BASS_PERFORMANCE_RESULT)
if(NOT BASS_PERFORMANCE_RESULT EQUAL 0)
  message(FATAL_ERROR "G5.4 performance bank not verified")
endif()
file(GLOB BASS_PERFORMANCE_FILES CONFIGURE_DEPENDS "${BASS_PERFORMANCE_DIR}/*.wav")
list(LENGTH BASS_PERFORMANCE_FILES BASS_PERFORMANCE_COUNT)
if(NOT BASS_PERFORMANCE_COUNT EQUAL 68)
  message(FATAL_ERROR "G5.4 bank must contain exactly 68 recordings")
endif()
juce_add_binary_data(BassPerformanceData HEADER_NAME BassPerformanceData.h NAMESPACE BassPerformanceData
  SOURCES ${BASS_PERFORMANCE_FILES} "${BASS_PERFORMANCE_DIR}/LICENSE-muted.txt" "${BASS_PERFORMANCE_DIR}/CREDITS-performance.txt" "${BASS_PERFORMANCE_DIR}/manifest-performance.json")
target_link_libraries(LaBasse PRIVATE BassPerformanceData)
# G5.6: one verified recorded harmonic, embedded separately from prior banks.
set(BASS_HARMONICS_DIR "${CMAKE_BINARY_DIR}/bass-harmonics")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/prepare_bass_harmonics.py"
  --out "${BASS_HARMONICS_DIR}" --cache "${CMAKE_BINARY_DIR}/bass-harmonics-cache"
  RESULT_VARIABLE BASS_HARMONICS_RESULT)
if(NOT BASS_HARMONICS_RESULT EQUAL 0)
  message(FATAL_ERROR "G5.6 harmonic source not verified")
endif()
juce_add_binary_data(BassHarmonicsData HEADER_NAME BassHarmonicsData.h NAMESPACE BassHarmonicsData
  SOURCES "${BASS_HARMONICS_DIR}/harmonic_60.wav" "${BASS_HARMONICS_DIR}/LICENSE-harmonics.txt" "${BASS_HARMONICS_DIR}/manifest-harmonics.json")
target_link_libraries(LaBasse PRIVATE BassHarmonicsData)
# G5.7: original DI finger and string contact noises.
set(BASS_NOISE_DIR "${CMAKE_BINARY_DIR}/bass-noise")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/prepare_bass_noise.py"
  --out "${BASS_NOISE_DIR}" --cache "${CMAKE_BINARY_DIR}/bass-noise-cache"
  RESULT_VARIABLE BASS_NOISE_RESULT)
if(NOT BASS_NOISE_RESULT EQUAL 0)
  message(FATAL_ERROR "G5.7 noise recordings not verified")
endif()
file(GLOB BASS_NOISE_FILES CONFIGURE_DEPENDS "${BASS_NOISE_DIR}/*.wav")
list(LENGTH BASS_NOISE_FILES BASS_NOISE_COUNT)
if(NOT BASS_NOISE_COUNT EQUAL 10)
  message(FATAL_ERROR "G5.7 bank must contain ten original noise takes")
endif()
juce_add_binary_data(BassNoiseData HEADER_NAME BassNoiseData.h NAMESPACE BassNoiseData
  SOURCES ${BASS_NOISE_FILES} "${BASS_NOISE_DIR}/LICENSE-noise.txt" "${BASS_NOISE_DIR}/manifest-noise.json")
target_link_libraries(LaBasse PRIVATE BassNoiseData)




# Embed the supplied instrument artwork only when it is present.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Assets/StyleArtwork.png")
  file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/Assets/StyleArtwork.png" STYLE_ARTWORK_SHA)
  if(STYLE_ARTWORK_SHA STREQUAL "fa4d03e13e5365ea8eb6b42ee51e2fe054d7bd6e1ae54b765aacd0952a069ae1")
    set(STYLE_REFERENCE_VERIFIED TRUE)
  else()
    message(WARNING "Style artwork differs from the original supplied crop; final qualification remains blocked.")
  endif()
  juce_add_binary_data(StyleArtwork SOURCES Assets/StyleArtwork.png)
  target_link_libraries(LaBasse PRIVATE StyleArtwork)
  target_compile_definitions(LaBasse PRIVATE LA_BASSE_ARTWORK=1)
  if(STYLE_REFERENCE_VERIFIED)
    target_compile_definitions(LaBasse PRIVATE LA_BASSE_REFERENCE_ARTWORK=1)
  endif()
endif()

juce_add_console_app(StyleUIQA PRODUCT_NAME "Style UI QA")
target_sources(StyleUIQA PRIVATE tests/StyleUIQA.cpp Source/Plugin.cpp)
target_compile_definitions(StyleUIQA PRIVATE STYLE_UI_QA=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(StyleUIQA PRIVATE juce::juce_audio_utils juce::juce_recommended_config_flags BassFactorySamples BassMultisampleData BassArticulationData BassPerformanceData BassHarmonicsData BassNoiseData)
if(LIBERTY_AT_HYBRID_PREVIEW)
  target_compile_definitions(LaBasse PRIVATE LIBERTY_AT_HYBRID_PREVIEW=1)
  target_compile_definitions(StyleUIQA PRIVATE LIBERTY_AT_HYBRID_PREVIEW=1)
  set(TRACKER_DEFAULT_MODE 2)
else()
  set(TRACKER_DEFAULT_MODE 120)
endif()
if(TARGET StyleArtwork)
  target_link_libraries(StyleUIQA PRIVATE StyleArtwork)
  target_compile_definitions(StyleUIQA PRIVATE LA_BASSE_ARTWORK=1)
  if(STYLE_REFERENCE_VERIFIED)
    target_compile_definitions(StyleUIQA PRIVATE LA_BASSE_REFERENCE_ARTWORK=1)
  endif()
endif()

# Binary-format host smoke is separate from direct processor tests.
juce_add_console_app(Vst3BinaryHostQA PRODUCT_NAME "VST3 Binary Host QA")
target_sources(Vst3BinaryHostQA PRIVATE tests/Vst3BinaryHostQA.cpp)
target_compile_definitions(Vst3BinaryHostQA PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(Vst3BinaryHostQA PRIVATE juce::juce_audio_utils juce::juce_recommended_config_flags)
add_dependencies(Vst3BinaryHostQA LaBasse_VST3)
enable_testing()
add_executable(BassSoundEngineQA tests/BassSoundEngineQA.cpp)
add_test(NAME BassSoundEngineRecorded COMMAND BassSoundEngineQA "${BASS_FACTORY_DIR}")
add_executable(BassMultisampleQA tests/BassMultisampleQA.cpp)
add_test(NAME BassMultisampleRecorded COMMAND BassMultisampleQA "${BASS_MULTISAMPLE_DIR}")
add_executable(BassArticulationQA tests/BassArticulationQA.cpp)
add_test(NAME BassArticulationRecorded COMMAND BassArticulationQA "${BASS_ARTICULATION_DIR}")
add_executable(BassPerformanceQA tests/BassPerformanceQA.cpp)
add_test(NAME BassPerformanceRecorded COMMAND BassPerformanceQA "${BASS_PERFORMANCE_DIR}")
add_executable(BassTransitionQA tests/BassTransitionQA.cpp)
add_test(NAME BassTransitionRecorded COMMAND BassTransitionQA "${BASS_MULTISAMPLE_DIR}")
add_executable(BassExpressionQA tests/BassExpressionQA.cpp)
add_test(NAME BassExpressionRecorded COMMAND BassExpressionQA "${BASS_MULTISAMPLE_DIR}" "${BASS_HARMONICS_DIR}")
add_executable(BassNoiseQA tests/BassNoiseQA.cpp)
add_test(NAME BassNoiseRecorded COMMAND BassNoiseQA "${BASS_MULTISAMPLE_DIR}" "${BASS_ARTICULATION_DIR}" "${BASS_NOISE_DIR}")
add_executable(BassGrooveBankQA tests/BassGrooveBankQA.cpp)
add_test(NAME BassFactoryGrooves COMMAND BassGrooveBankQA)
add_executable(BassLocalPlaybackQA tests/BassLocalPlaybackQA.cpp)
add_test(NAME BassLocalPlaybackClock COMMAND BassLocalPlaybackQA)
add_test(NAME BassSongArticulationNative COMMAND StyleUIQA --song-articulation-qa)
set_tests_properties(BassSongArticulationNative PROPERTIES TIMEOUT 240)
add_test(NAME BassLocalAudioNativeClicks COMMAND StyleUIQA --local-audio-qa)
set_tests_properties(BassLocalAudioNativeClicks PROPERTIES TIMEOUT 120)
add_executable(BassMixerQA tests/BassMixerQA.cpp)
add_test(NAME BassMixerRouting COMMAND BassMixerQA)
add_executable(BassToneQA tests/BassToneQA.cpp)
add_test(NAME BassToneRecorded COMMAND BassToneQA "${BASS_MULTISAMPLE_DIR}")

add_executable(MidiFinalLockQA tests/MidiFinalLockQA.cpp)
add_test(NAME MidiFinalLockHostMatrix COMMAND MidiFinalLockQA)
add_test(NAME MidiVst3BinaryHost COMMAND Vst3BinaryHostQA "${CMAKE_BINARY_DIR}/LaBasse_artefacts/$<CONFIG>/VST3/LA BASSE.vst3")
set_tests_properties(MidiVst3BinaryHost PROPERTIES TIMEOUT 120)
add_executable(PianoRollMidiExportQA tests/PianoRollMidiExportQA.cpp)
add_test(NAME PianoRollMidiExportRegression COMMAND PianoRollMidiExportQA)
add_executable(RealtimeMidiQA tests/RealtimeMidiQA.cpp)
add_test(NAME RealtimeMidiSchedulerRegression COMMAND RealtimeMidiQA)
add_test(NAME RealtimeMidiNativeBridge COMMAND StyleUIQA --live-midi-qa)
add_test(NAME BassArticulationNativeBridge COMMAND StyleUIQA --bass-articulation-qa)
set_tests_properties(RealtimeMidiNativeBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
add_test(NAME MidiProfileProjectPersistence COMMAND StyleUIQA --project-midi-qa)
set_tests_properties(MidiProfileProjectPersistence PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
add_test(NAME StyleNativeSnapshots COMMAND StyleUIQA)
set_tests_properties(StyleNativeSnapshots PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

# Metrics self-test and synthetic audio smoke test are distinct from real DI validation.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(APPLE AND Python3_Interpreter_FOUND)
  add_test(NAME MidiAUBundleContract COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/au_bundle_check.py" "${CMAKE_BINARY_DIR}/LaBasse_artefacts/$<CONFIG>/AU/LA BASSE.component")
endif()
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerAcousticMetrics COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_benchmark.py" --self-test --exe "$<TARGET_FILE:StyleUIQA>")
  set_tests_properties(TrackerAcousticMetrics PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
endif()

# Real isolated DI diagnostics: separate from annotated phrase certification.
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerRealIsolatedDI COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_isolated_reference.py" --exe "$<TARGET_FILE:StyleUIQA>" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-isolated-metrics.json")
  set_tests_properties(TrackerRealIsolatedDI PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1500)
endif()

# Additional authorized electric-bass recordings, each in a distinct report.
if(Python3_Interpreter_FOUND)
  foreach(corpus IN ITEMS five-string bass-vi)
    add_test(NAME TrackerIsolated-${corpus} COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_isolated_reference.py" --exe "$<TARGET_FILE:StyleUIQA>" --manifest "${CMAKE_SOURCE_DIR}/tests/di-isolated-${corpus}.json" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-isolated-${corpus}-metrics.json")
    set_tests_properties(TrackerIsolated-${corpus} PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1500)
  endforeach()
endif()

# Diagnostic phrase fixtures: generated and assembled DI, not played phrases.
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerControlledPhrases COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_controlled_phrases.py" --exe "$<TARGET_FILE:StyleUIQA>" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-controlled-phrases.json")
  set_tests_properties(TrackerControlledPhrases PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1500)
endif()

# Held-out controlled phrases; parameters fixed before evaluation.
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerHeldoutPhrases COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_heldout_phrases.py" --exe "$<TARGET_FILE:StyleUIQA>" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-heldout-phrases.json")
  set_tests_properties(TrackerHeldoutPhrases PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1500)
endif()

# Exercise the exact default file import route in both standard and preview configurations.
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerImportMode COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_default_import.py" --exe "$<TARGET_FILE:StyleUIQA>" --expected ${TRACKER_DEFAULT_MODE} --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-default-import.json")
  set_tests_properties(TrackerImportMode PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 300)
endif()

# Short-note resolution and articulation stress (synthetic diagnostics only).
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerResolutionStress COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_resolution_stress.py" --exe "$<TARGET_FILE:StyleUIQA>" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-resolution-stress.json")
  set_tests_properties(TrackerResolutionStress PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1500)
endif()

if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerPerformedPipelineSmoke COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_performed_native_smoke.py" --exe "$<TARGET_FILE:StyleUIQA>")
  set_tests_properties(TrackerPerformedPipelineSmoke PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 900)
endif()

# Test-only native timeline bridge fed with the refined candidate output.
add_executable(Sub10TimelineQA tests/Sub10TimelineQA.cpp)
target_compile_features(Sub10TimelineQA PRIVATE cxx_std_20)
target_compile_definitions(Sub10TimelineQA PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(Sub10TimelineQA PRIVATE juce::juce_gui_basics juce::juce_recommended_config_flags)
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerSub10TimelineBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_sub10_timeline.py" --exe "$<TARGET_FILE:StyleUIQA>" --timeline "$<TARGET_FILE:Sub10TimelineQA>")
  set_tests_properties(TrackerSub10TimelineBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 900)
endif()

# G3.1: standalone offline vibrato evidence (no production linkage).
add_executable(ArticulationEvidenceQA tests/ArticulationEvidenceQA.cpp)
target_compile_features(ArticulationEvidenceQA PRIVATE cxx_std_20)
add_test(NAME TrackerArticulationEvidence COMMAND ArticulationEvidenceQA)
set_tests_properties(TrackerArticulationEvidence PROPERTIES TIMEOUT 120)

# G3.2: native evidence association and explicit refined-engine QA export.
add_executable(ArticulationOriginQA tests/ArticulationOriginQA.cpp)
target_compile_features(ArticulationOriginQA PRIVATE cxx_std_20)
add_test(NAME TrackerArticulationOriginUnit COMMAND ArticulationOriginQA)
set_tests_properties(TrackerArticulationOriginUnit PROPERTIES TIMEOUT 120)
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationOriginBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_origin.py" --exe "$<TARGET_FILE:StyleUIQA>")
  set_tests_properties(TrackerArticulationOriginBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1000)
endif()

# G3.3: conservative slide evidence on generated PCM and refined source origins.
add_executable(ArticulationSlideQA tests/ArticulationSlideQA.cpp)
target_compile_features(ArticulationSlideQA PRIVATE cxx_std_20)
add_test(NAME TrackerArticulationSlideUnit COMMAND ArticulationSlideQA)
set_tests_properties(TrackerArticulationSlideUnit PROPERTIES TIMEOUT 180)
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationSlideBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_slide_origin.py" --exe "$<TARGET_FILE:StyleUIQA>")
  set_tests_properties(TrackerArticulationSlideBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1500)
endif()

# G3.4: low-attack source pitch links compatible with hammer-on/pull-off.
add_executable(ArticulationLegatoQA tests/ArticulationLegatoQA.cpp)
target_compile_features(ArticulationLegatoQA PRIVATE cxx_std_20)
add_test(NAME TrackerArticulationLegatoUnit COMMAND ArticulationLegatoQA)
set_tests_properties(TrackerArticulationLegatoUnit PROPERTIES TIMEOUT 180)
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationLegatoBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_legato_origin.py" --exe "$<TARGET_FILE:StyleUIQA>")
  set_tests_properties(TrackerArticulationLegatoBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1500)
endif()

# G3.5: same-pitch renewed attack evidence, without note/timing mutation.
add_executable(ArticulationReattackQA tests/ArticulationReattackQA.cpp)
target_compile_features(ArticulationReattackQA PRIVATE cxx_std_20)
add_test(NAME TrackerArticulationReattackUnit COMMAND ArticulationReattackQA)
set_tests_properties(TrackerArticulationReattackUnit PROPERTIES TIMEOUT 180)
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationReattackBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_reattack_origin.py" --exe "$<TARGET_FILE:StyleUIQA>")
  set_tests_properties(TrackerArticulationReattackBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1500)
endif()

# G3.6: non-tonal transient evidence only in immutable source gaps.
add_executable(ArticulationUnpitchedQA tests/ArticulationUnpitchedQA.cpp)
target_compile_features(ArticulationUnpitchedQA PRIVATE cxx_std_20)
add_test(NAME TrackerArticulationUnpitchedUnit COMMAND ArticulationUnpitchedQA)
set_tests_properties(TrackerArticulationUnpitchedUnit PROPERTIES TIMEOUT 180)
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationUnpitchedBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_unpitched_origin.py" --exe "$<TARGET_FILE:StyleUIQA>")
  set_tests_properties(TrackerArticulationUnpitchedBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1500)
endif()

# G3.7: combined source-only articulation evidence arbitration.
add_executable(ArticulationFusionQA tests/ArticulationFusionQA.cpp)
target_compile_features(ArticulationFusionQA PRIVATE cxx_std_20)
add_test(NAME TrackerArticulationFusionUnit COMMAND ArticulationFusionQA)
set_tests_properties(TrackerArticulationFusionUnit PROPERTIES TIMEOUT 180)
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationFusionBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_fusion_origin.py" --exe "$<TARGET_FILE:StyleUIQA>")
  set_tests_properties(TrackerArticulationFusionBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1800)
endif()

# G3.8: independent reference scoring and strict generated false-positive gate.
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationQualificationSelfTest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_qualification.py" --self-test)
  add_test(NAME TrackerArticulationQualificationBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_qualification_bridge.py" --exe "$<TARGET_FILE:StyleUIQA>" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-articulation-qualification-generated.json")
  set_tests_properties(TrackerArticulationQualificationSelfTest PROPERTIES TIMEOUT 60)
  set_tests_properties(TrackerArticulationQualificationBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1800)
endif()

# G4.1: local performed-DI evaluator tooling checks; CI never uses private recordings.
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerG41PerformedArticulationSelfTest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_performed.py" --self-test)
  add_test(NAME TrackerG41PerformedArticulationNativeSmoke COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_performed.py" --native-smoke --exe "$<TARGET_FILE:StyleUIQA>")
  set_tests_properties(TrackerG41PerformedArticulationSelfTest TrackerG41PerformedArticulationNativeSmoke PROPERTIES TIMEOUT 300)
endif()

# G3.10: real detector composition on generated PCM with independently
# scheduled immutable source-note timelines (not a native-import benchmark).
add_executable(ArticulationMixedPhraseQA tests/ArticulationMixedPhraseQA.cpp)
target_compile_features(ArticulationMixedPhraseQA PRIVATE cxx_std_20)
add_test(NAME TrackerArticulationMixedPhraseUnit COMMAND ArticulationMixedPhraseQA)
set_tests_properties(TrackerArticulationMixedPhraseUnit PROPERTIES TIMEOUT 240)

# G3.11: end-to-end native mixed-phrase import; reference labels only,
# no supplied source note timeline.
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationMixedNativeSelfTest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_mixed_native.py" --self-test)
  add_test(NAME TrackerArticulationMixedNativeBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_mixed_native.py" --exe "$<TARGET_FILE:StyleUIQA>" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-articulation-mixed-native-generated.json")
  set_tests_properties(TrackerArticulationMixedNativeSelfTest PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 120)
  set_tests_properties(TrackerArticulationMixedNativeBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1800)
endif()

# G3.11 correction: bounded silence-aware QA partition planner.
add_executable(ArticulationQuietPartitionQA tests/ArticulationQuietPartitionQA.cpp)
target_compile_features(ArticulationQuietPartitionQA PRIVATE cxx_std_20)
add_test(NAME TrackerArticulationMixedNativeQuietPartitionUnit COMMAND ArticulationQuietPartitionQA)
set_tests_properties(TrackerArticulationMixedNativeQuietPartitionUnit PROPERTIES TIMEOUT 120)

# G3.12: near-spaced / continuous source gestures and native robustness
# variants; the original G3.10/G3.11 gates remain separately registered.
add_test(NAME TrackerArticulationRobustSourceUnit COMMAND ArticulationMixedPhraseQA --robust)
set_tests_properties(TrackerArticulationRobustSourceUnit PROPERTIES TIMEOUT 240)
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationRobustNativeSelfTest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_mixed_native.py" --robust --self-test)
  add_test(NAME TrackerArticulationRobustNativeBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_mixed_native.py" --robust --exe "$<TARGET_FILE:StyleUIQA>" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-articulation-robust-native-generated.json")
  set_tests_properties(TrackerArticulationRobustNativeSelfTest PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 180)
  set_tests_properties(TrackerArticulationRobustNativeBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1800)
endif()

# G3.14: adversarial negative controls, independently scheduled source notes
# and native import without supplied notes. Preserve every positive gate.
add_executable(ArticulationNegativeQA tests/ArticulationNegativeQA.cpp)
target_compile_features(ArticulationNegativeQA PRIVATE cxx_std_20)
add_test(NAME TrackerArticulationNegativeSourceUnit COMMAND ArticulationNegativeQA)
set_tests_properties(TrackerArticulationNegativeSourceUnit PROPERTIES TIMEOUT 240)
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationNegativeNativeSelfTest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_negative.py" --self-test)
  add_test(NAME TrackerArticulationNegativeNativeBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_negative.py" --exe "$<TARGET_FILE:StyleUIQA>" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-articulation-negative-native-generated.json")
  set_tests_properties(TrackerArticulationNegativeNativeSelfTest PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 120)
  set_tests_properties(TrackerArticulationNegativeNativeBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1800)
endif()

# G3.15: deterministic gain/polarity transformations of the positive corpus.
add_test(NAME TrackerArticulationDynamicSourceUnit COMMAND ArticulationMixedPhraseQA --dynamic)
set_tests_properties(TrackerArticulationDynamicSourceUnit PROPERTIES TIMEOUT 240)
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationDynamicNativeSelfTest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_dynamic.py" --self-test)
  add_test(NAME TrackerArticulationDynamicNativeBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_dynamic.py" --exe "$<TARGET_FILE:StyleUIQA>" --baseline "${CMAKE_SOURCE_DIR}/style-ui-qa/di-articulation-qualification-generated.json" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-articulation-dynamic-native-generated.json")
  set_tests_properties(TrackerArticulationDynamicNativeSelfTest PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 180)
  set_tests_properties(TrackerArticulationDynamicNativeBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1800 DEPENDS TrackerArticulationQualificationBridge)
endif()

# G3.16: exact source translation and native sample-coordinate robustness.
add_test(NAME TrackerArticulationTranslatedSourceUnit COMMAND ArticulationMixedPhraseQA --translated)
set_tests_properties(TrackerArticulationTranslatedSourceUnit PROPERTIES TIMEOUT 240)
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationTranslatedNativeSelfTest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_translated.py" --self-test)
  add_test(NAME TrackerArticulationTranslatedNativeBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_translated.py" --exe "$<TARGET_FILE:StyleUIQA>" --baseline "${CMAKE_SOURCE_DIR}/style-ui-qa/di-articulation-qualification-generated.json" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-articulation-translated-native-generated.json")
  set_tests_properties(TrackerArticulationTranslatedNativeSelfTest PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 180)
  set_tests_properties(TrackerArticulationTranslatedNativeBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1800 DEPENDS TrackerArticulationQualificationBridge)
endif()

# G3.17: pitch/register coverage with independently scheduled note origins.
add_test(NAME TrackerArticulationRegisterSourceUnit COMMAND ArticulationMixedPhraseQA --register)
set_tests_properties(TrackerArticulationRegisterSourceUnit PROPERTIES TIMEOUT 240)
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationRegisterNativeSelfTest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_register.py" --self-test)
  add_test(NAME TrackerArticulationRegisterNativeBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_register.py" --exe "$<TARGET_FILE:StyleUIQA>" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-articulation-register-native-generated.json")
  set_tests_properties(TrackerArticulationRegisterNativeSelfTest PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 180)
  set_tests_properties(TrackerArticulationRegisterNativeBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1800)
endif()

# G3.18: low-B string coverage for vibrato and reattack only.
add_test(NAME TrackerArticulationLowRegisterSourceUnit COMMAND ArticulationMixedPhraseQA --low-b)
set_tests_properties(TrackerArticulationLowRegisterSourceUnit PROPERTIES TIMEOUT 240)
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationLowRegisterNativeSelfTest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_low_register.py" --self-test)
  add_test(NAME TrackerArticulationLowRegisterNativeBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_low_register.py" --exe "$<TARGET_FILE:StyleUIQA>" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-articulation-low-register-native-generated.json")
  set_tests_properties(TrackerArticulationLowRegisterNativeSelfTest PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 180)
  set_tests_properties(TrackerArticulationLowRegisterNativeBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1800)
endif()

# G3.19: low-register slide recognition and independent cycle contour veto.
add_test(NAME TrackerArticulationLowSlideSourceUnit COMMAND ArticulationMixedPhraseQA --low-slides)
set_tests_properties(TrackerArticulationLowSlideSourceUnit PROPERTIES TIMEOUT 240)
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationLowSlideNativeSelfTest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_low_slide.py" --self-test)
  add_test(NAME TrackerArticulationLowSlideNativeBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_low_slide.py" --exe "$<TARGET_FILE:StyleUIQA>" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-articulation-low-slide-native-generated.json")
  set_tests_properties(TrackerArticulationLowSlideNativeSelfTest PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 180)
  set_tests_properties(TrackerArticulationLowSlideNativeBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1800)
endif()

# G3.20: low-register hammer-on/pull-off compatible acoustic links.
add_test(NAME TrackerArticulationLowLegatoSourceUnit COMMAND ArticulationMixedPhraseQA --low-legato)
set_tests_properties(TrackerArticulationLowLegatoSourceUnit PROPERTIES TIMEOUT 240)
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationLowLegatoNativeSelfTest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_low_legato.py" --self-test)
  add_test(NAME TrackerArticulationLowLegatoNativeBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_low_legato.py" --exe "$<TARGET_FILE:StyleUIQA>" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-articulation-low-legato-native-generated.json")
  set_tests_properties(TrackerArticulationLowLegatoNativeSelfTest PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 180)
  set_tests_properties(TrackerArticulationLowLegatoNativeBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1800)
endif()

# G3.21: harmonic phase/DC robustness of offline low-register slide evidence.
add_executable(ArticulationTimbreQA tests/ArticulationTimbreQA.cpp)
target_compile_features(ArticulationTimbreQA PRIVATE cxx_std_20)
add_test(NAME TrackerArticulationTimbreUnit COMMAND ArticulationTimbreQA)
set_tests_properties(TrackerArticulationTimbreUnit PROPERTIES TIMEOUT 240)
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationTimbreNativeSelfTest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_timbre.py" --self-test)
  add_test(NAME TrackerArticulationTimbreNativeBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_timbre.py" --exe "$<TARGET_FILE:StyleUIQA>" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-articulation-timbre-native-generated.json")
  set_tests_properties(TrackerArticulationTimbreNativeSelfTest PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 180)
  set_tests_properties(TrackerArticulationTimbreNativeBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1800)
endif()
# G3.22: independent native signed-offset renewal and negative controls.
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationDCRenewalSelfTest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_reattack_dc.py" --self-test)
  add_test(NAME TrackerArticulationDCRenewalNativeBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_reattack_dc.py" --exe "$<TARGET_FILE:StyleUIQA>" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-articulation-reattack-dc-native-generated.json")
  set_tests_properties(TrackerArticulationDCRenewalSelfTest PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 180)
  set_tests_properties(TrackerArticulationDCRenewalNativeBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1800)
endif()

# G3.23: signed DI bias robustness of offline legato pitch links.
add_test(NAME TrackerArticulationDCLinkUnit COMMAND ArticulationLegatoQA --dc)
set_tests_properties(TrackerArticulationDCLinkUnit PROPERTIES TIMEOUT 240)
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationDCLinkSelfTest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_legato_dc.py" --self-test)
  add_test(NAME TrackerArticulationDCLinkNativeBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_legato_dc.py" --exe "$<TARGET_FILE:StyleUIQA>" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-articulation-legato-dc-native-generated.json")
  set_tests_properties(TrackerArticulationDCLinkSelfTest PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 180)
  set_tests_properties(TrackerArticulationDCLinkNativeBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1800)
endif()

# G3.24: distinguish fundamental vibrato from modulated harmonic timbre.
add_test(NAME TrackerArticulationFundamentalUnit COMMAND ArticulationEvidenceQA --timbre)
set_tests_properties(TrackerArticulationFundamentalUnit PROPERTIES TIMEOUT 240)
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationFundamentalSelfTest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_vibrato_timbre.py" --self-test)
  add_test(NAME TrackerArticulationFundamentalNativeBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_vibrato_timbre.py" --exe "$<TARGET_FILE:StyleUIQA>" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-articulation-vibrato-timbre-native-generated.json")
  set_tests_properties(TrackerArticulationFundamentalSelfTest PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 180)
  set_tests_properties(TrackerArticulationFundamentalNativeBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1800)
endif()

# G3.25: stable DI bias robustness of offline unpitched transients.
add_test(NAME TrackerArticulationDCTransientUnit COMMAND ArticulationUnpitchedQA --dc)
set_tests_properties(TrackerArticulationDCTransientUnit PROPERTIES TIMEOUT 240)
if(Python3_Interpreter_FOUND)
  add_test(NAME TrackerArticulationDCTransientSelfTest COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_unpitched_dc.py" --self-test)
  add_test(NAME TrackerArticulationDCTransientNativeBridge COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/di_articulation_unpitched_dc.py" --exe "$<TARGET_FILE:StyleUIQA>" --report "${CMAKE_SOURCE_DIR}/style-ui-qa/di-articulation-unpitched-dc-native-generated.json")
  set_tests_properties(TrackerArticulationDCTransientSelfTest PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 180)
  set_tests_properties(TrackerArticulationDCTransientNativeBridge PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 1800)
endif()
