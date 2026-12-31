#pragma once

#include <cstdint>

#include "game/fixed_pool.h"

struct Array;
struct JobMessage;
struct ReplaySave;
class ReplayRecordingBase;

// The compression arena, 52 bytes on the Xbox.
struct CompressionArena // 0x82E19ED0
{
    ChunkedArena arena;  // 0x00
    int32_t blocksInUse; // 0x2C, the blocks taken and not yet given back
    Array* replaySaves;  // 0x30, the ReplaySave pointers CompressionArena_UpdateReplaySaves walks
};

CompressionArena* CompressionArena_GetInstance(); // 0x8226CBC8, made on first use

// A chunk of a replay recording, 48 bytes on the Xbox; the I/O thread compresses it once it's full.
struct ReplayChunk
{
    ReplayChunk* next;               // 0x00, the next chunk
    ReplayRecordingBase* keyframe; // 0x04, the keyframe ReplayRecording_RecordKeyframe recorded at its start, or null
    float keyframeTime;            // 0x08, the time of that keyframe; -1 without one
    float lastRecordTime;          // 0x0C, the time of its last record
    uint32_t dataSize;       // 0x10, the size of the data at rawData
    uint32_t keyframeOffset; // 0x14, dataSize once the keyframe was written
    uint8_t* rawData;        // 0x18, the data to compress; freed once it's compressed
    uint32_t dataCapacity;   // 0x1C, its block's size, as counted in *byteCount
    uint32_t state;          // 0x20
    uint8_t* compressedData; // 0x24, the compressed data after an 8-byte {compressed size, size} header
    uint32_t compressedSize; // 0x28, its size with the header
    uint32_t* byteCount;     // 0x2C, a byte count the blocks are added to and taken from
};

constexpr uint32_t kReplayChunkIdle = 0;
constexpr uint32_t kReplayChunkQueued = 1;
constexpr uint32_t kReplayChunkCompressing = 2;
constexpr uint32_t kReplayChunkCompressed = 3;
constexpr uint32_t kReplayChunkDone = 4;

// The allocator Zlib_ZAlloc and Zlib_ZFree go through; ReplayChunk_Compress points them at its arena.
extern void* (*g_zlibAlloc)(uint32_t size);
extern void (*g_zlibFree)(void* block);
void* Zlib_ZAlloc(void* opaque, uint32_t items, uint32_t size); // 0x823C0DC0
void Zlib_ZFree(void* opaque, void* address);                   // 0x823C0DD8

void ReplayChunk_HandleJob(JobMessage* message); // 0x82528DA8, job types 18, 19 and 20
bool ReplayChunk_Compress(ReplayChunk* chunk);          // 0x8252A4A8, also a virtual method
void* CompressionArena_Alloc(uint32_t size);    // 0x8252B878, from the compression arena
void CompressionArena_Free(void* block); // 0x8252B8D0, empties the arena once nothing is left in it
