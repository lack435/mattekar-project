#include "AcTownBanners.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcHoltburgPresentationComponent.h"
#include "AcTownBannerFrameLoadComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTownBannersTest,
	"Mattekar.Rendering.TownBanners.PaintingOnBannerSlot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static UTexture* TextureOf(const UMaterialInterface* Material)
{
	UTexture* Texture = nullptr;
	if (Material) { Material->GetTextureParameterValue(FMaterialParameterInfo(TEXT("BaseColor")), Texture); }
	return Texture;
}

static float BannerScalarOf(const UMaterialInterface* Material, const TCHAR* Name)
{
	float Value = -1.0f;
	if (Material) { Material->GetScalarParameterValue(FMaterialParameterInfo(Name), Value); }
	return Value;
}

bool FAcTownBannersTest::RunTest(const FString& Parameters)
{
	for (const FSoftObjectPath& Path : AcTownBanners::AssetPaths())
	{
		const UTexture2D* Painting = Cast<UTexture2D>(Path.TryLoad());
		if (!TestNotNull(*Path.ToString(), Painting)) { return false; }
		TestTrue(TEXT("Painting is sRGB colour"), Painting->SRGB);
		// A runtime banner mesh has no streaming data: a streamed painting stays at a blurred low mip.
		TestTrue(TEXT("Painting stays resident"), Painting->NeverStream);
		TestTrue(TEXT("Painting is at most 1024 px"), Painting->GetSizeX() <= 1024 && Painting->GetSizeY() <= 1024);
	}
	TestFalse(TEXT("Holtburg keeps its own banner"), AcTownBanners::IsBannerSetup(AcTownBanners::HoltburgSetupId));
	UTexture* Arwic = Cast<UTexture>(AcTownBanners::PaintingPath(0x08000CF6).TryLoad());
	UMaterialInterface* Master = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentOpaque.M_RuntimeContentOpaque"));
	if (!TestNotNull(TEXT("Arwic painting"), Arwic) || !TestNotNull(TEXT("Runtime surface master"), Master)) { return false; }

	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	const auto MakeBanner = [World, Master](const TCHAR* ArtSlot, UMaterialInstanceDynamic*& OutNative)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMesh* Mesh = DuplicateObject<UStaticMesh>(
			LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")), GetTransientPackage());
		// The retail slot wears a runtime MID: the DAT texture, sampled at (u, 1 - v).
		OutNative = UMaterialInstanceDynamic::Create(Master, GetTransientPackage());
		OutNative->SetTextureParameterValue(TEXT("BaseColor"), UTexture2D::CreateTransient(4, 4));
		OutNative->SetScalarParameterValue(TEXT("VFlip"), 1.0f);
		Mesh->GetStaticMaterials().Reset();
		Mesh->GetStaticMaterials().Add(FStaticMaterial(OutNative, TEXT("surface_0x080001C8")));
		Mesh->GetStaticMaterials().Add(FStaticMaterial(OutNative, ArtSlot));
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->AddInstanceComponent(Source);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Mesh);
		Source->RegisterComponent();
		return Source;
	};

	UMaterialInstanceDynamic* Native = nullptr;
	UStaticMeshComponent* Source = MakeBanner(TEXT("surface_0x08000CF6"), Native);
	AcTownBanners::Attach(*Source, 0x02000290);
	TestNull(TEXT("Another setup is untouched"), Source->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	AcTownBanners::Attach(*Source, AcTownBanners::HoltburgSetupId);
	TestNull(TEXT("Holtburg's setup is untouched"), Source->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	AcTownBanners::Attach(*Source, 0x020006D7);
	AcTownBanners::Attach(*Source, 0x020006D7);
	UAcHoltburgPresentationComponent* Owner = Source->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (TestNotNull(TEXT("Banner owner"), Owner))
	{
		TestEqual(TEXT("One surface after repeat attachment"), Owner->Slots.Num(), 1);
		Owner->Present(true);
		UMaterialInterface* Remastered = Source->GetMaterial(1);
		TestTrue(TEXT("Remastered shows the town's painting"), TextureOf(Remastered) == Arwic);
		TestTrue(TEXT("The painting keeps the retail shading"), Remastered && Remastered->GetBaseMaterial() == Master->GetBaseMaterial());
		TestEqual(TEXT("The upright painting is not V-flipped"), BannerScalarOf(Remastered, TEXT("VFlip")), 0.0f);
		TestTrue(TEXT("The unrelated slot keeps its retail art"), Source->GetMaterial(0) == Native);
		Owner->Present(false);
		TestTrue(TEXT("Classic restores the retail banner"), Source->GetMaterial(1) == Native);
	}

	// A banner whose slot has no stable material yet (a fade the effects domain lost) waits, then binds.
	UMaterialInstanceDynamic* Waiting = nullptr;
	UStaticMeshComponent* Faded = MakeBanner(TEXT("surface_0x08000D62"), Waiting);
	AcTownBanners::PaintingPath(0x08000D62).TryLoad();
	Faded->SetMaterial(1, nullptr);
	Faded->GetStaticMesh()->GetStaticMaterials()[1].MaterialInterface = nullptr;
	AcTownBanners::Attach(*Faded, 0x020006E1);
	UAcTownBannerLoadComponent* Load = Faded->GetOwner()->FindComponentByClass<UAcTownBannerLoadComponent>();
	if (TestNotNull(TEXT("An unready banner waits"), Load))
	{
		TestNull(TEXT("Nothing replaced yet"), Faded->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
		Faded->SetMaterial(1, Waiting);
		Load->TickComponent(0.0f, LEVELTICK_All, nullptr);
		TestNotNull(TEXT("The banner binds once ready"), Faded->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
		TestFalse(TEXT("The waiting owner leaves"), IsValid(Load) && Load->IsRegistered());
	}

	UMaterialInstanceDynamic* Plain = nullptr;
	UStaticMeshComponent* Unrelated = MakeBanner(TEXT("surface_0x08000D13"), Plain);
	AcTownBanners::Attach(*Unrelated, 0x020006D7);
	TestNull(TEXT("A slot that is no town's art is untouched"), Unrelated->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	TestNull(TEXT("... and nothing waits for it"), Unrelated->GetOwner()->FindComponentByClass<UAcTownBannerLoadComponent>());
	// The support slot order varies by town. Holtburg's independent painting must survive the swap too.
	UMaterialInstanceDynamic* NativeFrame = nullptr;
	UMeshComponent* Founding = MakeBanner(TEXT("surface_0x08000D13"), NativeFrame);
	CastChecked<UStaticMeshComponent>(Founding)->GetStaticMesh()->GetStaticMaterials().Add(
		FStaticMaterial(NativeFrame, TEXT("surface_0x080001C9")));
	AcTownBanners::Attach(*Founding, AcTownBanners::HoltburgSetupId);
	UAcTownBannerFrameLoadComponent* FrameLoad = Founding->GetOwner()->FindComponentByClass<UAcTownBannerFrameLoadComponent>();
	if (TestNotNull(TEXT("Founding banner requests its shared frame"), FrameLoad))
	{
		FlushAsyncLoading();
		FrameLoad->TickComponent(0.f, LEVELTICK_All, nullptr);
		UAcHoltburgPresentationComponent* Frame = Founding->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (TestNotNull(TEXT("Loaded frame"), Frame))
		{
			AcTownBanners::Attach(*Founding, AcTownBanners::HoltburgSetupId);
			TestEqual(TEXT("One timber assembly"), Frame->Additions.Num(), 1);
			Frame->Present(true);
			TestTrue(TEXT("Both supports masked"), Founding->GetMaterial(0) != NativeFrame &&
				Founding->GetMaterial(0) == Founding->GetMaterial(2));
			TestTrue(TEXT("Cloth stays on its own slot"), Founding->GetMaterial(1) == NativeFrame);
			Frame->Present(false);
			TestTrue(TEXT("Native timber restored"), Founding->GetMaterial(0) == NativeFrame && Founding->GetMaterial(2) == NativeFrame);
		}
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
