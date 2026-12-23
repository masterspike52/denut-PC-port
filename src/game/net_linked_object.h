#pragma once

#include <cstdint>
#include <string>

#include "game/multiplayer.h"
#include "game/net_object_links.h"

// The base of the net objects with an Object of their own in linkedObject (vtable 0x8211A840, 24 slots). Its field 0xB4
// is that one's asset as a network enum, 0xEC its typeBits and 0x124 its run number.
class ObjNetObj : public MultiplayerObject
{
public:
    ObjNetObj(MultiplayerSession* party, uint16_t classId); // 0x8236ABB0
    explicit ObjNetObj(const RemoteObjectParams* params);   // 0x8236AC20, a remote one, counted under its run
    ~ObjNetObj();                                           // 0x8236ACE0

    void vf0(int32_t flags) override;              // 0x8236AB58
    Object* vf1() override;                        // 0x824B11A0, its fields
    uint8_t* vf2() override;                       // 0x824B11A0
    bool vf3() override;                           // 0x8236ADB0, whether it has its object, made now if it can be
    std::string vf4(bool html) override;           // 0x8267EE90
    bool vf5() override;                           // 0x826B9BC8
    float vf6() override;                          // 0x8227F418, 2
    bool vf7() override;                           // 0x826B9BD0
    MultiplayerObject_vf8 vf8() override;          // 0x82357AB8, {0, 1}
    void vf9(NetMachine* oldOwner) override;       // 0x82616A68, tells its object whether it's local
    void vf10(NetPriorityOrigin* origin) override; // 0x824E3AD0
    MultiplayerObject_vf11 vf11() override;        // 0x82357AA8, {0}
    bool vf12() override;                          // 0x826B9BC8
    bool vf13(NetMachine* link) override;          // 0x826B9BD0
    uint16_t vf14() override;                      // 0x82353320, 2
    bool vf15() override;                          // 0x826B9BD0
    bool vf16() override;                          // 0x826B9BD0
    bool vf17() override;                          // 0x8236AE18, makes its object from empty params
    intptr_t vf18() override;                      // 0x8236AE60, destroys its object
    bool vf19() override;                          // 0x8236AE98, sends its object's values, or takes them when remote
    void vf20() override;                          // 0x826B9BD0
    void vf21() override;                          // 0x826B9BD0
    void vf22() override;                          // 0x824E3AD0
    bool vf23(int32_t unk) override;               // 0x824E3AD0
    // Slots 24 to 26 aren't in its Xbox vtable, which ends at slot 23.
    int32_t vf24() override;
    uint32_t vf25() override;
    bool vf26() override;

    NetObjLinkList links{this}; // 0x68, the links that follow it, over MultiplayerObject's profile
};
