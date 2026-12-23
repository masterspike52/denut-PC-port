#include "assets/record_types.h"
#include "assets/types/anim_record.h"

namespace assets
{
void VisitAnimAsset(Codec& c, uint32_t at)
{
    VisitAnimRecord(c, at);
}
} // namespace assets
