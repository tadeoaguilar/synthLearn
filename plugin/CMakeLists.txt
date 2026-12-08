# The JUCE plugin: a thin wrapper that connects the host (Ableton) to synth::dsp.
# Lesson: docs/lessons/02-plugin-skeleton.md
#
# juce_add_plugin() creates one shared-code target (synthLab) plus one small
# target per format (synthLab_VST3, synthLab_AU, synthLab_Standalone) that
# wraps it in the right bundle/binary for that format.

if(APPLE)
    set(SYNTHLAB_FORMATS VST3 AU Standalone)
    set(SYNTHLAB_COPY_AFTER_BUILD TRUE)    # into ~/Library/Audio/Plug-Ins/...
else()
    set(SYNTHLAB_FORMATS VST3 Standalone)
    # The Windows VST3 folder (C:\Program Files\Common Files\VST3) needs admin
    # rights, so we don't copy automatically there. See lesson 02.
    set(SYNTHLAB_COPY_AFTER_BUILD FALSE)
endif()

juce_add_plugin(synthLab
    COMPANY_NAME            "synthLab"
    PLUGIN_MANUFACTURER_CODE Slab           # 4 chars, at least one uppercase
    PLUGIN_CODE             Syl1            # 4 chars, unique per plugin of this manufacturer
    PRODUCT_NAME            "synthLab"
    FORMATS                 ${SYNTHLAB_FORMATS}
    IS_SYNTH                TRUE            # an instrument: makes sound, no audio input
    NEEDS_MIDI_INPUT        TRUE            # instruments live on MIDI tracks in Ableton
    NEEDS_MIDI_OUTPUT       FALSE
    IS_MIDI_EFFECT          FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES         Instrument Synth
    AU_MAIN_TYPE            kAudioUnitType_MusicDevice
    COPY_PLUGIN_AFTER_BUILD ${SYNTHLAB_COPY_AFTER_BUILD})

target_sources(synthLab PRIVATE
    PluginProcessor.cpp)

target_compile_definitions(synthLab PUBLIC
    JUCE_WEB_BROWSER=0                     # we don't embed a browser
    JUCE_USE_CURL=0                        # nor download anything
    JUCE_VST3_CAN_REPLACE_VST2=0)          # there was never a VST2 version

target_link_libraries(synthLab
    PRIVATE
        synth::dsp
        juce::juce_audio_utils             # pulls in audio_processors, gui, etc.
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)
