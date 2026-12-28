#ifndef DENUT_STENCIL_HLSLI
#define DENUT_STENCIL_HLSLI

// The component that a stencil texture has its value in: Direct3D's second, as with Vulkan's views, but Metal's first.
#ifdef METAL
#define STENCIL x
#else
#define STENCIL y
#endif

#endif
