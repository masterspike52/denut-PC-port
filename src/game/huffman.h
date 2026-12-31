#pragma once

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <vector>

struct BitStream;
class HuffmanNode;

// vtable 0x821649E0: a node of a HuffmanTree.
class HuffmanNodeBase
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    virtual ~HuffmanNodeBase();
    virtual void Print(std::ostream& out, int32_t depth) = 0; // prints it, indented by depth tabs
    virtual bool IsLeaf() = 0;                                 // whether it's a leaf
    virtual int32_t GetHeight() = 0;                              // its height, 1 for a leaf

    HuffmanNode* parent = nullptr; // 0x04, its parent
    uint32_t weight = 0;           // 0x08, its weight
};

// vtable 0x821649F0, 16 bytes on the Xbox.
class HuffmanLeaf : public HuffmanNodeBase
{
public:
    void Print(std::ostream& out, int32_t depth) override; // 0x826977C0
    bool IsLeaf() override { return true; }                 // 0x826B9BD0
    int32_t GetHeight() override { return 1; }                 // 0x826B9BD0

    uint32_t symbol = 0; // 0x0C, its symbol
};

// vtable 0x821649D0, 24 bytes on the Xbox: frees both branches with it.
class HuffmanNode : public HuffmanNodeBase
{
public:
    ~HuffmanNode() override;
    void Print(std::ostream& out, int32_t depth) override; // 0x826976B0
    bool IsLeaf() override { return false; }                // 0x826B9BC8
    int32_t GetHeight() override;                              // 0x82CC5170

    int32_t height = 0;                    // 0x0C, its height
    HuffmanNodeBase* zeroBranch = nullptr; // 0x10, the 0 branch
    HuffmanNodeBase* oneBranch = nullptr;  // 0x14, the 1 branch
};

// vtable 0x821649CC, 36 bytes on the Xbox: a code built from each symbol's weight, with an optional escape symbol
// after the others.
class HuffmanTree
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    HuffmanTree(uint32_t count, const uint32_t* weights, bool escape); // 0x82696EC0
    virtual ~HuffmanTree();

    HuffmanNodeBase* escapeLeaf = nullptr; // 0x04, the escape symbol's leaf, or null
    HuffmanNodeBase* root = nullptr;       // 0x08, the root
    std::vector<HuffmanNodeBase*> leaves;  // 0x0C, the leaves by symbol
};

// A symbol and whether it's the tree's escape symbol.
struct HuffmanSymbol
{
    uint32_t symbol;  // 0x00
    uint8_t isEscape; // 0x04
};

HuffmanSymbol* HuffmanTree_MakeSymbol(HuffmanSymbol* out, const HuffmanTree* tree, uint32_t symbol); // 0x82696E60
void HuffmanTree_EncodeSymbol(HuffmanTree* tree, const HuffmanSymbol* symbol, BitStream* stream); // 0x82697888
// 0x826978F0. The path from the root down to the node, a bit per branch: 1 for the second.
void HuffmanTree_WriteCodeBits(HuffmanTree* tree, const HuffmanNodeBase* node, BitStream* stream, bool escape);
// Follows the bits from the node to a leaf; the escape leaf when they run out first.
HuffmanNodeBase* HuffmanTree_DecodeSymbol(HuffmanTree* tree, HuffmanNodeBase* node, BitStream* stream); // 0x82697958
