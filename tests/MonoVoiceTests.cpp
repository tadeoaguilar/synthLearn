#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <synth/voice/MonoVoice.h>

using Catch::Matchers::WithinAbs;

namespace {
constexpr double kSampleRate = 48000.0;

synth::MonoVoice makeVoice(double glideMs)
{
    synth::MonoVoice v;
    v.prepare(kSampleRate, 512);
    v.setGlideMs(glideMs);
    return v;
}

void run(synth::MonoVoice& v, int samples)
{
    for (int i = 0; i < samples; ++i)
        (void)v.process();
}
} // namespace

TEST_CASE("Voice: the first note doesn't glide", "[voice]")
{
    auto v = makeVoice(100.0);
    v.noteOn(72, 1.0f);
    run(v, 1);
    CHECK_THAT(v.getCurrentNote(), WithinAbs(72.0, 1e-12));
}

TEST_CASE("Voice: legato glides evenly in semitones", "[voice]")
{
    auto v = makeVoice(100.0);   // 100 ms = 4800 samples
    v.noteOn(60, 1.0f);
    run(v, 100);
    v.noteOn(72, 1.0f);          // still sounding: glide

    run(v, 2400);                // halfway through the glide
    CHECK_THAT(v.getCurrentNote(), WithinAbs(66.0, 1e-6));   // halfway in pitch: F#

    run(v, 2400);
    CHECK_THAT(v.getCurrentNote(), WithinAbs(72.0, 1e-12));
}

TEST_CASE("Voice: glide 0 changes pitch at once", "[voice]")
{
    auto v = makeVoice(0.0);
    v.noteOn(60, 1.0f);
    v.noteOn(67, 1.0f);
    CHECK_THAT(v.getCurrentNote(), WithinAbs(67.0, 1e-12));
}

TEST_CASE("Voice: note off fades out within the declick time", "[voice]")
{
    auto v = makeVoice(0.0);
    v.noteOn(69, 1.0f);
    run(v, 1000);
    v.noteOff();
    CHECK(v.isActive());   // still fading

    const int declickSamples = static_cast<int>(synth::MonoVoice::kDeclickMs * kSampleRate / 1000.0);
    run(v, declickSamples);
    CHECK_FALSE(v.isActive());
    CHECK_THAT(v.process(), WithinAbs(0.0, 1e-9));
}

TEST_CASE("Voice: silent until a note arrives", "[voice]")
{
    auto v = makeVoice(0.0);
    CHECK_FALSE(v.isActive());
    for (int i = 0; i < 100; ++i)
        CHECK_THAT(v.process(), WithinAbs(0.0, 1e-9));
}
