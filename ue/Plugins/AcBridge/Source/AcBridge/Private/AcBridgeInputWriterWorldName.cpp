// #2199 (v115, WT-2): the world-name query's UE side -- publish a request, read the bridge's ack.

#include "AcBridgeInputWriter.h"
#include "AcBridgeReaderHelpers.h"
#include "AcWorldNameQuery.h"
#include "HAL/PlatformMisc.h"

uint32 FAcBridgeInputWriter::RequestWorldName(uint32 Iid)
{
	if (Shared == nullptr || Iid == 0u || !TryLockInput())
	{
		return 0u;
	}
	uint32 Seq = 0u;
	if (Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION)
	{
		Seq = AcBridge_RequestWorldName(Shared, Iid);
	}
	UnlockInput();
	return Seq;
}

bool FAcBridgeInputWriter::ReadWorldNameAck(FAcWorldNameAckState& Out) const
{
	if (Shared == nullptr || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	const volatile AcWorldNameAck* Ack = &Shared->world_name_ack;
	for (int32 Attempt = 0; Attempt < 4; ++Attempt)
	{
		const uint32 Before = Ack->seq;
		if ((Before & 1u) != 0u)
		{
			continue;
		}
		FPlatformMisc::MemoryBarrier();
		char Name[AC_WORLD_NAME_MAX] = {};
		for (uint32 Index = 0u; Index < AC_WORLD_NAME_MAX; ++Index)
		{
			Name[Index] = Ack->name[Index];
		}
		FAcWorldNameAckState Copy;
		Copy.BridgeEpoch = Ack->bridge_epoch;
		Copy.RequestSeq = Ack->request_seq;
		Copy.Iid = Ack->iid;
		Copy.Result = Ack->result;
		Copy.ItemType = Ack->item_type;
		Copy.StackSize = Ack->stack_size;
		Copy.MaxStackSize = Ack->max_stack_size;
		FPlatformMisc::MemoryBarrier();
		if (Ack->seq == Before)
		{
			Copy.Name = AcCopyInlineName(Name, AC_WORLD_NAME_MAX);
			ReadWorldNameArt(Copy);
			Out = MoveTemp(Copy);
			return true;
		}
	}
	return false;
}

void FAcBridgeInputWriter::ReadWorldNameArt(FAcWorldNameAckState& InOutAck) const
{
	// v152 (#3490): the bridge writes the art before the ack, so the art for the ack just read is there; a
	// request answered since is another's and leaves the icons 0.
	const volatile AcWorldNameArt* Art = &Shared->world_name_art;
	for (int32 Attempt = 0; Attempt < 4; ++Attempt)
	{
		const uint32 Before = Art->seq;
		if ((Before & 1u) != 0u)
		{
			continue;
		}
		FPlatformMisc::MemoryBarrier();
		const uint32 RequestSeq = Art->request_seq;
		const uint32 Iid = Art->iid;
		const uint32 BridgeEpoch = Art->bridge_epoch;
		const uint32 Icon = Art->icon_did;
		const uint32 Underlay = Art->underlay_icon_did;
		const uint32 Overlay = Art->overlay_icon_did;
		const uint32 Bitfield = Art->weenie_bitfield;
		FPlatformMisc::MemoryBarrier();
		if (Art->seq != Before)
		{
			continue;
		}
		if (RequestSeq == InOutAck.RequestSeq && Iid == InOutAck.Iid && BridgeEpoch == InOutAck.BridgeEpoch)
		{
			InOutAck.IconDid = Icon;
			InOutAck.UnderlayIconDid = Underlay;
			InOutAck.OverlayIconDid = Overlay;
			InOutAck.WeenieBitfield = Bitfield;
		}
		return;
	}
}
