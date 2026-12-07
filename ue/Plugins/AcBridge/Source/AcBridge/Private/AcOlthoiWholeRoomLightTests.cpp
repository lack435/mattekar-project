#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "AcGiantMushroomLightComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcOlthoiHiveMotion.h"
#include "AcOlthoiLightOrganComponent.h"
#include "AcOlthoiWholeRoom.h"
#include "AcSetupLightService.h"
#include "AcWorldStreamer.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiWholeRoomLightTest, "Mattekar.Lighting.OlthoiWholeRoom",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #4225: a whole-room Olthoi remaster owns its room's light. While it is shown, an unclaimed retail light
// standing in its cell is dark; the same light in a partial cell, a light in no cell and a light a lilac
// claims stay lit; Classic and the review switch restore it; and a colony that followed the retired light
// keeps its own.
bool FAcOlthoiWholeRoomLightTest::RunTest(const FString&)
{
	for (const FSoftObjectPath& Path : UAcOlthoiLightOrganComponent::AssetPaths())
	{
		if (!TestNotNull(TEXT("saved lilac dependency"), Path.TryLoad())) { return false; }
	}
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("cube"), Cube) || !TestNotNull(TEXT("world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	UAcSetupLightService* Service = NewObject<UAcSetupLightService>();
	Service->BindStreamer(Streamer);
	IConsoleVariable* Retire = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.OlthoiRetailLightRetire"));
	if (!TestNotNull(TEXT("review switch"), Retire)) { return false; }
	const int32 PreviousRetire = Retire->GetInt();
	ON_SCOPE_EXIT { Retire->Set(PreviousRetire, ECVF_SetByCode); };
	Retire->Set(1, ECVF_SetByCode);

	// A streamed cell as the streamer leaves it: its shell recorded, under a presentation owner.
	const auto MakeShell = [&](uint32 CellId, const FVector& Location) -> UStaticMeshComponent*
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Shell);
		Shell->SetStaticMesh(Cube);
		Shell->RegisterComponent();
		Actor->SetActorLocation(Location);
		Streamer->EnvCellActors.FindOrAdd(CellId).Add(Actor);
		Streamer->RecordShellSpawnTransform(*Actor, Actor->GetActorTransform());
		return Shell;
	};
	// A retail setup light standing in CellId (0: none), as AttachSetupLights registers it.
	const auto MakeRetailLight = [&](uint32 CellId, uint32 SetupId, const FVector& Location) -> UPointLightComponent*
	{
		AActor* Actor = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(Actor);
		Actor->SetRootComponent(Root);
		Root->ComponentTags.Add(FName(*FString::Printf(TEXT("AcSource_0x%08X"), SetupId)));
		Root->RegisterComponent();
		Actor->SetActorLocation(Location);
		UPointLightComponent* Light = NewObject<UPointLightComponent>(Actor);
		Light->SetupAttachment(Root);
		Light->SetIntensityUnits(ELightUnits::Unitless);
		Light->SetLightColor(FLinearColor(FColor(200, 100, 200)));
		Light->RegisterComponent();
		UAcSetupLightService::FSpawnedLight Entry;
		Entry.Light = Light; Entry.BaseIntensity = 1; Entry.BaseRangeM = 5.2f; Entry.bLocal = true;
		Entry.bMarker = true; Entry.SetupId = SetupId; Entry.NativeColor = Light->GetLightColor();
		Entry.NativeLocation = Light->GetRelativeLocation(); Entry.SourceCellId = CellId;
		Service->SpawnedLights.Add(Entry);
		return Light;
	};

	// The whole room carries a lilac reusing its 0x02000817 marker, as a tunnel bend does.
	constexpr uint32 WholeCell = 0x72020150;
	constexpr uint32 PartialCell = 0x72020144;
	UStaticMeshComponent* Whole = MakeShell(WholeCell, FVector(12000, -3000, -600));
	UStaticMeshComponent* Partial = MakeShell(PartialCell, FVector(-12000, 3000, -600));
	FAcEnvCell Cell;
	Cell.AcPos = FVector(50, 70, -6);
	FAcScenePlacement& Marker = Cell.Statics.AddDefaulted_GetRef();
	Marker.ModelId = 0x02000817;
	Marker.AcPos = Cell.AcPos + FVector(.8, 2., 1.2);
	if (!TestTrue(TEXT("lilac attaches"), UAcOlthoiLightOrganComponent::Attach(*Whole, Cell, TEXT("bend")))) { return false; }
	UAcHoltburgPresentationComponent::AddMesh(*Partial, *Partial, Cube, EAcPresentationLighting::RetainSource);
	AcOlthoiWholeRoom::Mark(*Whole);
	UAcHoltburgPresentationComponent* WholePresentation = Whole->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	UAcHoltburgPresentationComponent* PartialPresentation = Partial->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	UAcOlthoiLightOrganComponent* Lilac = Whole->GetOwner()->FindComponentByClass<UAcOlthoiLightOrganComponent>();
	if (!TestNotNull(TEXT("whole-room owner"), WholePresentation) || !TestNotNull(TEXT("partial owner"), PartialPresentation) ||
		!TestNotNull(TEXT("lilac owner"), Lilac)) { return false; }

	UPointLightComponent* Fill = MakeRetailLight(WholeCell, 0x0200081A, Whole->GetComponentLocation() + FVector(300, 0, 0));
	UPointLightComponent* PartialFill = MakeRetailLight(PartialCell, 0x0200081A, Partial->GetComponentLocation());
	UPointLightComponent* Outside = MakeRetailLight(0, 0x0200081A, FVector(0, 0, 5000));
	UPointLightComponent* Claimed = MakeRetailLight(WholeCell, 0x02000817,
		Whole->GetComponentLocation() + (Marker.AcPos - Cell.AcPos) * FVector(100, -100, 100));
	const auto Show = [&](bool bRemastered)
	{
		WholePresentation->Present(bRemastered);
		PartialPresentation->Present(bRemastered);
		Lilac->TickComponent(0.f, LEVELTICK_All, nullptr);
		Service->UpdateSpawnedLights();
	};

	// A giant mushroom with retail's warm marker standing at it claims that marker; the same marker with no
	// mushroom at it is an ordinary retail light.
	const auto ToWorld = [&](const FVector& AcPos) { return Whole->GetComponentLocation() + (AcPos - Cell.AcPos) * FVector(100, -100, 100); };
	FAcScenePlacement Mushroom;
	Mushroom.ModelId = 0x02000AC1;
	Mushroom.AcPos = Cell.AcPos + FVector(-4, 3, 0);
	FAcScenePlacement MushroomMarker;
	MushroomMarker.ModelId = UAcGiantMushroomLightComponent::RetailMarkerSetupId;
	MushroomMarker.AcPos = Mushroom.AcPos + FVector(-.24, .35, 1.61);
	Cell.Statics.Add(Mushroom);
	Cell.Statics.Add(MushroomMarker);
	AActor* MushroomActor = World->SpawnActor<AActor>();
	UStaticMeshComponent* MushroomMesh = NewObject<UStaticMeshComponent>(MushroomActor);
	MushroomActor->SetRootComponent(MushroomMesh);
	MushroomMesh->SetStaticMesh(Cube);
	MushroomMesh->RegisterComponent();
	MushroomActor->SetActorLocation(ToWorld(Mushroom.AcPos));
	UAcGiantMushroomLightComponent::Attach(*MushroomMesh, Cell, Mushroom,
		[&](const FVector& AcPos, const FQuat&) { return FTransform(ToWorld(AcPos)); });
	UPointLightComponent* AtMushroom = MakeRetailLight(WholeCell, UAcGiantMushroomLightComponent::RetailMarkerSetupId,
		ToWorld(MushroomMarker.AcPos));
	UPointLightComponent* AwayFromMushroom = MakeRetailLight(WholeCell, UAcGiantMushroomLightComponent::RetailMarkerSetupId,
		ToWorld(Cell.AcPos + FVector(4, -3, 1.6)));

	Show(true);
	TestTrue(TEXT("the whole room is shown and owns its lighting"), AcOlthoiWholeRoom::OwnsLighting(*Whole));
	TestTrue(TEXT("the warm marker at a giant mushroom is the mushroom's and stays lit"), AtMushroom->Intensity > 0.f);
	TestEqual(TEXT("the same marker at no mushroom goes dark"), AwayFromMushroom->Intensity, 0.f);

	// Shown remastered, the mushroom that claims retail's marker brings no copy of it; a mushroom with no
	// marker at it brings one, hidden again in Classic.
	UAcAssetLibrary* Assets = NewObject<UAcAssetLibrary>();
	FAcLight& MarkerDef = Assets->SetupLightDefs.FindOrAdd(UAcGiantMushroomLightComponent::RetailMarkerSetupId).AddDefaulted_GetRef();
	MarkerDef.Color = FLinearColor(FColor(200, 150, 100));
	MarkerDef.Intensity = 1.f;
	MarkerDef.FalloffM = 7.f;
	UAcGiantMushroomLightComponent* Claiming = MushroomActor->FindComponentByClass<UAcGiantMushroomLightComponent>();
	if (!TestNotNull(TEXT("mushroom light owner"), Claiming)) { return false; }
	Claiming->UpdateLight(true, Assets);
	TestEqual(TEXT("a mushroom that claims retail's marker brings no copy"), Claiming->Lights.Num(), 0);
	FAcEnvCell LoneCell;
	FAcScenePlacement Lone;
	Lone.ModelId = 0x02000AC5;
	LoneCell.Statics.Add(Lone);
	AActor* LoneActor = World->SpawnActor<AActor>();
	UStaticMeshComponent* LoneMesh = NewObject<UStaticMeshComponent>(LoneActor);
	LoneActor->SetRootComponent(LoneMesh);
	LoneMesh->SetStaticMesh(Cube);
	LoneMesh->RegisterComponent();
	UAcGiantMushroomLightComponent::Attach(*LoneMesh, LoneCell, Lone,
		[](const FVector& AcPos, const FQuat&) { return FTransform(AcPos * 100.0); });
	UAcGiantMushroomLightComponent* Bringing = LoneActor->FindComponentByClass<UAcGiantMushroomLightComponent>();
	if (!TestNotNull(TEXT("lone mushroom light owner"), Bringing)) { return false; }
	Bringing->UpdateLight(true, Assets);
	TestEqual(TEXT("a mushroom with no marker brings one light"), Bringing->Lights.Num(), 1);
	TestTrue(TEXT("and shows it while drawn remastered"), Bringing->Lights.Num() == 1 && Bringing->Lights[0]->IsVisible());
	Bringing->UpdateLight(false, Assets);
	TestTrue(TEXT("Classic hides it"), Bringing->Lights.Num() == 1 && !Bringing->Lights[0]->IsVisible());
	TestFalse(TEXT("a partial cladding does not"), AcOlthoiWholeRoom::OwnsLighting(*Partial));
	TestEqual(TEXT("an unclaimed retail light in the whole room goes dark"), Fill->Intensity, 0.f);
	TestTrue(TEXT("the same light in a partial cell stays lit"), PartialFill->Intensity > 0.f);
	TestTrue(TEXT("a light in no cell stays lit"), Outside->Intensity > 0.f);
	TestTrue(TEXT("the marker a lilac claims stays lit"), Claimed->Intensity > 0.f);

	Show(false);
	TestEqual(TEXT("Classic restores the retail light"), Fill->Intensity, PartialFill->Intensity);
	Show(true);
	TestEqual(TEXT("Remastered retires it again"), Fill->Intensity, 0.f);
	Retire->Set(0, ECVF_SetByCode);
	Service->UpdateSpawnedLights();
	TestTrue(TEXT("the review switch keeps it"), Fill->Intensity > 0.f);
	Retire->Set(1, ECVF_SetByCode);
	Service->UpdateSpawnedLights();
	TestEqual(TEXT("and retires it again"), Fill->Intensity, 0.f);

	// A colony drove its light and glow from the nearest retail light, the one just retired; in a whole
	// room it keeps its own level instead.
	FAcOlthoiHiveGroup Group;
	FAcOlthoiHiveLight& Spec = Group.Lights.AddDefaulted_GetRef();
	Spec.Piece = 0;
	Spec.Position = FVector(300, 0, 0);
	// Its driver is the fill, the nearest retail light to this point.
	Spec.DriverOffset = Spec.Position;
	Spec.Strength = 1.f;
	UStaticMeshComponent* Piece = UAcHoltburgPresentationComponent::AddMesh(*Whole, *Whole, Cube, EAcPresentationLighting::RetainSource);
	if (!TestNotNull(TEXT("colony piece"), Piece)) { return false; }
	UAcOlthoiHiveMotion* Colony = NewObject<UAcOlthoiHiveMotion>(Whole->GetOwner());
	Colony->Initialize(*Whole, *Piece, Group, {Piece});
	Colony->RegisterComponent();
	Show(true);
	Colony->TickComponent(0.f, LEVELTICK_All, nullptr);
	float ColonyLight = 0.f;
	for (const UPointLightComponent* Light : TInlineComponentArray<UPointLightComponent*>(Whole->GetOwner()))
	{
		if (Light->ComponentHasTag(TEXT("MattekarOlthoiLight"))) { ColonyLight = Light->Intensity; }
	}
	TestEqual(TEXT("its retail driver is retired"), Fill->Intensity, 0.f);
	TestTrue(TEXT("the colony keeps its light"), ColonyLight > 0.f);
	return true;
}
#endif
