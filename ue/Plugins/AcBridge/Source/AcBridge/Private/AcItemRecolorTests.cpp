#include "AcItemRecolor.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcRuntimeStaticMesh.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemRecolorRegionsTest,
	"AcBridge.Items.RecolorRegions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemRecolorRegionsTest::RunTest(const FString&)
{
	using AcItemRecolor::FRegions;
	// An 8x8 map: palette index 5 on the left half, 9 on the right, one unpaletted texel at (1, 1).
	AcItemReplacement::FRegionMap Map;
	Map.Size = 8;
	Map.BasePaletteId = 0x04000001;
	for (int32 Y = 0; Y < 8; ++Y)
	{
		for (int32 X = 0; X < 8; ++X)
		{
			Map.Indices.Add(X < 4 ? 5 : 9);
		}
	}
	Map.Indices[1 * 8 + 1] = AcItemReplacement::FRegionMap::NoIndex;
	TArray<FColor> Uniform;
	Uniform.Init(FColor(128, 128, 128), 64);
	FRegions Regions;
	if (!TestTrue(TEXT("the regions build"), AcItemRecolor::BuildRegions(Map, Uniform, 8, 8, Regions)))
	{
		return false;
	}
	TestEqual(TEXT("the local palette holds the map's indices in first-seen order"), Regions.PaletteIndices,
		TArray<uint16>({5, 9}));
	TestEqual(TEXT("the regions keep the map's palette"), Regions.BasePaletteId, 0x04000001u);
	TestEqual(TEXT("an unpaletted texel recolours nothing"), static_cast<int32>(Regions.Texels[1 * 8 + 1].First), 0);
	const AcItemRecolor::FRegionTexel& Inside = Regions.Texels[4 * 8 + 0];
	TestTrue(TEXT("a texel two from the border takes its own entry alone"),
		Inside.First == 1 && Inside.Second == 0 && Inside.Weight == 255);
	const AcItemRecolor::FRegionTexel& LeftEdge = Regions.Texels[4 * 8 + 3];
	TestTrue(FString::Printf(TEXT("the border blends, its own entry heavier (%d, %d, %d)"), LeftEdge.First, LeftEdge.Second,
		LeftEdge.Weight), LeftEdge.First == 1 && LeftEdge.Second == 2 && LeftEdge.Weight > 128 && LeftEdge.Weight < 250);
	const AcItemRecolor::FRegionTexel& RightEdge = Regions.Texels[4 * 8 + 4];
	TestTrue(TEXT("and from the other side the other entry is heavier"), RightEdge.First == 2 && RightEdge.Second == 1);

	// Where the authored colour changes at the border (brass beside dark wood), the tint stays on its own side.
	TArray<FColor> Edge;
	for (int32 Pixel = 0; Pixel < 64; ++Pixel)
	{
		Edge.Add(Pixel % 8 < 4 ? FColor(230, 200, 120) : FColor(20, 15, 10));
	}
	if (TestTrue(TEXT("the regions build over an authored edge"), AcItemRecolor::BuildRegions(Map, Edge, 8, 8, Regions)))
	{
		TestTrue(FString::Printf(TEXT("a tint does not cross an authored colour edge (%d)"), Regions.Texels[4 * 8 + 3].Weight),
			Regions.Texels[4 * 8 + 3].First == 1 && Regions.Texels[4 * 8 + 3].Weight >= 254);
	}

	// A palette shorter than an entry, or one that leaves an entry as it is, keeps the authored colour.
	const uint32 Default[] = {0xFF808080, 0xFF808080, 0xFF808080, 0xFF808080, 0xFF808080, 0xFFC08040};
	const uint32 Live[] = {0xFF808080, 0xFF808080, 0xFF808080, 0xFF808080, 0xFF808080, 0xFFC08040};
	const TArray<FLinearColor> Transforms = AcItemRecolor::BuildPaletteTransforms(Regions, Live, Default);
	if (TestEqual(TEXT("one transform per local entry"), Transforms.Num(), 2))
	{
		TestTrue(TEXT("an unchanged entry keeps the authored colour"),
			Transforms[0].Equals(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f), 1.0e-4f));
		TestTrue(TEXT("an entry past the palette keeps the authored colour"),
			Transforms[1].Equals(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f), 1.0e-4f));
	}
	const FLinearColor Authored(0.4f, 0.2f, 0.1f, 0.5f);
	TestTrue(TEXT("so a texel recoloured by it is unchanged"),
		AcItemRecolor::ApplyPalette(Authored, Regions, 4 * 8 + 0, Transforms).Equals(Authored, 1.0e-4f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemRecolorRenderTest,
	"Mattekar.Rendering.ItemReplacement.GpuRecolor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// An isolated preview world with a capture camera at the origin looking down +X, a quad filling its view (UV u runs
// left to right across the picture, v top to bottom), and a base-colour capture of it.
class FAcRecolorScene final
{
public:
	FAcRecolorScene()
	{
		UWorld::InitializationValues Initialization;
		Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
			.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
			.SetTransactional(false).CreateFXSystem(false);
		World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num,
			&Initialization);
		if (!World)
		{
			return;
		}
		World->SetShouldTick(false);
		GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	}

	~FAcRecolorScene()
	{
		if (World)
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}
	}

	bool Build(UMaterialInterface& Material, FString& OutError)
	{
		if (!World)
		{
			OutError = TEXT("no preview world");
			return false;
		}
		FAcRuntimeStaticMeshData Data;
		constexpr float HalfSize = 100.0f;
		for (const FVector2f Corner : {FVector2f(0, 0), FVector2f(1, 0), FVector2f(1, 1), FVector2f(0, 1)})
		{
			FAcRuntimeStaticMeshVertex& Vertex = Data.Vertices.AddDefaulted_GetRef();
			Vertex.Position = FVector3f(0.0f, (Corner.X * 2.0f - 1.0f) * HalfSize, (1.0f - Corner.Y * 2.0f) * HalfSize);
			Vertex.Normal = FVector3f(-1.0f, 0.0f, 0.0f);
			Vertex.Uv = Corner;
		}
		Data.Indices = {0, 1, 2, 0, 2, 3};
		FAcRuntimeStaticMeshSection& Section = Data.Sections.AddDefaulted_GetRef();
		Section.IndexCount = 6;
		UStaticMesh* Mesh = FAcRuntimeStaticMesh::CreateTransient(World, Data, &Material, OutError);
		if (!Mesh)
		{
			return false;
		}
		AActor* Actor = World->SpawnActor<AActor>();
		Quad = NewObject<UStaticMeshComponent>(Actor);
		Quad->SetStaticMesh(Mesh);
		Actor->SetRootComponent(Quad);
		Quad->RegisterComponent();
		Quad->SetWorldLocation(FVector(100.0, 0.0, 0.0));
		AActor* CameraActor = World->SpawnActor<AActor>();
		Camera = NewObject<USceneCaptureComponent2D>(CameraActor);
		CameraActor->SetRootComponent(Camera);
		Camera->bCaptureEveryFrame = false;
		Camera->bCaptureOnMovement = false;
		Camera->CaptureSource = ESceneCaptureSource::SCS_BaseColor;
		Camera->FOVAngle = 60.0f;
		Camera->TextureTarget = NewObject<UTextureRenderTarget2D>(Camera);
		Camera->TextureTarget->ClearColor = FLinearColor::Black;
		Camera->TextureTarget->InitCustomFormat(Size, Size, PF_FloatRGBA, true);
		Camera->TextureTarget->UpdateResourceImmediate(true);
		Camera->RegisterComponent();
		return true;
	}

	/** The base colour the quad draws in Material at UV u (v 0.5). */
	FLinearColor Sample(UMaterialInterface& Material, float U)
	{
		Quad->SetMaterial(0, &Material);
		World->SendAllEndOfFrameUpdates();
		FlushRenderingCommands();
		Camera->CaptureScene();
		FlushRenderingCommands();
		TArray<FLinearColor> Pixels;
		FTextureRenderTargetResource* Target = Camera->TextureTarget->GameThread_GetRenderTargetResource();
		if (!Target || !Target->ReadLinearColorPixels(Pixels) || Pixels.Num() != Size * Size)
		{
			return FLinearColor::Transparent;
		}
		// The quad spans 200 cm at 100 cm: tan(30 deg) x 100 of it either side of the centre fills the picture.
		const float Visible = FMath::Tan(FMath::DegreesToRadians(30.0f));
		const float Screen = FMath::Clamp(0.5f + (U * 2.0f - 1.0f) / (2.0f * Visible), 0.0f, 0.999f);
		return Pixels[(Size / 2) * Size + FMath::FloorToInt32(Screen * Size)];
	}

private:
	static constexpr int32 Size = 32;
	UWorld* World = nullptr;
	UStaticMeshComponent* Quad = nullptr;
	USceneCaptureComponent2D* Camera = nullptr;
};
}

// A Width x 1 sRGB texture of Colors, sampled without filtering, as a payload base colour.
static UTexture2D* AcRecolorTestBaseColor(TConstArrayView<FColor> Colors)
{
	UTexture2D* Texture = UTexture2D::CreateTransient(Colors.Num(), 1, PF_B8G8R8A8);
	Texture->SRGB = true;
	Texture->Filter = TF_Nearest;
	FMemory::Memcpy(Texture->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE), Colors.GetData(),
		Colors.Num() * sizeof(FColor));
	Texture->GetPlatformData()->Mips[0].BulkData.Unlock();
	Texture->UpdateResource();
	return Texture;
}

bool FAcItemRecolorRenderTest::RunTest(const FString&)
{
	// The shader (AcItemRecolor.ush, in the PBR master) draws what AcItemRecolor's CPU mirror computes: the palette
	// tint, the alias hue shift and the surface swap, each over the payload's own base colour.
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the drawn recolour is skipped"));
		return true;
	}
	UMaterialInterface* Master = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/M_CreaturePilotPbr.M_CreaturePilotPbr"));
	if (!TestNotNull(TEXT("the PBR master"), Master) ||
		!TestTrue(TEXT("draws the recolour (rebuild it with build_creature_pilot_material.py)"),
			AcItemRecolor::DrawsRecolor(*Master)))
	{
		return false;
	}
	const FColor Left(200, 120, 60);
	const FColor Right(40, 90, 200);
	UTexture2D* BaseColor = AcRecolorTestBaseColor({Left, Right});
	const auto MakeMaterial = [Master, BaseColor]()
	{
		TStrongObjectPtr<UMaterialInstanceDynamic> Material(
			UMaterialInstanceDynamic::Create(Master, GetTransientPackage()));
		Material->SetTextureParameterValue(TEXT("BaseColor"), BaseColor);
		return Material;
	};

	// The palette: one entry over the whole map, a grey default turned red.
	AcItemReplacement::FRegionMap Map;
	Map.Size = 4;
	Map.Indices.Init(0, 16);
	TArray<FColor> Guide;
	Guide.Init(Left, 16);
	AcItemRecolor::FRegions Regions;
	TestTrue(TEXT("the regions build"), AcItemRecolor::BuildRegions(Map, Guide, 4, 4, Regions));
	const uint32 Default[] = {0xFF808080};
	const uint32 Live[] = {0xFFC02020};
	const TArray<FLinearColor> Transforms = AcItemRecolor::BuildPaletteTransforms(Regions, Live, Default);
	float IndexScale = 0.0f;
	UTexture2D* RegionsTexture = AcItemRecolor::CreateRegionsTexture(Regions, IndexScale);
	const TStrongObjectPtr<UMaterialInstanceDynamic> Palette = MakeMaterial();
	AcItemRecolor::SetPalette(*Palette, RegionsTexture, IndexScale, AcItemRecolor::CreatePaletteTexture(Transforms));
	const FLinearColor ExpectedPalette = AcItemRecolor::ApplyPalette(FLinearColor(Left), Regions, 0, Transforms);

	// The hue: the left colour's hue turned 120 degrees.
	const float LeftHue = FLinearColor(Left.R / 255.0f, Left.G / 255.0f, Left.B / 255.0f).LinearRGBToHSV().R;
	const AcItemReplacement::FSurfaceTint Tint{LeftHue, FMath::Fmod(LeftHue + 120.0f, 360.0f)};
	const TStrongObjectPtr<UMaterialInstanceDynamic> Hue = MakeMaterial();
	AcItemRecolor::SetHue(*Hue, AcItemRecolor::CreateHueTexture(TArray<uint8>({1, 1}), 2, 1),
		AcItemRecolor::CreateHueTableTexture({Tint}));
	FColor Shifted = Left;
	AcItemRecolor::ShiftHue(Shifted, Tint);

	// The swap: every pixel draws the right one.
	const TStrongObjectPtr<UMaterialInstanceDynamic> Swap = MakeMaterial();
	AcItemRecolor::SetSwap(*Swap, AcItemRecolor::CreateSwapTexture(TArray<int32>({1, 1}), 2, 1));

	const TStrongObjectPtr<UMaterialInstanceDynamic> Plain = MakeMaterial();
	const TSharedRef<FAcRecolorScene> Scene = MakeShared<FAcRecolorScene>();
	FString Error;
	if (!TestTrue(*FString::Printf(TEXT("the scene builds (%s)"), *Error), Scene->Build(*Plain, Error)))
	{
		return false;
	}
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	FlushRenderingCommands();
	// A first draw can request permutations after the flush: draw each once before measuring.
	for (UMaterialInterface* Material : {Plain.Get(), Palette.Get(), Hue.Get(), Swap.Get()})
	{
		Scene->Sample(*Material, 0.25f);
	}
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	AddCommand(new FFunctionLatentCommand([this, Scene, Plain, Palette, Hue, Swap, ExpectedPalette, Shifted, Left, Right,
		bWaitedForFrame = false]() mutable
	{
		if (!bWaitedForFrame)
		{
			// Collect across the latent frame so unrooted transient MIDs/textures fail deterministically (#9848).
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			bWaitedForFrame = true;
			return false;
		}
		// The G-buffer keeps eight bits a channel.
		constexpr float Tolerance = 0.02f;
		const auto Check = [this](const TCHAR* What, const FLinearColor& Actual, const FLinearColor& Expected)
		{
			TestTrue(FString::Printf(TEXT("%s: drawn %s, expected %s"), What, *Actual.ToString(), *Expected.ToString()),
				FMath::IsNearlyEqual(Actual.R, Expected.R, Tolerance) && FMath::IsNearlyEqual(Actual.G, Expected.G, Tolerance) &&
				FMath::IsNearlyEqual(Actual.B, Expected.B, Tolerance));
		};
		Check(TEXT("without a layer the base colour draws as authored"), Scene->Sample(*Plain, 0.25f), FLinearColor(Left));
		Check(TEXT("the palette tint draws the CPU mirror's colour"), Scene->Sample(*Palette, 0.25f), ExpectedPalette);
		Check(TEXT("the hue shift draws the CPU mirror's colour"), Scene->Sample(*Hue, 0.25f), FLinearColor(Shifted));
		Check(TEXT("the swap draws the pixel it names"), Scene->Sample(*Swap, 0.25f), FLinearColor(Right));
		Check(TEXT("and leaves the pixel that names itself"), Scene->Sample(*Swap, 0.75f), FLinearColor(Right));
		return true;
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcCreatureMarkingsRenderTest,
	"Mattekar.Rendering.CreaturePilot.Markings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static float AcMarkingsTestLuma(const FLinearColor& Color)
{
	return 0.2126f * Color.R + 0.7152f * Color.G + 0.0722f * Color.B;
}

bool FAcCreatureMarkingsRenderTest::RunTest(const FString&)
{
	// The PBR master draws a variant's markings overlay (AcCreaturePilotMarkings.cpp: MarkingsMap, MarkingsStrength,
	// MarkingsDetailLuma) over the skin of the region mask. A master rebuilt without that stage once dropped every
	// creature's tattoos while the runtime still painted them.
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the drawn markings are skipped"));
		return true;
	}
	UMaterialInterface* Master = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/M_CreaturePilotPbr.M_CreaturePilotPbr"));
	if (!TestNotNull(TEXT("the PBR master"), Master))
	{
		return false;
	}
	// Skin on the left half, cloth on the right; one opaque mark over both.
	const FColor Skin(200, 120, 60);
	const FColor Cloth(40, 90, 200);
	const FColor Mark(30, 200, 90);
	UTexture2D* BaseColor = AcRecolorTestBaseColor({Skin, Cloth});
	UTexture2D* Regions = AcRecolorTestBaseColor({FColor(255, 0, 0), FColor(0, 255, 0)});
	UTexture2D* Marks = AcRecolorTestBaseColor({Mark, Mark});
	const float SkinLuma = AcMarkingsTestLuma(FLinearColor(Skin));
	const auto MakeMaterial = [Master, BaseColor, Regions, Marks, SkinLuma](float Strength, float DetailLuma)
	{
		TStrongObjectPtr<UMaterialInstanceDynamic> Material(
			UMaterialInstanceDynamic::Create(Master, GetTransientPackage()));
		Material->SetTextureParameterValue(TEXT("BaseColor"), BaseColor);
		Material->SetTextureParameterValue(TEXT("RegionMask"), Regions);
		Material->SetTextureParameterValue(TEXT("MarkingsMap"), Marks);
		Material->SetScalarParameterValue(TEXT("MarkingsStrength"), Strength);
		Material->SetScalarParameterValue(TEXT("MarkingsDetailLuma"), DetailLuma);
		return Material;
	};
	const TStrongObjectPtr<UMaterialInstanceDynamic> Painted = MakeMaterial(1.0f, SkinLuma);
	const TStrongObjectPtr<UMaterialInstanceDynamic> Hidden = MakeMaterial(0.0f, SkinLuma);
	// The skin 1.25x as bright as the body's mean: the mark keeps that grain.
	const TStrongObjectPtr<UMaterialInstanceDynamic> Grain = MakeMaterial(1.0f, SkinLuma / 1.25f);
	const TSharedRef<FAcRecolorScene> Scene = MakeShared<FAcRecolorScene>();
	FString Error;
	if (!TestTrue(*FString::Printf(TEXT("the scene builds (%s)"), *Error), Scene->Build(*Painted, Error)))
	{
		return false;
	}
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	FlushRenderingCommands();
	for (UMaterialInterface* Material : {Painted.Get(), Hidden.Get(), Grain.Get()})
	{
		Scene->Sample(*Material, 0.25f);
	}
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	AddCommand(new FFunctionLatentCommand([this, Scene, Painted, Hidden, Grain, Skin, Cloth, Mark,
		bWaitedForFrame = false]() mutable
	{
		if (!bWaitedForFrame)
		{
			// Collect across the latent frame so unrooted transient MIDs/textures fail deterministically (#9848).
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			bWaitedForFrame = true;
			return false;
		}
		constexpr float Tolerance = 0.02f;
		const auto Check = [this](const TCHAR* What, const FLinearColor& Actual, const FLinearColor& Expected)
		{
			TestTrue(FString::Printf(TEXT("%s: drawn %s, expected %s"), What, *Actual.ToString(), *Expected.ToString()),
				FMath::IsNearlyEqual(Actual.R, Expected.R, Tolerance) && FMath::IsNearlyEqual(Actual.G, Expected.G, Tolerance) &&
				FMath::IsNearlyEqual(Actual.B, Expected.B, Tolerance));
		};
		Check(TEXT("a mark draws its colour over the skin (rebuild the master with build_creature_pilot_material.py)"),
			Scene->Sample(*Painted, 0.25f), FLinearColor(Mark));
		Check(TEXT("and leaves the cloth"), Scene->Sample(*Painted, 0.75f), FLinearColor(Cloth));
		Check(TEXT("hidden markings leave the skin"), Scene->Sample(*Hidden, 0.25f), FLinearColor(Skin));
		Check(TEXT("a mark keeps the authored grain"), Scene->Sample(*Grain, 0.25f), FLinearColor(Mark) * 1.25f);
		return true;
	}));
	return true;
}

#endif
