#include "assets/record_types.h"

// Asset id lists: ids up to a null one, which ends the asset.
namespace assets
{
void VisitAidList(Codec& c, uint32_t at)
{
    c.Aids("ids", at, c.Size() / 4);
}
} // namespace assets
