#if WITH_DEV_AUTOMATION_TESTS
#include "AcWorldStreamer.h"
#include "AcBridgeReaderTypes.h"
#include "AcFarTerrainDomain.h"
#include "AcTeleportGate.h"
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
#endif
