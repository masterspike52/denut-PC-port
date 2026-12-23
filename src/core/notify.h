#pragma once

#include <cstdint>

struct NotifyLink
{
    NotifyLink* prev;
    NotifyLink* next;
};

using NotifyCallback = void (*)(const uint32_t* param);

// A handler registered on a channel; notificationId 9 is the system UI notification.
struct NotifyNode : NotifyLink
{
    uint32_t notificationId;
    NotifyCallback callback;
    uint32_t callbackArg; // 0x10
};

// Each channel heads a list of nodes and owns one XNotify listener.
struct NotifyChannel : NotifyLink
{
    void* listener;
};

constexpr int kNotifyChannelCount = 2;

extern NotifyChannel g_notifyChannels[kNotifyChannelCount]; // 0x82E198B4
extern uint64_t const kNotifyChannelAreas[kNotifyChannelCount]; // 0x82106F58
extern bool g_notifyChannelsReady;                          // 0x82E198B0

void Notifications_Dispatch(); // 0x821CF150
