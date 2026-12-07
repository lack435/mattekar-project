#include "AcPresentationFrameDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcNativeOriginalViewFrame.h"
#include "Util/AcFrameMath.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include <limits>
#endif

namespace
{
	constexpr uint32 IdentityFlagMask = AC_OBJ_STATIC_PLACEMENT;
}

// #7292: creatures and players are movers; a bridge that still settles a pausing one as a static placement
// (one built before the rule excluded them) must not give it a new lifetime each time it pauses or moves.
static uint32 WithoutMoverStaticPlacement(uint32 Flags)
{
	return (Flags & (AC_OBJ_IS_CREATURE | AC_OBJ_IS_PLAYER)) != 0u
		? Flags & ~static_cast<uint32>(AC_OBJ_STATIC_PLACEMENT) : Flags;
}

void UAcPresentationFrameDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	CurrentFrame = MakeShared<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe>();
	CurrentWorldContext = MakeShared<FWorldPresentationContextV1, ESPMode::ThreadSafe>();
}

void UAcPresentationFrameDomain::Deinitialize()
{
	ResetEpochState();
	CurrentFrame.Reset();
	CurrentWorldContext.Reset();
	Subsystem = nullptr;
}

void UAcPresentationFrameDomain::ResetEpochState()
{
	Lifetimes.Reset();
	ObservedBridgeEpoch = 0;
	WorldEpoch = 0;
	LastAcceptedTeleportSequence = 0;
	bLastCompleteInWorld = false;
	ObservationSourceEpoch = {};
	ObservationSourceFrameIndex = 0;
	SourceObservationTimeSeconds = 0.0;
}

void UAcPresentationFrameDomain::OnBridgeLost()
{
	ResetEpochState();
	CurrentFrame = MakeShared<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe>();
	CurrentWorldContext = MakeShared<FWorldPresentationContextV1, ESPMode::ThreadSafe>();
}

void UAcPresentationFrameDomain::PublishIncoherent(const FAcFrameContextV2& Ctx)
{
	FAcCoherentPresentationFrameV1 Next = CurrentFrame.IsValid()
		? *CurrentFrame : FAcCoherentPresentationFrameV1{};
	Next.SourceFrameIndex = Ctx.Frame != nullptr ? Ctx.Frame->header.frame_index : 0;
	Next.bCoherent = false;
	Next.bObjectTableComplete = false;
	Next.DyingCreatures.Reset();
	Next.HiddenCorpses.Reset();
	CurrentFrame = MakeShared<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe>(MoveTemp(Next));

	FWorldPresentationContextV1 World = CurrentWorldContext.IsValid()
		? *CurrentWorldContext : FWorldPresentationContextV1{};
	World.SourceFrameIndex = Ctx.Frame != nullptr ? Ctx.Frame->header.frame_index : 0;
	World.bCoherent = false;
	CurrentWorldContext = MakeShared<FWorldPresentationContextV1, ESPMode::ThreadSafe>(MoveTemp(World));
}

void UAcPresentationFrameDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Dt;
	if (Ctx.Frame == nullptr || Ctx.BridgeEpoch == 0 || !FMath::IsFinite(Ctx.PresentationNowSeconds) ||
		(Ctx.Frame->header.flags & AC_FRAME_TRUNCATED) != 0)
	{
		PublishIncoherent(Ctx);
		return;
	}
	// Writer frame indices are monotonic within a bridge epoch. Reject an old snapshot
	// before its world flags can change the accepted world edge or object lifetimes.
	if (ObservationSourceEpoch.BridgeEpoch == Ctx.BridgeEpoch &&
		Ctx.Frame->header.frame_index < ObservationSourceFrameIndex)
	{
		PublishIncoherent(Ctx);
		return;
	}
	const uint32 Count = FMath::Min<uint32>(
		Ctx.Frame->header.object_count, AC_BRIDGE_MAX_OBJECTS);
	TSet<uint32> ValidatedObjectIds;
	ValidatedObjectIds.Reserve(Count);
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		const uint32 ObjectId = Ctx.Frame->objects[Index].object_id;
		if (ObjectId == 0 || ValidatedObjectIds.Contains(ObjectId))
		{
			PublishIncoherent(Ctx);
			return;
		}
		ValidatedObjectIds.Add(ObjectId);
	}

	if (ObservedBridgeEpoch != Ctx.BridgeEpoch)
	{
		ResetEpochState();
		ObservedBridgeEpoch = Ctx.BridgeEpoch;
	}

	const bool bInWorld = (Ctx.Frame->header.flags & AC_FRAME_IN_WORLD) != 0;
	const bool bNativeSource = Ctx.Reader && Ctx.Reader->IsNative();
	FAcTeleportState Teleport;
	const uint32 TeleportSequence = bNativeSource
		? Ctx.Reader->GetNativeTeleportSequence()
		: Ctx.Reader && Ctx.Reader->ReadTeleport(Teleport) ? Teleport.TeleportSeq : 0;
	bool bWorldEdge = bInWorld && !bLastCompleteInWorld;
	if (TeleportSequence != 0)
	{
		if (LastAcceptedTeleportSequence != 0 &&
			TeleportSequence != LastAcceptedTeleportSequence)
		{
			bWorldEdge = true;
		}
		LastAcceptedTeleportSequence = TeleportSequence;
	}
	if (bWorldEdge || WorldEpoch == 0)
	{
		++WorldEpoch;
		for (TPair<uint32, FLifetimeState>& Pair : Lifetimes)
		{
			Pair.Value.bPresent = false;
		}
	}
	bLastCompleteInWorld = bInWorld;

	FAcCoherentPresentationFrameV1 Next;
	Next.SourceEpoch = {Ctx.BridgeEpoch, WorldEpoch, LastAcceptedTeleportSequence};
	Next.SourceFrameIndex = Ctx.Frame->header.frame_index;
	const bool bSameObservationEpoch = ObservationSourceEpoch == Next.SourceEpoch;
	// Incoherent wrappers carry their attempted frame index beside the last complete payload.
	// Keep accepted identity separately so a duplicate after an invalid read cannot refresh age.
	if (!bSameObservationEpoch || Next.SourceFrameIndex != ObservationSourceFrameIndex)
	{
		ObservationSourceEpoch = Next.SourceEpoch;
		ObservationSourceFrameIndex = Next.SourceFrameIndex;
		SourceObservationTimeSeconds = Ctx.PresentationNowSeconds;
	}
	Next.SourceObservationTimeSeconds = SourceObservationTimeSeconds;
	Next.bNativeSource = bNativeSource;
	Next.bCoherent = true;
	Next.bInWorld = bInWorld;
	Next.bObjectTableComplete = true;
	Next.PlayerGuid = Ctx.Frame->header.player_object_id;
	if (const FAcNativeOriginalViewFrame* NativePresentation = bNativeSource
			? Ctx.Reader->ReadNativePresentation(Next.SourceFrameIndex) : nullptr)
	{
		Next.LocalPlayerSimTimeSeconds = NativePresentation->PlayerPhysicsSeconds;
		Next.LocalPlayerStickyTargetId = NativePresentation->PlayerStickyTargetId;
	}

	Next.Objects.Reserve(Count);
	Next.ObjectIndexById.Reserve(Count);
	TSet<uint32> SeenObjectIds;
	SeenObjectIds.Reserve(Count);
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		const AcObject& Object = Ctx.Frame->objects[Index];
		SeenObjectIds.Add(Object.object_id);
		FLifetimeState& Lifetime = Lifetimes.FindOrAdd(Object.object_id);
		const uint32 SourceFlags = WithoutMoverStaticPlacement(Object.flags);
		const uint32 IdentityFlags = SourceFlags & IdentityFlagMask;
		if (!Lifetime.bPresent || Lifetime.ObjectEpoch == 0 || Lifetime.SetupId != Object.setup_id ||
			Lifetime.IdentityFlags != IdentityFlags)
		{
			++Lifetime.ObjectEpoch;
		}
		Lifetime.SetupId = Object.setup_id;
		Lifetime.IdentityFlags = IdentityFlags;
		Lifetime.bPresent = true;

		const int32 PublishedIndex = Next.Objects.Add({Object, Lifetime.ObjectEpoch});
		Next.Objects[PublishedIndex].Object.flags = AcPresentedObjectFlags(SourceFlags);
		Next.ObjectIndexById.Add(Object.object_id, PublishedIndex);
		if (Object.cell_id == 0)
		{
			continue;
		}
		Next.SeenLandblocks.Add((Object.cell_id >> 16) & 0xFFFFu);
		if (Object.object_id != Next.PlayerGuid)
		{
			continue;
		}

		Next.bHavePlayerLandblock = true;
		Next.PlayerLandblock = (Object.cell_id >> 16) & 0xFFFFu;
		Next.PlayerCellId = Object.cell_id;
		Next.PlayerAcLocalOrigin = FVector(Object.origin.x, Object.origin.y, Object.origin.z);
		const FVector AcWorld(
			static_cast<float>((Object.cell_id >> 24) & 0xFFu) * AcUtil::AcLandblockMeters + Object.origin.x,
			static_cast<float>((Object.cell_id >> 16) & 0xFFu) * AcUtil::AcLandblockMeters + Object.origin.y,
			Object.origin.z);
		Next.bHavePlayerPose = true;
		Next.PlayerUeLocation = AcUtil::AcWorldToUe(AcWorld, Ctx.World);
		Next.PlayerUeYaw = FQuat(Object.rotation.x, -Object.rotation.y,
			Object.rotation.z, -Object.rotation.w).Rotator().Yaw;
		Next.PlayerScale = FMath::Max(Object.scale, 0.25f);
		Next.PlayerCharacterHeadingDeg = -FMath::RadiansToDegrees(
			2.0f * FMath::Atan2(Object.rotation.z, Object.rotation.w));
	}
	for (TPair<uint32, FLifetimeState>& Pair : Lifetimes)
	{
		if (!SeenObjectIds.Contains(Pair.Key))
		{
			Pair.Value.bPresent = false;
		}
	}
	if (bInWorld && !bWorldEdge && bNativeSource)
	{
		if (const FAcNativeOriginalViewFrame* Native = Ctx.Reader->ReadNativePresentation(Next.SourceFrameIndex))
		{
			Next.HiddenCorpses = Native->HiddenCorpses;
			for (const TPair<uint32, AcObject>& Body : Native->DyingCreatures)
			{
				const FLifetimeState* Lifetime = Lifetimes.Find(Body.Key);
				Next.DyingCreatures.Add(Body.Key, {Body.Value, Lifetime ? Lifetime->ObjectEpoch : 0});
			}
		}
	}
	// v95 child attachments (issue #1504): the reader already refused a frame_index mismatch,
	// so every record here pairs with this object table. Publish only pairs whose two objects
	// are both present, converted once to UE axes: the part-relative Frame is a rigid offset in
	// the parent part's own axes, so it takes the same C=(x,-y,z) conjugation the mirror applies
	// to every object rotation, scaled meters -> centimeters, with no world-origin rebase.
	if (Ctx.Attachments != nullptr && Ctx.Attachments->frame_index == Ctx.Frame->header.frame_index)
	{
		Next.bAttachmentsComplete = (Ctx.Attachments->flags & AC_ATTACHMENT_TRUNCATED) == 0;
		const uint32 AttachmentCount = FMath::Min<uint32>(Ctx.Attachments->count, AC_ATTACHMENT_MAX_RECORDS);
		Next.Attachments.Reserve(AttachmentCount);
		for (uint32 Index = 0; Index < AttachmentCount; ++Index)
		{
			const AcObjectAttachment& Record = Ctx.Attachments->records[Index];
			if (!SeenObjectIds.Contains(Record.object_id) || !SeenObjectIds.Contains(Record.parent_id))
			{
				continue;
			}
			FAcObjectAttachmentV1 Attachment;
			Attachment.ObjectId = Record.object_id;
			Attachment.ParentId = Record.parent_id;
			Attachment.ParentPart = Record.parent_part;
			Attachment.LocationId = Record.location_id;
			Attachment.PartRelative = FTransform(
				FQuat(Record.rotation.x, -Record.rotation.y, Record.rotation.z, -Record.rotation.w).GetNormalized(),
				FVector(Record.origin.x, -Record.origin.y, Record.origin.z) * AcUtil::AcToUe);
			Next.Attachments.Add(Attachment);
		}
	}

	CurrentFrame = MakeShared<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe>(MoveTemp(Next));
	if (CurrentFrame->bHavePlayerPose && Subsystem != nullptr && Subsystem->GetInputSource() != nullptr)
	{
		Subsystem->GetInputSource()->SetCharacterHeadingDeg(CurrentFrame->PlayerCharacterHeadingDeg);
	}
}

void UAcPresentationFrameDomain::PublishWorldPresentationContext(
	const FWorldPresentationContextV1& Context)
{
	if (!CurrentFrame.IsValid() || Context.SourceEpoch != CurrentFrame->SourceEpoch ||
		Context.SourceFrameIndex != CurrentFrame->SourceFrameIndex)
	{
		return;
	}
	CurrentWorldContext = MakeShared<FWorldPresentationContextV1, ESPMode::ThreadSafe>(Context);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPresentationFrameCoherenceTest,
	"AcBridge.Presentation.Frame.CoherenceEpochAndRecovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPresentationFrameCoherenceTest::RunTest(const FString&)
{
	UAcPresentationFrameDomain* Domain = NewObject<UAcPresentationFrameDomain>();
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	FMemory::Memzero(*Frame);
	Frame->header.flags = AC_FRAME_IN_WORLD;
	Frame->header.frame_index = 10;
	Frame->header.object_count = 1;
	Frame->header.player_object_id = 0x50000001u;
	Frame->objects[0].object_id = Frame->header.player_object_id;
	Frame->objects[0].setup_id = 0x0200004Eu;
	Frame->objects[0].cell_id = 0x01010001u;
	Frame->objects[0].origin = {1.0f, 2.0f, 3.0f};
	Frame->objects[0].rotation = {0.0f, 0.0f, 0.0f, 1.0f};
	Frame->objects[0].scale = 1.0f;

	FAcFrameContextV2 Context;
	Context.Frame = Frame.Get();
	Context.BridgeEpoch = 7;
	Context.PlayerGuid = Frame->header.player_object_id;
	Context.bInWorld = true;
	Context.PresentationNowSeconds = 1.0;
	Context.CharacterInterpolationDelaySeconds = 0.060;
	Context.PresentationProvider.Provider = Domain;
	Domain->TickDomain(Context, 0.016f);
	TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Published =
		Domain->GetPresentationFrame();
	TestTrue(TEXT("first complete frame is coherent"), Published->bCoherent);
	TestEqual(TEXT("world epoch starts at one"), Published->SourceEpoch.WorldEpoch, uint64{1});
	TestEqual(TEXT("object epoch starts at one"), Published->Objects[0].ObjectEpoch, uint64{1});
	const FVector FirstOrigin = Published->PlayerAcLocalOrigin;
	TestEqual(TEXT("accepted source frame records its first observation time"),
		Published->SourceObservationTimeSeconds, 1.0);
	Context.PresentationNowSeconds = 1.2;
	Domain->TickDomain(Context, 0.016f);
	TestEqual(TEXT("duplicate source frame cannot refresh the shared observation clock"),
		Domain->GetPresentationFrame()->SourceObservationTimeSeconds, 1.0);
	TestEqual(TEXT("character display clock holds when the source buffer runs out"),
		Context.CharacterDisplayTimeSeconds(), 1.0);

	Frame->header.flags |= AC_FRAME_TRUNCATED;
	Frame->header.frame_index = 11;
	Frame->objects[0].origin.x = 99.0f;
	Domain->TickDomain(Context, 0.016f);
	Published = Domain->GetPresentationFrame();
	TestFalse(TEXT("truncated table is incoherent"), Published->bCoherent);
	TestEqual(TEXT("truncated prefix cannot mutate player pose"),
		Published->PlayerAcLocalOrigin, FirstOrigin);
	Frame->header.flags &= ~AC_FRAME_TRUNCATED;
	Frame->header.frame_index = 10;
	Context.PresentationNowSeconds = 1.3;
	Domain->TickDomain(Context, 0.016f);
	TestEqual(TEXT("same source snapshot after a truncated interlude keeps its accepted timestamp"),
		Domain->GetPresentationFrame()->SourceObservationTimeSeconds, 1.0);
	Context.PresentationNowSeconds = std::numeric_limits<double>::quiet_NaN();
	Domain->TickDomain(Context, 0.016f);
	TestFalse(TEXT("invalid observation clock does not produce a coherent publication"),
		Domain->GetPresentationFrame()->bCoherent);
	Context.PresentationNowSeconds = 1.4;
	Domain->TickDomain(Context, 0.016f);
	TestEqual(TEXT("same snapshot after an invalid clock cannot refresh its accepted timestamp"),
		Domain->GetPresentationFrame()->SourceObservationTimeSeconds, 1.0);

	Frame->header.flags &= ~AC_FRAME_TRUNCATED;
	Frame->header.frame_index = 12;
	Context.PresentationNowSeconds = 1.5;
	Domain->TickDomain(Context, 0.016f);
	Published = Domain->GetPresentationFrame();
	TestTrue(TEXT("complete recovery is coherent"), Published->bCoherent);
	TestTrue(TEXT("recovery publishes latest complete pose"),
		FMath::IsNearlyEqual(Published->PlayerAcLocalOrigin.X, 99.0f));
	TestEqual(TEXT("continuous object lifetime keeps epoch"), Published->Objects[0].ObjectEpoch, uint64{1});
	TestEqual(TEXT("a new source snapshot advances observation time"),
		Published->SourceObservationTimeSeconds, 1.5);
	Frame->header.frame_index = 11;
	Frame->header.flags &= ~AC_FRAME_IN_WORLD;
	Context.PresentationNowSeconds = 1.6;
	Domain->TickDomain(Context, 0.016f);
	TestFalse(TEXT("stale source snapshot is rejected"), Domain->GetPresentationFrame()->bCoherent);
	Frame->header.frame_index = 12;
	Frame->header.flags |= AC_FRAME_IN_WORLD;
	Domain->TickDomain(Context, 0.016f);
	TestEqual(TEXT("stale source snapshot cannot replace accepted source time"),
		Domain->GetPresentationFrame()->SourceObservationTimeSeconds, 1.5);
	TestEqual(TEXT("stale out-of-world snapshot cannot create a false world edge"),
		Domain->GetPresentationFrame()->SourceEpoch.WorldEpoch, uint64{1});

	Frame->header.frame_index = 13;
	Frame->header.object_count = 0;
	Domain->TickDomain(Context, 0.016f);
	Frame->header.frame_index = 14;
	Frame->header.object_count = 1;
	Domain->TickDomain(Context, 0.016f);
	Published = Domain->GetPresentationFrame();
	TestEqual(TEXT("complete disappearance and reuse increments object epoch"),
		Published->Objects[0].ObjectEpoch, uint64{2});

	Frame->header.frame_index = 15;
	Frame->objects[0].setup_id = 0x0200004Fu;
	Domain->TickDomain(Context, 0.016f);
	Published = Domain->GetPresentationFrame();
	TestEqual(TEXT("same-id Setup change increments object epoch"),
		Published->Objects[0].ObjectEpoch, uint64{3});

	Frame->header.frame_index = 16;
	Frame->header.object_count = 2;
	Frame->objects[1] = Frame->objects[0];
	Domain->TickDomain(Context, 0.016f);
	Published = Domain->GetPresentationFrame();
	TestFalse(TEXT("duplicate object identity makes the frame incoherent"), Published->bCoherent);
	TestEqual(TEXT("duplicate frame retains the last complete object table"),
		Published->Objects.Num(), 1);
	Frame->header.object_count = 1;

	Context.BridgeEpoch = 8;
	Frame->header.frame_index = 17;
	Context.PresentationNowSeconds = 2.0;
	Domain->TickDomain(Context, 0.016f);
	Published = Domain->GetPresentationFrame();
	TestEqual(TEXT("new bridge is separately qualified"), Published->SourceEpoch.BridgeEpoch, 8u);
	TestEqual(TEXT("new bridge restarts qualified world epoch"), Published->SourceEpoch.WorldEpoch, uint64{1});
	TestEqual(TEXT("new bridge restarts qualified object epoch"), Published->Objects[0].ObjectEpoch, uint64{1});
	TestEqual(TEXT("new source epoch starts a new accepted observation clock"),
		Published->SourceObservationTimeSeconds, 2.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPresentationWorldContextFenceTest,
	"AcBridge.Presentation.Frame.WorldContextFence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPresentationWorldContextFenceTest::RunTest(const FString&)
{
	UAcPresentationFrameDomain* Domain = NewObject<UAcPresentationFrameDomain>();
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	FMemory::Memzero(*Frame);
	Frame->header.flags = AC_FRAME_IN_WORLD;
	Frame->header.frame_index = 21;
	FAcFrameContextV2 Context;
	Context.Frame = Frame.Get();
	Context.BridgeEpoch = 2;
	Context.bInWorld = true;
	Context.PresentationProvider.Provider = Domain;
	Domain->TickDomain(Context, 0.016f);

	FWorldPresentationContextV1 World;
	World.SourceEpoch = Domain->GetPresentationFrame()->SourceEpoch;
	World.SourceFrameIndex = 20;
	World.bCoherent = true;
	World.bSuppressOverworld = true;
	Domain->PublishWorldPresentationContext(World);
	TestFalse(TEXT("stale frame cannot publish derived context"),
		Domain->GetWorldPresentationContext().IsValid() &&
		Domain->GetWorldPresentationContext()->bSuppressOverworld);
	World.SourceFrameIndex = 21;
	Domain->PublishWorldPresentationContext(World);
	TestTrue(TEXT("matching source fence publishes derived context"),
		Domain->GetWorldPresentationContext()->bSuppressOverworld);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPresentationStoppedMissileTest,
	"AcBridge.Presentation.Frame.StoppedMissileNotDrawn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPresentationStoppedMissileTest::RunTest(const FString&)
{
	// #4884: a missile that expired without striking hangs in the client's table where it stopped (27 s seen).
	UAcPresentationFrameDomain* Domain = NewObject<UAcPresentationFrameDomain>();
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	FMemory::Memzero(*Frame);
	Frame->header.flags = AC_FRAME_IN_WORLD;
	Frame->header.frame_index = 40;
	Frame->header.object_count = 1;
	AcObject& Missile = Frame->objects[0];
	Missile.object_id = 0x80000101u;
	Missile.cell_id = 0xA9B3001Fu;
	Missile.rotation.w = 1.0f;
	Missile.scale = 1.0f;
	Missile.flags = AC_OBJ_VISIBLE | AC_OBJ_LIGHTS_ACTIVE | AC_OBJ_IS_MISSILE;
	FAcFrameContextV2 Context;
	Context.Frame = Frame.Get();
	Context.BridgeEpoch = 4;
	Context.bInWorld = true;
	Context.PresentationNowSeconds = 1.0;
	Context.PresentationProvider.Provider = Domain;
	auto PresentedFlags = [&]()
	{
		++Frame->header.frame_index;
		Domain->TickDomain(Context, 0.016f);
		return Domain->GetPresentationFrame()->Objects[0].Object.flags;
	};
	TestEqual(TEXT("a missile in flight is presented as the bridge publishes it"), PresentedFlags(),
		Missile.flags);
	Missile.flags |= AC_OBJ_STATIC_PLACEMENT;
	const uint32 Stopped = PresentedFlags();
	TestTrue(TEXT("one that has stopped is not drawn"), (Stopped & AC_OBJ_NODRAW) != 0u);
	TestEqual(TEXT("and keeps every flag the bridge set"), Stopped & ~static_cast<uint32>(AC_OBJ_NODRAW), Missile.flags);
	Missile.flags &= ~static_cast<uint32>(AC_OBJ_STATIC_PLACEMENT);
	TestEqual(TEXT("moving again, it is drawn again"), PresentedFlags() & AC_OBJ_NODRAW, 0u);
	Missile.flags = AC_OBJ_VISIBLE | AC_OBJ_STATIC_PLACEMENT;
	TestEqual(TEXT("a settled object that is no missile is drawn"), PresentedFlags() & AC_OBJ_NODRAW, 0u);
	Missile.flags = AC_OBJ_VISIBLE | AC_OBJ_NODRAW;
	TestTrue(TEXT("and the client's own NODRAW passes through"), (PresentedFlags() & AC_OBJ_NODRAW) != 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPresentationMoverStaticPlacementTest,
	"AcBridge.Presentation.Frame.MoverStaticPlacement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPresentationMoverStaticPlacementTest::RunTest(const FString&)
{
	// #7292: a creature that pauses keeps one lifetime even when the bridge marks it a static placement.
	UAcPresentationFrameDomain* Domain = NewObject<UAcPresentationFrameDomain>();
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	FMemory::Memzero(*Frame);
	Frame->header.flags = AC_FRAME_IN_WORLD;
	Frame->header.frame_index = 40;
	Frame->header.object_count = 2;
	AcObject& Creature = Frame->objects[0];
	Creature.object_id = 0x80000201u;
	Creature.cell_id = 0xA9B3001Fu;
	Creature.setup_id = 0x020007DDu;
	Creature.rotation.w = 1.0f;
	Creature.scale = 1.0f;
	Creature.flags = AC_OBJ_VISIBLE | AC_OBJ_IS_CREATURE;
	AcObject& Fixture = Frame->objects[1];
	Fixture = Creature;
	Fixture.object_id = 0x80000202u;
	Fixture.flags = AC_OBJ_VISIBLE;
	FAcFrameContextV2 Context;
	Context.Frame = Frame.Get();
	Context.BridgeEpoch = 4;
	Context.bInWorld = true;
	Context.PresentationNowSeconds = 1.0;
	Context.PresentationProvider.Provider = Domain;
	auto Tick = [&]()
	{
		++Frame->header.frame_index;
		Domain->TickDomain(Context, 0.016f);
		return Domain->GetPresentationFrame();
	};
	const uint64 CreatureEpoch = Tick()->Objects[0].ObjectEpoch;
	const uint64 FixtureEpoch = Domain->GetPresentationFrame()->Objects[1].ObjectEpoch;
	Creature.flags |= AC_OBJ_STATIC_PLACEMENT;
	Fixture.flags |= AC_OBJ_STATIC_PLACEMENT;
	const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Settled = Tick();
	TestEqual(TEXT("a pausing creature keeps its lifetime"), Settled->Objects[0].ObjectEpoch, CreatureEpoch);
	TestEqual(TEXT("and is presented without the static placement"),
		Settled->Objects[0].Object.flags & AC_OBJ_STATIC_PLACEMENT, 0u);
	TestNotEqual(TEXT("a fixture that settles still gets a static lifetime"), Settled->Objects[1].ObjectEpoch, FixtureEpoch);
	Creature.flags &= ~static_cast<uint32>(AC_OBJ_STATIC_PLACEMENT);
	TestEqual(TEXT("moving again keeps it too"), Tick()->Objects[0].ObjectEpoch, CreatureEpoch);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPresentationAttachmentCompletenessTest,
	"AcBridge.Presentation.Frame.AttachmentCompleteness",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPresentationAttachmentCompletenessTest::RunTest(const FString&)
{
	// A reader may treat a missing pair as "not attached" only when the set is complete (#4184).
	UAcPresentationFrameDomain* Domain = NewObject<UAcPresentationFrameDomain>();
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	FMemory::Memzero(*Frame);
	Frame->header.flags = AC_FRAME_IN_WORLD;
	Frame->header.frame_index = 30;
	Frame->header.object_count = 2;
	Frame->header.player_object_id = 0x50000001u;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		Frame->objects[Index].object_id = Index == 0 ? 0x50000001u : 0x80000001u;
		Frame->objects[Index].cell_id = 0x01010001u;
		Frame->objects[Index].rotation.w = 1.0f;
		Frame->objects[Index].scale = 1.0f;
	}
	TUniquePtr<AcAttachmentFrame> Attachments = MakeUnique<AcAttachmentFrame>();
	FMemory::Memzero(*Attachments);
	Attachments->frame_index = 30;
	Attachments->count = 1;
	Attachments->records[0].object_id = 0x80000001u;
	Attachments->records[0].parent_id = 0x50000001u;
	Attachments->records[0].rotation.w = 1.0f;
	FAcFrameContextV2 Context;
	Context.Frame = Frame.Get();
	Context.Attachments = Attachments.Get();
	Context.BridgeEpoch = 3;
	Context.bInWorld = true;
	Context.PresentationNowSeconds = 1.0;
	Context.PresentationProvider.Provider = Domain;
	Domain->TickDomain(Context, 0.016f);
	TestTrue(TEXT("a paired, untruncated set is complete"), Domain->GetPresentationFrame()->bAttachmentsComplete);
	TestEqual(TEXT("and carries its pair"), Domain->GetPresentationFrame()->Attachments.Num(), 1);

	Frame->header.frame_index = Attachments->frame_index = 31;
	Attachments->flags = AC_ATTACHMENT_TRUNCATED;
	Domain->TickDomain(Context, 0.016f);
	TestFalse(TEXT("a truncated set is not"), Domain->GetPresentationFrame()->bAttachmentsComplete);

	Frame->header.frame_index = 32;
	Attachments->flags = 0;
	Domain->TickDomain(Context, 0.016f);
	TestFalse(TEXT("nor is a set from another publish"), Domain->GetPresentationFrame()->bAttachmentsComplete);
	TestEqual(TEXT("which carries no pairs"), Domain->GetPresentationFrame()->Attachments.Num(), 0);
	return true;
}
#endif
