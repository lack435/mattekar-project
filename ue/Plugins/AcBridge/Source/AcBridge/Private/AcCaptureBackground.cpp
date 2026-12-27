#include "AcCaptureBackground.h"

#include "AcCaptureShowFlags.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "ImageCore.h"
#include "MaterialShared.h"
#include "Materials/MaterialInterface.h"
#include "Particles/ParticleSystemComponent.h"
#include "TextureResource.h"
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AcCaptureStreaming.h"
#include "AcItemStudioCapture.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "ImageUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "SceneInterface.h"
#endif

/** Under every cut-out pixel, so a viewer that ignores alpha shows a clean background. */
static const FColor GAcCutOutGround(128, 128, 128, 0);

bool AcCaptureBackgroundShare(USceneCaptureComponent2D& Capture, UTextureRenderTarget2D& Scratch, int64 PixelCount,
	TArray<float>& OutShare)
{
	OutShare.Reset();
	// The scene colour's alpha is how much of the (black) background the scene lets through.
	Capture.TextureTarget = &Scratch;
	Capture.CaptureSource = SCS_SceneColorHDR;
	Capture.CaptureScene();
	TArray<FLinearColor> SceneColor;
	FTextureRenderTargetResource* Resource = Scratch.GameThread_GetRenderTargetResource();
	if (!Resource || !Resource->ReadLinearColorPixels(SceneColor) || SceneColor.Num() != PixelCount)
	{
		return false;
	}
	OutShare.SetNumUninitialized(SceneColor.Num());
	for (int32 Index = 0; Index < SceneColor.Num(); ++Index)
	{
		OutShare[Index] = FMath::Clamp(SceneColor[Index].A, 0.0f, 1.0f);
	}
	return true;
}

/**
 * The tonemapper's grain quantization dithers black up a step (13 in the 8-bit picture) on about a tenth of the
 * empty background, so it is not quite black: light at or below this is not a glow.
 */
static constexpr uint8 GAcLitNoiseFloor = 16;

/**
 * A lit picture is its surfaces laid over a black background, so each pixel's light already carries its opacity:
 * straight alpha divides it back out, in linear light (the picture is display encoded). A glow (light added over
 * what is behind) can be brighter than its opacity allows; its alpha rises until the light fits, so it still shows
 * over transparency.
 */
static void AcCutOutLit(TArrayView64<FColor> Pixels, TConstArrayView64<float> Share, bool bSrgb)
{
	for (int64 Index = 0; Index < Pixels.Num(); ++Index)
	{
		const FColor& Pixel = Pixels[Index];
		const FLinearColor Light = bSrgb ? FLinearColor::FromSRGBColor(Pixel) : Pixel.ReinterpretAsLinear();
		const bool bGlows = FMath::Max3(Pixel.R, Pixel.G, Pixel.B) > GAcLitNoiseFloor;
		const float Alpha = FMath::Min(1.0f,
			FMath::Max(1.0f - Share[Index], bGlows ? FMath::Max3(Light.R, Light.G, Light.B) : 0.0f));
		if (Alpha < 0.5f / 255.0f)
		{
			Pixels[Index] = GAcCutOutGround;
			continue;
		}
		const FLinearColor Straight(FMath::Min(1.0f, Light.R / Alpha), FMath::Min(1.0f, Light.G / Alpha),
			FMath::Min(1.0f, Light.B / Alpha));
		FColor Out = bSrgb ? Straight.ToFColorSRGB() : Straight.ToFColor(false);
		Out.A = static_cast<uint8>(FMath::RoundToInt32(Alpha * 255.0f));
		Pixels[Index] = Out;
	}
}

bool AcCutOutBackground(USceneCaptureComponent2D& Capture, UTextureRenderTarget2D& Scratch, double FarthestSubjectDepth,
	FImage& InOutPicture)
{
	TArrayView64<FColor> Pixels = InOutPicture.AsBGRA8();
	if (Capture.CaptureSource == SCS_FinalColorLDR)
	{
		TArray<float> Share;
		if (!AcCaptureBackgroundShare(Capture, Scratch, Pixels.Num(), Share))
		{
			return false;
		}
		AcCutOutLit(Pixels, Share, InOutPicture.GammaSpace == EGammaSpace::sRGB);
		return true;
	}
	Capture.TextureTarget = &Scratch;
	Capture.CaptureSource = SCS_SceneDepth;
	Capture.CaptureScene();
	TArray<FLinearColor> Depths;
	FTextureRenderTargetResource* Resource = Scratch.GameThread_GetRenderTargetResource();
	if (!Resource || !Resource->ReadLinearColorPixels(Depths) || Depths.Num() != Pixels.Num())
	{
		return false;
	}
	for (int64 Index = 0; Index < Pixels.Num(); ++Index)
	{
		Pixels[Index] = Depths[Index].R > FarthestSubjectDepth ? GAcCutOutGround
			: FColor(Pixels[Index].R, Pixels[Index].G, Pixels[Index].B, 255);
	}
	return true;
}

static bool AcDrawsTranslucentSurface(const UPrimitiveComponent& Component)
{
	if (Component.IsA<UFXSystemComponent>())
	{
		return false;
	}
	TArray<UMaterialInterface*> Materials;
	Component.GetUsedMaterials(Materials);
	for (const UMaterialInterface* Material : Materials)
	{
		if (Material && IsTranslucentBlendMode(*Material))
		{
			return true;
		}
	}
	return false;
}

bool AcSetNeutralCaptureSource(USceneCaptureComponent2D& Capture, UTextureRenderTarget2D& Color,
	TConstArrayView<UPrimitiveComponent*> Subject)
{
	bool bTranslucent = false;
	for (const UPrimitiveComponent* Component : Subject)
	{
		bTranslucent = bTranslucent || (Component && AcDrawsTranslucentSurface(*Component));
	}
	// Without lighting the view is the unlit view mode, which also turns exposure off (IsAutoExposureDebugMode);
	// without the tonemapper the final colour is only gamma encoded (BuildCommonPermutationDomain), by the target's
	// display gamma: 2.2 for an 8-bit target, whose sRGB write then encodes it a second time and washes the colour
	// out toward white. A display gamma of 1 leaves the one encoding to the target. (A Shipping build fixes the
	// tonemapper on; these captures are editor and development tooling.)
	const FAcCaptureShowFlag NeutralFlags[] = {{TEXT("Lighting"), false}, {TEXT("Tonemapper"), !bTranslucent}};
	AcSetCaptureShowFlags(Capture, NeutralFlags);
	Capture.CaptureSource = bTranslucent ? SCS_FinalColorLDR : SCS_BaseColor;
	if (bTranslucent)
	{
		Color.TargetGamma = 1.0f;
	}
	return bTranslucent;
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCaptureBackgroundCutOutTest,
	"Mattekar.Capture.BackgroundCutOut",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

// A translucent surface with nothing behind it writes no depth, yet a lit cut-out keeps it at partial alpha rather
// than cutting it away as background (#3152); a neutral capture keeps its colour too (#4950); the base colour view
// keeps cutting out by depth.
bool FAcCaptureBackgroundCutOutTest::RunTest(const FString&)
{
	UMaterialInterface* Master = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentTranslucent.M_RuntimeContentTranslucent"));
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("the translucent runtime master loads"), Master) || !TestNotNull(TEXT("the cube loads"), Cube))
	{
		return false;
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	// A half-clear red crystal, lit by its own glow so the test needs no lights.
	UMaterialInstanceDynamic* Crystal = UMaterialInstanceDynamic::Create(Master, World);
	Crystal->SetVectorParameterValue(TEXT("BaseColorFactor"), FLinearColor::Red);
	Crystal->SetScalarParameterValue(TEXT("HasTexture"), 0.0f);
	Crystal->SetScalarParameterValue(TEXT("EmissiveScale"), 1.0f);
	Crystal->SetScalarParameterValue(TEXT("OpacityScale"), 0.5f);
	FString Error;
	if (!TestTrue(FString::Printf(TEXT("the crystal material is ready (%s)"), *Error),
		AcPrepareStudioMaterial(*Crystal, World->Scene ? World->Scene->GetShaderPlatform() : GMaxRHIShaderPlatform, Error)))
	{
		return false;
	}
	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags |= RF_Transient;
	AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator, Parameters);
	UStaticMeshComponent* Component = Actor ? Actor->GetStaticMeshComponent() : nullptr;
	AActor* CaptureActor = World->SpawnActor<AActor>(Parameters);
	if (!TestNotNull(TEXT("the crystal is placed"), Component) || !TestNotNull(TEXT("the camera is placed"), CaptureActor))
	{
		return false;
	}
	Component->SetMobility(EComponentMobility::Movable);
	Component->SetStaticMesh(Cube);
	Component->SetMaterial(0, Crystal);
	USceneCaptureComponent2D* Capture = NewObject<USceneCaptureComponent2D>(CaptureActor, NAME_None, RF_Transient);
	CaptureActor->SetRootComponent(Capture);
	Capture->bCaptureEveryFrame = false;
	Capture->bCaptureOnMovement = false;
	Capture->RegisterComponent();
	Capture->bAlwaysPersistRenderingState = true;
	Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
	Capture->ShowOnlyComponent(Component);
	Capture->FOVAngle = 30.0f;
	Capture->ShowFlags.SetTemporalAA(false);
	Capture->ShowFlags.SetMotionBlur(false);
	Capture->ShowFlags.SetBloom(false);
	Capture->ShowFlags.SetEyeAdaptation(false);
	Capture->PostProcessSettings.bOverride_AutoExposureMethod = true;
	Capture->PostProcessSettings.AutoExposureMethod = AEM_Manual;
	Capture->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	Capture->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
	Capture->SetWorldLocationAndRotation(FVector(-400.0, 0.0, 0.0), FRotator::ZeroRotator);
	constexpr int32 Size = 128;
	UTextureRenderTarget2D* Picture = NewObject<UTextureRenderTarget2D>(Capture, NAME_None, RF_Transient);
	Picture->InitCustomFormat(Size, Size, PF_B8G8R8A8, false);
	UTextureRenderTarget2D* Scratch = NewObject<UTextureRenderTarget2D>(Capture, NAME_None, RF_Transient);
	Scratch->InitCustomFormat(Size, Size, PF_A32B32G32R32F, true);
	const auto Shoot = [&](ESceneCaptureSource Source, FImage& OutShot)
	{
		Capture->TextureTarget = Picture;
		Capture->CaptureSource = Source;
		if (!AcWaitForCapturePipelines(*Capture))
		{
			return false;
		}
		// The first capture of a fresh view state can come back unexposed; discard one.
		Capture->CaptureScene();
		if (!AcWaitForCapturePipelines(*Capture))
		{
			return false;
		}
		Capture->CaptureScene();
		return FImageUtils::GetRenderTargetImage(Picture, OutShot) && OutShot.Format == ERawImageFormat::BGRA8;
	};
	constexpr int64 CentreIndex = static_cast<int64>(Size / 2) * Size + Size / 2;

	FImage Lit;
	if (!TestTrue(TEXT("the lit crystal is captured"), Shoot(SCS_FinalColorLDR, Lit)))
	{
		return false;
	}
	const FColor Before = Lit.AsBGRA8()[CentreIndex];
	if (!TestTrue(TEXT("the lit crystal is cut out"), AcCutOutBackground(*Capture, *Scratch, 450.0, Lit)))
	{
		return false;
	}
	FColor Centre = Lit.AsBGRA8()[CentreIndex];
	TestTrue(FString::Printf(TEXT("the crystal stays, partly clear (centre %s)"), *Centre.ToString()),
		Centre.A > 40 && Centre.A < 230);
	TestTrue(FString::Printf(TEXT("the crystal keeps its colour (centre %s)"), *Centre.ToString()), Centre.R > Centre.G + 40);
	// Laid back over black in linear light, the cut-out crystal is the picture it came from.
	const bool bSrgb = Lit.GammaSpace == EGammaSpace::sRGB;
	const FLinearColor Straight = bSrgb ? FLinearColor::FromSRGBColor(Centre) : Centre.ReinterpretAsLinear();
	const FLinearColor Original = bSrgb ? FLinearColor::FromSRGBColor(Before) : Before.ReinterpretAsLinear();
	const FLinearColor OverBlack = Straight * (Centre.A / 255.0f);
	TestTrue(FString::Printf(TEXT("over black the crystal is unchanged (was %s, cut out %s)"), *Before.ToString(),
		*Centre.ToString()), FMath::IsNearlyEqual(OverBlack.R, Original.R, 0.02f) &&
		FMath::IsNearlyEqual(OverBlack.G, Original.G, 0.02f) && FMath::IsNearlyEqual(OverBlack.B, Original.B, 0.02f));
	// The whole top row is empty background: the tonemapper's dither must not leave a faint veil over it.
	int32 Veiled = 0;
	for (int32 X = 0; X < Size; ++X)
	{
		Veiled += Lit.AsBGRA8()[X].A != 0 ? 1 : 0;
	}
	TestEqual(TEXT("empty background is transparent"), Veiled, 0);

	// Neutral: the G-buffer has no translucent surfaces, so the crystal is captured unlit and keeps its own colour
	// (#4950). No glow this time, so the colour seen is its base colour, not its emission.
	Crystal->SetScalarParameterValue(TEXT("EmissiveScale"), 0.0f);
	const TArray<UPrimitiveComponent*> Subject{Component};
	TestTrue(TEXT("a translucent subject is captured unlit"), AcSetNeutralCaptureSource(*Capture, *Picture, Subject));
	FImage Neutral;
	if (!TestTrue(TEXT("the neutral crystal is captured and cut out"), Shoot(Capture->CaptureSource, Neutral) &&
		AcCutOutBackground(*Capture, *Scratch, 450.0, Neutral)))
	{
		return false;
	}
	Centre = Neutral.AsBGRA8()[CentreIndex];
	// Half clear and pure red: encoded once, not washed toward white by a second gamma encoding.
	TestTrue(FString::Printf(TEXT("the neutral crystal is half clear (centre %s)"), *Centre.ToString()),
		Centre.A > 110 && Centre.A < 150);
	TestTrue(FString::Printf(TEXT("the neutral crystal is its base colour, not black or washed out (centre %s)"),
		*Centre.ToString()), Centre.R > 230 && Centre.G < 60 && Centre.B < 60);

	// Base colour has no translucent surfaces: an opaque cube is cut out by depth.
	Component->SetMaterial(0, nullptr);
	TestFalse(TEXT("an opaque subject reads its base colour"), AcSetNeutralCaptureSource(*Capture, *Picture, Subject));
	TestEqual(TEXT("the opaque source is the G-buffer's base colour"), Capture->CaptureSource.GetValue(), SCS_BaseColor);
	FImage BaseColor;
	if (!TestTrue(TEXT("the opaque cube's base colour is captured and cut out"), Shoot(SCS_BaseColor, BaseColor) &&
		AcCutOutBackground(*Capture, *Scratch, 450.0, BaseColor)))
	{
		return false;
	}
	Centre = BaseColor.AsBGRA8()[CentreIndex];
	const FColor Corner = BaseColor.AsBGRA8()[0];
	TestEqual(TEXT("an opaque surface is opaque"), Centre.A, static_cast<uint8>(255));
	TestEqual(TEXT("empty background is transparent"), Corner.A, static_cast<uint8>(0));
	return true;
}
#endif
