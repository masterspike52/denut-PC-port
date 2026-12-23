#pragma once

#include <windows.h>

#include <d3d12.h>
#include <wrl/client.h>

#include <cstdint>
#include <future>
#include <map>
#include <memory>
#include <vector>

// Gives Direct3D 12's resources places in big heaps, since one with memory of its own can take milliseconds to make.
namespace render
{
struct HeapBlock;

struct HeapPlace
{
    HeapBlock* block = nullptr; // null for nowhere
    uint64_t offset = 0;
    uint64_t size = 0;
};

class HeapPool
{
public:
    HeapPool();
    ~HeapPool();

    // The flags say what the heaps are for: only buffers, or only textures that aren't targets.
    void Init(ID3D12Device* device, D3D12_HEAP_FLAGS flags);

    // Nowhere when that's too big for a heap or there's no memory.
    HeapPlace Allocate(uint64_t size, uint64_t alignment);
    void Free(const HeapPlace& place);
    static ID3D12Heap* HeapOf(const HeapPlace& place);

private:
    using HeapPointer = Microsoft::WRL::ComPtr<ID3D12Heap>;

    void MakeSpare();
    static HeapPlace AllocateIn(HeapBlock& block, uint64_t size, uint64_t alignment);

    ID3D12Device* m_device = nullptr;
    D3D12_HEAP_FLAGS m_flags = D3D12_HEAP_FLAG_NONE;
    std::vector<std::unique_ptr<HeapBlock>> m_blocks;
    std::future<HeapPointer> m_spare; // another thread makes the next heap before it's needed
};
} // namespace render
