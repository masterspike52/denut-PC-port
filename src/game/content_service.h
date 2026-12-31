#pragma once

#include <cstdint>
#include <map>
#include <mutex>

struct Array;

// What the service's listeners hold: each is told when a download and when an upload finishes.
class ContentTaskListener
{
public:
    virtual bool OnDownloadFinished(uint32_t* task, int32_t result, uint32_t unk) = 0; // true keeps the task open
    virtual bool OnUploadFinished(uint32_t* task, int32_t result, uint32_t unk) = 0;
};

// Base vtable 0x82168554, shared by every task handler: ContentService_RegisterTask's handler gets the result.
class ContentTaskHandler
{
public:
    virtual void OnTaskFinished(int32_t result, void* unk) = 0;
};

// ContentService::runningTasks's values, 12 bytes on the Xbox.
struct ContentTaskEntry
{
    ContentTaskHandler* handler; // 0x00, told the result unless isCancelled is set
    void* userData;              // 0x04
    uint8_t isCancelled; // 0x08, cancelled
};

// The content service, vtable 0x82124FFC; 80 bytes on the Xbox. Slots 2 to 8 hand their arguments to slot 9.
class ContentService
{
public:
    ContentService(); // 0x824A28C8
    virtual void vf0(); // 0x824E3AD0, does nothing
    virtual void vf1(); // 0x824E3AD0, does nothing
    virtual void vf2(uint32_t unk, uint32_t unk2); // 0x824A25E0, vf9(0, 0, ...)
    virtual void vf3(uint32_t unk, uint32_t unk2); // 0x821B4DB8, vf9(0, 1, ...)
    virtual void vf4(uint32_t unk, uint32_t unk2); // 0x824A2600, vf9(0, 2, ...)
    virtual void vf5(uint32_t unk, uint32_t unk2); // 0x824A2620, vf9(1, 2, ...)
    virtual void vf6(uint32_t unk, uint32_t unk2); // 0x824A2640, vf9(0, 3, ...)
    virtual void vf7(uint32_t unk, uint32_t unk2); // 0x824A2660, vf9(0, 4, ...)
    virtual void vf8(uint32_t unk, uint32_t unk2); // 0x824A2680, vf9(0, 5, ...)
    virtual void vf9(int32_t unk, int32_t kind, uint32_t unk2, uint32_t unk3); // 0x824E3AD0, does nothing
    virtual void vf10(); // 0x824E3AD0, does nothing
    virtual ~ContentService(); // 0x824A29A0, slot 11: the deleting destructor (body 0x824A29F8)
    static void operator delete(void* block);

    uint8_t isRunning; // 0x04, set once ContentService_Start succeeds
    uint8_t unk05[0x3];
    uint32_t managerTask;                     // 0x08, the task handle ContentManager_Initialize returns
    std::map<uint32_t, ContentTaskEntry*> runningTasks; // 0x0C, the running tasks; 32 bytes on the Xbox
    std::recursive_mutex lock; // 0x2C, an RTL_CRITICAL_SECTION on the Xbox
    Array* listeners;          // 0x48, the ContentTaskListener pointers
    float lastRunningTime;     // 0x4C, Time_SinceStartup when it was made
};

extern ContentService* g_contentService;
extern uint8_t g_contentServiceCreated; // set once ContentService_Get has made it

ContentService* ContentService_Get();             // 0x821BCE18, made on first use
bool ContentService_Start(ContentService* service); // 0x824A2A80
int32_t ContentService_OnDownloadFinished(uint32_t* task, int32_t result, uint32_t unk); // 0x824A2F40
int32_t ContentService_OnUploadFinished(uint32_t* task, int32_t result, uint32_t unk); // 0x824A2FD8
bool ContentService_RegisterTask(ContentService* service, uint32_t task, ContentTaskHandler* handler,
                                 void* userData);                       // 0x824A2BB0
bool ContentService_CancelTask(ContentService* service, uint32_t task); // 0x824A2C20
void ContentService_AbortPendingTasks(ContentService* service);           // 0x824A2D18
void ContentService_RetireFinishedTask(ContentService* service);      // 0x824A2DF8
void ContentService_Update(ContentService* service);                      // 0x821C8850
