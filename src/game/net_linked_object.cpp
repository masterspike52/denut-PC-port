#include "game/net_linked_object.h"

#include <cstdlib>

#include "core/memory.h"
#include "game/level_elements.h"
#include "game/net_base_fields.h"
#include "game/network_enum.h"
#include "game/objects.h"

namespace
{
ObjNetFields* FieldsOf(const MultiplayerObject* net)
{
    return static_cast<ObjNetFields*>(net->fields);
}

// The run number its object counts under, 0 for none.
uint32_t RunNumber(const MultiplayerObject* net)
{
    return static_cast<uint8_t>(FieldsOf(net)->criticalId.vf14());
}
} // namespace

// 0x8236ABB0
ObjNetObj::ObjNetObj(MultiplayerSession* party, uint16_t classId) : MultiplayerObject(party, classId)
{
    linkedObject = nullptr;
}

// 0x8236AC20
ObjNetObj::ObjNetObj(const RemoteObjectParams* params) : MultiplayerObject(params)
{
    linkedObject = nullptr;
    if (const uint32_t run = RunNumber(this))
        ++g_deferredRunObjectCounts[run];
}

// 0x8236ACE0
ObjNetObj::~ObjNetObj()
{
    if (const uint32_t run = RunNumber(this))
    {
        if (g_deferredRunObjectCounts[run]-- == 1)
            g_deferredRunObjectCounts.erase(run);
    }
    if (linkedObject)
        linkedObject->netObject = nullptr;
}

// 0x8236AB58
void ObjNetObj::vf0(int32_t flags)
{
    this->~ObjNetObj();
    if (flags & 1)
        Mem_Free(this);
}

// 0x824B11A0
Object* ObjNetObj::vf1()
{
    return reinterpret_cast<Object*>(fields);
}

// 0x824B11A0
uint8_t* ObjNetObj::vf2()
{
    return reinterpret_cast<uint8_t*>(fields);
}

// 0x8236ADB0
bool ObjNetObj::vf3()
{
    if (linkedObject)
        return true;
    return g_canMakeNetEntities && vf17();
}

// 0x8267EE90
std::string ObjNetObj::vf4(bool html)
{
    return NetObj_FormatDebugString(this, html);
}

// 0x826B9BC8
bool ObjNetObj::vf5()
{
    return false;
}

// 0x8227F418
float ObjNetObj::vf6()
{
    return 2.0f;
}

// 0x826B9BD0
bool ObjNetObj::vf7()
{
    return true;
}

// 0x82357AB8
MultiplayerObject_vf8 ObjNetObj::vf8()
{
    return {0, 1};
}

// 0x82616A68
void ObjNetObj::vf9(NetMachine*)
{
    if (linkedObject)
        linkedObject->isLocal = NetObj_IsLocal(this) ? 1 : 0;
}

// 0x824E3AD0
void ObjNetObj::vf10(NetPriorityOrigin*) {}

// 0x82357AA8
MultiplayerObject_vf11 ObjNetObj::vf11()
{
    return {0.0f};
}

// 0x826B9BC8
bool ObjNetObj::vf12()
{
    return false;
}

// 0x826B9BD0
bool ObjNetObj::vf13(NetMachine*)
{
    return true;
}

// 0x82353320
uint16_t ObjNetObj::vf14()
{
    return 2;
}

// 0x826B9BD0
bool ObjNetObj::vf15()
{
    return true;
}

// 0x826B9BD0
bool ObjNetObj::vf16()
{
    return true;
}

// 0x8236AE18
bool ObjNetObj::vf17()
{
    ObjCreateParams params;
    ObjCreateParams_InitNull(&params);
    Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(&params)), &params, this);
    return true;
}

// 0x8236AE60
intptr_t ObjNetObj::vf18()
{
    Object_DestroyAndFree(linkedObject);
    linkedObject = nullptr;
    return 0;
}

// 0x8236AE98. The Xbox needs linkedObject set; what it returns goes unused.
bool ObjNetObj::vf19()
{
    Object* const object = linkedObject;
    ObjNetFields* const fields = FieldsOf(this);
    if (NetObj_IsLocal(this))
    {
        if (object->assetId)
            NetField_SetUIntInRange(&fields->assetHash, NetworkEnum_FindIndex(&object->assetId));
        NetField_SetUIntInRange(&fields->flags, object->typeBits);
        if (!object->countsInRun)
            return true;
        NetField_SetByteInRange(&fields->criticalId, static_cast<uint8_t>(object->runNumber));
        ++g_deferredRunObjectCounts[object->runNumber];
        return true;
    }
    object->typeBits = static_cast<uint32_t>(fields->flags.vf14());
    const uint32_t run = RunNumber(this);
    if (!run)
        return true;
    object->countsInRun = 1;
    object->runNumber = run;
    ++g_deferredRunObjectCounts[run];
    return true;
}

// 0x826B9BD0
void ObjNetObj::vf20() {}

// 0x826B9BD0
void ObjNetObj::vf21() {}

// 0x824E3AD0
void ObjNetObj::vf22() {}

// 0x824E3AD0. It gives back whatever was there on the Xbox, which nothing reads.
bool ObjNetObj::vf23(int32_t)
{
    return true;
}

// Slots 24 to 26 aren't in the Xbox vtable; a call through them would run whatever follows it.
int32_t ObjNetObj::vf24()
{
    std::abort();
}

uint32_t ObjNetObj::vf25()
{
    std::abort();
}

bool ObjNetObj::vf26()
{
    std::abort();
}
