#include "core/text_reader.h"

#include <cstring>

// 0x823342A0. A line ending in '\n' also loses the character before it, the '\r' of CRLF files.
const char* TextReader_NextLine(TextReader* reader)
{
    for (;;)
    {
        const char* lineStart = reader->cursor;
        if (reader->cursor - reader->start >= reader->size)
            return nullptr;
        while (*reader->cursor && *reader->cursor != '\n')
        {
            if (reader->cursor - reader->start >= reader->size)
                return nullptr;
            ++reader->cursor;
        }

        // The Xbox strncpy_s fails on a line that doesn't fit, which leaves it empty.
        const int32_t length = static_cast<int32_t>(reader->cursor - lineStart);
        if (length < static_cast<int32_t>(sizeof(reader->line)))
        {
            std::memcpy(reader->line, lineStart, length);
            reader->line[length] = '\0';
            if (*reader->cursor == '\n' && length > 0)
                reader->line[length - 1] = '\0';
        }
        else
        {
            reader->line[0] = '\0';
        }
        ++reader->cursor;

        if (reader->line[0] == '#')
            continue;
        const char* c = lineStart;
        while (c < reader->cursor && static_cast<signed char>(*c) <= ' ')
            ++c;
        if (c != reader->cursor)
            return reader->line;
    }
}
