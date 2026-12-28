#include "AcCaptureBackground.h"
#include "AcCaptureShowFlags.h"
#include "AcCaptureStreaming.h"
#include "AcPortalRig.h"
#include "AcSeasonAssets.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcTeleportGate.h"
#include "Components/PointLightComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#if WITH_EDITOR
#include "AcItemStudioCapture.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "SceneInterface.h"
#endif

// UpdateShowFlags is protected; re-setting the settings runs it the way OnRegister does on a global
// component re-register (a scalability or material-quality change, r.CustomDepth).
static void ReregisterShowFlags(USceneCaptureComponent& Capture)
{
	const TArray<FEngineShowFlagsSetting> Settings = Capture.GetShowFlagSettings();
	Capture.SetShowFlagSettings(Settings);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPortalCaptureShowFlagsSurviveReregisterTest,
	"Mattekar.Rendering.Portal.CaptureShowFlagsSurviveReregister",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #7468: the portal capture keeps its sky, fog and world-lighting features off through a re-register.
bool FAcPortalCaptureShowFlagsSurviveReregisterTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AAcPortalRig* Rig = World->SpawnActor<AAcPortalRig>();
	if (!TestNotNull(TEXT("rig"), Rig) || !TestNotNull(TEXT("capture"), Rig->Capture.Get()))
	{
		return false;
	}
	USceneCaptureComponent2D& Capture = *Rig->Capture;
	// The rig's capture is registered, so this is the OnRegister a global re-register (r.CustomDepth) runs.
	Capture.ReregisterComponent();
	TestFalse(TEXT("atmosphere stays off"), static_cast<bool>(Capture.ShowFlags.Atmosphere));
	TestFalse(TEXT("fog stays off"), static_cast<bool>(Capture.ShowFlags.Fog));
	TestFalse(TEXT("volumetric fog stays off"), static_cast<bool>(Capture.ShowFlags.VolumetricFog));
	TestFalse(TEXT("clouds stay off"), static_cast<bool>(Capture.ShowFlags.Cloud));
	TestFalse(TEXT("sky lighting stays off"), static_cast<bool>(Capture.ShowFlags.SkyLighting));
	TestFalse(TEXT("dynamic shadows stay off"), static_cast<bool>(Capture.ShowFlags.DynamicShadows));
	TestFalse(TEXT("Lumen GI stays off"), static_cast<bool>(Capture.ShowFlags.LumenGlobalIllumination));
	TestFalse(TEXT("Lumen reflections stay off"), static_cast<bool>(Capture.ShowFlags.LumenReflections));
	TestFalse(TEXT("ambient occlusion stays off"), static_cast<bool>(Capture.ShowFlags.AmbientOcclusion));
	TestFalse(TEXT("reflections stay off"), static_cast<bool>(Capture.ShowFlags.ReflectionEnvironment));
	TestTrue(TEXT("lighting itself stays on"), static_cast<bool>(Capture.ShowFlags.Lighting));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNeutralCaptureSourceSurvivesReregisterTest,
	"Mattekar.Capture.NeutralSourceSurvivesReregister",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #7468: the object shot's and creature reference's neutral capture stays unlit through a re-register.
bool FAcNeutralCaptureSourceSurvivesReregisterTest::RunTest(const FString&)
{
	TStrongObjectPtr<USceneCaptureComponent2D> Capture(NewObject<USceneCaptureComponent2D>(GetTransientPackage()));
	TStrongObjectPtr<UTextureRenderTarget2D> Color(NewObject<UTextureRenderTarget2D>(GetTransientPackage()));
	TestFalse(TEXT("a subject with no translucent surface reads its base colour"),
		AcSetNeutralCaptureSource(*Capture, *Color, {}));
	ReregisterShowFlags(*Capture);
	TestFalse(TEXT("lighting stays off"), static_cast<bool>(Capture->ShowFlags.Lighting));
	// The base colour view is never tonemapped; the setting stays as set all the same.
	TestTrue(TEXT("the tonemapper stays as set"), static_cast<bool>(Capture->ShowFlags.Tonemapper));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPortalAuthoredTunnelKeyLightTest,
	"Mattekar.Rendering.Portal.AuthoredTunnelHasNoKeyLight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #7468: the emissive authored tunnel takes no key light, by the light itself rather than the capture's
// DirectLighting show flag, which a Shipping build fixes on. Classic keeps its key.
bool FAcPortalAuthoredTunnelKeyLightTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AAcPortalRig* Rig = World->SpawnActor<AAcPortalRig>();
	if (!TestNotNull(TEXT("rig"), Rig) || !TestNotNull(TEXT("key light"), Rig->KeyLight.Get()))
	{
		return false;
	}
	TStrongObjectPtr<UAcTeleportGate> Gate(NewObject<UAcTeleportGate>());
	Gate->bPortalTunnelAuthored = true;
	Gate->UpdatePortalTunnelLighting(*Rig, Rig->Tunnel);
	TestFalse(TEXT("the authored tunnel's key light is out"), Rig->KeyLight->IsVisible());
	Gate->bPortalTunnelAuthored = false;
	Gate->UpdatePortalTunnelLighting(*Rig, Rig->Tunnel);
	TestTrue(TEXT("Classic's key light is on"), Rig->KeyLight->IsVisible());
	TestTrue(TEXT("the capture's direct lighting is left on"), static_cast<bool>(Rig->Capture->ShowFlags.DirectLighting));
	return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPortalCaptureIgnoresWorldPostProcessTest,
	"Mattekar.Rendering.Portal.CaptureIgnoresWorldPostProcess",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

// #7468: the reveal's unbound world warp reaches the portal capture too, which would warp the live portal
// a second time. #8117: so does the season's unbound grade, which washed the tunnel pale in Winter. The
// capture neutralises both in every build, since a Shipping build cannot turn the PostProcessMaterial show
// flag off.
bool FAcPortalCaptureIgnoresWorldPostProcessTest::RunTest(const FString&)
{
	UMaterialInterface* Master = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentTranslucent.M_RuntimeContentTranslucent"));
	UMaterialInterface* WarpMaster = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/M_AcPortalWarp.M_AcPortalWarp"));
	UMaterialInterface* GradeMaster = LoadObject<UMaterialInterface>(nullptr, AcSeasonAssets::WinterGradeMaterial);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("the runtime master loads"), Master) || !TestNotNull(TEXT("the warp loads"), WarpMaster) ||
		!TestNotNull(TEXT("the winter grade loads"), GradeMaster) || !TestNotNull(TEXT("the cube loads"), Cube))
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
	const EShaderPlatform Platform = World->Scene ? World->Scene->GetShaderPlatform() : GMaxRHIShaderPlatform;
	// A glowing red cube off the view's centre, so a radial warp moves its edges.
	UMaterialInstanceDynamic* Glow = UMaterialInstanceDynamic::Create(Master, World);
	Glow->SetVectorParameterValue(TEXT("BaseColorFactor"), FLinearColor::Red);
	Glow->SetScalarParameterValue(TEXT("HasTexture"), 0.0f);
	Glow->SetScalarParameterValue(TEXT("EmissiveScale"), 1.0f);
	Glow->SetScalarParameterValue(TEXT("OpacityScale"), 1.0f);
	UMaterialInstanceDynamic* Warp = UMaterialInstanceDynamic::Create(WarpMaster, World);
	UMaterialInstanceDynamic* Grade = UMaterialInstanceDynamic::Create(GradeMaster, World);
	FString Error;
	if (!TestTrue(FString::Printf(TEXT("the materials are ready (%s)"), *Error),
		AcPrepareStudioMaterial(*Glow, Platform, Error) && AcPrepareStudioMaterial(*Warp, Platform, Error) &&
		AcPrepareStudioMaterial(*Grade, Platform, Error)))
	{
		return false;
	}
	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags |= RF_Transient;
	AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(FVector(0.0, 70.0, 40.0), FRotator::ZeroRotator, Parameters);
	UStaticMeshComponent* Component = Actor ? Actor->GetStaticMeshComponent() : nullptr;
	AAcPortalRig* Rig = World->SpawnActor<AAcPortalRig>(FVector::ZeroVector, FRotator::ZeroRotator, Parameters);
	if (!TestNotNull(TEXT("the cube is placed"), Component) || !TestNotNull(TEXT("the rig is placed"), Rig))
	{
		return false;
	}
	Component->SetMobility(EComponentMobility::Movable);
	Component->SetStaticMesh(Cube);
	Component->SetMaterial(0, Glow);
	USceneCaptureComponent2D* Capture = Rig->Capture;
	constexpr int32 Size = 128;
	UTextureRenderTarget2D* Picture = NewObject<UTextureRenderTarget2D>(Capture, NAME_None, RF_Transient);
	Picture->InitCustomFormat(Size, Size, PF_B8G8R8A8, false);
	Capture->bCaptureEveryFrame = false;
	Capture->TextureTarget = Picture;
	Capture->ShowOnlyComponent(Component);
	Capture->SetWorldLocationAndRotation(FVector(-400.0, 0.0, 0.0), FRotator::ZeroRotator);
	// Temporal anti-aliasing's jitter, the adapting exposure and the bloom halo's noise move pixels between
	// two shots of the same view.
	const FAcCaptureShowFlag Steady[] = {{TEXT("TemporalAA"), false}, {TEXT("EyeAdaptation"), false},
		{TEXT("MotionBlur"), false}, {TEXT("Bloom"), false}, {TEXT("Grain"), false}};
	AcSetCaptureShowFlags(*Capture, Steady);
	const auto Shoot = [&](FImage& OutShot)
	{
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
	const auto CountDiffering = [](const FImage& Left, const FImage& Right)
	{
		int32 Differing = 0;
		const TArrayView64<const FColor> LeftPixels = Left.AsBGRA8();
		const TArrayView64<const FColor> RightPixels = Right.AsBGRA8();
		for (int64 Index = 0; Index < LeftPixels.Num(); ++Index)
		{
			const FColor& A = LeftPixels[Index];
			const FColor& B = RightPixels[Index];
			const int32 Delta = FMath::Max3(FMath::Abs(A.R - B.R), FMath::Abs(A.G - B.G), FMath::Abs(A.B - B.B));
			// The output's dither flips pixels of a black ground by one step, 13 of 255, between two shots of one view.
			Differing += Delta > 24 ? 1 : 0;
		}
		return Differing;
	};

	FImage Plain;
	if (!TestTrue(TEXT("the unwarped portal is captured"), Shoot(Plain)))
	{
		return false;
	}
	Warp->SetScalarParameterValue(TEXT("Warp"), 1.0f);
	Warp->SetScalarParameterValue(TEXT("WarpStrength"), 1.0f);
	Rig->WorldWarp->Settings.AddBlendable(Warp, 1.0f);
	Rig->WorldWarp->BlendWeight = 1.0f;
	FImage Warped;
	if (!TestTrue(TEXT("the portal is captured under the world warp"), Shoot(Warped)))
	{
		return false;
	}
	const int32 WarpedPixels = CountDiffering(Plain, Warped);
	if (!TestTrue(FString::Printf(TEXT("the world warp reaches an unguarded capture (%d pixels moved)"), WarpedPixels),
		WarpedPixels > Size * Size / 100))
	{
		return false;
	}
	Rig->KeepWorldWarpOutOfCapture(*WarpMaster);
	FImage Guarded;
	if (!TestTrue(TEXT("the guarded portal is captured"), Shoot(Guarded)))
	{
		return false;
	}
	const int32 GuardedPixels = CountDiffering(Plain, Guarded);
	if (!TestTrue(FString::Printf(TEXT("the guarded capture is the unwarped portal (%d pixels differ)"), GuardedPixels),
		GuardedPixels <= Size * Size / 1000))
	{
		return false;
	}
	// Full Winter, as UAcLightingController's unbound season volume carries it.
	UPostProcessComponent* SeasonVolume = NewObject<UPostProcessComponent>(Rig, NAME_None, RF_Transient);
	SeasonVolume->bUnbound = true;
	SeasonVolume->RegisterComponent();
	Grade->SetScalarParameterValue(TEXT("Strength"), 1.0f);
	SeasonVolume->Settings.AddBlendable(Grade, 1.0f);
	FImage Graded;
	if (!TestTrue(TEXT("the portal is captured under the winter grade"), Shoot(Graded)))
	{
		return false;
	}
	const int32 GradedPixels = CountDiffering(Plain, Graded);
	if (!TestTrue(FString::Printf(TEXT("the winter grade reaches an unguarded capture (%d pixels changed)"), GradedPixels),
		GradedPixels > Size * Size / 100))
	{
		return false;
	}
	Rig->KeepSeasonGradeOutOfCapture(*GradeMaster);
	FImage Neutral;
	if (!TestTrue(TEXT("the season-guarded portal is captured"), Shoot(Neutral)))
	{
		return false;
	}
	const int32 NeutralPixels = CountDiffering(Plain, Neutral);
	TestTrue(FString::Printf(TEXT("the season-guarded capture is the ungraded portal (%d pixels differ)"), NeutralPixels),
		NeutralPixels <= Size * Size / 1000);
	return true;
}
#endif

#endif
