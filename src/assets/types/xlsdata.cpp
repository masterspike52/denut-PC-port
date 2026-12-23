#include "assets/record_types.h"

// The game's one xlsdata asset is 280 zero bytes. Only a name in the default asset refs table leads to it, and nothing
// looks that name up.
namespace assets
{
void VisitXlsData(Codec& c, uint32_t at)
{
    c.U32s("unk00", at, c.Size() / 4);
}
} // namespace assets
