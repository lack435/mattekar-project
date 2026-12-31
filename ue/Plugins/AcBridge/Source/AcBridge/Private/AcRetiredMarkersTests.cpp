#if WITH_DEV_AUTOMATION_TESTS
#include "AcRetiredMarkers.h"
#include "AcSetupLightService.h"
#include "AcWorldStreamerTypes.h"
#include "Components/PointLightComponent.h"
#include "Engine/Scene.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetiredMarkerLightTest, "Mattekar.Lighting.RetiredMarkers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #4992: a bare retail marker a dressing owns is dark under Remastered World Art and lit under Classic, whatever its
// setup; an unowned marker, and an owned placement's light that draws a fixture, stay lit.
bool FAcRetiredMarkerLightTest::RunTest(const FString&)
{
	const FAcEnvCell Cell;
	const auto NoCell = [](uint16) -> const FAcEnvCell* { return nullptr; };
	const auto Placement = [](uint32 PlacementId, uint32 ModelId)
	{
		FAcScenePlacement Result;
		Result.PlacementId = PlacementId;
		Result.ModelId = ModelId;
		return Result;
	};
	TestTrue(TEXT("the dropped lid replaces only its bare floor pool"),
		AcRetiredMarkers::IsOwned(Cell, 0x018F025C, Placement(0xC00000C1, 0x02000360), NoCell) &&
		!AcRetiredMarkers::IsOwned(Cell, 0x018F025C, Placement(0xC00000C2, 0x02000360), NoCell));
	TestTrue(TEXT("the octagon replaces both warm floor pools"),
		AcRetiredMarkers::IsOwned(Cell, 0x003F014B, Placement(0xC0000169, 0x02000360), NoCell) &&
		AcRetiredMarkers::IsOwned(Cell, 0x003F014C, Placement(0xC000016A, 0x02000360), NoCell));
	TestFalse(TEXT("an additional warm light in the octagon still counts"),
		AcRetiredMarkers::IsOwned(Cell, 0x003F014B, Placement(0xC000016A, 0x02000360), NoCell));
	TestTrue(TEXT("a Mount Ingot chamber floor marker is owned"),
		AcRetiredMarkers::IsOwned(Cell, 0x6448014F, Placement(0xC000000C, 0x02000364), NoCell));
	TestTrue(TEXT("the marker under the quartz at the three-way is owned"),
		AcRetiredMarkers::IsOwned(Cell, 0x64480161, Placement(0xC0000005, 0x02000363), NoCell));
	TestTrue(TEXT("the floor marker at the ochre crossing is owned"),
		AcRetiredMarkers::IsOwned(Cell, 0x6448016A, Placement(0xC0000007, 0x02000363), NoCell));
	TestFalse(TEXT("the same setup at the adjoining elbow keeps its light"),
		AcRetiredMarkers::IsOwned(Cell, 0x64480174, Placement(0xC0000006, 0x02000363), NoCell));
	TestTrue(TEXT("so is a Glenden Wood disc"),
		AcRetiredMarkers::IsOwned(Cell, 0x01E303C0, Placement(0xC00001EB, 0x020001CA), NoCell));
	TestFalse(TEXT("the same placement in another cell is not"),
		AcRetiredMarkers::IsOwned(Cell, 0x64480150, Placement(0xC000000C, 0x02000364), NoCell));
	TestFalse(TEXT("nor another model at that placement"),
		AcRetiredMarkers::IsOwned(Cell, 0x6448014F, Placement(0xC000000C, 0x02000839), NoCell));
	TestFalse(TEXT("nor a white floor marker outside a lined corner passage"),
		AcRetiredMarkers::IsOwned(Cell, 0x01E30100, Placement(0xC0000001, 0x020001CA), NoCell));

	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Passage = World->SpawnActor<AActor>();
	USceneComponent* Shell = NewObject<USceneComponent>(Passage);
	Passage->SetRootComponent(Shell);
	Shell->RegisterComponent();
	Shell->SetWorldTransform(FTransform(FRotator(0., 90., 0.), FVector(2100., 4600., -600.)));
	const FVector Deck = Shell->GetComponentTransform().TransformPosition(FVector(.08, -.68, 2.77));
	TestFalse(TEXT("An undressed floor keeps its pool"),
		AcRetiredMarkers::IsMineGalleryPool(*Shell, AcRetiredMarkers::WarmChamberMarker, Deck));
	Shell->ComponentTags.Add(AcRetiredMarkers::MineGalleryTag);
	TestTrue(TEXT("A fitted gallery owns its central floor pool"),
		AcRetiredMarkers::IsMineGalleryPool(*Shell, AcRetiredMarkers::WarmChamberMarker, Deck));
	TestFalse(TEXT("A raised or offset light or another setup stays"),
		AcRetiredMarkers::IsMineGalleryPool(*Shell, AcRetiredMarkers::WarmChamberMarker, Deck + FVector(0., 0., 150.)) ||
		AcRetiredMarkers::IsMineGalleryPool(*Shell, AcRetiredMarkers::WarmChamberMarker, Deck + FVector(100., 0., 0.)) ||
		AcRetiredMarkers::IsMineGalleryPool(*Shell, AcRetiredMarkers::GreenPassageMarker, Deck));
	Shell->ComponentTags.Remove(AcRetiredMarkers::MineGalleryTag);
	USceneComponent* Grade = NewObject<USceneComponent>(Passage);
	Grade->SetupAttachment(Shell);
	Grade->ComponentTags.Add(TEXT("MattekarEarthTunnelJunction"));
	Grade->ComponentTags.Add(TEXT("gray_descent"));
	Grade->RegisterComponent();
	const FVector Marker = Shell->GetComponentTransform().TransformPosition(FVector(0., 200., -350.));
	const auto IsCovered = [&]() { return AcRetiredMarkers::IsCoveredByQuartz(*Shell, 0x02000362, Marker); };
	TestFalse(TEXT("A fitted ramp alone keeps its light"), IsCovered());
	UPointLightComponent* Quartz = NewObject<UPointLightComponent>(Passage);
	Quartz->SetupAttachment(Shell);
	Quartz->SetRelativeLocation(FVector(150., 200., -200.));
	Quartz->ComponentTags.Add(TEXT("MattekarQuartzLight"));
	Quartz->SetAttenuationRadius(600.f);
	Quartz->RegisterComponent();
	TestTrue(TEXT("Quartz covers the low marker on a rotated grade"), IsCovered());
	const FVector TreadMarker = Shell->GetComponentTransform().TransformPosition(FVector(-89., -87., -239.));
	const auto HasTreadCoverage = [&]()
	{
		return AcRetiredMarkers::IsCoveredByQuartz(*Shell, AcRetiredMarkers::LowGradeMarker, TreadMarker);
	};
	TestTrue(TEXT("Low warm marker yields to the bank quartz"), HasTreadCoverage());
	TestFalse(TEXT("Elevated warm marker still lights the passage"),
		AcRetiredMarkers::IsCoveredByQuartz(*Shell, AcRetiredMarkers::LowGradeMarker, TreadMarker + 50. * FVector::UpVector));
	TestFalse(TEXT("An elevated marker stays lit"),
		AcRetiredMarkers::IsCoveredByQuartz(*Shell, 0x02000362, Marker + 140. * FVector::UpVector));
	TestFalse(TEXT("The bend marker does not belong to a ramp"),
		AcRetiredMarkers::IsCoveredByQuartz(*Shell, 0x02000363, Marker));
	Quartz->SetVisibility(false);
	TestFalse(TEXT("No replacement keeps the warm tread light"), HasTreadCoverage());
	TestFalse(TEXT("A hidden mount restores the original pool"), IsCovered());
	const FVector LocalMarker = Shell->GetComponentTransform().InverseTransformPosition(Marker);
	TestTrue(TEXT("The floor marker cannot block its own replacement"),
		AcRetiredMarkers::CanReplaceWithQuartz(*Shell, 0x02000362, LocalMarker));
	TestFalse(TEXT("An unrelated marker on the same floor still counts"),
		AcRetiredMarkers::CanReplaceWithQuartz(*Shell, 0x02000364, LocalMarker));
	Quartz->SetVisibility(true);
	Quartz->SetAttenuationRadius(100.f);
	TestFalse(TEXT("A short reach keeps the warm tread light"), HasTreadCoverage());
	TestFalse(TEXT("A local glow without reach keeps the original pool"), IsCovered());
	Quartz->SetAttenuationRadius(600.f);
	Grade->SetVisibility(false);
	TestFalse(TEXT("Returning to the native shell restores the pool"), IsCovered());

	const FVector BendMarker = Shell->GetComponentTransform().TransformPosition(FVector(0., 200., 25.));
	const auto IsBendCovered = [&]() { return AcRetiredMarkers::IsCoveredByQuartz(*Shell, 0x02000363, BendMarker); };
	USceneComponent* Bend = NewObject<USceneComponent>(Passage);
	Bend->SetupAttachment(Shell);
	Bend->ComponentTags.Add(TEXT("MattekarEarthTunnelJunction"));
	Bend->RegisterComponent();
	TestFalse(TEXT("A junction alone does not own a bend marker"), IsBendCovered());
	Bend->ComponentTags.Add(TEXT("warm_passage"));
	TestTrue(TEXT("The fitted warm bend yields its low marker to quartz"), IsBendCovered());
	Quartz->SetVisibility(false);
	TestFalse(TEXT("A hidden pocket leaves the bend marker lit"), IsBendCovered());
	Quartz->SetVisibility(true);
	Bend->ComponentTags.Remove(TEXT("warm_passage"));
	Bend->ComponentTags.Add(TEXT("gray_bend"));
	TestTrue(TEXT("The gray bend uses the same coverage check"), IsBendCovered());

	const FVector GreenMarker = Shell->GetComponentTransform().TransformPosition(FVector(0., 200., 80.));
	const auto IsFill = [&]() { return AcRetiredMarkers::IsDiffuseFill(*Shell, 0x0200080E, GreenMarker); };
	TestFalse(TEXT("Other earth finishes keep the green light intact"), IsFill());
	Bend->ComponentTags.Remove(TEXT("gray_bend"));
	Bend->ComponentTags.Add(TEXT("gray_narrow"));
	TestTrue(TEXT("The narrow passage softens the low green marker"), IsFill());
	TestFalse(TEXT("The narrow passage keeps an elevated green light"),
		AcRetiredMarkers::IsDiffuseFill(*Shell, 0x0200080E, GreenMarker + 100. * FVector::UpVector));
	TestFalse(TEXT("Other floor lights keep their intensity"),
		AcRetiredMarkers::IsDiffuseFill(*Shell, 0x02000363, GreenMarker));
	const FVector WarmMarker = Shell->GetComponentTransform().TransformPosition(FVector(0., 0., 3.));
	TestFalse(TEXT("A warm floor marker in the passage is unchanged"),
		AcRetiredMarkers::IsDiffuseFill(*Shell, 0x02000360, WarmMarker));
	Bend->SetVisibility(false);
	TestFalse(TEXT("Hiding the narrow passage restores the green light"), IsFill());
	Bend->ComponentTags.Remove(TEXT("gray_narrow"));
	const auto IsRedFill = [&](const FVector& Local)
	{
		return AcRetiredMarkers::IsDiffuseFill(*Shell, 0x020007FB, Shell->GetComponentTransform().TransformPosition(Local));
	};
	const FVector Landing(1.6, -.7, 10.33);
	TestTrue(TEXT("The cap can light above dim red fill while other floor lights still count"),
		AcRetiredMarkers::IsRedChamberFill(0x020007FB, Landing.Z) &&
		!AcRetiredMarkers::IsRedChamberFill(AcRetiredMarkers::WarmChamberMarker, 3.) &&
		!AcRetiredMarkers::IsRedChamberFill(0, 3.));
	Bend->ComponentTags.Add(TEXT("dark_chamber"));
	TestFalse(TEXT("A hidden chamber restores the red pool"), IsRedFill(Landing));
	Bend->SetVisibility(true);
	TestTrue(TEXT("The red landing pool loses its reflection"), IsRedFill(Landing));
	TestTrue(TEXT("The red pool down the bank follows the same rule"), IsRedFill(FVector(-475., 474., -573.75)));
	TestFalse(TEXT("A raised red light stays intact"), IsRedFill(FVector(0., 0., 80.)));
	TestFalse(TEXT("A red pool below the drop is outside the chamber"), IsRedFill(FVector(0., 0., -610.)));
	const auto IsFloorFill = [&]() { return AcRetiredMarkers::IsDiffuseFill(*Shell, 0x02000363, WarmMarker); };
	TestFalse(TEXT("Other chambers retain their marker response"), IsFloorFill());
	Bend->ComponentTags.Add(TEXT("flat_room"));
	TestTrue(TEXT("The low marker keeps its diffuse pool in a fitted room"), IsFloorFill());
	TestFalse(TEXT("Elevated markers retain their highlights"),
		AcRetiredMarkers::IsDiffuseFill(*Shell, 0x02000363, GreenMarker));
	Bend->ComponentTags.Remove(TEXT("flat_room"));
	const auto IsGalleryCovered = [&]()
	{
		return AcRetiredMarkers::IsCoveredByQuartz(*Shell, AcRetiredMarkers::GalleryMarker, WarmMarker);
	};
	TestFalse(TEXT("Other chambers keep the green pool"), IsGalleryCovered());
	Bend->ComponentTags.Add(TEXT("deep_gallery"));
	TestTrue(TEXT("Live gallery quartz replaces the central marker"), IsGalleryCovered());
	TestFalse(TEXT("An offset green light still counts"),
		AcRetiredMarkers::CanReplaceWithQuartz(*Shell, AcRetiredMarkers::GalleryMarker, FVector(120., 0., 3.)));
	Quartz->SetVisibility(false);
	TestFalse(TEXT("A blocked mineral restores the gallery pool"), IsGalleryCovered());
	Quartz->SetVisibility(true);
	Bend->ComponentTags.Remove(TEXT("deep_gallery"));
	TestTrue(TEXT("The fitted dark floor loses the warm marker's reflection"),
		AcRetiredMarkers::IsDiffuseFill(*Shell, 0x02000360, WarmMarker));
	TestFalse(TEXT("A raised warm emitter keeps its reflection"),
		AcRetiredMarkers::IsDiffuseFill(*Shell, 0x02000360, GreenMarker));

	UAcSetupLightService* Service = NewObject<UAcSetupLightService>();
	// A setup light on its holder, as AttachSetupLights registers it; bOwned: the streamer tagged the holder.
	const auto MakeLight = [&](bool bOwned, bool bMarker) -> UPointLightComponent*
	{
		AActor* Holder = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(Holder);
		Holder->SetRootComponent(Root);
		Root->RegisterComponent();
		if (bOwned) { Holder->Tags.Add(AcRetiredMarkers::Tag); }
		UPointLightComponent* Light = NewObject<UPointLightComponent>(Holder);
		Light->SetupAttachment(Root);
		Light->SetIntensityUnits(ELightUnits::Unitless);
		Light->SetLightColor(FLinearColor(FColor(250, 215, 156)));
		Light->RegisterComponent();
		UAcSetupLightService::FSpawnedLight Entry;
		Entry.Light = Light; Entry.BaseIntensity = 1; Entry.BaseRangeM = 6.f; Entry.bLocal = true;
		Entry.bMarker = bMarker; Entry.SetupId = 0x02000364; Entry.NativeColor = Light->GetLightColor();
		Entry.NativeLocation = Light->GetRelativeLocation(); Entry.SourceCellId = 0x6448014F;
		Service->SpawnedLights.Add(Entry);
		return Light;
	};
	UPointLightComponent* Owned = MakeLight(true, true);
	UPointLightComponent* Unowned = MakeLight(false, true);
	UPointLightComponent* Fixture = MakeLight(true, false);
	const auto Show = [&](bool bRemastered)
	{
		Service->WorldArtRemasteredForTesting = bRemastered;
		Service->UpdateSpawnedLights();
	};

	Show(true);
	TestEqual(TEXT("Remastered: the owned marker is dark"), Owned->Intensity, 0.f);
	TestTrue(TEXT("an unowned marker stays lit"), Unowned->Intensity > 0.f);
	TestTrue(TEXT("a light that draws a fixture stays lit"), Fixture->Intensity > 0.f);
	Show(false);
	TestTrue(TEXT("Classic lights the owned marker again"), Owned->Intensity > 0.f);
	TestEqual(TEXT("as bright as the unowned one"), Owned->Intensity, Unowned->Intensity);
	Show(true);
	TestEqual(TEXT("and Remastered retires it again"), Owned->Intensity, 0.f);
	return true;
}
#endif
