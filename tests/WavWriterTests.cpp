#include <catch2/catch_test_macros.hpp>

#include <synth/render/WavWriter.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {
std::vector<std::uint8_t> readAllBytes(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
}

// Little-endian readers: the mirror image of WavWriter::writeLE.
std::uint32_t u32(const std::vector<std::uint8_t>& b, std::size_t at)
{
    return static_cast<std::uint32_t>(b[at]) | (static_cast<std::uint32_t>(b[at + 1]) << 8)
         | (static_cast<std::uint32_t>(b[at + 2]) << 16) | (static_cast<std::uint32_t>(b[at + 3]) << 24);
}
std::uint16_t u16(const std::vector<std::uint8_t>& b, std::size_t at)
{
    return static_cast<std::uint16_t>(b[at] | (b[at + 1] << 8));
}
std::int16_t i16(const std::vector<std::uint8_t>& b, std::size_t at)
{
    return static_cast<std::int16_t>(u16(b, at));
}
std::string tag(const std::vector<std::uint8_t>& b, std::size_t at)
{
    return std::string(b.begin() + static_cast<std::ptrdiff_t>(at),
                       b.begin() + static_cast<std::ptrdiff_t>(at + 4));
}

std::filesystem::path tempWav(const char* name)
{
    return std::filesystem::temp_directory_path() / name;
}
} // namespace

TEST_CASE("WavWriter: header describes the data", "[render][wav]")
{
    const auto path = tempWav("synthlab_header.wav");
    {
        synth::WavWriter wav(path, 48000, 2);
        REQUIRE(wav.isOpen());
        const std::array<float, 6> stereo{ 0.f, 0.f, 0.f, 0.f, 0.f, 0.f };   // 3 frames
        wav.write(stereo);
    }   // destructor runs here and finalizes the header (RAII)

    const auto b = readAllBytes(path);
    REQUIRE(b.size() == 44 + 6 * 2);
    CHECK(tag(b, 0) == "RIFF");
    CHECK(u32(b, 4) == 36 + 12);
    CHECK(tag(b, 8) == "WAVE");
    CHECK(tag(b, 12) == "fmt ");
    CHECK(u32(b, 16) == 16);
    CHECK(u16(b, 20) == 1);            // PCM
    CHECK(u16(b, 22) == 2);            // channels
    CHECK(u32(b, 24) == 48000);        // sample rate
    CHECK(u32(b, 28) == 48000 * 4);    // byte rate
    CHECK(u16(b, 32) == 4);            // block align
    CHECK(u16(b, 34) == 16);           // bits per sample
    CHECK(tag(b, 36) == "data");
    CHECK(u32(b, 40) == 12);           // data bytes

    std::filesystem::remove(path);
}

TEST_CASE("WavWriter: float samples become clamped int16", "[render][wav]")
{
    const auto path = tempWav("synthlab_samples.wav");
    {
        synth::WavWriter wav(path, 44100, 1);
        const std::array<float, 6> samples{ 0.0f, 1.0f, -1.0f, 0.5f, 2.0f, -2.0f };
        wav.write(samples);
    }

    const auto b = readAllBytes(path);
    REQUIRE(b.size() == 44 + 6 * 2);
    CHECK(i16(b, 44) == 0);
    CHECK(i16(b, 46) == 32767);
    CHECK(i16(b, 48) == -32767);
    CHECK(i16(b, 50) == 16384);        // 0.5 * 32767 = 16383.5, rounded
    CHECK(i16(b, 52) == 32767);        // 2.0 clipped to 1.0
    CHECK(i16(b, 54) == -32767);       // -2.0 clipped to -1.0

    std::filesystem::remove(path);
}

TEST_CASE("WavWriter: close() can be called before the destructor", "[render][wav]")
{
    const auto path = tempWav("synthlab_close.wav");
    synth::WavWriter wav(path, 48000, 1);
    const std::array<float, 2> samples{ 0.25f, -0.25f };
    wav.write(samples);
    wav.close();
    wav.close();                       // second call does nothing
    CHECK_FALSE(wav.isOpen());

    const auto b = readAllBytes(path);
    REQUIRE(b.size() == 48);
    CHECK(u32(b, 40) == 4);

    std::filesystem::remove(path);
}
