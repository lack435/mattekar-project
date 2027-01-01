#include "AcPrefabLightService.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "AcCastleFortifications.h"
#include "AcCragstoneStructures.h"
#include "AcPresentationFrame.h"
#include "AcTownDecorationAssets.h"
#include "AcTownDecorationLoadTestHelpers.h"
#include "AcWorldStreamerTypes.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPrefabLightContainedStaticsTest,
	"Mattekar.Lighting.PrefabLightSlots.ContainedStatics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPrefabLightContainedStaticsTest::RunTest(const FString&)
{
	constexpr uint32 Lamp = 0x020001BD;
	// The tavern's upper east room: a slot room of the shipped table.
	constexpr uint32 FullCellId = 0xA9B40162;
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Shell = World->SpawnActor<AActor>();
	UStaticMeshComponent* ShellMesh = NewObject<UStaticMeshComponent>(Shell);
	Shell->SetRootComponent(ShellMesh);
	ShellMesh->RegisterComponent();

	UAcAssetLibrary* Assets = NewObject<UAcAssetLibrary>();
	Assets->SetupLightDefs.Add(Lamp, {FAcLight{}});
	UAcPrefabLightService* Service = NewObject<UAcPrefabLightService>();
	Service->Initialize(Assets, nullptr);

	FAcEnvCell Cell;
	Cell.ShapeKey = 0x034E0007;
	Cell.AcPos = FVector(100.0, 50.0, 10.0);
	Cell.bSeenOutsideKnown = true;
	Cell.bSeenOutside = true;
	FAcScenePlacement Hanging;
	Hanging.PlacementId = 0x40000002;
	Hanging.ModelId = Lamp;
	Hanging.AcPos = FVector(101.0, 50.5, 12.5);

	FAcPrefabLightRoomView Room;
	Service->OnEnvCellRealized(FullCellId, Cell, {}, Shell, 0.0);
	if (!TestTrue(TEXT("The cell belongs to a slot room"), Service->GetRoomView(FullCellId, Room)))
	{
		World->DestroyWorld(false);
		return false;
	}
	TestEqual(TEXT("A bare room has no light of its own"), Room.Lights.Num(), 0);

	// Retail lists this lamp among the landblock statics; it stands in the cell (#3088).
	Service->OnEnvCellRealized(FullCellId, Cell, {Hanging}, Shell, 1.0);
	Service->GetRoomView(FullCellId, Room);
	const TArray<FVector> Contained = Room.Lights;
	TestEqual(TEXT("A landblock lamp standing in the room lights it"), Contained.Num(), 1);

	FAcEnvCell Furnished = Cell;
	Furnished.Statics.Add(Hanging);
	Service->OnEnvCellRealized(FullCellId, Furnished, {}, Shell, 2.0);
	Service->GetRoomView(FullCellId, Room);
	TestTrue(TEXT("It counts where the same lamp among the cell's statics would"),
		Room.Lights.Num() == 1 && Contained.Num() == 1 && Room.Lights[0].Equals(Contained[0], 0.01));

	// The unlit hanging lantern has no light of its own; it burns as this lamp (EffectsSetup, #4283), so it lights
	// the room and the slot table places no wall lantern beside it.
	FAcScenePlacement Unlit = Hanging;
	Unlit.ModelId = 0x0200010C;
	Service->OnEnvCellRealized(FullCellId, Cell, {Unlit}, Shell, 2.5);
	Service->GetRoomView(FullCellId, Room);
	TestEqual(TEXT("An unlit twin lit as its lamp lights the room"), Room.Lights.Num(), 1);

	// The retired marker in the Glenden elbow emits no light. Other placements of this
	// same setup still count. Use the slot room above to inspect the service's gathered lights.
	constexpr uint32 Elbow = 0x01E303C0;
	Hanging.ModelId = 0x020001CA;
	Hanging.PlacementId = 0xC00001EB;
	Assets->SetupLightDefs.Add(Hanging.ModelId, {FAcLight{}});
	Service->OnEnvCellRealized(Elbow, Cell, {Hanging}, Shell, 3.0);
	Service->GetRoomView(Elbow, Room);
	TestEqual(TEXT("The retired marker leaves the room dark"), Room.Lights.Num(), 0);
	++Hanging.PlacementId;
	Service->OnEnvCellRealized(Elbow, Cell, {Hanging}, Shell, 4.0);
	Service->GetRoomView(Elbow, Room);
	TestEqual(TEXT("An active marker of the same model counts"), Room.Lights.Num(), 1);

	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPrefabLightKitTorchesTest,
	"Mattekar.Lighting.PrefabLightSlots.KitTorches",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPrefabLightKitTorchesTest::RunTest(const FString&)
{
	// A kit's own wall torches are lights the room already has (#3640): the castle tower's on its
	// support beams, Cragstone's on its cell.
	constexpr uint32 CastleBeam = 0x01002D1C;
	constexpr uint32 CragstoneRoom = 0x03E10000;
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Shell = World->SpawnActor<AActor>();
	UStaticMeshComponent* ShellMesh = NewObject<UStaticMeshComponent>(Shell);
	Shell->SetRootComponent(ShellMesh);
	ShellMesh->RegisterComponent();
	UAcPrefabLightService* Service = NewObject<UAcPrefabLightService>();
	Service->Initialize(NewObject<UAcAssetLibrary>(), nullptr);
	// A kit shows its torches, and the service counts them, only with its content prepared.
	TArray<FSoftObjectPath> Paths = AcCastleFortifications::AssetPaths(AcCastleFortifications::RequiredSet(CastleBeam).GetValue());
	Paths.Append(AcCragstoneStructures::AssetPaths(AcCragstoneStructures::FamilyFor(CragstoneRoom)));
	const TSharedPtr<FStreamableHandle> Prepared = LoadTownDecorationForTest(*this, Paths, TEXT("Kit content"));
	if (!Prepared)
	{
		World->DestroyWorld(false);
		return false;
	}
	TestTrue(TEXT("A castle wall shows no torch"), AcCastleFortifications::ShownTorchMounts(0x01002CDE).IsEmpty());

	FAcEnvCell Cell;
	Cell.ShapeKey = 0x034E0007;  // a slot room of the shipped table (the tavern's upper east room)
	Cell.AcPos = FVector(100.0, 50.0, 10.0);
	Cell.bSeenOutsideKnown = true;
	Cell.bSeenOutside = true;
	FAcScenePlacement Beam;
	Beam.PlacementId = 0x40000003;
	Beam.ModelId = CastleBeam;
	Beam.AcPos = FVector(101.0, 50.5, 14.0);
	Beam.AcRot = FQuat(FVector::UpVector, UE_HALF_PI);
	Cell.Statics.Add(Beam);
	FAcPrefabLightRoomView Room;
	Service->OnEnvCellRealized(0xA9B40162, Cell, {}, Shell, 0.0);
	if (TestTrue(TEXT("The cell belongs to a slot room"), Service->GetRoomView(0xA9B40162, Room)) &&
		TestEqual(TEXT("Each torch on the beam lights the room"), Room.Lights.Num(), 2))
	{
		const TArray<FTransform> Mounts = AcCastleFortifications::TorchMounts(CastleBeam);
		const double Apart = FVector::Dist(Mounts[0].TransformPosition(AcWallTorchFlameOffset),
			Mounts[1].TransformPosition(AcWallTorchFlameOffset));
		TestTrue(TEXT("At their flames, carried with the beam"), FMath::IsNearlyEqual(FVector::Dist(Room.Lights[0], Room.Lights[1]), Apart, 0.01));
	}

	FAcEnvCell Cragstone;
	Cragstone.ShapeKey = CragstoneRoom;
	Cragstone.AcPos = FVector(60.0, 70.0, 20.0);
	Cragstone.bSeenOutsideKnown = true;
	Cragstone.bSeenOutside = true;
	Service->OnEnvCellRealized(0x12340100, Cragstone, {}, Shell, 0.0);
	if (TestTrue(TEXT("The Cragstone room is a slot room"), Service->GetRoomView(0x12340100, Room)) &&
		TestEqual(TEXT("Its own torch lights it"), Room.Lights.Num(), 1))
	{
		TestTrue(TEXT("At the flame, in the cell's frame"), Room.Lights[0].Equals(
			AcCragstoneStructures::TorchMounts(CragstoneRoom)[0].TransformPosition(AcWallTorchFlameOffset), 0.01));
	}

	IConsoleVariable* const TrialVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.SanctuaryTrial"));
	if (!TestNotNull(TEXT("Sanctuary trial"), TrialVar)) { World->DestroyWorld(false); return false; }
	const int32 PreviousTrial = TrialVar->GetInt();
	ON_SCOPE_EXIT { TrialVar->Set(PreviousTrial); };
	TrialVar->Set(0);
	FAcEnvCell Passage = Cragstone;
	Passage.ShapeKey = 0x03E20000;
	Service->OnEnvCellRealized(0x1D130100, Passage, {}, Shell, 0.0);
	Passage.ShapeKey = 0x03E20001;
	Service->OnEnvCellRealized(0x1D130101, Passage, {}, Shell, 0.0);
	if (TestTrue(TEXT("Shared passage is a slot room"), Service->GetRoomView(0x1D130101, Room)))
	{
		TestTrue(TEXT("Off pools both passage cells for the original wall light"), Room.Cells.Contains(0x1D130100));
	}
	// Hilltop basements (0x03F40000) report their four AcHilltopTorchesComponent mounts so the
	// generated corner torch in family-03F4/room-0000 stands down rather than doubling up.
	const TSharedPtr<FStreamableHandle> HilltopPrepared = LoadTownDecorationForTest(*this,
		AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Hilltop), TEXT("Hilltop kit content"));
	if (HilltopPrepared)
	{
		FAcEnvCell Hilltop;
		Hilltop.ShapeKey = 0x03F40000;
		Hilltop.AcPos = FVector(60.0, 70.0, 20.0);
		Hilltop.bSeenOutsideKnown = true;
		Hilltop.bSeenOutside = true;
		Service->OnEnvCellRealized(0x1A520100, Hilltop, {}, Shell, 0.0);
		if (TestTrue(TEXT("Off retains the hilltop slot room"), Service->GetRoomView(0x1A520100, Room)))
		{
			TestTrue(TEXT("Off does not suppress the fallback with trial mounts"), Room.Lights.IsEmpty());
		}
		TrialVar->Set(1);
		Service->OnTableChanged(0.1);
		if (TestTrue(TEXT("Trial fits the passage separately"), Service->GetRoomView(0x1D130101, Room)))
		{
			TestEqual(TEXT("Only the trial splits its wall bays"), Room.Cells.Num(), 1);
		}
		Service->OnEnvCellRealized(0x482E013B, Hilltop, {}, Shell, 0.0);
		if (TestTrue(TEXT("Hilltop basement is a slot room"), Service->GetRoomView(0x482E013B, Room)))
		{
			TestEqual(TEXT("All four authored hilltop wall torches count as room lights"), Room.Lights.Num(), 4);
		}
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}


// The tavern's upper east room (shape 0x034E0007): a slot room of the shipped table, minimum 1, whose
// one slot is its lantern.
static constexpr uint32 AcUpperEastCell = 0xA9B40162;
static constexpr uint32 AcServerLamp = 0x020001BD;

/** A service tracking the upper east room on Shell, its lamps' setups lit. */
static UAcPrefabLightService* AcMakeUpperEastService(AActor& Shell, TConstArrayView<uint32> LitSetups)
{
	UStaticMeshComponent* ShellMesh = NewObject<UStaticMeshComponent>(&Shell);
	Shell.SetRootComponent(ShellMesh);
	ShellMesh->RegisterComponent();
	UAcAssetLibrary* Assets = NewObject<UAcAssetLibrary>();
	for (const uint32 Setup : LitSetups) { Assets->SetupLightDefs.Add(Setup, {FAcLight{}}); }
	UAcPrefabLightService* Service = NewObject<UAcPrefabLightService>();
	Service->Initialize(Assets, nullptr);
	FAcEnvCell Cell;
	Cell.ShapeKey = 0x034E0007;
	Cell.AcPos = FVector(100.0, 50.0, 10.0);
	Cell.bSeenOutsideKnown = true;
	Cell.bSeenOutside = true;
	Service->OnEnvCellRealized(AcUpperEastCell, Cell, {}, &Shell, 0.0);
	return Service;
}

/** Publish one object in the upper east room. */
static void AcAddRoomObject(FAcCoherentPresentationFrameV1& Presentation, uint32 ObjectId, uint32 SetupId, uint32 Flags,
	const AcVec3& Origin)
{
	FAcAnimatedObjectPresentationFrameV1 Entry;
	Entry.Object.object_id = ObjectId;
	Entry.Object.setup_id = SetupId;
	Entry.Object.flags = Flags;
	Entry.Object.cell_id = AcUpperEastCell;
	Entry.Object.origin = Origin;
	Entry.Object.rotation.w = 1.0f;
	Entry.Object.scale = 1.0f;
	Presentation.ObjectIndexById.Add(ObjectId, Presentation.Objects.Add(Entry));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPrefabLightServerLightsTest,
	"Mattekar.Lighting.PrefabLightSlots.ServerLights",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPrefabLightServerLightsTest::RunTest(const FString&)
{
	// Only a lamp standing in the room counts as one of its lights. A lit weapon the player wields
	// reports the player's cell, and can read settled while the player stands still (#4181).
	constexpr uint32 Lance = 0x02000A74;
	constexpr uint32 PlayerId = 0x50000001;
	constexpr uint32 LanceId = 0x80000001;
	constexpr uint32 FloorLampId = 0x80000002;
	constexpr uint32 FixtureId = 0x80000003;
	constexpr uint32 MountedLampId = 0x80000004;
	constexpr uint32 FallingLampId = 0x80000005;
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	UAcPrefabLightService* Service = AcMakeUpperEastService(*World->SpawnActor<AActor>(), {Lance, AcServerLamp});

	FAcCoherentPresentationFrameV1 Presentation;
	Presentation.bAttachmentsComplete = true;
	AcAddRoomObject(Presentation, PlayerId, 0x02000001, AC_OBJ_IS_PLAYER | AC_OBJ_IS_CREATURE, {101.0f, 50.5f, 10.0f});
	AcAddRoomObject(Presentation, LanceId, Lance, AC_OBJ_IS_ITEM | AC_OBJ_LIGHTS_ACTIVE | AC_OBJ_STATIC_PLACEMENT,
		{101.0f, 50.5f, 11.0f});
	Presentation.Attachments.Add({LanceId, PlayerId, 15, 0, FTransform::Identity});
	// Not yet settled: still falling, or a mover.
	AcAddRoomObject(Presentation, FallingLampId, AcServerLamp, AC_OBJ_IS_ITEM | AC_OBJ_LIGHTS_ACTIVE, {101.5f, 51.0f, 10.5f});

	FAcPrefabLightRoomView Room;
	Service->Tick(Presentation, 0.0);
	if (!TestTrue(TEXT("The cell belongs to a slot room"), Service->GetRoomView(AcUpperEastCell, Room)))
	{
		World->DestroyWorld(false);
		return false;
	}
	TestEqual(TEXT("Neither a wielded lit weapon nor an unsettled lamp lights the room"), Room.Lights.Num(), 0);

	// A lamp set down on the floor, and one riding a placed fixture, stand in the room.
	constexpr uint32 Settled = AC_OBJ_LIGHTS_ACTIVE | AC_OBJ_STATIC_PLACEMENT;
	AcAddRoomObject(Presentation, FloorLampId, AcServerLamp, AC_OBJ_IS_ITEM | Settled, {102.0f, 51.0f, 10.0f});
	AcAddRoomObject(Presentation, FixtureId, 0x02000002, AC_OBJ_SOLID | AC_OBJ_STATIC_PLACEMENT, {100.5f, 50.2f, 12.0f});
	AcAddRoomObject(Presentation, MountedLampId, AcServerLamp, Settled, {100.5f, 50.2f, 12.5f});
	Presentation.Attachments.Add({MountedLampId, FixtureId, 0, 0, FTransform::Identity});
	Service->Tick(Presentation, 0.5);
	Service->GetRoomView(AcUpperEastCell, Room);
	TestEqual(TEXT("Lamps standing in the room light it, the carried weapon and the falling lamp still not"),
		Room.Lights.Num(), 2);

	// An incomplete attachment set (#4184) can miss the lance's pair: it is still carried.
	FAcCoherentPresentationFrameV1 Incomplete = Presentation;
	Incomplete.Attachments.RemoveAll([](const FAcObjectAttachmentV1& Attachment) { return Attachment.ObjectId == LanceId; });
	Incomplete.bAttachmentsComplete = false;
	Service->Tick(Incomplete, 1.0);
	Service->GetRoomView(AcUpperEastCell, Room);
	TestEqual(TEXT("A carried weapon missing from an incomplete set is still carried"), Room.Lights.Num(), 2);
	// A complete set without it: the lance was set down, and stands in the room.
	FAcCoherentPresentationFrameV1 SetDown = Incomplete;
	SetDown.bAttachmentsComplete = true;
	Service->Tick(SetDown, 1.5);
	Service->GetRoomView(AcUpperEastCell, Room);
	TestEqual(TEXT("A complete set without it means the lance stands in the room"), Room.Lights.Num(), 3);

	World->DestroyWorld(false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPrefabLightSettledRoomTest,
	"Mattekar.Lighting.PrefabLightSlots.SettledRoomKeepsItsLights",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPrefabLightSettledRoomTest::RunTest(const FString&)
{
	// A lamp the server places while the room is loading takes over its slot's role; once the room has
	// settled, a lamp that turns up never takes a lit fixture away (#4181's chandelier).
	constexpr uint32 LampId = 0x80000010;
	constexpr uint32 Settled = AC_OBJ_LIGHTS_ACTIVE | AC_OBJ_STATIC_PLACEMENT;
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	UAcPrefabLightService* Service = AcMakeUpperEastService(*World->SpawnActor<AActor>(), {AcServerLamp});
	FAcCoherentPresentationFrameV1 Empty;
	FAcCoherentPresentationFrameV1 WithLamp;
	AcAddRoomObject(WithLamp, LampId, AcServerLamp, Settled, {102.0f, 51.0f, 10.0f});
	FAcPrefabLightRoomView Room;
	auto LanternState = [&]()
	{
		Service->GetRoomView(AcUpperEastCell, Room);
		return Room.Resolution.States.Num() == 1 ? AcPrefabLightSlots::StateName(Room.Resolution.States[0]) : TEXT("none");
	};

	Service->Tick(Empty, 1.0);
	TestEqual(TEXT("A bare room lights its lantern"), FString(LanternState()), FString(TEXT("lit")));
	Service->Tick(WithLamp, 2.0);
	Service->Tick(WithLamp, 3.0);
	TestEqual(TEXT("A lamp placed while the room loads takes the lantern's role"), FString(LanternState()),
		FString(TEXT("not_needed")));
	Service->Tick(Empty, 4.0);
	Service->Tick(Empty, 5.0);
	TestEqual(TEXT("A lost lamp lets the lantern light"), FString(LanternState()), FString(TEXT("lit")));

	Service->Tick(WithLamp, 10.0);
	Service->Tick(WithLamp, 11.0);
	TestEqual(TEXT("In a settled room the lantern stays lit"), FString(LanternState()), FString(TEXT("lit")));
	TestEqual(TEXT("beside the lamp"), Room.Resolution.LightCount, 2);

	// A room lit before all its cells arrived (the incomplete timeout) is still loading when one does:
	// the new cell's lamp takes over a slot's role however long the room has been lit. The tavern's
	// east room: minimum 2, its corridor torch first, then its room torch.
	AActor* EastShell = World->SpawnActor<AActor>();
	UStaticMeshComponent* EastMesh = NewObject<UStaticMeshComponent>(EastShell);
	EastShell->SetRootComponent(EastMesh);
	EastMesh->RegisterComponent();
	FAcEnvCell Corridor;
	Corridor.ShapeKey = 0x034E0000;
	Corridor.AcPos = FVector(140.0, 50.0, 10.0);
	Corridor.bSeenOutsideKnown = true;
	Corridor.bSeenOutside = true;
	FAcEnvCell Chamber = Corridor;
	Chamber.ShapeKey = 0x034E0001;
	FAcScenePlacement Lamp;
	Lamp.PlacementId = 0x40000005;
	Lamp.ModelId = AcServerLamp;
	Lamp.AcPos = FVector(141.0, 50.5, 12.5);
	Chamber.Statics.Add(Lamp);
	constexpr uint32 CorridorCell = 0xA9B40170;
	constexpr uint32 ChamberCell = 0xA9B40171;
	auto EastStates = [&]()
	{
		Service->GetRoomView(CorridorCell, Room);
		FString Text;
		for (const EAcLightSlotState State : Room.Resolution.States) { Text += AcPrefabLightSlots::StateName(State); Text += TEXT(","); }
		return Text;
	};
	Service->OnEnvCellRealized(CorridorCell, Corridor, {}, EastShell, 20.0);
	Service->Tick(Empty, 21.0);
	TestEqual(TEXT("The part-built room lights both torches"), EastStates(), FString(TEXT("lit,lit,")));
	Service->OnEnvCellRealized(ChamberCell, Chamber, {}, EastShell, 30.0);
	Service->Tick(Empty, 31.0);
	TestEqual(TEXT("Its late cell's lamp takes the room torch's role"), EastStates(), FString(TEXT("lit,not_needed,")));

	World->DestroyWorld(false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPrefabLightShrineKeyTest,
	"Mattekar.Lighting.PrefabLightSlots.ShrineKeyLightsRoomBelow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPrefabLightShrineKeyTest::RunTest(const FString&)
{
	// A shrine crown's key hangs in a cell of its own, above the room it lights (#3281): it counts for a room whose
	// cells lie under it, wherever the building stands, and not for one beside it.
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Shell = World->SpawnActor<AActor>();
	UAcPrefabLightService* Service = AcMakeUpperEastService(*Shell, {});
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMeshComponent* ShellMesh = Cast<UStaticMeshComponent>(Shell->GetRootComponent());
	if (!TestNotNull(TEXT("Cube mesh"), Cube) || !TestNotNull(TEXT("Shell mesh"), ShellMesh))
	{
		World->DestroyWorld(false);
		return false;
	}
	// The room's shell spans 100 cm around the origin.
	ShellMesh->SetStaticMesh(Cube);
	ShellMesh->UpdateBounds();
	auto MakeKey = [World](const FVector& Location)
	{
		AActor* Crown = World->SpawnActor<AActor>();
		UPointLightComponent* Light = NewObject<UPointLightComponent>(Crown);
		Crown->SetRootComponent(Light);
		Light->RegisterComponent();
		Light->SetWorldLocation(Location);
		return Light;
	};
	FAcCoherentPresentationFrameV1 Empty;
	FAcPrefabLightRoomView Room;
	Service->Tick(Empty, 1.0);
	Service->GetRoomView(AcUpperEastCell, Room);
	TestEqual(TEXT("A bare room has no light"), Room.Lights.Num(), 0);

	UPointLightComponent* Beside = MakeKey(FVector(500.0, 0.0, 400.0));
	Service->SetSanctuarySpireKey(*Beside, true, 2.0);
	Service->GetRoomView(AcUpperEastCell, Room);
	TestEqual(TEXT("A key beside the room does not light it"), Room.Lights.Num(), 0);

	// A taller building's crown hangs out of its key's reach of the floor (#3281's dome).
	UPointLightComponent* High = MakeKey(FVector(0.0, 0.0, 400.0));
	High->SetAttenuationRadius(300.0f);
	Service->SetSanctuarySpireKey(*High, true, 2.0);
	Service->GetRoomView(AcUpperEastCell, Room);
	TestEqual(TEXT("A key that does not reach the floor does not light it"), Room.Lights.Num(), 0);
	Service->SetSanctuarySpireKey(*High, false, 2.0);

	UPointLightComponent* Above = MakeKey(FVector(10.0, -20.0, 400.0));
	Service->SetSanctuarySpireKey(*Above, true, 2.0);
	Service->Tick(Empty, 3.0);
	Service->GetRoomView(AcUpperEastCell, Room);
	TestEqual(TEXT("The key above the room lights it"), Room.Lights.Num(), 1);
	TestTrue(TEXT("Its lantern stands down for the key"), Room.Resolution.States.Num() == 1 &&
		Room.Resolution.States[0] != EAcLightSlotState::Lit);

	Service->SetSanctuarySpireKey(*Above, false, 4.0);
	Service->GetRoomView(AcUpperEastCell, Room);
	TestEqual(TEXT("A key that stops presenting no longer counts"), Room.Lights.Num(), 0);

	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
