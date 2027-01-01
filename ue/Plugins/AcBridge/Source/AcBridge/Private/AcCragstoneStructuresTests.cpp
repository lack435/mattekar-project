#include "AcCragstoneStructures.h"
#include "AcTownDecorationAssets.h"
#include "AcTownDecorationLoadTestHelpers.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcHilltopTorchLayout.h"
#include "AcHilltopTorchesComponent.h"
#include "AcGlowCardLightComponent.h"
#include "AcWorldPortalComponent.h"
#include "AcRuntimeSkeletalMesh.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Animation/SkeletalMeshActor.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "AcSavedMeshSlotTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCragstoneAnimatedSurfaceTest, "Mattekar.Cragstone.AnimatedSurfaceIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCragstoneAnimatedSurfaceTest::RunTest(const FString& Parameters)
{
	FAcRuntimeSkeletalMeshData Data;
	FAcRuntimeSkeletalBone Root;
	Root.Name = TEXT("Root");
	Data.Bones.Add(Root);
	for (const FVector3f& Position : {FVector3f(0, 0, 0), FVector3f(100, 0, 0), FVector3f(0, 100, 0)})
	{
		FAcRuntimeSkinnedVertex Vertex;
		Vertex.Position = Position;
		Data.Vertices.Add(Vertex);
	}
	Data.Indices = {0, 1, 2, 0, 2, 1};
	FAcRuntimeSkeletalMeshSection Wood;
	Wood.SurfaceId = 0x080007DA;
	Wood.IndexCount = 3;
	Data.Sections.Add(Wood);
	FAcRuntimeSkeletalMeshSection Stone;
	Stone.SurfaceId = 0x080007DF;
	Stone.FirstIndex = 3;
	Stone.IndexCount = 3;
	Stone.MaterialIndex = 1;
	Data.Sections.Add(Stone);
	USkeleton* Skeleton = nullptr;
	FString Error;
	USkeletalMesh* Mesh = FAcRuntimeSkeletalMesh::Build(Data, Skeleton, Error);
	if (!TestNotNull(*Error, Mesh)) { return false; }
	TestEqual(TEXT("Animated wood keeps its native surface name"), Mesh->GetMaterials()[0].MaterialSlotName, FName(TEXT("surface_0x080007DA")));
	TestEqual(TEXT("Animated grindstone is identified independently of slot order"), Mesh->GetMaterials()[1].MaterialSlotName, FName(TEXT("surface_0x080007DF")));

	const TSharedPtr<FStreamableHandle> Prepared = LoadTownDecorationForTest(*this,
		AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Windmill), TEXT("Windmill assets"));
	if (!Prepared) { return false; }
	// A packaged game draws the default checkerboard on a rig whose material was not saved for skeletal meshes (#9367).
	// Read before anything wears it: the editor adds a missing usage to a material in use.
	const UMaterialInterface* Millstone = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Windmill/M_Millstone.M_Millstone"));
	if (!TestNotNull(TEXT("The grindstone's finish"), Millstone)) { return false; }
	TestTrue(TEXT("Its finish is saved for a skeletal rig"), Millstone->GetMaterial()->GetUsageByFlag(MATUSAGE_SkeletalMesh));
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Actor = World->SpawnActor<AActor>();
	USkeletalMeshComponent* Rig = NewObject<USkeletalMeshComponent>(Actor);
	Actor->SetRootComponent(Rig);
	Rig->SetSkeletalMeshAsset(Mesh);
	Rig->RegisterComponent();
	AcCragstoneStructures::Attach(*Rig, 0x020003E6);
	UAcHoltburgPresentationComponent* Presentation = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("The grindstone is presented"), Presentation)) { return false; }
	Presentation->Present(true);
	const UMaterialInterface* Finish = Rig->GetMaterial(1);
	TestTrue(TEXT("The grindstone wears its finish"), Finish && Finish->GetMaterial() == Millstone->GetMaterial());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHilltopTorchesTest, "Mattekar.Cragstone.ConditionalTorches",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHilltopTorchesTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* const TrialVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.SanctuaryTrial"));
	if (!TestNotNull(TEXT("Sanctuary switch"), TrialVar)) { return false; }
	const int32 PreviousTrial = TrialVar->GetInt();
	ON_SCOPE_EXIT { TrialVar->Set(PreviousTrial); };
	TrialVar->Set(0);
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const bool bEast = (Index & 1) != 0;
		const FTransform Shipped(FRotator(0, bEast ? 90 : -90, 0),
			FVector(bEast ? 606 : -606, Index < 2 ? -1000 : -1800, -424.5));
		TestTrue(TEXT("Off keeps the original wall socket"), AcHilltopTorchLayout::Mount(Index).Equals(Shipped));
		const FVector Point = Shipped.GetTranslation();
		TestEqual(TEXT("Off reserves only the obstructed socket"),
			AcHilltopTorchLayout::Unblocked(15, FBox(Point, Point)), uint8(15 & ~(1 << Index)));
	}
	TestTrue(TEXT("Off leaves generated corner lights eligible"),
		AcCragstoneStructures::ShownTorchMounts(0x03F40000).IsEmpty());
	TrialVar->Set(1);
	uint8 Previous = 0;
	TestEqual(TEXT("First empty scan waits for streaming"), AcHilltopTorchLayout::StableMask(15, Previous), uint8(0));
	TestEqual(TEXT("Second empty scan enables four mounts"), AcHilltopTorchLayout::StableMask(15, Previous), uint8(15));
	TestEqual(TEXT("Late obstruction withdraws immediately"), AcHilltopTorchLayout::StableMask(14, Previous), uint8(14));
	TestEqual(TEXT("Removal must settle again"), AcHilltopTorchLayout::StableMask(15, Previous), uint8(14));
	TestEqual(TEXT("Stable removal restores only the cleared mount"), AcHilltopTorchLayout::StableMask(15, Previous), uint8(15));
	TestEqual(TEXT("Existing light withdraws all"), AcHilltopTorchLayout::StableMask(0, Previous), uint8(0));
	TestEqual(TEXT("Exact shape routes globally"), AcCragstoneStructures::FamilyFor(0x03F40000), AcCragstoneStructures::EFamily::Hilltop);
	TestEqual(TEXT("Adjacent unrelated shape is not admitted"), AcCragstoneStructures::FamilyFor(0x03F40005), AcCragstoneStructures::EFamily::None);

	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("isolated occupancy world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	AActor* RoomActor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Room = NewObject<UStaticMeshComponent>(RoomActor);
	RoomActor->SetRootComponent(Room);
	Room->SetMobility(EComponentMobility::Movable);
	Room->RegisterComponent();
	// Nonzero translation and rotation exercise another placement and rebased coordinates.
	RoomActor->SetActorTransform(FTransform(FRotator(0, 90, 0), FVector(7000, -8000, 500)));
	UAcHilltopTorchesComponent* Torches = NewObject<UAcHilltopTorchesComponent>(RoomActor);
	Torches->Source = Room;
	TestEqual(TEXT("Unlit empty room has all candidates"), Torches->Scan(), uint8(15));
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("obstacle mesh"), Cube)) { return false; }
	AActor* Obstacle = World->SpawnActor<AActor>();
	UStaticMeshComponent* Furniture = NewObject<UStaticMeshComponent>(Obstacle);
	Obstacle->SetRootComponent(Furniture);
	Furniture->SetMobility(EComponentMobility::Movable);
	Furniture->SetStaticMesh(Cube);
	Furniture->RegisterComponent();
	Furniture->SetWorldLocation(Room->GetComponentTransform().TransformPosition(FVector(-576, -785, -400)));
	TestEqual(TEXT("Rotated room tests wall-local furniture clearance"), Torches->Scan(), uint8(14));
	Obstacle->SetActorHiddenInGame(true);
	TestEqual(TEXT("Hidden furniture does not reserve a mount"), Torches->Scan(), uint8(15));
	ASkeletalMeshActor* Character = World->SpawnActor<ASkeletalMeshActor>();
	Character->Tags.Add(TEXT("AcCharacterMover"));
	Character->GetSkeletalMeshComponent()->SetMobility(EComponentMobility::Movable);
	Character->SetActorLocation(Room->GetComponentTransform().TransformPosition(FVector(-576, -785, -400)));
	UStaticMeshComponent* Equipment = NewObject<UStaticMeshComponent>(Character);
	Equipment->SetMobility(EComponentMobility::Movable);
	Equipment->SetupAttachment(Character->GetRootComponent());
	Equipment->SetStaticMesh(Cube);
	Equipment->RegisterComponent();
	UPointLightComponent* CarriedLight = NewObject<UPointLightComponent>(Character);
	CarriedLight->SetMobility(EComponentMobility::Movable);
	CarriedLight->SetupAttachment(Character->GetRootComponent());
	CarriedLight->RegisterComponent();
	TestEqual(TEXT("Passing character and carried light leave furniture admission unchanged"), Torches->Scan(), uint8(15));
	AActor* BatchActor = World->SpawnActor<AActor>();
	UInstancedStaticMeshComponent* Instances = NewObject<UInstancedStaticMeshComponent>(BatchActor);
	BatchActor->SetRootComponent(Instances);
	Instances->SetStaticMesh(Cube);
	Instances->RegisterComponent();
	Instances->AddInstance(FTransform(Room->GetComponentTransform().TransformPosition(FVector(-900, -785, -400))), true);
	Instances->AddInstance(FTransform(Room->GetComponentTransform().TransformPosition(FVector(900, -785, -400))), true);
	TestEqual(TEXT("Combined landblock bounds do not count as occupied room"), Torches->Scan(), uint8(15));
	Instances->AddInstance(FTransform(Room->GetComponentTransform().TransformPosition(FVector(576, -1985, -400))), true);
	TestEqual(TEXT("One actual in-room instance reserves its mount"), Torches->Scan(), uint8(7));
	AActor* Marker = World->SpawnActor<AActor>();
	UPointLightComponent* Light = NewObject<UPointLightComponent>(Marker);
	Marker->SetRootComponent(Light);
	Light->RegisterComponent();
	Light->SetWorldLocation(Room->GetComponentTransform().TransformPosition(FVector(0, -1200, -300)));
	Light->SetVisibility(false);
	TestEqual(TEXT("Invisible native light helper reserves the whole basement"), Torches->Scan(), uint8(0));
	Light->SetWorldLocation(Room->GetComponentTransform().TransformPosition(FVector(0, -1200, 300)));
	TestEqual(TEXT("A light above the basement does not suppress it"), Torches->Scan(), uint8(7));

	// Verify single-mount bunker trial clearance (424E far walls) honors obstacles and lights.
	AActor* BunkerActor = World->SpawnActor<AActor>();
	UStaticMeshComponent* BunkerRoom = NewObject<UStaticMeshComponent>(BunkerActor);
	BunkerActor->SetRootComponent(BunkerRoom);
	BunkerRoom->SetMobility(EComponentMobility::Movable);
	BunkerRoom->RegisterComponent();
	BunkerActor->SetActorTransform(FTransform(FRotator(0, 180, 0), FVector(-4000, 3000, 200)));
	UAcHilltopTorchesComponent* BunkerTorch = NewObject<UAcHilltopTorchesComponent>(BunkerActor);
	BunkerTorch->Source = BunkerRoom;
	BunkerTorch->bBunkerTrial = true;
	BunkerTorch->BunkerMount = FTransform(FRotator(0, -90, 0), FVector(-599.8, -150.0, -245.0));
	BunkerTorch->BunkerRoomBounds = FBox(FVector(-600, -1050, -480), FVector(-160, 300, -80));
	FTransform ChosenMount = FTransform::Identity;
	TestEqual(TEXT("Clear bunker wall admits its trial torch"), BunkerTorch->Scan(&ChosenMount), uint8(1));
	TestTrue(TEXT("Clear bunker wall keeps default mount"), ChosenMount.GetLocation().Equals(BunkerTorch->BunkerMount.GetLocation(), 0.5));
	Obstacle->SetActorHiddenInGame(false);
	Furniture->SetWorldLocation(BunkerRoom->GetComponentTransform().TransformPosition(FVector(-575.0, -150.0, -220.0)));
	TestEqual(TEXT("Obstacle at default spot slides bunker torch along the same wall"), BunkerTorch->Scan(&ChosenMount), uint8(1));
	TestTrue(TEXT("Slid bunker torch stays flush on the same wall"),
		FMath::IsNearlyEqual(ChosenMount.GetLocation().X, BunkerTorch->BunkerMount.GetLocation().X, 0.5) &&
		FMath::Abs(ChosenMount.GetLocation().Y - BunkerTorch->BunkerMount.GetLocation().Y) > 100.0);
	Obstacle->SetActorHiddenInGame(true);
	TestEqual(TEXT("Hidden obstacle restores default bunker torch mount"), BunkerTorch->Scan(&ChosenMount), uint8(1));
	TestTrue(TEXT("Restored mount returns to center"), ChosenMount.GetLocation().Equals(BunkerTorch->BunkerMount.GetLocation(), 0.5));
	// Translucent dark-volume / VFX proxy spheres (M_AcDarkVolume) must not block bunker mounts.
	Furniture->SetCastShadow(false);
	Furniture->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Obstacle->SetActorHiddenInGame(false);
	TestEqual(TEXT("Non-shadow NoCollision Engine proxy mesh does not block bunker torch"), BunkerTorch->Scan(&ChosenMount), uint8(1));
	TestTrue(TEXT("Unblocked mount stays at center"), ChosenMount.GetLocation().Equals(BunkerTorch->BunkerMount.GetLocation(), 0.5));
	Obstacle->SetActorHiddenInGame(true);
	Furniture->SetCastShadow(true);
	Furniture->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	Light->SetWorldLocation(BunkerRoom->GetComponentTransform().TransformPosition(FVector(-350.0, -150.0, -245.0)));
	Light->SetVisibility(true);
	Light->SetAttenuationRadius(300.0f);
	Light->SetIntensity(200.0f);
	TestEqual(TEXT("Short candle or accent light does not suppress bunker torch"), BunkerTorch->Scan(&ChosenMount), uint8(1));
	Light->SetAttenuationRadius(600.0f);
	Light->SetIntensity(300.0f);
	UAcWorldPortalComponent* Portal = NewObject<UAcWorldPortalComponent>(Marker);
	Marker->AddInstanceComponent(Portal);
	TestEqual(TEXT("Portal light does not suppress 050E0000/050E0001 bunker torch"), BunkerTorch->Scan(&ChosenMount), uint8(1));
	BunkerTorch->bBunkerStandDownForPortal = true;
	TestEqual(TEXT("Portal light suppresses 050E0002 conditional third bunker torch"), BunkerTorch->Scan(&ChosenMount), uint8(0));
	BunkerTorch->bBunkerStandDownForPortal = false;
	Marker->RemoveInstanceComponent(Portal);
	Portal->DestroyComponent();
	UAcGlowCardLightComponent* GlowCard = NewObject<UAcGlowCardLightComponent>(Marker);
	Marker->AddInstanceComponent(GlowCard);
	TestEqual(TEXT("Glow-card light does not suppress bunker torch"), BunkerTorch->Scan(&ChosenMount), uint8(1));
	Marker->RemoveInstanceComponent(GlowCard);
	GlowCard->DestroyComponent();
	TestEqual(TEXT("Real room lamp within reach suppresses bunker torch"), BunkerTorch->Scan(&ChosenMount), uint8(0));
	return true;
}

// The canvas shades the ground and tower but must not contact-shadow its own billows (#9945).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWindmillSailShadowTest, "Mattekar.Cragstone.WindmillSailShadow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWindmillSailShadowTest::RunTest(const FString& Parameters)
{
	const TSharedPtr<FStreamableHandle> Prepared = LoadTownDecorationForTest(*this,
		AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Windmill), TEXT("Windmill assets"));
	if (!Prepared) { return false; }
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Rotor = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Rotor);
	Rotor->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Rotor->RegisterComponent();
	const TArray<UStaticMeshComponent*> Parts = AcCragstoneStructures::Attach(*Rotor, 0x020003E5);
	TestEqual(TEXT("Canvas, timber and iron"), Parts.Num(), 3);
	for (const UStaticMeshComponent* Part : Parts)
	{
		const bool bCanvas = Part->GetStaticMesh()->GetFName() == TEXT("SM_rotor_3");
		TestTrue(TEXT("The part casts a shadow"), Part->CastShadow);
		TestEqual(TEXT("Only the canvas casts no contact shadow"), !Part->bCastContactShadow, bCanvas);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCragstoneSavedArtTest, "Mattekar.Cragstone.SavedBundles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCragstoneSavedArtTest::RunTest(const FString& Parameters)
{
	for (AcCragstoneStructures::EFamily Family : {AcCragstoneStructures::EFamily::Tent,
		AcCragstoneStructures::EFamily::Windmill, AcCragstoneStructures::EFamily::Hilltop,
		AcCragstoneStructures::EFamily::Shelter, AcCragstoneStructures::EFamily::Tower})
	{
		for (const FSoftObjectPath& Path : AcCragstoneStructures::AssetPaths(Family))
		{
			UObject* Asset = Path.TryLoad();
			if (!TestNotNull(*Path.ToString(), Asset)) { continue; }
			if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset); Mesh && Path.ToString().Contains(TEXT("CragstoneStructures")))
			{
				TestEqual(TEXT("One finish per batch"), Mesh->GetStaticMaterials().Num(), 1);
				TestNotNull(TEXT("Saved finish dependency"), Mesh->GetMaterial(0));
			}
		}
	}
	return true;
}

// The one hall with a mural on its end wall wears the copy without relief there; every other hall keeps its own (#9189).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMuralHallTest, "Mattekar.Cragstone.MuralHall",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMuralHallTest::RunTest(const FString& Parameters)
{
	const TSharedPtr<FStreamableHandle> Prepared = LoadTownDecorationForTest(*this,
		AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Hilltop), TEXT("Hilltop assets"));
	if (!Prepared) { return false; }
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Native stand-in"), Native) || !TestNotNull(TEXT("Preview world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	const auto HallIn = [&](uint32 FullCellId)
	{
		AActor* Owner = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Owner);
		Owner->SetRootComponent(Source);
		Source->SetStaticMesh(Native);
		Source->RegisterComponent();
		const TArray<UStaticMeshComponent*> Parts = AcCragstoneStructures::Attach(*Source, 0x03F40000, nullptr, FullCellId);
		return Parts.Num() == 1 && Parts[0]->GetStaticMesh() ? Parts[0]->GetStaticMesh()->GetName() : FString();
	};
	TestEqual(TEXT("The hall with the mural"), HallIn(0x482E013B), FString(TEXT("SM_hall_mural")));
	TestEqual(TEXT("Another room of its landblock"), HallIn(0x482E013C), FString(TEXT("SM_hall")));
	TestEqual(TEXT("A hall with no room named"), HallIn(0), FString(TEXT("SM_hall")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSharedSanctuaryExteriorTest, "Mattekar.Cragstone.SharedSanctuaryExterior",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSharedSanctuaryExteriorTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("Shelter preloads the hilltop bundle"), AcCragstoneStructures::FamilyFor(0x0100107D), AcCragstoneStructures::EFamily::Hilltop);
	TestTrue(TEXT("Shelter uses the exterior route"), AcCragstoneStructures::IsExterior(0x0100107D));
	TestTrue(TEXT("Shelter receives exterior weather"), AcCragstoneStructures::HasWeather(0x0100107D));
	TestEqual(TEXT("Shelter basement stays native"), AcCragstoneStructures::FamilyFor(0x03DF0002), AcCragstoneStructures::EFamily::None);
	TestEqual(TEXT("Shelter upper room uses its fitted bundle"), AcCragstoneStructures::FamilyFor(0x03DF0003), AcCragstoneStructures::EFamily::Shelter);
	UStaticMesh* Exterior = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Hilltop/SM_exterior.SM_exterior"));
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Shared saved exterior"), Exterior) || !TestNotNull(TEXT("Native stand-in"), Native)) { return false; }
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated exterior world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	for (uint32 Identity : {0x010011C0u, 0x0100107Du})
	{
		AActor* Owner = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Owner);
		Owner->SetRootComponent(Source);
		Source->SetMobility(EComponentMobility::Movable);
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		Source->RegisterComponent();
		Owner->SetActorTransform(FTransform(FRotator(0, 137, 0), FVector(7000, -8000, 500)));
		const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, Identity);
		if (!TestEqual(TEXT("One exterior replacement"), Pieces.Num(), 1)) { return false; }
		TestTrue(TEXT("Both identities reuse the saved mesh"), Pieces[0]->GetStaticMesh() == Exterior);
		TestTrue(TEXT("Replacement follows the rotated native pivot"), Pieces[0]->GetComponentTransform().Equals(Source->GetComponentTransform()));
		TestTrue(TEXT("Repeat admission adds nothing"), AcCragstoneStructures::Attach(*Source, Identity).IsEmpty());
		UAcHoltburgPresentationComponent* Presentation = Owner->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Presentation owner"), Presentation)) { return false; }
		Presentation->Present(true);
		TestFalse(TEXT("Remastered hides the native shell"), Source->IsVisible());
		TestTrue(TEXT("Remastered draws the shared exterior"), Pieces[0]->IsVisible());
		TestTrue(TEXT("Native mesh remains intact"), Source->GetStaticMesh() == Native);
		TestEqual(TEXT("Native pawn collision stays intact"), Source->GetCollisionResponseToChannel(ECC_Pawn), ECR_Block);
		Presentation->Present(false);
		TestTrue(TEXT("Classic restores the native shell"), Source->IsVisible());
		TestFalse(TEXT("Classic hides the authored exterior"), Pieces[0]->IsVisible());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEmpyreanShelterTest, "Mattekar.Cragstone.EmpyreanShelter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEmpyreanShelterTest::RunTest(const FString& Parameters)
{
	using AcCragstoneStructures::EFamily;
	TestEqual(TEXT("Unrelated basement excluded"), AcCragstoneStructures::FamilyFor(0x03DF0002), EFamily::None);
	TestEqual(TEXT("Separate crown effect excluded"), AcCragstoneStructures::FamilyFor(0x020005BB), EFamily::None);
	TestTrue(TEXT("Sentinel uses globally prepared shelter assets"), AcTownDecorationAssets::RequiredSets(0x1234, 0x0200039B)
		.Contains(AcTownDecorationAssets::ESet::EmpyreanShelter));
	TestTrue(TEXT("Outdoor ruins carry weather"), AcCragstoneStructures::HasWeather(0x02000411));
	TestTrue(TEXT("Courtyard pillars preload globally"), AcTownDecorationAssets::RequiredSets(0xBEEF, 0x02000413)
		.Contains(AcTownDecorationAssets::ESet::EmpyreanShelter));
	TestTrue(TEXT("Courtyard pillars receive exterior weather"), AcCragstoneStructures::HasWeather(0x02000413));
	TestTrue(TEXT("Portal pillars preload globally"), AcTownDecorationAssets::RequiredSets(0xBEEF, 0x02000410)
		.Contains(AcTownDecorationAssets::ESet::EmpyreanShelter));
	TestTrue(TEXT("Portal pillars receive exterior weather"), AcCragstoneStructures::HasWeather(0x02000410));
	for (uint32 Identity : {0x02000414u, 0x02000416u})
	{
		TestTrue(TEXT("Pillar variations preload globally"), AcTownDecorationAssets::RequiredSets(0xBEEF, Identity)
			.Contains(AcTownDecorationAssets::ESet::EmpyreanShelter));
		TestTrue(TEXT("Pillar variations receive exterior weather"), AcCragstoneStructures::HasWeather(Identity));
	}
	TestTrue(TEXT("Tapered pedestals preload globally"), AcTownDecorationAssets::RequiredSets(0xBEEF, 0x02000248)
		.Contains(AcTownDecorationAssets::ESet::EmpyreanShelter));
	TestTrue(TEXT("Tapered pedestals receive exterior weather"), AcCragstoneStructures::HasWeather(0x02000248));
	for (uint32 Identity : {0x0200024Bu, 0x01000B53u, 0x0200024Cu})
	{
		TestTrue(TEXT("Sanctuary ruin additions preload globally"), AcTownDecorationAssets::RequiredSets(0xBEEF, Identity)
			.Contains(AcTownDecorationAssets::ESet::EmpyreanShelter));
		TestTrue(TEXT("Sanctuary ruin additions receive exterior weather"), AcCragstoneStructures::HasWeather(Identity));
	}
	TestFalse(TEXT("Stair cells stay dry"), AcCragstoneStructures::HasWeather(0x03DF0001));
	for (const FSoftObjectPath& Path : AcCragstoneStructures::AssetPaths(EFamily::Shelter))
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
	}
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Native stand-in"), Native)) { return false; }
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated shelter world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	for (uint32 Identity : {0x0200039Bu, 0x02000395u, 0x02000413u, 0x02000410u, 0x02000414u, 0x02000416u, 0x02000248u,
		0x0200024Bu, 0x01000B53u, 0x0200024Cu, 0x03DF0003u, 0x03DF0001u, 0x03DF0004u, 0x03DF0002u})
	{
		AActor* Owner = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Owner);
		Owner->SetRootComponent(Source);
		Source->SetMobility(EComponentMobility::Movable);
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		Source->RegisterComponent();
		Owner->SetActorTransform(FTransform(FRotator(0, 137, 0), FVector(3000000, -2300000, 2600)));
		UMaterialInterface* Original = Source->GetMaterial(0);
		const TCHAR* RuinName = Identity == 0x0200024B ? TEXT("SM_short_support") :
			Identity == 0x01000B53 ? TEXT("SM_capital") : Identity == 0x0200024C ? TEXT("SM_fallen_support") : nullptr;
		UStaticMesh* RuinMesh = nullptr;
		if (RuinName)
		{
			const FString Path = FString(TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/RuinAssemblies/")) + RuinName;
			RuinMesh = AcTownDecorationAssets::Resolve<UStaticMesh>(Path);
			if (!TestNotNull(TEXT("Expected saved ruin piece"), RuinMesh)) { return false; }
			UMaterialInterface* Finish = RuinMesh->GetMaterial(0);
			SetSavedMeshSlot(*RuinMesh, 0, nullptr);
			const TArray<UStaticMeshComponent*> Incomplete = AcCragstoneStructures::Attach(*Source, Identity);
			SetSavedMeshSlot(*RuinMesh, 0, Finish);
			TestTrue(TEXT("Incomplete ruin bundle leaves native presentation intact"),
				Incomplete.IsEmpty() && Source->IsVisible() && Source->GetMaterial(0) == Original);
		}
		const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, Identity);
		UAcHoltburgPresentationComponent* Presentation = Owner->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (Identity == 0x03DF0002)
		{
			TestTrue(TEXT("Basement has no authored component"), Presentation == nullptr && Pieces.IsEmpty());
			TestTrue(TEXT("Basement material unchanged"), Source->GetMaterial(0) == Original);
			continue;
		}
		if (!TestNotNull(TEXT("Saved presentation owner"), Presentation)) { return false; }
		Presentation->Present(true);
		if (Identity == 0x03DF0001 || Identity == 0x03DF0004)
		{
			TestTrue(TEXT("Stairs retain their native geometry"), Pieces.IsEmpty() && Source->IsVisible());
			TestEqual(TEXT("Native pieces receive the shared stone"), GetNameSafe(Source->GetMaterial(0)), FString(TEXT("M_2")));
		}
		else
		{
			if (!TestEqual(TEXT("One saved mesh per owner"), Pieces.Num(), 1)) { return false; }
			if (RuinMesh)
			{
				TestTrue(TEXT("Each ruin identity receives its own accepted mesh"), Pieces[0]->GetStaticMesh() == RuinMesh);
			}
			TestTrue(TEXT("Far rotated placement retains local fit"), Pieces[0]->GetComponentTransform().Equals(Source->GetComponentTransform()));
			TestTrue(TEXT("Authored presentation replaces visible native geometry"), !Source->IsVisible() && Pieces[0]->IsVisible());
		}
		TestTrue(TEXT("Native mesh and pawn collision preserved"), Source->GetStaticMesh() == Native &&
			Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
		TestTrue(TEXT("Repeated attachment is idempotent"), AcCragstoneStructures::Attach(*Source, Identity).IsEmpty());
		Presentation->Present(false);
		TestTrue(TEXT("Classic restores the native presentation"), Source->IsVisible() && Source->GetMaterial(0) == Original);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCragstoneFortTrialSourceReleaseTest, "Mattekar.Cragstone.FortTrialSourceRelease",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCragstoneFortTrialSourceReleaseTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* const TrialVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.SanctuaryTrial"));
	if (!TestNotNull(TEXT("ac.SanctuaryTrial cvar"), TrialVar)) { return false; }
	const int32 PreviousTrial = TrialVar->GetInt();
	ON_SCOPE_EXIT { TrialVar->Set(PreviousTrial); };

	const TSharedPtr<FStreamableHandle> FortPrepared = LoadTownDecorationForTest(*this,
		AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Fort), TEXT("Fort assets"));
	const TSharedPtr<FStreamableHandle> ShelterPrepared = LoadTownDecorationForTest(*this,
		AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Shelter), TEXT("Shelter assets"));
	if (!FortPrepared || !ShelterPrepared) { return false; }
	// Ensure trial fort straight meshes are resident in the editor asset registry.
	for (const TCHAR* AssetPath : {
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/SM_straight_stone.SM_straight_stone"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/SM_straight_red.SM_straight_red")})
	{
		if (!TestNotNull(AssetPath, LoadObject<UStaticMesh>(nullptr, AssetPath))) { return false; }
	}
	UStaticMesh* const Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Native stand-in"), Native)) { return false; }

	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* const World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated fort lighting world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };

	auto SpawnSource = [World, Native]() -> UStaticMeshComponent*
	{
		AActor* const Owner = World->SpawnActor<AActor>();
		UStaticMeshComponent* const Source = NewObject<UStaticMeshComponent>(Owner);
		Owner->SetRootComponent(Source);
		Source->SetMobility(EComponentMobility::Movable);
		Source->SetStaticMesh(Native);
		Source->SetAffectDistanceFieldLighting(true);
		Source->SetAffectDynamicIndirectLighting(true);
		Source->RegisterComponent();
		return Source;
	};

	// 1. Replaced trial Fort piece (ac.SanctuaryTrial 1) releases native source lighting/DF and restores on Classic.
	TrialVar->Set(1);
	UStaticMeshComponent* const FortTrialSource = SpawnSource();
	const TArray<UStaticMeshComponent*> FortTrialPieces = AcCragstoneStructures::Attach(*FortTrialSource, 0x0100177B);
	UAcHoltburgPresentationComponent* const FortTrialPres =
		FortTrialSource->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestFalse(TEXT("Fort trial attaches replacement pieces"), FortTrialPieces.IsEmpty()) ||
		!TestNotNull(TEXT("Fort trial presentation owner"), FortTrialPres)) { return false; }
	FortTrialPres->Present(true);
	TestFalse(TEXT("Fort trial hides native source"), FortTrialSource->IsVisible());
	TestFalse(TEXT("Fort trial releases source distance field"), FortTrialSource->bAffectDistanceFieldLighting);
	TestFalse(TEXT("Fort trial releases source dynamic indirect lighting"), FortTrialSource->bAffectDynamicIndirectLighting);
	TestFalse(TEXT("Fort trial disables source indirect lighting while hidden"), FortTrialSource->bAffectIndirectLightingWhileHidden);
	FortTrialPres->Present(false);
	TestTrue(TEXT("Classic restores fort source visibility"), FortTrialSource->IsVisible());
	TestTrue(TEXT("Classic restores fort source distance field"), FortTrialSource->bAffectDistanceFieldLighting);
	TestTrue(TEXT("Classic restores fort source dynamic indirect lighting"), FortTrialSource->bAffectDynamicIndirectLighting);

	// 2. Non-Sanctuary Cragstone piece (Shelter) still retains source lighting/DF even with trial on.
	UStaticMeshComponent* const ShelterSource = SpawnSource();
	const TArray<UStaticMeshComponent*> ShelterPieces = AcCragstoneStructures::Attach(*ShelterSource, 0x0200039B);
	UAcHoltburgPresentationComponent* const ShelterPres =
		ShelterSource->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestFalse(TEXT("Non-Sanctuary Cragstone attaches replacement"), ShelterPieces.IsEmpty()) ||
		!TestNotNull(TEXT("Non-Sanctuary Cragstone presentation owner"), ShelterPres)) { return false; }
	ShelterPres->Present(true);
	TestFalse(TEXT("Non-Sanctuary Cragstone hides native source"), ShelterSource->IsVisible());
	TestTrue(TEXT("Non-Sanctuary Cragstone retains source distance field"), ShelterSource->bAffectDistanceFieldLighting);
	TestTrue(TEXT("Non-Sanctuary Cragstone retains source dynamic indirect lighting"), ShelterSource->bAffectDynamicIndirectLighting);

	// 3. Fort piece with trial off keeps RetainSource unchanged for current players.
	TrialVar->Set(0);
	UStaticMeshComponent* const FortDefaultSource = SpawnSource();
	const TArray<UStaticMeshComponent*> FortDefaultPieces = AcCragstoneStructures::Attach(*FortDefaultSource, 0x0100177B);
	UAcHoltburgPresentationComponent* const FortDefaultPres =
		FortDefaultSource->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestFalse(TEXT("Fort default attaches stock pieces"), FortDefaultPieces.IsEmpty()) ||
		!TestNotNull(TEXT("Fort default presentation owner"), FortDefaultPres)) { return false; }
	FortDefaultPres->Present(true);
	TestTrue(TEXT("Fort with trial off retains source distance field"), FortDefaultSource->bAffectDistanceFieldLighting);
	TestTrue(TEXT("Fort with trial off retains source dynamic indirect lighting"), FortDefaultSource->bAffectDynamicIndirectLighting);

	return true;
}

#endif
