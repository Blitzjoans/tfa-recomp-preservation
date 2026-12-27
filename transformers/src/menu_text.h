#pragma once
// The port's own menus in the game's language (menu_text.cpp): F1 and the rows the port adds to the game's Options.
//
// The code keeps its texts in English and asks for them here as they are drawn: the English text is the key, menu_words.inc
// has the French, Spanish, German and Italian ones, and a text it does not have shows in English. The language is the game's
// (language.h: the overlay's Gameplay > Language, or the console's), so it changes with it while the game runs.
//
// TF_MENU_TEXT_MISSING=1 (tests) logs each text asked for that has no translation, once.

#include <initializer_list>
#include <string>

struct ImVec4;

namespace menu_text
{
    // `text` in the game's language, or `text` itself: the table's texts as they are.
    const char *t(const char *text);
    // The same, and texts made of known ones: with numbers in them ("Remake 3 broken images" is the table's "Remake {0} broken
    // images"), with something in brackets at the end, and sentences one after the other.
    std::string t(const std::string &text);
    // A pattern in the game's language with {0}, {1}... replaced by `parts` (which are put in as they are).
    std::string fill(const char *pattern, std::initializer_list<std::string> parts);
    // For the game's own screens: the same, in the game font's bytes (Windows-1252). A slider's row is its name and its choice
    // ("Vibration 75%"): each on its own.
    const std::string &inGameFont(const std::string &text);
}

// ImGui's text calls with their format in the game's language (a "%s" alone: the text given).
namespace say
{
    void text(const char *format, ...);
    void disabled(const char *format, ...);
    void wrapped(const char *format, ...);
    void coloured(const ImVec4 &colour, const char *format, ...);
    void plain(const char *text);
}
