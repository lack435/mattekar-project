#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReader.h"

/** Drives the reader from test-owned snapshots and events without a live session. */
struct FAcBridgeReaderTestAccess
{
	static void Attach(FAcBridgeReader& Reader, const AcBridgeShared* Shared) { Reader.Shared = Shared; }
	static void Detach(FAcBridgeReader& Reader) { Reader.Shared = nullptr; }
	static void ProjectNativeUiEvents(TArrayView<FAcNativeUiEvent> NativeEvents, TArray<FAcUiEvent>& OutEvents)
	{
		FAcBridgeReader::ProjectNativeUiEvents(NativeEvents, OutEvents);
	}
	static void ProjectFellowship(FAcBridgeReader& Reader, uint32 BridgeEpoch, const AcCore::FShadowState& State)
	{
		Reader.SampleRetailFellowship(BridgeEpoch);
		Reader.PublishCoreFellowship(State);
	}
	static void ProjectTitles(FAcBridgeReader& Reader, uint32 BridgeEpoch, const AcCore::FShadowState& State)
	{
		Reader.SampleRetailTitles(BridgeEpoch);
		Reader.PublishCoreTitles(State);
	}
	static void ProjectFriends(FAcBridgeReader& Reader, uint32 BridgeEpoch, const AcCore::FShadowState& State)
	{
		Reader.SampleRetailFriends(BridgeEpoch);
		Reader.PublishCoreFriends(State);
	}
	static void ProjectAllegiance(FAcBridgeReader& Reader, uint32 BridgeEpoch, const AcCore::FShadowState& State)
	{
		Reader.SampleRetailAllegiance(BridgeEpoch);
		Reader.PublishCoreAllegiance(State);
	}
	static void ProjectMagic(FAcBridgeReader& Reader, uint32 BridgeEpoch, const AcCore::FShadowState& State,
		const AcCore::FPlayerStateActions& Actions, TOptional<uint32>& InOutPendingUpdateMs)
	{
		Reader.SampleRetailMagic(BridgeEpoch);
		if (Reader.TryPublishCoreMagic(State, InOutPendingUpdateMs))
		{
			InOutPendingUpdateMs.Reset();
		}
		Reader.PublishCoreSpellBars(Actions);
	}
	static void ProjectHousing(FAcBridgeReader& Reader, uint32 BridgeEpoch, const AcCore::FShadowState& State)
	{
		Reader.PublishCoreHousing(State, BridgeEpoch);
	}
	static void ProjectBook(FAcBridgeReader& Reader, uint32 BridgeEpoch, const AcCore::FShadowState& State)
	{
		Reader.PublishCoreBook(State, BridgeEpoch);
	}
	static void ProjectJournal(FAcBridgeReader& Reader, uint32 BridgeEpoch, const AcCore::FShadowState& State)
	{
		Reader.PublishCoreJournal(State, BridgeEpoch);
	}
};

#endif
