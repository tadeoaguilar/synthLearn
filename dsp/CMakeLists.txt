# The DSP engine. Header-only for now (INTERFACE library); it becomes a
# STATIC library once we add .cpp files in later steps.
add_library(synth_dsp INTERFACE)
add_library(synth::dsp ALIAS synth_dsp)

target_include_directories(synth_dsp INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(synth_dsp INTERFACE cxx_std_20)

if(MSVC)
    target_compile_options(synth_dsp INTERFACE /W4 /permissive-)
else()
    target_compile_options(synth_dsp INTERFACE -Wall -Wextra -Wpedantic)
endif()
