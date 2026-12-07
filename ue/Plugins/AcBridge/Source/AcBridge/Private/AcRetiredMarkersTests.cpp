#if WITH_DEV_AUTOMATION_TESTS
#include "AcRetiredMarkers.h"
#include "AcSetupLightService.h"
#include "AcWorldStreamerTypes.h"
#include "Components/PointLightComponent.h"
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
	TestTrue(TEXT("a Mount Ingot chamber floor marker is owned"),
		AcRetiredMarkers::IsOwned(Cell, 0x6448014F, Placement(0xC000000C, 0x02000364), NoCell));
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
