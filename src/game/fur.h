#pragma once

#include <cstdint>

struct D3DTexture;

// What the FUR option changes. The game draws fur as layers that go out from the skin, each with the slice of its height
// from a stack of textures; it has them short, few and only near the camera.
void Fur_SetFull(bool isFull);
bool Fur_IsFull();

constexpr int32_t kFurParts = 2; // draws of full fur for each of the game's layers

// The game's layers for a model as far away.
int32_t Fur_LayerCount(float distance);

// The stack to draw in the place of one of the game's, which can be the same.
D3DTexture* Fur_StackFor(D3DTexture* stack);
