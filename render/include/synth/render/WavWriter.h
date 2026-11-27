#pragma once
// Writes 16-bit PCM .wav files. Offline use only: this does file I/O, so it
// must never run on the audio thread, and it lives outside dsp/ on purpose.
// Lesson: docs/lessons/01-sine-to-wav.md
//
// A WAV file is a 44-byte header followed by raw samples:
//
//   offset size  field
//   0      4     "RIFF"
//   4      4     file size - 8                (patched in close())
//   8      4     "WAVE"
//   12     4     "fmt "
//   16     4     16  (size of the fmt chunk)
//   20     2     1   (format: 1 = integer PCM)
//   22     2     number of channels
//   24     4     sample rate
//   28     4     byte rate   = sampleRate * blockAlign
//   32     2     block align = channels * 2 bytes
//   34     2     16  (bits per sample)
//   36     4     "data"
//   40     4     size of the sample data in bytes (patched in close())
//   44     ...   samples, little-endian int16, channels interleaved (L R L R ...)

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>

namespace synth {

class WavWriter
{
public:
    // RAII: the constructor acquires the resource (opens the file) ...
    WavWriter(const std::filesystem::path& path, int sampleRate, int numChannels)
        : file_(path, std::ios::binary),
          sampleRate_(static_cast<std::uint32_t>(sampleRate)),
          numChannels_(static_cast<std::uint16_t>(numChannels))
    {
        if (file_)
            writeHeader();   // sizes are placeholders until close()
    }

    // ... and the destructor releases it, even on an early return or exception.
    ~WavWriter() { close(); }

    // A WavWriter owns its file, so copying one makes no sense.
    WavWriter(const WavWriter&) = delete;
    WavWriter& operator=(const WavWriter&) = delete;

    [[nodiscard]] bool isOpen() const { return file_.is_open() && file_.good(); }

    // Append samples. For more than one channel they must be interleaved.
    // Values are clamped to [-1, 1] first, so loud input clips instead of
    // wrapping around to the opposite sign.
    void write(std::span<const float> interleaved)
    {
        if (!isOpen())
            return;

        for (float sample : interleaved)
        {
            const float clamped = std::clamp(sample, -1.0f, 1.0f);
            const auto pcm = static_cast<std::int16_t>(std::lround(clamped * kFullScale));
            writeLE(static_cast<std::uint16_t>(pcm), 2);
        }
        dataBytes_ += static_cast<std::uint32_t>(interleaved.size() * kBytesPerSample);
    }

    // Patch the two size fields and close the file. Safe to call twice.
    void close()
    {
        if (!file_.is_open())
            return;

        file_.seekp(4);
        writeLE(36 + dataBytes_, 4);
        file_.seekp(40);
        writeLE(dataBytes_, 4);
        file_.close();
    }

private:
    static constexpr float kFullScale = 32767.0f;     // largest int16 value
    static constexpr std::uint32_t kBytesPerSample = 2;

    void writeHeader()
    {
        const std::uint32_t blockAlign = numChannels_ * kBytesPerSample;

        file_.write("RIFF", 4);
        writeLE(36, 4);                       // placeholder: 36 + dataBytes
        file_.write("WAVE", 4);
        file_.write("fmt ", 4);
        writeLE(16, 4);
        writeLE(1, 2);                        // PCM
        writeLE(numChannels_, 2);
        writeLE(sampleRate_, 4);
        writeLE(sampleRate_ * blockAlign, 4); // byte rate
        writeLE(blockAlign, 2);
        writeLE(16, 2);                       // bits per sample
        file_.write("data", 4);
        writeLE(0, 4);                        // placeholder: dataBytes
    }

    // Write the lowest `numBytes` bytes of `value`, least significant first
    // ("little-endian"). Doing it byte by byte with shifts gives the same file
    // on any CPU, whatever its native byte order.
    void writeLE(std::uint32_t value, int numBytes)
    {
        for (int i = 0; i < numBytes; ++i)
            file_.put(static_cast<char>((value >> (8 * i)) & 0xFF));
    }

    std::ofstream file_;
    std::uint32_t sampleRate_;
    std::uint16_t numChannels_;
    std::uint32_t dataBytes_ = 0;
};

} // namespace synth
