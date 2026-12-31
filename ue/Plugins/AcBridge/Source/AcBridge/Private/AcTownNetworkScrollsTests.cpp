#include "AcTownNetworkScrolls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcHoltburgPresentationComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTownNetworkScrollsTest,
	"Mattekar.Rendering.TownNetworkScrolls",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static UTexture* ParameterOf(const UMaterialInterface* Material, const TCHAR* Name)
{
	UTexture* Texture = nullptr;
	if (Material) { Material->GetTextureParameterValue(FMaterialParameterInfo(Name), Texture); }
	return Texture;
}

bool FAcTownNetworkScrollsTest::RunTest(const FString& Parameters)
{
	// Sho's name panel; the painting must be resident for the attachment to bind in one call.
	UTexture* Sho = Cast<UTexture>(AcTownNetworkScrolls::PaintingPath(0x08001629).TryLoad());
	if (!TestNotNull(TEXT("Sho painting"), Sho)) { return false; }
	TestTrue(TEXT("A runtime scroll mesh has no streaming data: the painting stays resident"), Sho->NeverStream);
	TestTrue(TEXT("A picture sign's canvas is a portrait"), AcTownNetworkScrolls::IsPortrait(0x080015E4));
	TestFalse(TEXT("A scroll's name panel is no portrait"), AcTownNetworkScrolls::IsPortrait(0x08001629));
	TestFalse(TEXT("The shared picture frame has no painting"), AcTownNetworkScrolls::PaintingPath(0x080015E3).IsValid());
	UTexture* Drudge = Cast<UTexture>(AcTownNetworkScrolls::PaintingPath(0x080015E4).TryLoad());
	if (!TestNotNull(TEXT("Drudge portrait"), Drudge)) { return false; }
	LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Mattekar/Rendition/WorldArt/Signs/TownNetworkScrolls/M_Scroll.M_Scroll"));

	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	UMaterialInterface* Native = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	const auto MakeSign = [World, Native](const TCHAR* PanelSlot, const FVector& At)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMesh* Mesh = DuplicateObject<UStaticMesh>(
			LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")), GetTransientPackage());
		Mesh->GetStaticMaterials().Reset();
		Mesh->GetStaticMaterials().Add(FStaticMaterial(Native, TEXT("surface_0x0800122B")));
		Mesh->GetStaticMaterials().Add(FStaticMaterial(Native, PanelSlot));
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->AddInstanceComponent(Source);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Mesh);
		Source->SetWorldLocation(At);
		Source->RegisterComponent();
		return Source;
	};

	UStaticMeshComponent* Scroll = MakeSign(TEXT("surface_0x08001629"), FVector(0, 0, 300));
	AcTownNetworkScrolls::Attach(*Scroll, 0x02000290);
	TestNull(TEXT("Another setup is untouched"), Scroll->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	AcTownNetworkScrolls::Attach(*Scroll, 0x020019EE);
	AcTownNetworkScrolls::Attach(*Scroll, 0x020019EE);
	UAcHoltburgPresentationComponent* Owner = Scroll->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (TestNotNull(TEXT("Scroll owner"), Owner))
	{
		TestEqual(TEXT("One surface after repeat attachment"), Owner->Slots.Num(), 1);
		Owner->Present(true);
		UMaterialInterface* Remastered = Scroll->GetMaterial(1);
		TestTrue(TEXT("Remastered shows the destination's painting"), ParameterOf(Remastered, TEXT("Painting")) == Sho);
		const UTexture* Back = ParameterOf(Remastered, TEXT("BackPainting"));
		TestTrue(TEXT("Nobody letters the back of a scroll: a plain parchment back"), Back && Back != Sho);
		TestTrue(TEXT("The rods keep their retail art"), Scroll->GetMaterial(0) == Native);
		Owner->Present(false);
		TestTrue(TEXT("Classic restores the retail scroll"), Scroll->GetMaterial(1) == Native);
	}

	// A picture sign (Drudge) shows its portrait on both sides of its single-sided canvas; the frame stays retail.
	UStaticMeshComponent* Picture = MakeSign(TEXT("surface_0x080015E4"), FVector(5000, 0, 300));
	AcTownNetworkScrolls::Attach(*Picture, 0x020019A4);
	if (UAcHoltburgPresentationComponent* Framed = Picture->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
		TestNotNull(TEXT("Picture owner"), Framed))
	{
		Framed->Present(true);
		UMaterialInterface* Portrait = Picture->GetMaterial(1);
		TestTrue(TEXT("Remastered shows the creature's portrait"), ParameterOf(Portrait, TEXT("Painting")) == Drudge);
		TestTrue(TEXT("A single-sided canvas has no plain back"), ParameterOf(Portrait, TEXT("BackPainting")) == Drudge);
		TestTrue(TEXT("The frame keeps its retail art"), Picture->GetMaterial(0) == Native);
		Framed->Present(false);
		TestTrue(TEXT("Classic restores the retail picture"), Picture->GetMaterial(1) == Native);
	}
	const float Scale = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.TownNetworkScrollLampScale"))->GetFloat();
	const auto LightAt = [World](const FVector& At)
	{
		AActor* Holder = World->SpawnActor<AActor>();
		UPointLightComponent* Light = NewObject<UPointLightComponent>(Holder);
		Holder->SetRootComponent(Light);
		Light->SetWorldLocation(At);
		Light->RegisterComponent();
		return Light;
	};
	TestEqual(TEXT("The marker in front of a scroll is dimmed"), AcTownNetworkScrolls::LampScale(*LightAt(FVector(95, 0, 330))), Scale);
	TestEqual(TEXT("The marker in front of a picture sign is dimmed"), AcTownNetworkScrolls::LampScale(*LightAt(FVector(5095, 0, 330))), Scale);
	TestEqual(TEXT("A light away from every sign is untouched"), AcTownNetworkScrolls::LampScale(*LightAt(FVector(2500, 0, 300))), 1.f);
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
