#if WITH_DEV_AUTOMATION_TESTS
#include "AcWorldStreamer.h"
#include "AcBiomeDressingDomain.h"
#include "AcBridgeReaderTypes.h"
#include "AcBridgeSubsystem.h"
#include "AcFarTerrainDomain.h"
#include "AcFrameContext.h"
#include "AcObjectMirror.h"
#include "AcObjectMirrorInternal.h"
#include "AcPresentationFrame.h"
#include "AcTeleportGate.h"
#include "AcUploadedMeshComponent.h"
#include "AcWorldStreamerState.h"
#include "AcWorldStreamerTick.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldStreamerHeldDepartureTest,
	"Mattekar.Streaming.WorldStreamer.HeldDeparture",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldStreamerHeldDepartureTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("world"), World) || !TestNotNull(TEXT("query mesh"), Mesh)) { return false; }
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	Streamer->TeleportGate = NewObject<UAcTeleportGate>();
	const auto AddActor = [&]
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Component);
		Component->SetStaticMesh(Mesh);
		Actor->AddInstanceComponent(Component);
		Component->RegisterComponent();
		return Component;
	};
	UStaticMeshComponent* Open = AddActor();
	Streamer->RetireDepartedActor(*Open->GetOwner());
	TestFalse(TEXT("in play a departed actor goes at once"), Open->IsRegistered());
	Streamer->FlushRetirement();
	TestFalse(TEXT("a flush leaves nothing retiring"), Streamer->State().IsRetirementPending());

	Streamer->TeleportGate->bHolding = true;
	Streamer->State().bLastTouchPassComplete = true;
	const auto IsSettled = [&] { return Streamer->IsStreamRealizationSettled({}, true, {}, {}, {}, {}); };
	TestTrue(TEXT("nothing retiring is settled"), IsSettled());
	UStaticMeshComponent* Held = AddActor();
	Streamer->RetireDepartedActor(*Held->GetOwner());
	TestTrue(TEXT("behind the cover it waits for a slice"), Held->IsRegistered());
	TestFalse(TEXT("a waiting departure keeps the window unsettled"), IsSettled());
	AActor* Rig = World->SpawnActor<ASkeletalMeshActor>();
	Streamer->RetireDepartedActor(*Rig);
	TestTrue(TEXT("a rig frees its cache pin at once, so it goes at once"), Rig->IsHidden());
	Streamer->DrainRetirement(false);
	TestFalse(TEXT("a slice always advances"), Held->IsRegistered());

	for (int32 Index = 0; Index < 3; ++Index) { Streamer->RetireDepartedActor(*AddActor()->GetOwner()); }
	UStaticMeshComponent* Left = AddActor();
	Streamer->RetireDepartedActor(*Left->GetOwner());
	Streamer->TeleportGate->bHolding = false;
	FAcWorldStreamerTickState Tick;
	FStreamSpawnBudget Budget(1.0, false, 0, FPlatformTime::Seconds());
	Tick.SpawnBudget = &Budget;
	Tick.SpawnBudget->RecordAdvance(0);
	Streamer->RunDeferrableWork(Tick, false);
	TestFalse(TEXT("without the cover the rest goes in one frame, even while blocks are being built"), Left->IsRegistered());
	TestTrue(TEXT("no departure is left"), Streamer->State().DepartingActors.IsEmpty());
	Streamer->FlushRetirement();
	Streamer->RetireDepartedActor(*AddActor()->GetOwner());
	FStreamSpawnBudget Resting(1.0, false, 0, FPlatformTime::Seconds());
	Resting.Rest();
	Tick.SpawnBudget = &Resting;
	Streamer->RunDeferrableWork(Tick, false);
	TestTrue(TEXT("a rest after a crossing puts destruction off"), Streamer->State().IsRetirementPending());
	Streamer->RunDeferrableWork(Tick, true);
	TestFalse(TEXT("a rest taken to clear a place does not"), Streamer->State().IsRetirementPending());

	// The gate ticks after the streamer, so a hold that gives up waiting must clear the rest itself.
	UAcTeleportGate* Gate = Streamer->TeleportGate;
	Gate->Streamer = Streamer;
	Gate->bHolding = true;
	Gate->bPortalActive = true;
	UStaticMeshComponent* Exposed = AddActor();
	Streamer->RetireDepartedActor(*Exposed->GetOwner());
	// So must the ground far terrain left to its frame budget (#9512).
	UAcFarTerrainDomain* Ground = NewObject<UAcFarTerrainDomain>();
	Gate->FarTerrain = Ground;
	Ground->Streamer = Streamer;
	Ground->TeleportGate = Gate;
	Ground->Rig = World->SpawnActor<AActor>();
	Ground->bVisible = true;
	for (int32 Index = 0; Index < 8; ++Index)
	{
		UAcFarTerrainDomain::FPendingTile& Seam = Ground->PendingTiles.AddDefaulted_GetRef();
		Seam.Key = FIntPoint(Index, 0);
		Seam.bUrgentSeamUpdate = true;
	}
	Gate->HoldStartSeconds = FPlatformTime::Seconds();
	Gate->TickHoldRelease(World, {}, false);
	Gate->ClearDeparturesOnceVisible();
	Gate->FinishGroundOnceVisible(*World);
	TestEqual(TEXT("behind the cover the seam tiles keep to far terrain's own ticks"), Ground->PendingTiles.Num(), 8);
	TestTrue(TEXT("a running hold keeps its cover and its departures"), Gate->HidesWorld() && Exposed->IsRegistered());
	Gate->HoldStartSeconds = FPlatformTime::Seconds() - 1000.0;
	Gate->TickHoldRelease(World, {}, false);
	TestTrue(TEXT("a hold that times out opens onto the world while it still holds"), Gate->IsHolding() && !Gate->HidesWorld());
	Gate->ClearDeparturesOnceVisible();
	TestFalse(TEXT("with nothing of the place that was left in it"), Exposed->IsRegistered());
	Gate->FinishGroundOnceVisible(*World);
	TestTrue(TEXT("and no seam tile still to draw"), Ground->PendingTiles.IsEmpty());
	UStaticMeshComponent* Late = AddActor();
	Streamer->RetireDepartedActor(*Late->GetOwner());
	TestFalse(TEXT("what departs while the portal opens goes at once"), Late->IsRegistered());
	Streamer->FlushRetirement();
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTeleportHoldStartPredicateTest,
	"Mattekar.Streaming.TeleportGate.HoldStartPredicate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTeleportHoldStartPredicateTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("world"), World) || !TestNotNull(TEXT("query mesh"), Mesh)) { return false; }

	UAcBridgeSubsystem* FakeSubsystem = NewObject<UAcBridgeSubsystem>();
	UAcTeleportGate* Gate = NewObject<UAcTeleportGate>();
	Gate->Subsystem = FakeSubsystem;
	Gate->bSeqInit = true;
	Gate->LastTeleportSeq = 10;
	Gate->bHaveLastLandblock = true;
	Gate->LastLandblock = 0xA9B4; // Holtburg
	Gate->bWarpStateInit = true;
	Gate->bClientWarpValid = false;
	Gate->LastNativeWorldEntryEpoch = 1;

	struct FStubPresentationProvider final : IAcPresentationFrameProvider
	{
		TSharedPtr<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
			MakeShared<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe>();
		TSharedPtr<FWorldPresentationContextV1, ESPMode::ThreadSafe> WorldCtx =
			MakeShared<FWorldPresentationContextV1, ESPMode::ThreadSafe>();
		TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> GetPresentationFrame() const override { return Frame; }
		TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe> GetWorldPresentationContext() const override { return WorldCtx; }
	};
	FStubPresentationProvider Provider;
	const auto MakeCtx = [World, &Provider](bool bInWorld, uint32 PlayerLandblock, uint32 PlayerCellId)
	{
		Provider.Frame->bCoherent = true;
		Provider.Frame->bInWorld = bInWorld;
		Provider.Frame->bHavePlayerLandblock = PlayerLandblock != 0;
		Provider.Frame->PlayerLandblock = PlayerLandblock;
		Provider.Frame->PlayerCellId = PlayerCellId;
		FAcFrameContextV2 Ctx;
		Ctx.World = World;
		Ctx.bInWorld = bInWorld;
		Ctx.PresentationProvider.Provider = &Provider;
		return Ctx;
	};
	constexpr double Now = 100.0;

	// 1. Town to town (native active teleport): starts hold and covers world on Tick 0.
	{
		const FAcFrameContextV2 Ctx = MakeCtx(true, 0x7D64, 0x7D640019);
		FAcTeleportState T{};
		T.NativeEpoch = 1;
		T.bActive = true;
		T.TeleportSeq = 11;
		T.DestLandblock = 0x7D64;
		T.DestCellId = 0x7D640019;
		const FAcTeleportHoldStartEvaluation Eval = Gate->EvaluateHoldStart(Ctx, true, T, Now);
		TestTrue(TEXT("town-to-town starts covering hold"), Eval.bWillBeginHold && Eval.bWillCoverWorld && Eval.bNewActive);
	}

	// 2. Town to dungeon and back, and dungeon to dungeon: all start covering holds.
	{
		const FAcFrameContextV2 ToDungeon = MakeCtx(true, 0x0195, 0x01950100);
		FAcTeleportState T{};
		T.NativeEpoch = 1;
		T.bActive = true;
		T.TeleportSeq = 12;
		T.DestLandblock = 0x0195;
		T.DestCellId = 0x01950100;
		TestTrue(TEXT("town-to-dungeon covers on Tick 0"), Gate->EvaluateHoldStart(ToDungeon, true, T, Now).bWillCoverWorld);

		Gate->LastLandblock = 0x0195;
		const FAcFrameContextV2 DungeonToDungeon = MakeCtx(true, 0x0244, 0x02440103);
		T.TeleportSeq = 13;
		T.DestLandblock = 0x0244;
		T.DestCellId = 0x02440103;
		TestTrue(TEXT("dungeon-to-dungeon covers on Tick 0"), Gate->EvaluateHoldStart(DungeonToDungeon, true, T, Now).bWillCoverWorld);

		Gate->LastLandblock = 0x0244;
		const FAcFrameContextV2 BackToTown = MakeCtx(true, 0xA9B4, 0xA9B40019);
		T.TeleportSeq = 14;
		T.DestLandblock = 0xA9B4;
		T.DestCellId = 0xA9B40019;
		TestTrue(TEXT("dungeon-to-town covers on Tick 0"), Gate->EvaluateHoldStart(BackToTown, true, T, Now).bWillCoverWorld);
		Gate->LastLandblock = 0xA9B4;
	}

	// 3. Running across landblocks at speed (adjacent +/-1 in X, Y, or diagonal): never defers.
	for (const uint32 Adjacent : {0xAAB4u, 0xA8B4u, 0xA9B5u, 0xA9B3u, 0xAAB5u})
	{
		const FAcFrameContextV2 Ctx = MakeCtx(true, Adjacent, (Adjacent << 16) | 0x0019u);
		FAcTeleportState T{};
		T.NativeEpoch = 1;
		T.bActive = false;
		T.TeleportSeq = 10;
		const FAcTeleportHoldStartEvaluation Eval = Gate->EvaluateHoldStart(Ctx, true, T, Now);
		TestFalse(TEXT("running across adjacent landblock never starts hold"), Eval.bWillBeginHold || Eval.bWillCoverWorld || Eval.bJump);
		T.NativeEpoch = 0;
		const FAcTeleportHoldStartEvaluation RetailEval = Gate->EvaluateHoldStart(Ctx, true, T, Now);
		TestFalse(TEXT("retail adjacent landblock crossing never starts hold"), RetailEval.bWillBeginHold || RetailEval.bWillCoverWorld || RetailEval.bJump);
	}

	// 4. Short teleport inside the same area: no portal (not covered) and fast hold (no tunnel, not deferred).
	{
		const FAcFrameContextV2 SameBlock = MakeCtx(true, 0xA9B4, 0xA9B40025);
		FAcTeleportState NoPortal{};
		NoPortal.NativeEpoch = 1;
		NoPortal.bActive = false;
		NoPortal.TeleportSeq = 10;
		TestFalse(TEXT("short in-area move without portal does not defer"),
			Gate->EvaluateHoldStart(SameBlock, true, NoPortal, Now).bWillCoverWorld);

		Gate->bFastRequestPending = true;
		Gate->FastRequestSeconds = Now - 0.1;
		FAcTeleportState FastPortal{};
		FastPortal.NativeEpoch = 1;
		FastPortal.bActive = true;
		FastPortal.TeleportSeq = 11;
		FastPortal.DestLandblock = 0xA9B4;
		const FAcTeleportHoldStartEvaluation FastEval = Gate->EvaluateHoldStart(SameBlock, true, FastPortal, Now);
		TestTrue(TEXT("fast hold starts hold but does not defer Tick 0 cover"),
			FastEval.bWillBeginHold && FastEval.bWillBeFastHold && !FastEval.bWillCoverWorld);
		Gate->bFastRequestPending = false;
	}

	// 5. Lifestone after death (re-arming while revealing / exiting) and two portals quickly back-to-back.
	{
		Gate->bHolding = true;
		Gate->bRevealing = true;
		const FAcFrameContextV2 Lifestone = MakeCtx(true, 0x7D64, 0x7D640019);
		FAcTeleportState T{};
		T.NativeEpoch = 1;
		T.bActive = true;
		T.TeleportSeq = 15;
		TestTrue(TEXT("lifestone during reveal re-arms covering hold"),
			Gate->EvaluateHoldStart(Lifestone, true, T, Now).bWillCoverWorld);

		Gate->bRevealing = false;
		Gate->bInboundExitPlaying = true;
		T.NativeEpoch = 0;
		TestTrue(TEXT("retail rapid re-teleport during inbound exit re-arms covering hold"),
			Gate->EvaluateHoldStart(Lifestone, true, T, Now).bWillCoverWorld);

		Gate->bInboundExitPlaying = false;
		T.NativeEpoch = 1;
		T.TeleportSeq = 16;
		TestTrue(TEXT("native second portal while already holding starts covering hold"),
			Gate->EvaluateHoldStart(Lifestone, true, T, Now).bWillCoverWorld);
		Gate->bHolding = false;
	}

	// 6. Log off (world exit warp) and dropped connection / lapped read during Tick 0: must NOT defer.
	{
		const FAcFrameContextV2 Ctx = MakeCtx(true, 0xA9B4, 0xA9B40019);
		FAcTeleportState NativeLogoff{};
		NativeLogoff.NativeEpoch = 1;
		NativeLogoff.bNativeLogoffRequested = true;
		NativeLogoff.TeleportSeq = 10;
		const FAcTeleportHoldStartEvaluation LogoffEval = Gate->EvaluateHoldStart(Ctx, true, NativeLogoff, Now);
		TestTrue(TEXT("native logoff begins world-exit hold without covering world on Tick 0"),
			LogoffEval.bWillBeginHold && LogoffEval.bWorldExitWarp && !LogoffEval.bWillCoverWorld);

		FAcTeleportState RetailLogoff{};
		RetailLogoff.bClientWarpValid = true;
		RetailLogoff.TeleportSeq = 10;
		const FAcTeleportHoldStartEvaluation RetailLogoffEval = Gate->EvaluateHoldStart(Ctx, true, RetailLogoff, Now);
		TestTrue(TEXT("retail logoff warp does not defer Tick 0 cover"),
			RetailLogoffEval.bWillBeginHold && RetailLogoffEval.bWorldExitWarp && !RetailLogoffEval.bWillCoverWorld);

		FAcTeleportState Dropped{};
		const FAcTeleportHoldStartEvaluation DroppedEval = Gate->EvaluateHoldStart(Ctx, false, Dropped, Now);
		TestFalse(TEXT("dropped/lapped teleport read during Tick 0 does not defer"),
			DroppedEval.bWillBeginHold || DroppedEval.bWillCoverWorld);
	}

	// 7. Teleport back to the place just left while its old actors still drain: DepartingLandblocks flushes before respawn.
	{
		UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
		Streamer->TeleportGate = Gate;
		Gate->Streamer = Streamer;
		AActor* OldActor = World->SpawnActor<AActor>();
		UStaticMeshComponent* OldComp = NewObject<UStaticMeshComponent>(OldActor);
		OldActor->SetRootComponent(OldComp);
		OldComp->SetStaticMesh(Mesh);
		OldActor->AddInstanceComponent(OldComp);
		OldComp->RegisterComponent();

		Streamer->State().bTickStartingCoveringHold = true;
		Streamer->RetireDepartedActor(*OldActor, 0xA9B4);
		Streamer->State().bTickStartingCoveringHold = false;
		TestTrue(TEXT("Tick 0 starting cover queues departed actor and tracks its landblock"),
			OldComp->IsRegistered() && Streamer->State().DepartingLandblocks.Contains(0xA9B4));

		// Returning to 0xA9B4 sees DepartingLandblocks overlap and flushes waiting departures before respawn.
		if (Streamer->State().DepartingLandblocks.Contains(0xA9B4))
		{
			Streamer->RetireWaitingDepartures();
		}
		TestFalse(TEXT("rapid return unregisters old actor before respawn"), OldComp->IsRegistered());
		TestTrue(TEXT("rapid return clears DepartingLandblocks"), Streamer->State().DepartingLandblocks.IsEmpty());

		// Also verify ClearDeparturesOnceVisible flushes both Streamer and BiomeDressing if cover does not engage.
		AActor* LeftActor = World->SpawnActor<AActor>();
		UStaticMeshComponent* LeftComp = NewObject<UStaticMeshComponent>(LeftActor);
		LeftActor->SetRootComponent(LeftComp);
		LeftComp->SetStaticMesh(Mesh);
		LeftActor->AddInstanceComponent(LeftComp);
		LeftComp->RegisterComponent();
		Streamer->State().bTickStartingCoveringHold = true;
		Streamer->RetireDepartedActor(*LeftActor, 0x7D64);
		Streamer->State().bTickStartingCoveringHold = false;
		Gate->bHolding = false;
		Gate->ClearDeparturesOnceVisible();
		TestFalse(TEXT("ClearDeparturesOnceVisible flushes Tick 0 queued departures if cover did not engage"),
			LeftComp->IsRegistered());
		Streamer->FlushRetirement();
	}

	// 8. ObjectMirror Tick 0 deferred despawn: queues on Tick 0, keeps re-seen object on rapid return, flushes on ClearDeparturesOnceVisible.
	{
		UAcObjectMirror* Mirror = NewObject<UAcObjectMirror>();
		Mirror->TeleportGate = Gate;
		Gate->Mirror = Mirror;
		AActor* ActorA = World->SpawnActor<AActor>();
		AActor* ActorB = World->SpawnActor<AActor>();
		Mirror->Actors.Add(0x50000001u, ActorA);
		Mirror->Actors.Add(0x50000002u, ActorB);

		// Tick 0 starting cover defers both unseen objects instead of destroying them synchronously.
		const TSet<uint32> EmptySeen;
		Mirror->DespawnUnseenMirroredActors(EmptySeen, nullptr, 1, /*bCovered=*/true, /*bStartingCoveringHold=*/true, 1.0);
		TestEqual(TEXT("Tick 0 defers unseen mirrored actors"), Mirror->Actors.Num(), 2);
		TestEqual(TEXT("Tick 0 records deferred despawn ids"), Mirror->DeferredDespawnObjectIds.Num(), 2);

		// Rapid return: ActorA is seen again -> kept alive; ActorB remains unseen and is deferred/flushed cleanly.
		const TSet<uint32> SeenA{0x50000001u};
		Mirror->DespawnUnseenMirroredActors(SeenA, nullptr, 2, /*bCovered=*/true, /*bStartingCoveringHold=*/true, 1.0);
		TestTrue(TEXT("re-seen actor stays live on rapid return"), Mirror->Actors.Contains(0x50000001u));
		TestEqual(TEXT("only still-unseen actor remains deferred"), Mirror->DeferredDespawnObjectIds.Num(), 1);

		// If cover does not engage, ClearDeparturesOnceVisible flushes the remaining deferred despawn before rendering.
		Gate->bHolding = false;
		Gate->ClearDeparturesOnceVisible();
		TestTrue(TEXT("re-seen actor still present after flush"), Mirror->Actors.Contains(0x50000001u));
		TestFalse(TEXT("unseen actor retired by ClearDeparturesOnceVisible"), Mirror->Actors.Contains(0x50000002u));
		TestTrue(TEXT("deferred despawn queue is empty after flush"), Mirror->DeferredDespawnObjectIds.IsEmpty());
		Mirror->DespawnUnseenMirroredActors(EmptySeen, nullptr, 3, /*bCovered=*/false, /*bStartingCoveringHold=*/false, 1.0);
		Gate->Mirror = nullptr;
	}

	// 9. FarTerrain Tick 0 deferred eviction: stays queued on Tick 0, drains on covered ticks, flushes on FinishGroundOnceVisible.
	{
		UAcFarTerrainDomain* Far = NewObject<UAcFarTerrainDomain>();
		Far->TeleportGate = Gate;
		Gate->FarTerrain = Far;
		Far->Rig = World->SpawnActor<AActor>();
		const auto MakeTile = [&](const FIntPoint& Key)
		{
			UAcUploadedMeshComponent* Comp = NewObject<UAcUploadedMeshComponent>(Far->Rig);
			Far->Rig->AddInstanceComponent(Comp);
			Comp->RegisterComponent();
			Far->TileMeshes.Add(Key, Comp);
			Far->PendingEvictions.Add(Key);
			return Comp;
		};
		UAcUploadedMeshComponent* TileA = MakeTile(FIntPoint(1, 1));
		UAcUploadedMeshComponent* TileB = MakeTile(FIntPoint(2, 2));

		// Tick 0 starting cover leaves queued evictions untouched.
		Far->DrainPendingEvictions(/*bCovered=*/true, /*bStartingCoveringHold=*/true, 1.0);
		TestEqual(TEXT("Tick 0 defers far-terrain tile evictions"), Far->TileMeshes.Num(), 2);
		TestTrue(TEXT("queued far tiles remain registered on Tick 0"), TileA->IsRegistered() && TileB->IsRegistered());

		// Rapid return while Rebuild is deferred: FinishSeamTiles runs Rebuild first so wanted tiles are NOT evicted.
		UAcWorldStreamer* FarStreamer = NewObject<UAcWorldStreamer>();
		Far->Streamer = FarStreamer;
		// Tile (1, 1) covers landblocks [8..15, 8..15]; placing player at (12, 12) with far radius 6 keeps (1, 1) wanted and evicts (2, 2) if outside or keeps both.
		// Place player at (12, 12) with WindowRadius=1, FarRadius=3 -> Wanted is [9..15, 9..15], which is wholly inside tile (1, 1); tile (2, 2) ([16..23, 16..23]) is outside.
		Far->bRebuildDeferred = true;
		Far->DeferredPlayerX = 12;
		Far->DeferredPlayerY = 12;
		Far->DeferredWindowRadius = 1;
		Far->DeferredFarRadius = 3;
		Gate->bHolding = false;
		Gate->FinishGroundOnceVisible(*World);
		TestTrue(TEXT("rapid return FinishSeamTiles preserves re-wanted tile (1,1)"), Far->TileMeshes.Contains(FIntPoint(1, 1)) && TileA->IsRegistered());
		TestFalse(TEXT("rapid return FinishSeamTiles still evicts unwanted tile (2,2)"), Far->TileMeshes.Contains(FIntPoint(2, 2)));
		TestTrue(TEXT("PendingEvictions is empty after FinishGroundOnceVisible"), Far->PendingEvictions.IsEmpty());
		TestFalse(TEXT("bRebuildDeferred is cleared after FinishGroundOnceVisible"), Far->bRebuildDeferred);
		Gate->FarTerrain = nullptr;
	}

	// 10. ObjectMirror Tick 0 SpawnMirroredActor deferral suppresses new spawns (including player) while holding PendingLandblocks.
	{
		UAcObjectMirror* Mirror = NewObject<UAcObjectMirror>();
		FAcFrameContextV2 Ctx = MakeCtx(true, 0x7D64, 0x7D64000D);
		Ctx.PlayerGuid = 0x50000010u;
		TSet<uint32> Seen, GiveTargets, LooseObjects, PendingLandblocks, RecoloredObjects;
		TMap<uint32, TArray<uint32>> PartSwaps;
		TMap<uint32, FAcSwappedItemLook> SwappedLooks;
		int32 MirrorSpawns = 0;
		double MsTouch = 0.0, MsMesh = 0.0, MsMove = 0.0, MsCollision = 0.0;
		UAcObjectMirror::FObjectTickPass Pass{
			.Ctx = Ctx,
			.Presentation = *Provider.Frame,
			.bDeferNewSpawns = true,
			.Seen = Seen,
			.GiveTargets = GiveTargets,
			.LooseObjects = LooseObjects,
			.PendingLandblocks = PendingLandblocks,
			.RecoloredObjects = RecoloredObjects,
			.PartSwaps = PartSwaps,
			.SwappedLooks = SwappedLooks,
			.MirrorSpawns = MirrorSpawns,
			.MsTouch = MsTouch,
			.MsMesh = MsMesh,
			.MsMove = MsMove,
			.MsCollision = MsCollision,
		};
		AcObject DestObj{};
		DestObj.object_id = Ctx.PlayerGuid;
		DestObj.cell_id = 0x7D64000Du;
		AActor* Spawned = nullptr;
		bool bMeshPending = false;
		TestFalse(TEXT("Tick 0 bDeferNewSpawns suppresses new destination actor spawns"),
			Mirror->SpawnMirroredActor(DestObj, 1, FTransform::Identity, false, Pass, Spawned, bMeshPending));
		TestNull(TEXT("no actor spawned when bDeferNewSpawns is set"), Spawned);
		TestEqual(TEXT("MirrorSpawns stays 0"), MirrorSpawns, 0);
		TestTrue(TEXT("deferred spawn records destination landblock in PendingLandblocks"), PendingLandblocks.Contains(0x7D64u));
	}

	// 11. Frame-stable Tick teleport cache returns identical evaluation within one frame and clears on invalidation.
	{
		const FAcFrameContextV2 Ctx = MakeCtx(true, 0x7D64, 0x7D64000D);
		FAcTeleportState ActiveTeleport{};
		ActiveTeleport.NativeEpoch = 1;
		ActiveTeleport.bActive = true;
		ActiveTeleport.TeleportSeq = 99;
		ActiveTeleport.DestLandblock = 0x7D64;
		ActiveTeleport.DestCellId = 0x7D64000D;
		const FAcTeleportHoldStartEvaluation SeededEval = Gate->EvaluateHoldStart(Ctx, true, ActiveTeleport, Now);
		TestTrue(TEXT("seeded active teleport evaluates as covering hold"), SeededEval.bWillCoverWorld);
		Gate->SeedTickTeleportCacheForTest(World, true, ActiveTeleport, Now, SeededEval);
		// Pre-gate queries on the same GFrameCounter must reuse the cached positive evaluation even without re-reading.
		const FAcTeleportHoldStartEvaluation Cached = Gate->EvaluateHoldStart(Ctx);
		TestTrue(TEXT("cached tick evaluation returns positive covering hold within same frame"), Cached.bWillCoverWorld);
		// Invalidating the cache clears the frame-scoped snapshot so the next query re-evaluates fresh (null reader -> false).
		Gate->InvalidateTickTeleportCache();
		const FAcTeleportHoldStartEvaluation Fresh = Gate->EvaluateHoldStart(Ctx);
		TestFalse(TEXT("invalidating tick teleport cache forces fresh evaluation"), Fresh.bWillCoverWorld);
	}

	World->DestroyWorld(false);
	return true;
}
#endif
