#include "game/net_object_links.h"

namespace
{
void LockList(NetObjLinkList* list)
{
    uint32_t expected = 0;
    while (!list->lock.compare_exchange_weak(expected, 1, std::memory_order_acquire))
        expected = 0;
}

void UnlockList(NetObjLinkList* list)
{
    list->lock.store(0, std::memory_order_release);
}
} // namespace

// 0x8236A930. The Xbox walks it by the previous nodes; the links' own nodes stay as they are.
// 0x8236A9B0 is its deleting form.
NetObjLinkList::~NetObjLinkList()
{
    LockList(this);
    for (NetObjLinkNode* node = head.previous; node != &head; node = node->previous)
        static_cast<NetObjLink*>(node)->list = nullptr;
    UnlockList(this);
}

// 0x824DB5A0. Its own nodes and list stay as they are.
void VehicleNetObj_util_824DB5A0(NetObjLink* link)
{
    NetObjLinkList* const list = link->list;
    if (!list)
        return;
    LockList(list);
    link->next->previous = link->previous;
    link->previous->next = link->next;
    UnlockList(list);
}

// 0x824DB620. Unlinks it under its old list's lock, then links it first in the new one under that one's.
void VehicleNetObj_util_824DB620(NetObjLink* link, NetObjLinkList* list)
{
    if (link->list == list)
        return;
    VehicleNetObj_util_824DB5A0(link);
    link->list = list;
    if (!list)
        return;
    LockList(list);
    NetObjLinkNode* const head = &list->head;
    link->previous = head;
    link->next = head->next;
    head->next->previous = link;
    head->next = link;
    UnlockList(list);
}
