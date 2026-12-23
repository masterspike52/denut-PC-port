#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

// The Xbox 360's shader microcode as plain structs. What each bit means is what Microsoft's own disassembler in the game
// prints for it: ShaderDisasm_PrintInstruction 0x826D7BE8 and the functions named below.
namespace install
{
// Control flow, in the order of the opcodes (0x8263C970 walks it, 0x8263C480 the execs).
enum ShaderFlow : uint32_t
{
    ShaderFlow_Nop,
    ShaderFlow_Exec,
    ShaderFlow_ExecEnd,
    ShaderFlow_BoolExec,
    ShaderFlow_BoolExecEnd,
    ShaderFlow_PredicateExec,
    ShaderFlow_PredicateExecEnd,
    ShaderFlow_Loop,
    ShaderFlow_EndLoop,
    ShaderFlow_Call,
    ShaderFlow_Return,
    ShaderFlow_Jump,
    ShaderFlow_Allocate,
    ShaderFlow_BoolExecClean, // like BoolExec and BoolExecEnd to a translator
    ShaderFlow_BoolExecEndClean,
    ShaderFlow_VertexFetchesEnd,
};

enum ShaderAllocation : uint32_t
{
    ShaderAllocation_Position = 1,
    ShaderAllocation_Outputs = 2, // interpolators or colours
    ShaderAllocation_Memory = 3,
};

struct ShaderControl
{
    uint32_t op = 0;         // ShaderFlow
    uint32_t address = 0;    // an exec's first instruction, or a jump's or loop's control flow target
    uint32_t count = 0;      // an exec's instructions
    uint32_t fetches = 0;    // a bit for each of them that is a fetch
    uint32_t boolean = 0;    // the bool constant tested
    bool condition = false;  // the value that lets it run or jump
    bool unconditional = false;
    bool predicated = false; // a jump that tests the predicate instead of a bool constant
    uint32_t loop = 0;       // the loop constant
    uint32_t allocation = 0; // ShaderAllocation
};

// The vector unit's operations, in the order of the names at 0x82D88E00 on (0x826D6558).
enum ShaderVectorOp : uint32_t
{
    ShaderVectorOp_Add,
    ShaderVectorOp_Mul,
    ShaderVectorOp_Max,
    ShaderVectorOp_Min,
    ShaderVectorOp_Seq,
    ShaderVectorOp_Sgt,
    ShaderVectorOp_Sge,
    ShaderVectorOp_Sne,
    ShaderVectorOp_Frc,
    ShaderVectorOp_Trunc,
    ShaderVectorOp_Floor,
    ShaderVectorOp_Mad,
    ShaderVectorOp_CndEq,
    ShaderVectorOp_CndGe,
    ShaderVectorOp_CndGt,
    ShaderVectorOp_Dp4,
    ShaderVectorOp_Dp3,
    ShaderVectorOp_Dp2Add,
    ShaderVectorOp_Cube,
    ShaderVectorOp_Max4,
    ShaderVectorOp_SetpEqPush,
    ShaderVectorOp_SetpNePush,
    ShaderVectorOp_SetpGtPush,
    ShaderVectorOp_SetpGePush,
    ShaderVectorOp_KillEq,
    ShaderVectorOp_KillGt,
    ShaderVectorOp_KillGe,
    ShaderVectorOp_KillNe,
    ShaderVectorOp_Dst,
    ShaderVectorOp_MaxA,
};

// The scalar unit's (0x826D6938).
enum ShaderScalarOp : uint32_t
{
    ShaderScalarOp_Adds,
    ShaderScalarOp_AddsPrev,
    ShaderScalarOp_Muls,
    ShaderScalarOp_MulsPrev,
    ShaderScalarOp_MulsPrev2,
    ShaderScalarOp_Maxs,
    ShaderScalarOp_Mins,
    ShaderScalarOp_Seqs,
    ShaderScalarOp_Sgts,
    ShaderScalarOp_Sges,
    ShaderScalarOp_Snes,
    ShaderScalarOp_Frcs,
    ShaderScalarOp_Truncs,
    ShaderScalarOp_Floors,
    ShaderScalarOp_Exp,
    ShaderScalarOp_Logc,
    ShaderScalarOp_Log,
    ShaderScalarOp_Rcpc,
    ShaderScalarOp_Rcpf,
    ShaderScalarOp_Rcp,
    ShaderScalarOp_Rsqc,
    ShaderScalarOp_Rsqf,
    ShaderScalarOp_Rsq,
    ShaderScalarOp_MaxAs,
    ShaderScalarOp_MaxAsf,
    ShaderScalarOp_Subs,
    ShaderScalarOp_SubsPrev,
    ShaderScalarOp_SetpEq,
    ShaderScalarOp_SetpNe,
    ShaderScalarOp_SetpGt,
    ShaderScalarOp_SetpGe,
    ShaderScalarOp_SetpInv,
    ShaderScalarOp_SetpPop,
    ShaderScalarOp_SetpClr,
    ShaderScalarOp_SetpRstr,
    ShaderScalarOp_KillsEq,
    ShaderScalarOp_KillsGt,
    ShaderScalarOp_KillsGe,
    ShaderScalarOp_KillsNe,
    ShaderScalarOp_KillsOne,
    ShaderScalarOp_Sqrt,
    ShaderScalarOp_Unk41,
    ShaderScalarOp_Mulsc, // the constant forms have two numbers each, the low bit being part of the register's
    ShaderScalarOp_Mulsc1,
    ShaderScalarOp_Addsc,
    ShaderScalarOp_Addsc1,
    ShaderScalarOp_Subsc,
    ShaderScalarOp_Subsc1,
    ShaderScalarOp_Sin,
    ShaderScalarOp_Cos,
    ShaderScalarOp_RetainPrev,
};

struct ShaderOperand
{
    bool constant = false;
    uint32_t number = 0;
    bool relative = false; // a constant's number counts from a0
    uint32_t lanes = 0;    // the component each lane reads, two bits each
    bool absolute = false; // before negate
    bool negate = false;
};

// A vector and a scalar operation that run together: both read before either writes.
struct ShaderAlu
{
    bool exports = false; // both targets are then the one export register
    uint32_t vectorOp = 0;
    uint32_t vectorTarget = 0;
    uint32_t vectorMask = 0;
    bool vectorSaturate = false;
    uint32_t scalarOp = 0;
    uint32_t scalarTarget = 0;
    uint32_t scalarMask = 0;
    bool scalarSaturate = false;
    uint32_t zeros = 0; // an export's components set to 0 and to 1
    uint32_t ones = 0;
    ShaderOperand operands[3];
    ShaderOperand scalarRegister; // the second operand of Mulsc, Addsc and Subsc; the first is operands[2]
};

// Vertex formats, by the number their names have in the table at 0x82D89070.
enum ShaderFormat : uint32_t
{
    ShaderFormat_8_8_8_8 = 6,
    ShaderFormat_2_10_10_10 = 7,
    ShaderFormat_16_16 = 25,
    ShaderFormat_16_16_16_16 = 26,
    ShaderFormat_16_16_Float = 31,
    ShaderFormat_16_16_16_16_Float = 32,
    ShaderFormat_32 = 33,
    ShaderFormat_32_Float = 36,
    ShaderFormat_32_32_Float = 37,
    ShaderFormat_32_32_32_32_Float = 38,
    ShaderFormat_32_32_32_Float = 57,
};

constexpr uint32_t kFetchZero = 4; // what a fetch's target component gets besides 0 to 3, the fetched ones
constexpr uint32_t kFetchOne = 5;
constexpr uint32_t kFetchKeep = 7;

struct ShaderVertexFetch
{
    uint32_t source = 0; // the register and component with the index
    uint32_t sourceComponent = 0;
    uint32_t stream = 0;
    uint32_t format = 0; // ShaderFormat
    bool isSigned = false;
    bool integer = false; // not divided by its largest value
    bool mini = false;    // from the vertex of the last fetch that wasn't
    uint32_t stride = 0;  // in bytes
    int32_t offset = 0;
};

// The texture fetches the game's shaders have (0x826D6D98); the names are at 0x82DA3350.
enum ShaderTextureOp : uint32_t
{
    ShaderTextureOp_Fetch = 1,
    ShaderTextureOp_GetComputedLod = 17,
    ShaderTextureOp_SetLod = 24,
};

constexpr uint32_t kFilterKeep = 3; // the sampler's own
constexpr uint32_t kAnisotropyKeep = 7;

struct ShaderTextureFetch
{
    uint32_t op = 0; // ShaderTextureOp
    uint32_t source = 0;
    uint32_t sourceComponents = 0; // two bits each
    uint32_t constant = 0;
    uint32_t dimension = 0; // 0 1D, 1 2D, 2 3D, 3 cube
    bool unnormalized = false;
    uint32_t magFilter = 0; // 0 point, 1 linear, 2 base map, 3 the sampler's
    uint32_t minFilter = 0;
    uint32_t mipFilter = 0;
    uint32_t anisotropy = 0; // 0 none, then twice as much each, 7 the sampler's
    uint32_t volumeMagFilter = 0;
    uint32_t volumeMinFilter = 0;
    bool computedLod = false;
    bool registerLod = false; // what SetLod last gave
    int32_t offsets[3] = {0, 0, 0}; // in half texels
};

enum ShaderInstructionKind : uint32_t
{
    ShaderInstructionKind_Alu,
    ShaderInstructionKind_VertexFetch,
    ShaderInstructionKind_TextureFetch,
};

struct ShaderInstruction
{
    uint32_t kind = 0; // ShaderInstructionKind
    bool predicated = false;
    bool condition = false;
    uint32_t target = 0;  // a fetch's
    uint32_t swizzle = 0; // and what each component of it gets, three bits each
    ShaderAlu alu;
    ShaderVertexFetch vertex;
    ShaderTextureFetch texture;
};

struct ShaderLiteral
{
    uint32_t number = 0;
    uint32_t bits[4] = {0, 0, 0, 0};
};

struct ShaderLoopConstant
{
    uint32_t number = 0;
    uint32_t value = 0;
};

struct ShaderElement
{
    uint32_t instruction = 0;
    uint32_t usage = 0; // D3DDECLUSAGE
    uint32_t usageIndex = 0;
};

struct ShaderInterpolator
{
    uint32_t usage = 0;
    uint32_t usageIndex = 0;
    uint32_t number = 0; // the pixel shader's register, or the vertex shader's export
    uint32_t mask = 0;
};

struct ShaderCode
{
    bool vertex = false;
    bool bound = false; // its elements have a stream, offset and format already (D3DVertexShader_Bind 0x8263FBD0)
    uint32_t generatedRegister = 0; // where a pixel shader finds its position and point coordinates, or 0
    bool generatesPosition = false;
    std::vector<ShaderControl> controls;
    std::vector<ShaderInstruction> instructions; // by the address the control flow has; those before the first are empty
    std::vector<ShaderLiteral> literals;
    std::vector<ShaderLoopConstant> loopConstants;
    std::vector<ShaderElement> elements;
    std::vector<ShaderInterpolator> interpolators;
};

// From a whole container (assets/types/shader_record.h); false with the reason for one it doesn't fully understand,
// which includes any set bit that has no meaning here.
bool DecodeShader(std::span<const uint8_t> shader, ShaderCode* code, std::string* why);

// 64-bit FNV-1a of a whole container's literals and microcode, by which models.list tells shaders apart.
uint64_t HashShaderCode(std::span<const uint8_t> shader);
} // namespace install
