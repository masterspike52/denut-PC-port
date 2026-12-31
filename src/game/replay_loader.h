#pragma once

#include <cstdint>

struct FixedPool;
struct ReplayRecordList;

// 0 when the replay can be played: 1 without one, 5 without data, 6 for another version or record layout, 4 when
// it needs DLC flags this build lacks, 2 when its records don't parse.
int32_t Replay_ValidateHeader(const void* replay, uint32_t size); // 0x82517298

// Unpacks each compressed chunk after the header and parses its records into the two lists; with checkOnly the
// records are only checked. Types from typeLimit up fail.
bool Replay_LoadRecords(FixedPool* pool, ReplayRecordList** lists, const void* replay, uint32_t size,
                            int32_t typeLimit, bool checkOnly); // 0x82519660
bool Replay_LoadChunk(FixedPool* pool, ReplayRecordList** lists, const uint8_t* chunk, uint32_t size,
                            float* timeBase, int32_t typeLimit, bool checkOnly); // 0x8252A690

// Each record type's data size once loaded; kReplayRecordDataSizes has their sizes in the file.
extern const uint32_t kReplayParsedRecordSizes[122];
extern uint32_t g_mostReplayBlocks; // the most blocks alive at once in the parsed records
extern uint32_t g_replayBlockCount;        // the blocks alive so far: type 30 records make one, type 33 destroy one

// Parses an unpacked chunk's records; the first time seen becomes the time base the rest are made relative to.
// Without checkOnly each record is added to list 1 for the playback types, else list 0.
bool Replay_ParseRecords(FixedPool* pool, ReplayRecordList** lists, const uint8_t* data, uint32_t size,
                            float* timeBase, int32_t typeLimit, bool checkOnly); // 0x82518928
// Links list 0's records to the earlier records with the same key, once all are in.
void Replay_LinkRecords(ReplayRecordList** lists); // 0x82518DA0
