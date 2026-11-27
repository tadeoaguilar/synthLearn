cmake_minimum_required(VERSION 3.25)
project(synthLab VERSION 0.0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

# --- DSP engine: pure C++, no JUCE ------------------------------------------
add_subdirectory(dsp)

# --- Offline rendering: WAV writer + render programs (file I/O, not real-time)
add_subdirectory(render)

# --- Tests -------------------------------------------------------------------
option(SYNTHLAB_BUILD_TESTS "Build unit tests" ON)
if(SYNTHLAB_BUILD_TESTS)
    FetchContent_Declare(Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG        v3.7.1
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(Catch2)
    enable_testing()
    add_subdirectory(tests)
endif()

# --- Plugin (JUCE) arrives in Step 2 -----------------------------------------
# add_subdirectory(plugin)
