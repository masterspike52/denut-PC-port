#include "core/notify.h"

#include "platform/platform.h"

NotifyChannel g_notifyChannels[kNotifyChannelCount];
uint64_t const kNotifyChannelAreas[kNotifyChannelCount] = {1, 32};
bool g_notifyChannelsReady;

// 0x821CF150. Callbacks get {param, id, the node's callbackArg}; they read the param first.
void Notifications_Dispatch()
{
    for (NotifyChannel& channel : g_notifyChannels)
    {
        if (!channel.listener)
            continue;
        uint32_t id = 0;
        uintptr_t param = 0;
        while (platform::NotifyGetNext(channel.listener, 0, &id, &param))
        {
            for (auto* node = static_cast<NotifyNode*>(channel.next); node; node = static_cast<NotifyNode*>(node->next))
            {
                if (node->notificationId != id)
                    continue;
                const uint32_t message[3] = {static_cast<uint32_t>(param), id, node->callbackArg};
                node->callback(message);
            }
            id = 0;
            param = 0;
        }
    }
}
