#include "game/net_linked_object.h"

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
    return static_cast<uint8_t>(FieldsOf(net)->criticalId.GetLocalValue());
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
void ObjNetObj::Destroy(int32_t flags)
{
    this->~ObjNetObj();
    if (flags & 1)
        Mem_Free(this);
}

// 0x824B11A0
Object* ObjNetObj::GetConstFields()
{
    return reinterpret_cast<Object*>(fields);
}

// 0x824B11A0
uint8_t* ObjNetObj::GetFields()
{
    return reinterpret_cast<uint8_t*>(fields);
}

// 0x8236ADB0
bool ObjNetObj::TryFinishSetup()
{
    if (linkedObject)
        return true;
    return g_canMakeNetEntities && CreateLinkedObject();
}

// 0x8267EE90
std::string ObjNetObj::FormatDebugString(bool html)
{
    return NetObj_FormatDebugString(this, html);
}

// 0x826B9BC8
bool ObjNetObj::CanPassToHost()
{
    return false;
}

// 0x8227F418
float ObjNetObj::GetDestroyDelay()
{
    return 2.0f;
}

// 0x826B9BD0
bool ObjNetObj::CanRequestOwnership()
{
    return true;
}

// 0x82357AB8
NetObjOwnershipPermission ObjNetObj::GetOwnershipPermission()
{
    return {0, 1};
}

// 0x82616A68
void ObjNetObj::OnOwnerChanged(NetMachine*)
{
    if (linkedObject)
        linkedObject->isLocal = NetObj_IsLocal(this) ? 1 : 0;
}

// 0x824E3AD0
void ObjNetObj::FillPriorityOrigin(NetPriorityOrigin*) {}

// 0x82357AA8
NetObjHandoverPriority ObjNetObj::GetHandoverPriority()
{
    return {0.0f};
}

// 0x826B9BC8
bool ObjNetObj::TakesNearbyObjects()
{
    return false;
}

// 0x826B9BD0
bool ObjNetObj::ShouldSendUpdateTo(NetMachine*)
{
    return true;
}

// 0x82353320
uint16_t ObjNetObj::GetClassId()
{
    return 2;
}

// 0x826B9BD0
bool ObjNetObj::CarriesVoice()
{
    return true;
}

// 0x826B9BD0
bool ObjNetObj::CanBeSent()
{
    return true;
}

// 0x8236AE18
bool ObjNetObj::CreateLinkedObject()
{
    ObjCreateParams params;
    ObjCreateParams_InitNull(&params);
    Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(&params)), &params, this);
    return true;
}

// 0x8236AE60
void ObjNetObj::DestroyLinkedObject()
{
    Object_DestroyAndFree(linkedObject);
    linkedObject = nullptr;
}

// 0x8236AE98. It needs linkedObject set.
void ObjNetObj::OnObjectLinked()
{
    Object* const object = linkedObject;
    ObjNetFields* const fields = FieldsOf(this);
    if (NetObj_IsLocal(this))
    {
        if (object->assetId)
            NetField_SetUIntInRange(&fields->assetHash, NetworkEnum_FindIndex(&object->assetId));
        NetField_SetUIntInRange(&fields->flags, object->typeBits);
        if (!object->countsInRun)
            return;
        NetField_SetByteInRange(&fields->criticalId, static_cast<uint8_t>(object->runNumber));
        ++g_deferredRunObjectCounts[object->runNumber];
        return;
    }
    object->typeBits = static_cast<uint32_t>(fields->flags.GetLocalValue());
    const uint32_t run = RunNumber(this);
    if (!run)
        return;
    object->countsInRun = 1;
    object->runNumber = run;
    ++g_deferredRunObjectCounts[run];
}

// 0x824E3AD0
void ObjNetObj::WriteBlockList() {}
