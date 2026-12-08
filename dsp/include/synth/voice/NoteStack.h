#pragma once
// The keys currently held, in the order they were pressed.
// Lesson: docs/lessons/03-midi-mono-voice.md
//
// A monophonic synth plays one note at a time. When you hold C, then press E,
// it plays E ("last-note priority"). Release E while still holding C and it
// goes back to C. That needs memory of what is held, in order: a stack, but
// one where any element can be removed (you can release C first).
//
// Fixed capacity, no allocation: there are only 128 MIDI notes and each can
// be held at most once, so a 128-slot array can never overflow.

#include <algorithm>
#include <array>
#include <cstdint>

namespace synth {

class NoteStack
{
public:
    static constexpr int kCapacity = 128;

    // Press: move the note to the top (removing an older copy if present).
    void push(int note) noexcept
    {
        if (note < 0 || note >= kCapacity)
            return;
        remove(note);
        notes_[static_cast<std::size_t>(size_++)] = static_cast<std::uint8_t>(note);
    }

    // Release: take the note out, wherever it is. Returns false if not held.
    bool remove(int note) noexcept
    {
        const auto end = notes_.begin() + size_;
        const auto it = std::find(notes_.begin(), end, static_cast<std::uint8_t>(note));
        if (it == end)
            return false;
        std::copy(it + 1, end, it);   // shift the newer notes down one slot
        --size_;
        return true;
    }

    void clear() noexcept { size_ = 0; }

    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }
    [[nodiscard]] int size() const noexcept { return size_; }

    // The most recently pressed note that is still held. Only valid if !empty().
    [[nodiscard]] int top() const noexcept { return notes_[static_cast<std::size_t>(size_ - 1)]; }

private:
    std::array<std::uint8_t, kCapacity> notes_{};
    int size_ = 0;
};

} // namespace synth
