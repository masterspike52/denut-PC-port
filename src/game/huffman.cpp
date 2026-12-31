#include "game/huffman.h"

#include <algorithm>
#include <deque>
#include <ostream>
#include <string>

#include "core/bit_stream.h"
#include "core/memory.h"

void* HuffmanNodeBase::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void HuffmanNodeBase::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x82697A38, the deleting destructor
HuffmanNodeBase::~HuffmanNodeBase() {}

// 0x826977C0
void HuffmanLeaf::Print(std::ostream& out, int32_t depth)
{
    const auto indent = std::string(static_cast<size_t>(depth), '\t');
    out << indent << "Leaf: Value = " << static_cast<unsigned long>(symbol) << ", Freq = "
        << static_cast<unsigned long>(weight) << std::endl;
}

// 0x82697630
// 0x826975D8, the deleting destructor
HuffmanNode::~HuffmanNode()
{
    delete zeroBranch;
    delete oneBranch;
}

// 0x826976B0
void HuffmanNode::Print(std::ostream& out, int32_t depth)
{
    const auto indent = std::string(static_cast<size_t>(depth), '\t');
    out << indent << "Node: Freq = " << static_cast<unsigned long>(weight) << std::endl;
    out << indent << "{" << std::endl;
    zeroBranch->Print(out, depth + 1);
    oneBranch->Print(out, depth + 1);
    out << indent << "}" << std::endl;
}

// 0x82CC5170
int32_t HuffmanNode::GetHeight()
{
    return height;
}

void* HuffmanTree::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void HuffmanTree::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x82696EC0. Each round sorts the queue by weight and joins the two lightest; the taller of the two, or the
// lighter at the same height, takes the 1 branch.
HuffmanTree::HuffmanTree(uint32_t count, const uint32_t* weights, bool escape)
{
    const uint32_t size = escape ? count + 1 : count;
    leaves.resize(size);
    for (uint32_t i = 0; i < count; ++i)
    {
        auto* const leaf = new HuffmanLeaf;
        if (leaf)
        {
            leaf->weight = weights[i] <= 1 ? 1 : weights[i];
            leaf->symbol = i;
        }
        leaves[i] = leaf;
    }
    if (escape)
    {
        auto* const leaf = new HuffmanLeaf;
        if (leaf)
            leaf->symbol = count;
        leaves[count] = leaf;
        escapeLeaf = leaves[count];
    }

    std::deque<HuffmanNodeBase*> queue(size);
    for (uint32_t i = 0; i < size; ++i)
        queue[i] = leaves[i];
    while (queue.size() > 1)
    {
        // Stable, so that players on different systems get the same codes.
        std::stable_sort(queue.begin(), queue.end(),
                         [](const HuffmanNodeBase* a, const HuffmanNodeBase* b) { return a->weight < b->weight; });
        HuffmanNodeBase* const first = queue.front();
        queue.pop_front();
        HuffmanNodeBase* const second = queue.front();
        queue.pop_front();
        const bool swap = first->GetHeight() > second->GetHeight() ||
                          (first->GetHeight() == second->GetHeight() && first->weight < second->weight);
        auto* const node = new HuffmanNode;
        if (node)
        {
            HuffmanNodeBase* const zero = swap ? second : first;
            HuffmanNodeBase* const one = swap ? first : second;
            node->weight = zero->weight + one->weight;
            node->height = one->GetHeight() + 1;
            node->zeroBranch = zero;
            node->oneBranch = one;
            zero->parent = node;
            one->parent = node;
        }
        queue.push_back(node);
    }
    root = queue.front();
}

// 0x82697558
// 0x82697500, the deleting destructor
HuffmanTree::~HuffmanTree()
{
    delete root;
    root = nullptr;
}

// 0x82696E60
HuffmanSymbol* HuffmanTree_MakeSymbol(HuffmanSymbol* out, const HuffmanTree* tree, uint32_t symbol)
{
    out->symbol = symbol;
    out->isEscape = tree->escapeLeaf == tree->leaves[symbol];
    return out;
}

// 0x82697888
void HuffmanTree_EncodeSymbol(HuffmanTree* tree, const HuffmanSymbol* symbol, BitStream* stream)
{
    const HuffmanNodeBase* const leaf = tree->leaves[symbol->symbol];
    HuffmanTree_WriteCodeBits(tree, leaf, stream, tree->escapeLeaf == leaf);
}

// 0x826978F0
void HuffmanTree_WriteCodeBits(HuffmanTree* tree, const HuffmanNodeBase* node, BitStream* stream, bool escape)
{
    const HuffmanNode* const parent = node->parent;
    if (!parent)
        return;
    HuffmanTree_WriteCodeBits(tree, parent, stream, escape);
    BitStream_WriteBits(stream, node != parent->zeroBranch, 1);
}

// 0x82697958
HuffmanNodeBase* HuffmanTree_DecodeSymbol(HuffmanTree* tree, HuffmanNodeBase* node, BitStream* stream)
{
    if (node->IsLeaf())
        return node;
    for (;;)
    {
        const auto left = static_cast<int32_t>(8 * stream->size - 8 * stream->byteOffset - stream->bitOffset);
        const uint32_t bit = left > 0 ? BitStream_ReadBits(stream, 1) : 0;
        if (left <= 0)
            return tree->escapeLeaf;
        const auto* const branch = static_cast<HuffmanNode*>(node);
        node = bit ? branch->oneBranch : branch->zeroBranch;
        if (node->IsLeaf())
            return node;
    }
}
