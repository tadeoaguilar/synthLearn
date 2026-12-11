# Offline rendering: file I/O helpers and small programs that write audio files.
# Kept separate from dsp/ because dsp/ must not do I/O (it runs on the audio thread).
add_library(synth_render INTERFACE)
add_library(synth::render ALIAS synth_render)
target_include_directories(synth_render INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(synth_render INTERFACE synth::dsp)

add_executable(render_sine render_sine.cpp)
target_link_libraries(render_sine PRIVATE synth::render)

add_executable(render_adsr render_adsr.cpp)
target_link_libraries(render_adsr PRIVATE synth::render)

add_executable(render_osc render_osc.cpp)
target_link_libraries(render_osc PRIVATE synth::render)

add_executable(render_chord render_chord.cpp)
target_link_libraries(render_chord PRIVATE synth::render)

add_executable(render_filter render_filter.cpp)
target_link_libraries(render_filter PRIVATE synth::render)

add_executable(render_mod render_mod.cpp)
target_link_libraries(render_mod PRIVATE synth::render)
