#include "assets/record_types.h"

// The maps of Klungo's second game: columns, rows, then a tile number each, row by row.
// What Rare's level editor saved for itself follows, which the game doesn't read.
namespace assets
{
void VisitLevel(Codec& c, uint32_t at)
{
    const uint32_t columns = c.U32("columns", at);
    const uint32_t rows = c.U32("rows", at + 4);
    const uint32_t end = at + 8 + columns * rows * 4;
    c.I32s("tiles", at + 8, columns * rows);
    c.Bytes("editorSettings", end, c.Size() - end);
}
} // namespace assets
