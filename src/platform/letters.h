#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Text in fonts the program brings along, for systems without one that's sure to be there. Texts are UTF-8, and sizes
// those of the letter M in pixels.
namespace platform::letters
{
enum class Face
{
    Regular,
    Bold,
};

// How much of each pixel a line covers, up to 255.
struct Cover
{
    int width = 0;
    int height = 0; // the line's, whichever letters are in it
    std::vector<uint8_t> values;
};

float LineHeight(Face face, float size);
float Width(std::string_view text, Face face, float size);
Cover Draw(std::string_view line, Face face, float size);
std::vector<std::string> Break(std::string_view text, Face face, float size, float width); // into lines, between words
std::string Shorten(std::string_view line, Face face, float size, float width); // with dots at its end if it's too long

std::string Utf8(std::u16string_view text);
} // namespace platform::letters
