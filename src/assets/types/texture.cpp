#include "assets/record_types.h"
#include "assets/types/texture_record.h"

namespace assets
{
void VisitTexture(Codec& c, uint32_t at)
{
    VisitTextureRecord(c, at);
}
} // namespace assets
