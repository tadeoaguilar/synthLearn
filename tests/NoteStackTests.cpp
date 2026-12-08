#include <catch2/catch_test_macros.hpp>

#include <synth/voice/NoteStack.h>

TEST_CASE("NoteStack: the last pressed note is on top", "[notestack]")
{
    synth::NoteStack s;
    CHECK(s.empty());
    s.push(60);
    s.push(64);
    s.push(67);
    CHECK(s.top() == 67);
    CHECK(s.size() == 3);
}

TEST_CASE("NoteStack: releasing the top returns to the previous note", "[notestack]")
{
    synth::NoteStack s;
    s.push(60);
    s.push(64);
    CHECK(s.remove(64));
    CHECK(s.top() == 60);
}

TEST_CASE("NoteStack: releasing an older note keeps the top", "[notestack]")
{
    synth::NoteStack s;
    s.push(60);
    s.push(64);
    s.push(67);
    CHECK(s.remove(60));
    CHECK(s.top() == 67);
    CHECK(s.remove(67));
    CHECK(s.top() == 64);   // order of the rest is preserved
}

TEST_CASE("NoteStack: pressing a held note again moves it to the top", "[notestack]")
{
    synth::NoteStack s;
    s.push(60);
    s.push(64);
    s.push(60);
    CHECK(s.size() == 2);
    CHECK(s.top() == 60);
}

TEST_CASE("NoteStack: removing a note that isn't held does nothing", "[notestack]")
{
    synth::NoteStack s;
    s.push(60);
    CHECK_FALSE(s.remove(61));
    CHECK(s.size() == 1);
}

TEST_CASE("NoteStack: all 128 notes fit; out-of-range notes are ignored", "[notestack]")
{
    synth::NoteStack s;
    for (int n = 0; n < 128; ++n)
        s.push(n);
    CHECK(s.size() == 128);
    s.push(128);
    s.push(-1);
    CHECK(s.size() == 128);
    CHECK(s.top() == 127);
    s.clear();
    CHECK(s.empty());
}
