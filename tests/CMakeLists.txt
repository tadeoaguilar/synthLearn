add_executable(synth_tests
    AdsrTests.cpp
    DecibelsTests.cpp
    FftTests.cpp
    FilterTests.cpp
    LfoTests.cpp
    LinearSmootherTests.cpp
    MidiTests.cpp
    ModMatrixTests.cpp
    NoiseTests.cpp
    NoteStackTests.cpp
    OscillatorTests.cpp
    PanTests.cpp
    SineOscillatorTests.cpp
    SynthEngineTests.cpp
    VoiceTests.cpp
    WavWriterTests.cpp
    support/AllocationCounter.cpp   # replaces global operator new (see the file)
)
target_link_libraries(synth_tests PRIVATE synth::dsp synth::render Catch2::Catch2WithMain)

# Register every Catch2 TEST_CASE individually with CTest so that
# `ctest -R <name>` can run a single test.
list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
include(Catch)
catch_discover_tests(synth_tests)
