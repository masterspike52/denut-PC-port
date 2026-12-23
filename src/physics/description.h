#pragma once

#include <cstdint>
#include <string_view>

#include "game/asset_handlers.h"
#include "libraries/havok.h"

// The objects of the havok assets, made from the JSON the installer turned their Havok packfiles into.

// hkClass, of which only the name is read.
struct HavokClass
{
    const char* name;
};

namespace physics
{
struct BuiltObjects
{
    HavokReferencedObject* owner;    // of all of them and with one reference, the caller's; null when they aren't right
    HavokReferencedObject* contents; // the last one, which the rest are for; not counted, as none of them is
};

// The objects of one of a havok asset's texts, install/converters/havok.cpp's "objects". With a type, only those whose
// contents are of it.
BuiltObjects BuildObjects(const void* text, uint32_t size, std::string_view type = {});

// The first triangles of the mesh a chunk's contents are or hold, or null. They're for the asset's loader to point at
// its data before anything uses the shape.
HavokTrianglesSubpart* FirstTriangles(void* contents);

// Builds what bodies with the shape collide with, which else happens once the first needs it. Slow for a level's mesh.
void PrepareShape(const void* shape);
} // namespace physics
