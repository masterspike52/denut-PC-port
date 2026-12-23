#include "assets/record_types.h"

// XUI's own XUIZ archives, whole: XuiPackageReader_InitFromStream (0x82A49410) parses the file, unaligned entries and
// all. The format is big-endian by definition, in the archive and in its XUIB files, so its reader does the swapping.
namespace assets
{
void VisitXuiPackage(Codec& c, uint32_t at)
{
    c.Bytes("xuiz", at, c.Size());
}
} // namespace assets
