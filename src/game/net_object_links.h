#pragma once

#include <atomic>
#include <cstdint>

class MultiplayerObject;

struct NetObjLinkNode
{
    NetObjLinkNode* next;     // 0x00, the next; the list's own node ends it
    NetObjLinkNode* previous; // 0x04, the previous
};

// The links that follow a net object (vtable 0x8211A83C, 16 bytes on the Xbox, at its 0x68); lock is a spin lock.
struct NetObjLinkList
{
    explicit NetObjLinkList(MultiplayerObject* owner) : owner(owner), head{&head, &head}, lock(0) {}
    ~NetObjLinkList(); // 0x8236A930, leaves each link in no list
    NetObjLinkList(const NetObjLinkList&) = delete;
    NetObjLinkList& operator=(const NetObjLinkList&) = delete;

    MultiplayerObject* owner; // 0x00, port-only, where the Xbox has the vtable: the net object, 0x68 before it there
    NetObjLinkNode head; // 0x04, its own node
    std::atomic<uint32_t> lock; // 0x0C
};

struct NetObjLink;
void VehicleNetObj_util_824DB5A0(NetObjLink* link);                       // 0x824DB5A0, unlinks it
void VehicleNetObj_util_824DB620(NetObjLink* link, NetObjLinkList* list); // 0x824DB620

// Follows a net object: its list goes null once the object is gone. 12 bytes on the Xbox.
struct NetObjLink : NetObjLinkNode
{
    NetObjLink() : NetObjLinkNode{this, this} {}
    explicit NetObjLink(NetObjLinkList* list) : NetObjLink()
    {
        VehicleNetObj_util_824DB620(this, list);
    }
    NetObjLink(const NetObjLink& other) : NetObjLink(other.list) {}
    NetObjLink& operator=(const NetObjLink& other)
    {
        VehicleNetObj_util_824DB620(this, other.list);
        return *this;
    }
    ~NetObjLink() { VehicleNetObj_util_824DB5A0(this); }

    // The net object it follows, or null.
    MultiplayerObject* Owner() const { return this->list ? this->list->owner : nullptr; }

    NetObjLinkList* list = nullptr; // 0x08, the list it's in
};
