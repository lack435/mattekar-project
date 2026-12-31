#include "AcUiNearby.h"

#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcLobbyDomain.h"
#include "AcNativeOriginalViewFrame.h"
#include "AcNativeSession.h"
#include "AcNativeSessionTypes.h"
#include "AcUiModel.h"
#include "Algo/Sort.h"
#include "Containers/Set.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
#include "ac_solid_fixture.h"
THIRD_PARTY_INCLUDES_END

static constexpr float GAcUiNearbyLandblockMeters = 192.0f;

static FVector AcRotateWorldOffsetToPlayerFrame(float East, float North, float Up, float HeadingDegrees)
{
	const double Heading = FMath::DegreesToRadians(static_cast<double>(HeadingDegrees));
	const double Cos = FMath::Cos(Heading);
	const double Sin = FMath::Sin(Heading);
	return FVector(East * Cos - North * Sin, East * Sin + North * Cos, Up);
}

template <typename DelegateType>
static bool AcHasLiveBindings(DelegateType& Delegate)
{
	if (!Delegate.IsBound())
	{
		return false;
	}
	if (!Delegate.GetAllObjects().IsEmpty())
	{
		return true;
	}
	// Every bound UObject is stale or destroyed; drop dead entries so the gather stops immediately.
	Delegate.Clear();
	return false;
}

EAcUiNearbyKind UAcUiNearby::ClassifyObject(const AcFindTarget::FNearbyObject& Object, bool bHook)
{
	using AcFindTarget::ENearbyKind;
	switch (AcFindTarget::ClassifyNearby(Object))
	{
	case ENearbyKind::Fellow:
	case ENearbyKind::Player:
		return EAcUiNearbyKind::Player;
	case ENearbyKind::Corpse:
		return EAcUiNearbyKind::Corpse;
	case ENearbyKind::Portal:
		return EAcUiNearbyKind::Portal;
	case ENearbyKind::Lifestone:
		return EAcUiNearbyKind::Lifestone;
	case ENearbyKind::Vendor:
		return EAcUiNearbyKind::Vendor;
	case ENearbyKind::Monster:
		return EAcUiNearbyKind::Monster;
	case ENearbyKind::Npc:
		return EAcUiNearbyKind::Npc;
	case ENearbyKind::Door:
		return EAcUiNearbyKind::Door;
	case ENearbyKind::Sign:
		return EAcUiNearbyKind::Sign;
	default:
		break;
	}
	constexpr uint32 ContainerItemType = 0x200u;
	constexpr uint32 StuckDescriptionFlag = 0x4u;
	if (!bHook && (Object.ItemType & ContainerItemType) != 0u &&
		(Object.DescriptionFlags & StuckDescriptionFlag) != 0u)
	{
		return EAcUiNearbyKind::Container;
	}
	if (!bHook && AcIsItem(Object.ItemType, Object.DescriptionFlags))
	{
		return EAcUiNearbyKind::Item;
	}
	return EAcUiNearbyKind::Other;
}

void UAcUiNearby::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
}

void UAcUiNearby::Deinitialize()
{
	InvalidateFrameCache();
	Clear(false);
	ForgetSharedNative();
	OnObjectAppeared.Clear();
	OnObjectLeft.Clear();
	OnObjectChanged.Clear();
	OnLoadedChanged.Clear();
	Subsystem = nullptr;
}

void UAcUiNearby::OnBridgeLost()
{
	bInWorld = false;
	bInPortal = false;
	LastBridgeEpoch = 0;
	LastPlayerIid = 0;
	LastTeleportSeq.Reset();
	LastNativeTeleportSeq = 0;
	ConsumerGatherDueSeconds = -1.0;
	NextModGatherSeconds = 0.0;
	InvalidateFrameCache();
	ForgetSharedNative();
	Clear(true);
}

void UAcUiNearby::UnbindObject(const UObject* Object)
{
	if (Object == nullptr)
	{
		return;
	}
	OnObjectAppeared.RemoveAll(Object);
	OnObjectLeft.RemoveAll(Object);
	OnObjectChanged.RemoveAll(Object);
	OnLoadedChanged.RemoveAll(Object);
}

void UAcUiNearby::RequestConsumerGather(double DueSeconds)
{
	if (ConsumerGatherDueSeconds < 0.0 || DueSeconds < ConsumerGatherDueSeconds)
	{
		ConsumerGatherDueSeconds = DueSeconds;
	}
	if (!bInWorld || bInPortal || !Subsystem)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (Now + GatherLeadSeconds < DueSeconds)
	{
		return;
	}
	UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>();
	if (FAcNativeSession* Session = Lobby ? Lobby->FindNativeInWorldSession() : nullptr)
	{
		Session->RequestNearby();
	}
}

void UAcUiNearby::NoteModPoll() const
{
	ModPollLeaseUntilSeconds = FPlatformTime::Seconds() + ModPollLeaseSeconds;
}

bool UAcUiNearby::HasLiveBoundListener()
{
	const bool bAppeared = AcHasLiveBindings(OnObjectAppeared);
	const bool bLeft = AcHasLiveBindings(OnObjectLeft);
	const bool bChanged = AcHasLiveBindings(OnObjectChanged);
	const bool bLoadedBound = AcHasLiveBindings(OnLoadedChanged);
	return bAppeared || bLeft || bChanged || bLoadedBound;
}

bool UAcUiNearby::IsModWanted(double Now)
{
	return HasLiveBoundListener() || Now < ModPollLeaseUntilSeconds;
}

void UAcUiNearby::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Dt;
	const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
	if (!Ctx.bInWorld || !Model || !Model->GetRadar().bValid)
	{
		bInWorld = false;
		bInPortal = false;
		LastBridgeEpoch = 0;
		LastPlayerIid = 0;
		LastTeleportSeq.Reset();
		LastNativeTeleportSeq = 0;
		ConsumerGatherDueSeconds = -1.0;
		NextModGatherSeconds = 0.0;
		InvalidateFrameCache();
		ForgetSharedNative();
		Clear(true);
		return;
	}

	bInWorld = true;
	const FAcUiRadarState& Radar = Model->GetRadar();
	FAcTeleportState Teleport{};
	const bool bHaveTeleport = Ctx.Reader && Ctx.Reader->ReadTeleport(Teleport);
	const uint32 NativeTeleportSeq = Ctx.Reader ? Ctx.Reader->GetNativeTeleportSequence() : 0u;
	if (ObserveWorldEdge(Ctx.BridgeEpoch, Radar.PlayerIid, bHaveTeleport, bHaveTeleport && Teleport.bActive,
		Teleport.TeleportSeq, NativeTeleportSeq))
	{
		ConsumerGatherDueSeconds = -1.0;
		return;
	}

	const double Now = FPlatformTime::Seconds();
	const bool bModWants = IsModWanted(Now);
	const bool bConsumerWants = ConsumerGatherDueSeconds >= 0.0;
	const double ConsumerDue = ConsumerGatherDueSeconds;
	ConsumerGatherDueSeconds = -1.0;

	if (!bModWants && bLoaded)
	{
		// No mod listens and the poll lease expired: drop tracked state so a future caller starts fresh.
		Clear(false);
		NextModGatherSeconds = 0.0;
	}
	if (!bModWants && !bConsumerWants)
	{
		ForgetSharedNative();
		NextModGatherSeconds = 0.0;
		return;
	}

	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (FAcNativeSession* Session = Lobby ? Lobby->FindNativeInWorldSession() : nullptr)
	{
		double Due = bModWants ? NextModGatherSeconds : ConsumerDue;
		if (bModWants && bConsumerWants)
		{
			Due = FMath::Min(Due, ConsumerDue);
		}
		if (Now + GatherLeadSeconds >= Due)
		{
			Session->RequestNearby();
		}
		TArray<FAcNativeNearbyObject> Copied;
		if (Session->CopyNearby(NativeSerial, Copied))
		{
			const double Heading = FMath::DegreesToRadians(static_cast<double>(Radar.HeadingDegrees));
			const double Cos = FMath::Cos(Heading);
			const double Sin = FMath::Sin(Heading);
			SharedNativeObjects.Reset(Copied.Num());
			for (const FAcNativeNearbyObject& Source : Copied)
			{
				AcFindTarget::FNearbyObject& Object = SharedNativeObjects.AddDefaulted_GetRef();
				Object.ObjectIid = Source.ObjectId;
				Object.Name = Source.Name;
				Object.Relative = FVector(Source.East * Cos - Source.North * Sin,
					Source.East * Sin + Source.North * Cos, Source.Up);
				Object.DistanceMeters = Source.Distance;
				Object.ItemType = Source.ItemType;
				Object.DescriptionFlags = Source.DescriptionFlags;
				Object.IconId = Source.IconId;
				Object.UnderlayIconId = Source.UnderlayIconId;
				Object.OverlayIconId = Source.OverlayIconId;
				Object.bFellow = Source.bFellow;
				Object.bAttackable = Source.bAttackable;
				Object.bPet = Source.PetOwnerId != 0;
			}
			bHasSharedNative = true;
			if (bModWants)
			{
				NextModGatherSeconds = Now + ModGatherIntervalSeconds;
				IngestNativeObjects(Copied, Radar.HeadingDegrees);
			}
		}
	}
	else
	{
		ForgetSharedNative();
		if (bModWants && Now >= NextModGatherSeconds)
		{
			NextModGatherSeconds = Now + ModGatherIntervalSeconds;
			TArray<FSourceObject> Sources;
			TSet<int64> Listed;
			for (const TArray<FAcUiRadarContact>* List : {&Radar.Contacts, &Radar.CompassContacts})
			{
				for (const FAcUiRadarContact& Contact : *List)
				{
					if (Contact.ObjectIid == Radar.PlayerIid || Contact.Name.TrimStartAndEnd().IsEmpty() ||
						Listed.Contains(Contact.ObjectIid))
					{
						continue;
					}
					Listed.Add(Contact.ObjectIid);
					AcFindTarget::FNearbyObject ClassifyInput;
					ClassifyInput.ObjectIid = Contact.ObjectIid;
					ClassifyInput.Name = Contact.Name;
					ClassifyInput.Relative = Contact.Relative;
					ClassifyInput.DistanceMeters = Contact.Relative.Size();

					FSourceObject& Entry = Sources.AddDefaulted_GetRef();
					Entry.Value.Iid = Contact.ObjectIid;
					Entry.Value.Name = Contact.Name;
					Entry.Value.Kind = ClassifyObject(ClassifyInput, false);
					Entry.Value.Relative = Contact.Relative;
					Entry.Value.Distance = static_cast<float>(Contact.Relative.Size());
				}
			}
			IngestSourceObjects(Sources);
		}
	}
}

void UAcUiNearby::IngestNativeObjects(TConstArrayView<FAcNativeNearbyObject> Native, float HeadingDegrees)
{
	TArray<FSourceObject> Sources;
	Sources.Reserve(Native.Num());
	for (const FAcNativeNearbyObject& Source : Native)
	{
		AcFindTarget::FNearbyObject ClassifyInput;
		ClassifyInput.ObjectIid = Source.ObjectId;
		ClassifyInput.Name = Source.Name;
		ClassifyInput.DistanceMeters = Source.Distance;
		ClassifyInput.ItemType = Source.ItemType;
		ClassifyInput.DescriptionFlags = Source.DescriptionFlags;
		ClassifyInput.IconId = Source.IconId;
		ClassifyInput.UnderlayIconId = Source.UnderlayIconId;
		ClassifyInput.OverlayIconId = Source.OverlayIconId;
		ClassifyInput.bFellow = Source.bFellow;
		ClassifyInput.bAttackable = Source.bAttackable;
		ClassifyInput.bPet = Source.PetOwnerId != 0;

		FSourceObject& Entry = Sources.AddDefaulted_GetRef();
		Entry.Value.Iid = Source.ObjectId;
		Entry.Value.Name = Source.Name;
		Entry.Value.Kind = ClassifyObject(ClassifyInput, Source.bHook);
		Entry.Value.Wcid = Source.Wcid;
		Entry.Value.ItemType = Source.ItemType;
		Entry.Value.StackSize = FMath::Max<int32>(1, static_cast<int32>(Source.StackSize));
		Entry.Value.bAttackable = Source.bAttackable;
		Entry.Value.bPet = Source.PetOwnerId != 0;
		Entry.Value.bFellow = Source.bFellow;
		Entry.Value.Distance = Source.Distance;
		Entry.Value.Relative = AcRotateWorldOffsetToPlayerFrame(Source.East, Source.North, Source.Up, HeadingDegrees);
		Entry.East = Source.East;
		Entry.North = Source.North;
		Entry.Up = Source.Up;
		Entry.Instance = Source.Instance;
		Entry.bHasWorldOffset = true;
		Entry.bHasInstance = true;
	}
	IngestSourceObjects(Sources);
}

bool UAcUiNearby::IsSameIdentity(const FTrackedObject& Existing, const FSourceObject& Incoming)
{
	if (Existing.bHasInstance && Incoming.bHasInstance && Existing.Instance != Incoming.Instance)
	{
		return false;
	}
	if (Existing.Object.Wcid != 0 && Incoming.Value.Wcid != 0 && Existing.Object.Wcid != Incoming.Value.Wcid)
	{
		return false;
	}
	return true;
}

bool UAcUiNearby::HasMetadataChanged(const FAcUiNearbyObject& Old, const FAcUiNearbyObject& New)
{
	return Old.Kind != New.Kind || Old.ItemType != New.ItemType || Old.StackSize != New.StackSize ||
		Old.bAttackable != New.bAttackable || Old.bPet != New.bPet || Old.bFellow != New.bFellow ||
		Old.Name != New.Name;
}

void UAcUiNearby::IngestSourceObjects(TConstArrayView<FSourceObject> Incoming)
{
	const bool bWasLoaded = bLoaded;
	const bool bNotifyAppeared = OnObjectAppeared.IsBound();
	const bool bNotifyLeft = OnObjectLeft.IsBound();
	const bool bNotifyChanged = OnObjectChanged.IsBound();

	TArray<FAcUiNearbyObject> Departed;
	TArray<FAcUiNearbyObject> Appeared;
	TArray<FAcUiNearbyObject> Changed;

	TSet<int64> PresentIds;
	PresentIds.Reserve(Incoming.Num());

	for (const FSourceObject& Source : Incoming)
	{
		if (Source.Value.Iid == 0 || PresentIds.Contains(Source.Value.Iid))
		{
			continue;
		}
		PresentIds.Add(Source.Value.Iid);

		FTrackedObject* Existing = TrackedObjects.Find(Source.Value.Iid);
		if (Existing && !IsSameIdentity(*Existing, Source))
		{
			if (bNotifyLeft)
			{
				FAcUiNearbyObject LeftCopy = Existing->Object;
				ResolveLivePose(*Existing, LeftCopy.Relative, LeftCopy.Distance);
				Departed.Add(MoveTemp(LeftCopy));
			}
			TrackedObjects.Remove(Source.Value.Iid);
			Existing = nullptr;
		}

		if (!Existing)
		{
			FTrackedObject& Added = TrackedObjects.Add(Source.Value.Iid);
			Added.Object = Source.Value;
			Added.East = Source.East;
			Added.North = Source.North;
			Added.Up = Source.Up;
			Added.Instance = Source.Instance;
			Added.Misses = 0;
			Added.bHasWorldOffset = Source.bHasWorldOffset;
			Added.bHasInstance = Source.bHasInstance;
			if (bNotifyAppeared)
			{
				FAcUiNearbyObject AppearedCopy = Added.Object;
				ResolveLivePose(Added, AppearedCopy.Relative, AppearedCopy.Distance);
				Appeared.Add(MoveTemp(AppearedCopy));
			}
		}
		else
		{
			const bool bMetaChanged = HasMetadataChanged(Existing->Object, Source.Value);
			Existing->Object = Source.Value;
			Existing->East = Source.East;
			Existing->North = Source.North;
			Existing->Up = Source.Up;
			if (Source.bHasInstance)
			{
				Existing->Instance = Source.Instance;
				Existing->bHasInstance = true;
			}
			Existing->bHasWorldOffset = Source.bHasWorldOffset;
			Existing->Misses = 0;
			if (bMetaChanged && bNotifyChanged)
			{
				FAcUiNearbyObject ChangedCopy = Existing->Object;
				ResolveLivePose(*Existing, ChangedCopy.Relative, ChangedCopy.Distance);
				Changed.Add(MoveTemp(ChangedCopy));
			}
		}
	}

	for (auto It = TrackedObjects.CreateIterator(); It; ++It)
	{
		if (PresentIds.Contains(It.Key()))
		{
			continue;
		}
		if (++It.Value().Misses >= ForgetAfterMisses)
		{
			if (bNotifyLeft)
			{
				FAcUiNearbyObject LeftCopy = It.Value().Object;
				ResolveLivePose(It.Value(), LeftCopy.Relative, LeftCopy.Distance);
				Departed.Add(MoveTemp(LeftCopy));
			}
			It.RemoveCurrent();
		}
	}

	bLoaded = true;

	// Broadcast only after state is settled: departures first (so an id reused in one gather leaves before it appears).
	for (const FAcUiNearbyObject& Object : Departed)
	{
		OnObjectLeft.Broadcast(Object);
	}
	for (const FAcUiNearbyObject& Object : Appeared)
	{
		OnObjectAppeared.Broadcast(Object);
	}
	for (const FAcUiNearbyObject& Object : Changed)
	{
		OnObjectChanged.Broadcast(Object);
	}
	if (!bWasLoaded)
	{
		OnLoadedChanged.Broadcast(true);
	}
}

void UAcUiNearby::Clear(bool bBroadcast)
{
	if (!bLoaded && TrackedObjects.IsEmpty())
	{
		return;
	}
	TArray<FAcUiNearbyObject> Departed;
	if (bBroadcast && OnObjectLeft.IsBound())
	{
		Departed.Reserve(TrackedObjects.Num());
		for (const TPair<int64, FTrackedObject>& Pair : TrackedObjects)
		{
			Departed.Add(Pair.Value.Object);
		}
	}
	const bool bWasLoaded = bLoaded;
	TrackedObjects.Reset();
	bLoaded = false;

	if (!bBroadcast)
	{
		return;
	}
	for (const FAcUiNearbyObject& Object : Departed)
	{
		OnObjectLeft.Broadcast(Object);
	}
	if (bWasLoaded)
	{
		OnLoadedChanged.Broadcast(false);
	}
}

void UAcUiNearby::ForgetSharedNative()
{
	SharedNativeObjects.Reset();
	bHasSharedNative = false;
}

void UAcUiNearby::InvalidateFrameCache() const
{
	CachedFrameIndex = MAX_uint64;
	CachedPlayerCellId = 0;
	FrameIndexByIid.Reset();
}

void UAcUiNearby::RefreshFrameCache() const
{
	const AcBridgeFrame* Frame = Subsystem ? Subsystem->GetLastInWorldFrame() : nullptr;
	if (!Frame || !(Frame->header.flags & AC_FRAME_IN_WORLD) || Frame->header.object_count == 0)
	{
		InvalidateFrameCache();
		return;
	}
	if (CachedFrameIndex == Frame->header.frame_index)
	{
		return;
	}
	CachedFrameIndex = Frame->header.frame_index;
	const AcObject& Player = Frame->objects[0];
	CachedPlayerCellId = Player.cell_id;
	CachedPlayerOrigin = FVector3f(Player.origin.x, Player.origin.y, Player.origin.z);
	CachedPlayerRotation = FQuat4f(Player.rotation.x, Player.rotation.y, Player.rotation.z,
		Player.rotation.w).GetNormalized();
	const uint32 Count = FMath::Min<uint32>(Frame->header.object_count, AC_BRIDGE_MAX_OBJECTS);
	FrameIndexByIid.Reset();
	FrameIndexByIid.Reserve(static_cast<int32>(Count));
	for (uint32 Index = 1; Index < Count; ++Index)
	{
		FrameIndexByIid.Add(Frame->objects[Index].object_id, Index);
	}
}

bool UAcUiNearby::ObserveWorldEdge(uint32 BridgeEpoch, int64 PlayerIid, bool bHaveTeleport, bool bTeleportActive,
	uint32 TeleportSeq, uint32 NativeTeleportSeq)
{
	const bool bEpochChanged = LastBridgeEpoch != 0 && BridgeEpoch != LastBridgeEpoch;
	const bool bPlayerChanged = LastPlayerIid != 0 && PlayerIid != LastPlayerIid;
	const bool bTeleportSeqChanged = bHaveTeleport && LastTeleportSeq.IsSet() && TeleportSeq != *LastTeleportSeq;
	const bool bNativeTeleportChanged = LastNativeTeleportSeq != 0 && NativeTeleportSeq != 0 &&
		NativeTeleportSeq != LastNativeTeleportSeq;

	LastBridgeEpoch = BridgeEpoch;
	LastPlayerIid = PlayerIid;
	if (bHaveTeleport)
	{
		LastTeleportSeq = TeleportSeq;
	}
	if (NativeTeleportSeq != 0)
	{
		LastNativeTeleportSeq = NativeTeleportSeq;
	}

	bInPortal = bTeleportActive;
	if (bEpochChanged || bPlayerChanged || bTeleportActive || bTeleportSeqChanged || bNativeTeleportChanged)
	{
		InvalidateFrameCache();
		ForgetSharedNative();
		Clear(true);
		NextModGatherSeconds = 0.0;
	}
	return bTeleportActive;
}

bool UAcUiNearby::ResolvePoseInFrame(const AcBridgeFrame& Frame, uint32 ObjectId,
	const TMap<uint32, uint32>& IndexByIid, uint32 PlayerCellId, const FVector3f& PlayerOrigin,
	const FQuat4f& PlayerRotation, bool bHasInstance, uint16 Instance,
	const TMap<uint32, uint16>* ObjectInstances, FVector& OutRelative, float& OutDistance)
{
	if (PlayerCellId == 0)
	{
		return false;
	}
	const uint32* FoundIndex = IndexByIid.Find(ObjectId);
	if (!FoundIndex || *FoundIndex >= Frame.header.object_count || *FoundIndex >= AC_BRIDGE_MAX_OBJECTS)
	{
		return false;
	}
	if (bHasInstance && ObjectInstances)
	{
		const uint16* LiveInstance = ObjectInstances->Find(ObjectId);
		if (LiveInstance == nullptr || *LiveInstance != Instance)
		{
			return false;
		}
	}
	const AcObject& Object = Frame.objects[*FoundIndex];
	const bool bPlayerOutdoors = (PlayerCellId & 0xFFFFu) < 0x100u;
	const bool bSameLandblock = (Object.cell_id >> 16) == (PlayerCellId >> 16);
	if (Object.cell_id == 0 || (!bSameLandblock && !(bPlayerOutdoors && (Object.cell_id & 0xFFFFu) < 0x100u)))
	{
		return false;
	}
	const int32 BlocksEast = static_cast<int32>(Object.cell_id >> 24) - static_cast<int32>(PlayerCellId >> 24);
	const int32 BlocksNorth = static_cast<int32>((Object.cell_id >> 16) & 0xFFu) -
		static_cast<int32>((PlayerCellId >> 16) & 0xFFu);
	const FVector3f Offset(
		Object.origin.x - PlayerOrigin.X + BlocksEast * GAcUiNearbyLandblockMeters,
		Object.origin.y - PlayerOrigin.Y + BlocksNorth * GAcUiNearbyLandblockMeters,
		Object.origin.z - PlayerOrigin.Z);
	const FVector3f Relative = PlayerRotation.UnrotateVector(Offset);
	const float Distance = Offset.Size();
	if (Relative.ContainsNaN() || !FMath::IsFinite(Distance))
	{
		return false;
	}
	OutRelative = FVector(Relative.X, Relative.Y, Relative.Z);
	OutDistance = Distance;
	return true;
}

void UAcUiNearby::ResolveLivePose(const FTrackedObject& Entry, FVector& OutRelative, float& OutDistance) const
{
	RefreshFrameCache();
	const AcBridgeFrame* Frame = Subsystem ? Subsystem->GetLastInWorldFrame() : nullptr;
	if (Frame && Entry.Object.Iid > 0 && Entry.Object.Iid <= MAX_uint32)
	{
		const FAcBridgeReader* Reader = Subsystem->GetReader();
		const FAcNativeOriginalViewFrame* NativeView = Reader
			? Reader->ReadNativePresentation(Frame->header.frame_index) : nullptr;
		if (ResolvePoseInFrame(*Frame, static_cast<uint32>(Entry.Object.Iid), FrameIndexByIid, CachedPlayerCellId,
			CachedPlayerOrigin, CachedPlayerRotation, Entry.bHasInstance, Entry.Instance,
			NativeView ? &NativeView->ObjectInstances : nullptr, OutRelative, OutDistance))
		{
			return;
		}
	}

	if (Entry.bHasWorldOffset)
	{
		const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
		if (Model && Model->GetRadar().bValid)
		{
			OutRelative = AcRotateWorldOffsetToPlayerFrame(Entry.East, Entry.North, Entry.Up,
				Model->GetRadar().HeadingDegrees);
		}
		else
		{
			OutRelative = Entry.Object.Relative;
		}
		OutDistance = FVector3f(Entry.East, Entry.North, Entry.Up).Size();
		return;
	}

	OutRelative = Entry.Object.Relative;
	OutDistance = Entry.Object.Distance;
}

bool UAcUiNearby::IsLoaded() const
{
	NoteModPoll();
	return bLoaded;
}

bool UAcUiNearby::GetObjects(TArray<FAcUiNearbyObject>& OutObjects) const
{
	NoteModPoll();
	OutObjects.Reset();
	if (!bLoaded)
	{
		return false;
	}
	OutObjects.Reserve(TrackedObjects.Num());
	for (const TPair<int64, FTrackedObject>& Pair : TrackedObjects)
	{
		FAcUiNearbyObject& Copy = OutObjects.Add_GetRef(Pair.Value.Object);
		ResolveLivePose(Pair.Value, Copy.Relative, Copy.Distance);
	}
	Algo::Sort(OutObjects, [](const FAcUiNearbyObject& Left, const FAcUiNearbyObject& Right)
	{
		return Left.Distance != Right.Distance ? Left.Distance < Right.Distance : Left.Iid < Right.Iid;
	});
	return true;
}

bool UAcUiNearby::FindObject(int64 Iid, FAcUiNearbyObject& OutObject) const
{
	NoteModPoll();
	OutObject = FAcUiNearbyObject{};
	if (!bLoaded)
	{
		return false;
	}
	const FTrackedObject* Found = TrackedObjects.Find(Iid);
	if (!Found)
	{
		return false;
	}
	OutObject = Found->Object;
	ResolveLivePose(*Found, OutObject.Relative, OutObject.Distance);
	return true;
}
