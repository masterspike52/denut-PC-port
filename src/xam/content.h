#pragma once

// The parts of the content packages (xam/content.cpp) that other files of the port need.
namespace xam
{
// Whether denut_install put a downloadable package under content\dlc.
bool HasMarketplaceContent();
// A write into the open package failed, so closing it keeps the old one instead.
void NoteContentWriteFailed();
} // namespace xam
