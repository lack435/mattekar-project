#include "AcExaminePreviewDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCaptureStreaming.h"
#include "AcCharacterPreviewStage.h"
#include "AcOwnPrimitiveData.h"
#include "AcPrimitiveDataSlots.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/PointLight.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/SpotLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

// #8701 / #8728: what the examine preview shows, how often it captures, and its studio light isolation.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExaminePreviewChooseTest, "Mattekar.UI.ExaminePreview.Choose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExaminePreviewChooseTest::RunTest(const FString&)
{
	AcExaminePreview::FInputs Inputs;
	Inputs.bOptionOn = true;
	Inputs.bDetailsShown = true;
	Inputs.Iid = 0x80001234;
	Inputs.bLiveActor = true;
	Inputs.bStandIn = true;
	Inputs.bIconKnown = true;
	TestTrue(TEXT("the live actor, as the player sees it (in hand or on the ground too), comes first"),
		AcExaminePreview::Choose(Inputs) == EAcExaminePreviewSource::Live);
	Inputs.bLiveActor = false;
	TestTrue(TEXT("an item in a pack shows as a stand-in"), AcExaminePreview::Choose(Inputs) == EAcExaminePreviewSource::StandIn);
	Inputs.bStandIn = false;
	TestTrue(TEXT("with no model, its icon"), AcExaminePreview::Choose(Inputs) == EAcExaminePreviewSource::Icon);
	Inputs.bIconKnown = false;
	TestTrue(TEXT("with nothing known, nothing"), AcExaminePreview::Choose(Inputs) == EAcExaminePreviewSource::None);

	Inputs.bLiveActor = true;
	Inputs.bOptionOn = false;
	TestTrue(TEXT("the option off shows nothing"), AcExaminePreview::Choose(Inputs) == EAcExaminePreviewSource::None);
	Inputs.bOptionOn = true;
	Inputs.bDetailsShown = false;
	TestTrue(TEXT("folded Details render nothing"), AcExaminePreview::Choose(Inputs) == EAcExaminePreviewSource::None);
	Inputs.bDetailsShown = true;
	Inputs.Iid = 0;
	TestTrue(TEXT("no object shows nothing"), AcExaminePreview::Choose(Inputs) == EAcExaminePreviewSource::None);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExaminePreviewCaptureStepsTest, "Mattekar.UI.ExaminePreview.CaptureSteps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExaminePreviewCaptureStepsTest::RunTest(const FString&)
{
	// A 120 Hz frame rate captures at the throttle's rate, not every frame.
	float Carry = 0.0f;
	int32 Captures = 0;
	for (int32 Frame = 0; Frame < 120; ++Frame)
	{
		Captures += AcExaminePreview::TakeCaptureSteps(1.0f / 120.0f, Carry);
	}
	const int32 Expected = FMath::RoundToInt32(1.0f / AcExaminePreview::CaptureSeconds);
	TestTrue(TEXT("one second at 120 Hz captures at the throttle's rate"), FMath::Abs(Captures - Expected) <= 1);

	// A hitch captures once and turns the figure one step, not by the whole stall.
	Carry = 0.0f;
	TestEqual(TEXT("a two-second hitch is one step"), AcExaminePreview::TakeCaptureSteps(2.0f, Carry), 1);
	TestTrue(TEXT("the carry stays under a step"), Carry < AcExaminePreview::CaptureSeconds);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExaminePreviewIsolationConfigTest, "Mattekar.UI.ExaminePreview.IsolationConfig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExaminePreviewIsolationConfigTest::RunTest(const FString&)
{
	TStrongObjectPtr<USceneCaptureComponent2D> Capture(NewObject<USceneCaptureComponent2D>(GetTransientPackage()));
	AcExaminePreview::ConfigureCapture(*Capture);
	TestFalse(TEXT("capture excludes default world view-lighting channel 0"),
		static_cast<bool>(Capture->ViewLightingChannels.bViewChannel0));
	TestTrue(TEXT("capture uses dedicated studio view-lighting channel 1"),
		static_cast<bool>(Capture->ViewLightingChannels.bViewChannel1));
	TestEqual(TEXT("capture view-lighting mask is strictly channel 1"),
		static_cast<int32>(Capture->ViewLightingChannels.GetMaskForStruct()), 1 << 1);
	// Show flag settings survive re-registration (UpdateShowFlags).
	const TArray<FEngineShowFlagsSetting> Settings = Capture->GetShowFlagSettings();
	Capture->SetShowFlagSettings(Settings);
	TestFalse(TEXT("sky lighting stays off"), static_cast<bool>(Capture->ShowFlags.SkyLighting));
	TestFalse(TEXT("directional lights stay off"), static_cast<bool>(Capture->ShowFlags.DirectionalLights));

	TStrongObjectPtr<UPointLightComponent> StudioLight(NewObject<UPointLightComponent>(GetTransientPackage()));
	AcExaminePreview::ConfigureStudioLight(*StudioLight);
	TestFalse(TEXT("studio light excludes default world view-lighting channel 0"),
		static_cast<bool>(StudioLight->ViewLightingChannels.bViewChannel0));
	TestTrue(TEXT("studio light uses dedicated studio view-lighting channel 1"),
		static_cast<bool>(StudioLight->ViewLightingChannels.bViewChannel1));
	TestTrue(TEXT("studio light illuminates primitive channel 0"), static_cast<bool>(StudioLight->LightingChannels.bChannel0));
	TestTrue(TEXT("studio light illuminates primitive channel 1"), static_cast<bool>(StudioLight->LightingChannels.bChannel1));
	TestTrue(TEXT("studio light illuminates primitive channel 2"), static_cast<bool>(StudioLight->LightingChannels.bChannel2));
	TestFalse(TEXT("studio light stays out of Lumen GI"), static_cast<bool>(StudioLight->bAffectGlobalIllumination));
	TestFalse(TEXT("studio light stays out of reflections"), static_cast<bool>(StudioLight->bAffectReflection));
	TestFalse(TEXT("studio light begins hidden"), StudioLight->IsVisible());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExaminePreviewAmbientGlowSuppressionTest,
	"Mattekar.UI.ExaminePreview.SuppressesWorldAmbientGlow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExaminePreviewAmbientGlowSuppressionTest::RunTest(const FString&)
{
	TStrongObjectPtr<UStaticMeshComponent> CharacterMesh(NewObject<UStaticMeshComponent>(GetTransientPackage()));
	TStrongObjectPtr<UStaticMeshComponent> OwnedEffectMesh(NewObject<UStaticMeshComponent>(GetTransientPackage()));
	CharacterMesh->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::InteriorAmbient, 48.5f);
	AcOwnPrimitiveData::Mark(*OwnedEffectMesh);
	OwnedEffectMesh->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::InteriorAmbient, 3.25f);

	UPrimitiveComponent* Components[] = {CharacterMesh.Get(), OwnedEffectMesh.Get()};
	{
		const AcExaminePreview::FScopedAmbientGlowSuppression Guard(Components);
		TestEqual(TEXT("character night/interior ambient glow is zeroed during capture"),
			CharacterMesh->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::InteriorAmbient], 0.0f);
		TestEqual(TEXT("components with own primitive data layout are untouched"),
			OwnedEffectMesh->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::InteriorAmbient], 3.25f);
	}
	TestEqual(TEXT("character night/interior ambient glow is restored after capture"),
		CharacterMesh->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::InteriorAmbient], 48.5f);
	TestEqual(TEXT("owned component custom primitive data stays intact after capture"),
		OwnedEffectMesh->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::InteriorAmbient], 3.25f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExaminePreviewIgnoresWorldLightsTest, "Mattekar.UI.ExaminePreview.IgnoresWorldLights",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExaminePreviewIgnoresWorldLightsTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender() || !GEngine)
	{
		AddWarning(TEXT("No renderer: skipping rendered examine preview light-isolation test"));
		return true;
	}
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("isolated preview world created"), World))
	{
		return false;
	}
	World->SetShouldTick(false);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};

	UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UMaterialInterface* MatteMaterial = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (!TestNotNull(TEXT("cube mesh loaded"), CubeMesh) || !TestNotNull(TEXT("matte material loaded"), MatteMaterial))
	{
		return false;
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.ObjectFlags |= RF_Transient;
	const FVector SubjectLocation(200.0, 0.0, 0.0);
	AStaticMeshActor* Subject = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(),
		FTransform(SubjectLocation), SpawnParams);
	if (!TestNotNull(TEXT("subject spawned"), Subject))
	{
		return false;
	}
	UStaticMeshComponent* SubjectMesh = Subject->GetStaticMeshComponent();
	SubjectMesh->SetMobility(EComponentMobility::Movable);
	SubjectMesh->SetStaticMesh(CubeMesh);
	SubjectMesh->SetMaterial(0, MatteMaterial);
	SubjectMesh->SetLightingChannels(true, true, true);

	auto SpawnCapture = [World, SubjectMesh](bool bExamineConfigured) -> ASceneCapture2D*
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		ASceneCapture2D* Actor = World->SpawnActor<ASceneCapture2D>(Params);
		if (!Actor)
		{
			return nullptr;
		}
		USceneCaptureComponent2D* Component = Actor->GetCaptureComponent2D();
		UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(Component);
		Target->RenderTargetFormat = RTF_RGBA16f;
		Target->ClearColor = FLinearColor(0.0f, 0.0f, 0.0f, 1.0f);
		Target->InitAutoFormat(32, 32);
		Target->UpdateResourceImmediate(true);
		Component->TextureTarget = Target;
		AcExaminePreview::ConfigureCapture(*Component);
		if (!bExamineConfigured)
		{
			// Default world view-lighting channel 0 to verify the test lights actually reach the subject.
			Component->ViewLightingChannels = FViewLightingChannels();
		}
		Component->SetWorldLocationAndRotation(FVector::ZeroVector, FRotator::ZeroRotator);
		Component->ShowOnlyComponent(SubjectMesh);
		return Actor;
	};

	ASceneCapture2D* ExamineCapture = SpawnCapture(true);
	ASceneCapture2D* WorldCapture = SpawnCapture(false);
	if (!TestNotNull(TEXT("examine capture spawned"), ExamineCapture) ||
		!TestNotNull(TEXT("world capture spawned"), WorldCapture))
	{
		return false;
	}

	TObjectPtr<APointLight> KeyLight = nullptr;
	TObjectPtr<APointLight> FillLight = nullptr;
	TObjectPtr<APointLight> RimLight = nullptr;
	AcCharacterPreview::SpawnLights(*World, SubjectLocation, KeyLight, FillLight, RimLight);
	if (!TestNotNull(TEXT("key light spawned"), KeyLight.Get()) ||
		!TestNotNull(TEXT("fill light spawned"), FillLight.Get()) ||
		!TestNotNull(TEXT("rim light spawned"), RimLight.Get()))
	{
		return false;
	}
	const FVector StudioOffsets[] = {
		FVector(-170.0, -120.0, 100.0),
		FVector(-220.0, 90.0, 20.0),
		FVector(130.0, 70.0, 140.0),
	};
	APointLight* StudioLights[] = {KeyLight.Get(), FillLight.Get(), RimLight.Get()};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		UPointLightComponent* Component = StudioLights[Index]->PointLightComponent;
		AcExaminePreview::ConfigureStudioLight(*Component);
		Component->SetWorldLocation(SubjectLocation + StudioOffsets[Index]);
		Component->SetVisibility(true);
	}

	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	auto SampleCenter = [this, World](ASceneCapture2D& CaptureActor) -> FLinearColor
	{
		USceneCaptureComponent2D* Component = CaptureActor.GetCaptureComponent2D();
		World->SendAllEndOfFrameUpdates();
		FlushRenderingCommands();
		Component->CaptureScene();
		FlushRenderingCommands();
		TArray<FLinearColor> Pixels;
		const bool bRead = Component->TextureTarget->GameThread_GetRenderTargetResource()->ReadLinearColorPixels(Pixels);
		if (!TestTrue(TEXT("read rendered capture pixels"), bRead && Pixels.Num() == 32 * 32))
		{
			return FLinearColor::Black;
		}
		return Pixels[16 * 32 + 16];
	};

	// Warm one capture so any initial material/shader/pipeline state is resident before measuring.
	const TArray<UPrimitiveComponent*> SubjectComponents = {SubjectMesh};
	if (!TestTrue(TEXT("examine preview pipelines finish precaching"), AcWaitForCapturePipelines(SubjectComponents)))
	{
		return false;
	}
	(void)SampleCenter(*ExamineCapture);
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	if (!TestTrue(TEXT("examine preview pipelines finish precaching after warm-up"),
		AcWaitForCapturePipelines(SubjectComponents)))
	{
		return false;
	}
	const FLinearColor BaselineExamine = SampleCenter(*ExamineCapture);
	TestTrue(TEXT("studio lights illuminate the subject in the examine preview"),
		BaselineExamine.R > 0.02f && BaselineExamine.G > 0.02f && BaselineExamine.B > 0.02f);

	const FLinearColor WorldWithStudioOnly = SampleCenter(*WorldCapture);
	TestTrue(TEXT("studio lights do not illuminate the default world view"),
		WorldWithStudioOnly.R < 0.005f && WorldWithStudioOnly.G < 0.005f && WorldWithStudioOnly.B < 0.005f);

	// Spawn bright saturated purple world point and spot lights right next to the subject (like a portal or torch).
	APointLight* WorldPoint = World->SpawnActor<APointLight>(SubjectLocation + FVector(-90.0, 0.0, 20.0),
		FRotator::ZeroRotator, SpawnParams);
	ASpotLight* WorldSpot = World->SpawnActor<ASpotLight>(SubjectLocation + FVector(-90.0, 40.0, 20.0),
		FVector(90.0, -40.0, -20.0).Rotation(), SpawnParams);
	if (!TestNotNull(TEXT("world point light spawned"), WorldPoint) ||
		!TestNotNull(TEXT("world spot light spawned"), WorldSpot))
	{
		return false;
	}
	WorldPoint->PointLightComponent->SetMobility(EComponentMobility::Movable);
	WorldPoint->PointLightComponent->SetUseInverseSquaredFalloff(false);
	WorldPoint->PointLightComponent->SetIntensity(80.0f);
	WorldPoint->PointLightComponent->SetAttenuationRadius(800.0f);
	WorldPoint->PointLightComponent->SetLightColor(FLinearColor(1.0f, 0.0f, 1.0f));
	WorldPoint->PointLightComponent->SetCastShadows(false);

	WorldSpot->SpotLightComponent->SetMobility(EComponentMobility::Movable);
	WorldSpot->SpotLightComponent->SetUseInverseSquaredFalloff(false);
	WorldSpot->SpotLightComponent->SetIntensity(80.0f);
	WorldSpot->SpotLightComponent->SetAttenuationRadius(800.0f);
	WorldSpot->SpotLightComponent->SetOuterConeAngle(60.0f);
	WorldSpot->SpotLightComponent->SetLightColor(FLinearColor(1.0f, 0.0f, 1.0f));
	WorldSpot->SpotLightComponent->SetCastShadows(false);

	const FLinearColor WorldWithPurpleLights = SampleCenter(*WorldCapture);
	TestTrue(TEXT("world view clearly receives the nearby purple world lights (test is non-vacuous)"),
		WorldWithPurpleLights.R > 0.5f && WorldWithPurpleLights.B > 0.5f &&
		WorldWithPurpleLights.R > WorldWithPurpleLights.G * 4.0f);

	const FLinearColor ExamineWithWorldLights = SampleCenter(*ExamineCapture);
	const float MaxDelta = FMath::Max3(
		FMath::Abs(ExamineWithWorldLights.R - BaselineExamine.R),
		FMath::Abs(ExamineWithWorldLights.G - BaselineExamine.G),
		FMath::Abs(ExamineWithWorldLights.B - BaselineExamine.B));
	TestTrue(FString::Printf(TEXT("examine preview ignores nearby world point/spot lights (baseline=(%.4f,%.4f,%.4f) withWorld=(%.4f,%.4f,%.4f) maxDelta=%.4f)"),
		BaselineExamine.R, BaselineExamine.G, BaselineExamine.B,
		ExamineWithWorldLights.R, ExamineWithWorldLights.G, ExamineWithWorldLights.B, MaxDelta),
		MaxDelta < 0.01f);
	return true;
}

#endif
