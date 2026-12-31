#include "AcParticles.h"
#include "AcAssetLibrary.h"
#include "AcParticleMaterials.h"
#include "AcRuntimeStaticMesh.h"
#include "AcEffectsDomain.h"
#include "AcStaticParticles.h"
#include "AcParticleTestWorld.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCaptureStreaming.h"
#include "Components/SceneComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleRenderedAlphaTest,
	"Mattekar.Particles.Presentation.RenderedAlphaOrderAndSolidFade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleRenderedAlphaTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the drawn particles are skipped"));
		return true;
	}
	const TSharedRef<AcParticleComponentTestPrivate::FScopedParticleWorld> Fixture =
		MakeShared<AcParticleComponentTestPrivate::FScopedParticleWorld>();
	const FAcRuntimeStaticMeshData Data = AcParticleComponentTestPrivate::MakeCameraFacingQuad(50.0f);
	FString Error;
	FAcParticleVisual RedVisual, BlueVisual, HybridVisual, AlphaVisual;
	FAcParticleVisual InverseVisual, InverseAdditiveVisual, AlphaWinsVisual, InverseClipVisual;
	FAcRuntimeMaterialBindingData Binding;
	Binding.SurfaceType = 1;
	Binding.Diffuse = 0.0f;
	Binding.Luminosity = 1.0f;
	Binding.ColorArgb = 0xFFFF0000;
	if (!TestTrue(TEXT("Create red solid surface"), AcParticleMaterials::Create(
		Binding, nullptr, RedVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	Binding.ColorArgb = 0xFF0000FF;
	if (!TestTrue(TEXT("Create blue solid surface"), AcParticleMaterials::Create(
		Binding, nullptr, BlueVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	UTexture2D* WhiteTexture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
	if (!TestNotNull(TEXT("Neutral texture for hybrid surface"), WhiteTexture)) { return false; }
	Binding.TextureSourceId = 0x06000001;
	Binding.SurfaceType = 0x10104; // ClipMap | Alpha | Additive, present in the particle corpus.
	Binding.BlendMode = EAcRuntimeMaterialBlendMode::Additive;
	if (!TestTrue(TEXT("Create clip/additive hybrid"), AcParticleMaterials::Create(
		Binding, WhiteTexture, HybridVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	TestTrue(TEXT("Hybrid full-opacity material retains additive blend"),
		HybridVisual.Surfaces[0].FullOpacity->GetBlendMode() == BLEND_Additive);
	TestTrue(TEXT("Hybrid fading material disables clipping and additive blend"),
		HybridVisual.Surfaces[0].Fading->GetBlendMode() == BLEND_Translucent);
	Binding.SurfaceType = 0x102; // Image | Alpha, the expected fade equation.
	Binding.BlendMode = EAcRuntimeMaterialBlendMode::Translucent;
	if (!TestTrue(TEXT("Create alpha-over reference"), AcParticleMaterials::Create(
		Binding, WhiteTexture, AlphaVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	// ACTX stores inverted alpha for InvAlpha variants. Test a nontrivial raw
	// alpha (191/255), so multiplying before/after inversion cannot agree by accident.
	UTexture2D* InvertedTexture = UTexture2D::CreateTransient(1, 1, PF_B8G8R8A8);
	if (!TestNotNull(TEXT("Inverse-alpha test texture"), InvertedTexture)) { return false; }
	FColor* Texel = static_cast<FColor*>(InvertedTexture->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE));
	*Texel = FColor(255, 0, 0, 64);
	InvertedTexture->GetPlatformData()->Mips[0].BulkData.Unlock();
	InvertedTexture->SRGB = false;
	InvertedTexture->UpdateResource();
	Binding.SurfaceType = 0x202;
	Binding.TextureFlags = 1;
	if (!TestTrue(TEXT("Create inverse-alpha surface"), AcParticleMaterials::Create(
		Binding, InvertedTexture, InverseVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	Binding.SurfaceType = 0x10202;
	Binding.BlendMode = EAcRuntimeMaterialBlendMode::Additive;
	if (!TestTrue(TEXT("Create inverse-additive surface"), AcParticleMaterials::Create(
		Binding, InvertedTexture, InverseAdditiveVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	Binding.SurfaceType = 0x302;
	Binding.BlendMode = EAcRuntimeMaterialBlendMode::Translucent;
	if (!TestTrue(TEXT("Create Alpha plus InvAlpha surface"), AcParticleMaterials::Create(
		Binding, InvertedTexture, AlphaWinsVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	Binding.SurfaceType = 0x204;
	if (!TestTrue(TEXT("Create inverse clip surface"), AcParticleMaterials::Create(
		Binding, InvertedTexture, InverseClipVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	TestTrue(TEXT("Inverse clip needs distinct full/fading policies despite sharing a UE blend class"),
		InverseClipVisual.Surfaces[0].FullOpacity != InverseClipVisual.Surfaces[0].Fading);
	// Finish newly loaded material/texture resources before building scene proxies. This
	// synchronous preview world does not get an editor frame to refresh fallback draw state.
	if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
	FlushRenderingCommands();
	TArray<UMaterialInterface*> Materials = { RedVisual.Surfaces[0].FullOpacity };
	RedVisual.Mesh = FAcRuntimeStaticMesh::CreateTransient(nullptr, Data, Materials, Error);
	BlueVisual.Mesh = RedVisual.Mesh;
	HybridVisual.Mesh = RedVisual.Mesh;
	AlphaVisual.Mesh = RedVisual.Mesh;
	InverseVisual.Mesh = RedVisual.Mesh;
	InverseAdditiveVisual.Mesh = RedVisual.Mesh;
	AlphaWinsVisual.Mesh = RedVisual.Mesh;
	InverseClipVisual.Mesh = RedVisual.Mesh;
	if (!TestNotNull(*Error, RedVisual.Mesh.Get())) { return false; }
	UAcParticlePrimitive* Red = Fixture->CreatePrimitive(RedVisual);
	UAcParticlePrimitive* Blue = Fixture->CreatePrimitive(BlueVisual);
	UAcParticlePrimitive* Hybrid = Fixture->CreatePrimitive(HybridVisual);
	UAcParticlePrimitive* Alpha = Fixture->CreatePrimitive(AlphaVisual);
	UAcParticlePrimitive* Inverse = Fixture->CreatePrimitive(InverseVisual);
	UAcParticlePrimitive* InverseAdditive = Fixture->CreatePrimitive(InverseAdditiveVisual);
	UAcParticlePrimitive* AlphaWins = Fixture->CreatePrimitive(AlphaWinsVisual);
	UAcParticlePrimitive* InverseClip = Fixture->CreatePrimitive(InverseClipVisual);
	if (!TestNotNull(TEXT("Red primitive"), Red) || !TestNotNull(TEXT("Blue primitive"), Blue)) { return false; }
	if (!TestNotNull(TEXT("Hybrid primitive"), Hybrid) || !TestNotNull(TEXT("Alpha primitive"), Alpha)) { return false; }
	if (!TestNotNull(TEXT("Inverse primitive"), Inverse) || !TestNotNull(TEXT("Inverse additive primitive"), InverseAdditive) ||
		!TestNotNull(TEXT("Alpha wins primitive"), AlphaWins) || !TestNotNull(TEXT("Inverse clip primitive"), InverseClip)) { return false; }
	Red->Present(FTransform(FVector(200, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.5f);
	Blue->Present(FTransform(FVector(300, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.5f);
	AActor* CameraActor = Red->GetWorld()->SpawnActor<AActor>();
	USceneCaptureComponent2D* Camera = NewObject<USceneCaptureComponent2D>(CameraActor);
	CameraActor->SetRootComponent(Camera);
	CameraActor->AddInstanceComponent(Camera);
	Camera->bCaptureEveryFrame = false;
	Camera->bCaptureOnMovement = false;
	Camera->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
	Camera->FOVAngle = 60.0f;
	Camera->TextureTarget = NewObject<UTextureRenderTarget2D>(Camera);
	Camera->TextureTarget->ClearColor = FLinearColor::Black;
	Camera->TextureTarget->InitCustomFormat(32, 32, PF_FloatRGBA, true);
	Camera->TextureTarget->UpdateResourceImmediate(true);
	Camera->RegisterComponent();
	const auto Sample = [this, Camera](const FVector& Location, float Yaw)
	{
		Camera->SetWorldLocationAndRotation(Location, FRotator(0, Yaw, 0));
		Camera->GetWorld()->SendAllEndOfFrameUpdates();
		FlushRenderingCommands();
		TestTrue(TEXT("Capture has a rendering scene"), Camera->GetWorld()->Scene != nullptr);
		TestTrue(TEXT("Capture is visible and registered"), Camera->IsVisible() && Camera->IsRegistered());
		Camera->CaptureScene();
		FlushRenderingCommands();
		TArray<FLinearColor> Pixels;
		const bool bRead = Camera->TextureTarget->GameThread_GetRenderTargetResource()->ReadLinearColorPixels(Pixels);
		if (!TestTrue(TEXT("Read rendered particle sample"), bRead && Pixels.Num() == 32 * 32))
		{
			return FLinearColor::Black;
		}
		return Pixels[16 * 32 + 16];
	};
	const TArray<UPrimitiveComponent*> AlphaPrimitives = {
		Red, Blue, Hybrid, Alpha, Inverse, InverseAdditive, AlphaWins, InverseClip};
	if (!TestTrue(TEXT("particle pipelines finish precaching"), AcWaitForCapturePipelines(AlphaPrimitives)))
	{
		return false;
	}
	Red->GetWorld()->SendAllEndOfFrameUpdates();
	FlushRenderingCommands();
	TestTrue(TEXT("Red has a render proxy"), Red->GetSceneProxy() != nullptr);
	TestTrue(TEXT("Blue has a render proxy"), Blue->GetSceneProxy() != nullptr);
	// First draws can request shader permutations after the initial compilation flush.
	// Exercise each actual full/fading material, including the early clip-fade pass;
	// warming only ordinary opaque/alpha/additive blend classes misses that pass.
	// Preparation is unconditional and never retries a measured pixel assertion.
	Red->HideParticle();
	Blue->HideParticle();
	for (UAcParticlePrimitive* Particle : {Red, Blue, Hybrid, Alpha, Inverse, InverseAdditive, AlphaWins, InverseClip})
	{
		for (float Opacity : {1.0f, 0.25f})
		{
			Particle->Present(FTransform(FVector(200, 0, 0)), FVector::ZeroVector,
				EAcParticleFacingMode::Fixed, nullptr, Opacity);
			Sample(FVector::ZeroVector, 0.0f);
		}
		Particle->HideParticle();
	}
	if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
	if (!TestTrue(TEXT("particle pipelines finish precaching after warm-up"), AcWaitForCapturePipelines(AlphaPrimitives)))
	{
		return false;
	}
	FlushRenderingCommands();
	Red->Present(FTransform(FVector(200, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.5f);
	Blue->Present(FTransform(FVector(300, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.5f);
	AddCommand(new FFunctionLatentCommand([this, Fixture, Red, Blue, Hybrid, Alpha, Inverse, InverseAdditive,
		AlphaWins, InverseClip, Sample, bWaitedForFrame = false]() mutable
	{
		if (!bWaitedForFrame)
		{
			bWaitedForFrame = true;
			return false;
		}
		const FLinearColor FromLeft = Sample(FVector::ZeroVector, 0.0f);
		// One-sided quads: turn both to face the reversed camera.
		const FQuat Reversed(FRotator(0, 180, 0));
		Red->Present(FTransform(Reversed, FVector(200, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.5f);
		Blue->Present(FTransform(Reversed, FVector(300, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.5f);
		const FLinearColor FromRight = Sample(FVector(500, 0, 0), 180.0f);
		TestTrue(*FString::Printf(TEXT("Near red composites over far blue: %s"), *FromLeft.ToString()),
			FromLeft.R > FromLeft.B * 1.5f && FromLeft.B > 0.01f);
		TestTrue(*FString::Printf(TEXT("Camera reversal composites near blue over far red: %s"), *FromRight.ToString()),
			FromRight.B > FromRight.R * 1.5f && FromRight.R > 0.01f);
		Blue->HideParticle();
		Red->Present(FTransform(FVector(200, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 1.0f);
		const FLinearColor Full = Sample(FVector::ZeroVector, 0.0f);
		Red->Present(FTransform(FVector(200, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.3f);
		const FLinearColor Faded = Sample(FVector::ZeroVector, 0.0f);
		TestTrue(*FString::Printf(TEXT("Solid surface renders its independent 30 percent alpha: full=%s faded=%s"),
			*Full.ToString(), *Faded.ToString()), Full.R > 0.1f &&
			FMath::IsNearlyEqual(Faded.R / Full.R, 0.3f, 0.05f) && Faded.B < 0.01f);
		Red->HideParticle();
		Blue->Present(FTransform(FVector(300, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 1.0f);
		Hybrid->Present(FTransform(FVector(200, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.3f);
		const FLinearColor HybridFade = Sample(FVector::ZeroVector, 0.0f);
		Hybrid->HideParticle();
		Alpha->Present(FTransform(FVector(200, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.3f);
		const FLinearColor AlphaFade = Sample(FVector::ZeroVector, 0.0f);
		TestTrue(*FString::Printf(TEXT("Clip/additive fade renders alpha-over: hybrid=%s reference=%s"),
			*HybridFade.ToString(), *AlphaFade.ToString()), AlphaFade.R > 0.1f &&
			FMath::IsNearlyEqual(HybridFade.R, AlphaFade.R, 0.01f) &&
			FMath::IsNearlyEqual(HybridFade.B, AlphaFade.B, 0.01f));
		Hybrid->Present(FTransform(FVector(200, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 1.0f);
		TestTrue(TEXT("Reused hybrid primitive restores its full-opacity additive material"),
			Hybrid->GetMaterial(0)->GetBlendMode() == BLEND_Additive);
		Hybrid->HideParticle();
		Alpha->HideParticle();
		const FTransform Foreground(FVector(200, 0, 0));
		constexpr float MaterialAlpha = 0.25f;
		constexpr float RawAlpha = 191.0f / 255.0f;
		const FLinearColor Background = Sample(FVector::ZeroVector, 0.0f);
		for (UAcParticlePrimitive* Particle : {Inverse, InverseAdditive, AlphaWins, InverseClip})
		{
			Particle->Present(Foreground, FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, MaterialAlpha);
			const FLinearColor Actual = Sample(FVector::ZeroVector, 0.0f);
			Particle->HideParticle();
			const bool bInverse = Particle == Inverse || Particle == InverseAdditive;
			const float Coverage = bInverse ? 1.0f - RawAlpha * MaterialAlpha : RawAlpha * MaterialAlpha;
			// The solid reference exercises the same lit/emissive path without a
			// texture or inversion. Its opacity directly represents expected coverage.
			Red->Present(Foreground, FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, Coverage);
			const FLinearColor Reference = Sample(FVector::ZeroVector, 0.0f);
			Red->HideParticle();
			const float ExpectedBlue = Particle == InverseAdditive ? Background.B : Reference.B;
			TestTrue(*FString::Printf(TEXT("Surface %s policy rendered correctly (inverse=%d additive=%d): actual=%s reference=%s"),
				*Particle->GetMaterial(0)->GetMaterial()->GetName(), bInverse, Particle == InverseAdditive,
				*Actual.ToString(), *Reference.ToString()),
				Reference.R > 0.1f && FMath::IsNearlyEqual(Actual.R, Reference.R, 0.015f) &&
				FMath::IsNearlyEqual(Actual.B, ExpectedBlue, 0.015f));
		}
		return true;
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleRenderedSurfaceTest,
	"Mattekar.Particles.Presentation.RenderedLightingAndBinaryCutout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleRenderedSurfaceTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the drawn particles are skipped"));
		return true;
	}
	const TSharedRef<AcParticleComponentTestPrivate::FScopedParticleWorld> Fixture =
		MakeShared<AcParticleComponentTestPrivate::FScopedParticleWorld>();
	const FAcRuntimeStaticMeshData Data = AcParticleComponentTestPrivate::MakeCameraFacingQuad(50.0f);
	FString Error;
	FAcRuntimeMaterialBindingData Binding;
	Binding.SurfaceType = 1;
	Binding.ColorArgb = 0xFFFF0000;
	Binding.Diffuse = 1.0f;
	Binding.Luminosity = 0.0f;
	FAcParticleVisual OpaqueVisual, CutoutVisual, ClearVisual, BlueVisual, GreenVisual;
	if (!TestTrue(TEXT("Create non-luminous opaque red"), AcParticleMaterials::Create(
		Binding, nullptr, OpaqueVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	const TArray<UMaterialInterface*> Materials = {OpaqueVisual.Surfaces[0].FullOpacity};
	OpaqueVisual.Mesh = FAcRuntimeStaticMesh::CreateTransient(nullptr, Data, Materials, Error);
	if (!TestNotNull(*Error, OpaqueVisual.Mesh.Get())) { return false; }
	Binding.TextureSourceId = 0x06000001;
	Binding.SurfaceType = 4;
	Binding.BlendMode = EAcRuntimeMaterialBlendMode::Masked;
	for (FAcParticleVisual* Visual : {&CutoutVisual, &ClearVisual})
	{
		UTexture2D* Texture = UTexture2D::CreateTransient(1, 1, PF_B8G8R8A8);
		if (!TestNotNull(TEXT("Binary cutout texture"), Texture)) { return false; }
		FColor* Texel = static_cast<FColor*>(Texture->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE));
		*Texel = FColor(255, 0, 0, Visual == &CutoutVisual ? 255 : 0);
		Texture->GetPlatformData()->Mips[0].BulkData.Unlock();
		Texture->SRGB = false;
		Texture->UpdateResource();
		if (!TestTrue(TEXT("Create non-luminous binary cutout"), AcParticleMaterials::Create(
			Binding, Texture, Visual->Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
		Visual->Mesh = OpaqueVisual.Mesh;
	}
	Binding.TextureSourceId = 0;
	Binding.SurfaceType = 1;
	Binding.BlendMode = EAcRuntimeMaterialBlendMode::Opaque;
	Binding.Diffuse = 0.0f;
	Binding.Luminosity = 1.0f;
	for (FAcParticleVisual* Visual : {&BlueVisual, &GreenVisual})
	{
		Binding.ColorArgb = Visual == &BlueVisual ? 0xFF0000FF : 0xFF00FF00;
		if (!TestTrue(TEXT("Create background color reference"), AcParticleMaterials::Create(
			Binding, nullptr, Visual->Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
		Visual->Mesh = OpaqueVisual.Mesh;
	}
	if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
	FlushRenderingCommands();
	UAcParticlePrimitive* Opaque = Fixture->CreatePrimitive(OpaqueVisual);
	UAcParticlePrimitive* Cutout = Fixture->CreatePrimitive(CutoutVisual);
	UAcParticlePrimitive* Clear = Fixture->CreatePrimitive(ClearVisual);
	UAcParticlePrimitive* Blue = Fixture->CreatePrimitive(BlueVisual);
	UAcParticlePrimitive* Green = Fixture->CreatePrimitive(GreenVisual);
	for (UAcParticlePrimitive* Primitive : {Opaque, Cutout, Clear, Blue, Green})
	{
		if (!TestNotNull(TEXT("Surface test primitive"), Primitive)) { return false; }
	}
	UWorld* World = Opaque->GetWorld();
	AActor* LightActor = World->SpawnActor<AActor>();
	UDirectionalLightComponent* Light = NewObject<UDirectionalLightComponent>(LightActor);
	LightActor->SetRootComponent(Light);
	LightActor->AddInstanceComponent(Light);
	Light->SetMobility(EComponentMobility::Movable);
	Light->SetCastShadows(false);
	Light->SetIntensity(5.0f);
	Light->RegisterComponent();
	Light->SetWorldRotation(FRotator::ZeroRotator);
	AActor* CameraActor = World->SpawnActor<AActor>();
	USceneCaptureComponent2D* Camera = NewObject<USceneCaptureComponent2D>(CameraActor);
	CameraActor->SetRootComponent(Camera);
	CameraActor->AddInstanceComponent(Camera);
	Camera->bCaptureEveryFrame = false;
	Camera->bCaptureOnMovement = false;
	Camera->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
	Camera->FOVAngle = 60.0f;
	Camera->TextureTarget = NewObject<UTextureRenderTarget2D>(Camera);
	Camera->TextureTarget->ClearColor = FLinearColor::Black;
	Camera->TextureTarget->InitCustomFormat(32, 32, PF_FloatRGBA, true);
	Camera->TextureTarget->UpdateResourceImmediate(true);
	Camera->RegisterComponent();
	const auto Sample = [this, Camera](bool bDepth = false)
	{
		Camera->CaptureSource = bDepth ? ESceneCaptureSource::SCS_SceneColorSceneDepth : ESceneCaptureSource::SCS_SceneColorHDR;
		Camera->GetWorld()->SendAllEndOfFrameUpdates();
		FlushRenderingCommands();
		Camera->CaptureScene();
		FlushRenderingCommands();
		TArray<FLinearColor> Pixels;
		if (!TestTrue(TEXT("Read rendered surface sample"),
			Camera->TextureTarget->GameThread_GetRenderTargetResource()->ReadLinearColorPixels(Pixels) && Pixels.Num() == 1024))
		{
			return FLinearColor::Black;
		}
		const FLinearColor Pixel = Pixels[16 * 32 + 16];
		return bDepth ? FLinearColor(Pixel.A, 0, 0, 1) : Pixel;
	};
	const FTransform Front(FVector(200, 0, 0));
	Blue->Present(FTransform(FVector(300, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 1.0f);
	Green->Present(FTransform(FVector(250, 0, 0)), FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.5f);
	// Fixed preparation for every tested primitive/blend class, before measurement.
	for (UAcParticlePrimitive* Primitive : {Opaque, Cutout, Clear})
	{
		for (float Opacity : {1.0f, 0.3f})
		{
			Primitive->Present(Front, FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, Opacity);
			Sample();
			Sample(true);
		}
		Primitive->HideParticle();
	}
	const TArray<UPrimitiveComponent*> SurfacePrimitives = {Opaque, Cutout, Clear, Blue, Green};
	if (!TestTrue(TEXT("surface particle pipelines finish precaching"), AcWaitForCapturePipelines(SurfacePrimitives)))
	{
		return false;
	}
	AddCommand(new FFunctionLatentCommand([this, Fixture, Opaque, Cutout, Clear, Light, Front, Sample,
		bWaitedForFrame = false]() mutable
	{
		if (!bWaitedForFrame)
		{
			bWaitedForFrame = true;
			return false;
		}
		const FLinearColor Background = Sample();
		TestTrue(TEXT("Reference layers contain green translucency over blue"), Background.G > 0.1f && Background.B > 0.1f);
		TestTrue(TEXT("Reference depth belongs to the opaque blue plane, not the green translucent plane"),
			FMath::IsNearlyEqual(Sample(true).R, 300.0f, 1.0f));
		FLinearColor OpaqueFade = FLinearColor::Black;
		for (UAcParticlePrimitive* Primitive : {Opaque, Cutout})
		{
			Primitive->Present(Front, FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 1.0f);
			Light->SetIntensity(5.0f);
			const FLinearColor Lit = Sample();
			TestTrue(TEXT("Full-opacity particle writes its own scene depth"),
				FMath::IsNearlyEqual(Sample(true).R, 200.0f, 1.0f));
			Light->SetIntensity(0.0f);
			const FLinearColor Dark = Sample();
			TestTrue(*FString::Printf(TEXT("Non-luminous surface responds to light: lit=%s dark=%s"), *Lit.ToString(), *Dark.ToString()),
				Lit.R > 0.05f && Dark.R < Lit.R * 0.1f);
			TestTrue(TEXT("Full-opacity surface depth occludes later translucent geometry"),
				Lit.G < 0.01f && Lit.B < 0.01f && Dark.G < 0.01f && Dark.B < 0.01f);
			Light->SetIntensity(5.0f);
			Primitive->Present(Front, FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.3f);
			const FLinearColor Faded = Sample();
			TestTrue(TEXT("Fading particle does not replace opaque background depth"),
				FMath::IsNearlyEqual(Sample(true).R, 300.0f, 1.0f));
			TestTrue(*FString::Printf(TEXT("Fading surface admits background translucency: %s"), *Faded.ToString()),
				Faded.G > 0.1f && Faded.B > 0.1f);
			if (Primitive == Opaque)
			{
				OpaqueFade = Faded;
			}
			else
			{
				TestTrue(TEXT("Faded cutout stays before ordinary translucency even when closer to the camera"),
					Faded.G > OpaqueFade.G + 0.05f && Faded.R < OpaqueFade.R);
			}
			Primitive->HideParticle();
		}
		Clear->Present(Front, FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 1.0f);
		const FLinearColor ThroughClear = Sample();
		TestTrue(TEXT("Rejected cutout texel leaves both background color and depth untouched"), ThroughClear.Equals(Background, 0.015f));
		TestTrue(TEXT("Rejected cutout texel does not write scene depth"),
			FMath::IsNearlyEqual(Sample(true).R, 300.0f, 1.0f));
		return true;
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleRenderedHybridTest,
	"Mattekar.Particles.Presentation.RenderedHybridClipAndDepth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleRenderedHybridTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the drawn particles are skipped"));
		return true;
	}
	const TSharedRef<AcParticleComponentTestPrivate::FScopedParticleWorld> Fixture =
		MakeShared<AcParticleComponentTestPrivate::FScopedParticleWorld>();
	const FAcRuntimeStaticMeshData Data = AcParticleComponentTestPrivate::MakeCameraFacingQuad(100.0f);
	FAcRuntimeMaterialBindingData Binding;
	Binding.SurfaceType = 1;
	Binding.ColorArgb = 0xFF0000FF;
	Binding.Diffuse = 0;
	Binding.Luminosity = 1;
	FString Error;
	FAcParticleVisual BlueVisual, RedVisual, GreenVisual, GreenClipVisual;
	if (!TestTrue(TEXT("Hybrid blue reference material"), AcParticleMaterials::Create(
		Binding, nullptr, BlueVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	BlueVisual.Mesh = FAcRuntimeStaticMesh::CreateTransient(
		nullptr, Data, BlueVisual.Surfaces[0].FullOpacity.Get(), Error);
	if (!TestNotNull(*Error, BlueVisual.Mesh.Get())) { return false; }
	for (FAcParticleVisual* Visual : {&RedVisual, &GreenVisual})
	{
		Binding.ColorArgb = Visual == &RedVisual ? 0xFFFF0000 : 0xFF00FF00;
		if (!TestTrue(TEXT("Hybrid solid reference material"), AcParticleMaterials::Create(
			Binding, nullptr, Visual->Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
		Visual->Mesh = BlueVisual.Mesh;
	}
	UAcParticlePrimitive* Blue = Fixture->CreatePrimitive(BlueVisual);
	UAcParticlePrimitive* Red = Fixture->CreatePrimitive(RedVisual);
	UAcParticlePrimitive* Green = Fixture->CreatePrimitive(GreenVisual);
	if (!Blue || !Red || !Green) { AddError(TEXT("Could not create hybrid reference primitives")); return false; }
	Binding.SurfaceType = 4;
	Binding.BlendMode = EAcRuntimeMaterialBlendMode::Masked;
	if (!TestTrue(TEXT("Green clip-bucket reference"), AcParticleMaterials::Create(
		Binding, nullptr, GreenClipVisual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
	GreenClipVisual.Mesh = BlueVisual.Mesh;
	UAcParticlePrimitive* GreenClip = Fixture->CreatePrimitive(GreenClipVisual);
	if (!TestNotNull(TEXT("Green clip-bucket primitive"), GreenClip)) { return false; }
	struct FCase
	{
		uint32 Surface;
		uint8 Alpha;
		uint32 Palette;
		UAcParticlePrimitive* Primitive = nullptr;
	};
	TArray<FCase> Cases = {{4, 199, 0}, {4, 200, 0}, {4, 201, 0},
		{0x104, 100, 1}, {0x10004, 200, 0}, {0x10104, 200, 0},
		{0x204, 100, 1}, {0x10204, 200, 0}, {0x304, 200, 0}};
	for (FCase& Case : Cases)
	{
		Binding.SurfaceType = Case.Surface;
		Binding.PaletteId = Case.Palette;
		Binding.BlendMode = Case.Surface & 0x10000 ? EAcRuntimeMaterialBlendMode::Additive
			: Case.Surface & 0x300 ? EAcRuntimeMaterialBlendMode::Translucent : EAcRuntimeMaterialBlendMode::Masked;
		Binding.TextureSourceId = 0x06000001;
		Binding.TextureFlags = Case.Surface & 0x200 ? 1 : 0;
		UTexture2D* Texture = UTexture2D::CreateTransient(1, 1, PF_B8G8R8A8);
		if (!TestNotNull(TEXT("Hybrid texture"), Texture)) { return false; }
		FColor* Texel = static_cast<FColor*>(Texture->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE));
		*Texel = FColor(255, 0, 0, Binding.TextureFlags ? 255 - Case.Alpha : Case.Alpha);
		Texture->GetPlatformData()->Mips[0].BulkData.Unlock();
		Texture->SRGB = false;
		Texture->UpdateResource();
		FAcParticleVisual Visual;
		Visual.Mesh = BlueVisual.Mesh;
		if (!TestTrue(TEXT("Hybrid material"), AcParticleMaterials::Create(
			Binding, Texture, Visual.Surfaces.AddDefaulted_GetRef(), Error))) { return false; }
		TestTrue(TEXT("Clip and fade are separate early-pass materials"),
			Visual.Surfaces[0].FullOpacity != Visual.Surfaces[0].Fading &&
			Visual.Surfaces[0].FullOpacity->GetMaterial()->TranslucencyPass == MTP_BeforeStandard &&
			Visual.Surfaces[0].Fading->GetMaterial()->TranslucencyPass == MTP_BeforeStandard);
		TestTrue(TEXT("Only the full-opacity variant writes depth"),
			Visual.Surfaces[0].FullOpacity->GetMaterial()->bWriteTranslucentDepth &&
			!Visual.Surfaces[0].Fading->GetMaterial()->bWriteTranslucentDepth);
		Case.Primitive = Fixture->CreatePrimitive(Visual);
		if (!TestNotNull(TEXT("Hybrid primitive"), Case.Primitive)) { return false; }
	}
	if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
	UWorld* World = Blue->GetWorld();
	AActor* CameraActor = World->SpawnActor<AActor>();
	USceneCaptureComponent2D* Camera = NewObject<USceneCaptureComponent2D>(CameraActor);
	CameraActor->SetRootComponent(Camera);
	CameraActor->AddInstanceComponent(Camera);
	Camera->bCaptureEveryFrame = false;
	Camera->bCaptureOnMovement = false;
	// Color and linear depth from the same completed scene, including translucency.
	Camera->CaptureSource = ESceneCaptureSource::SCS_SceneColorSceneDepth;
	Camera->FOVAngle = 60;
	Camera->TextureTarget = NewObject<UTextureRenderTarget2D>(Camera);
	Camera->TextureTarget->InitCustomFormat(32, 32, PF_FloatRGBA, true);
	Camera->TextureTarget->UpdateResourceImmediate(true);
	Camera->RegisterComponent();
	const auto Sample = [this, Camera]()
	{
		Camera->GetWorld()->SendAllEndOfFrameUpdates();
		FlushRenderingCommands();
		Camera->CaptureScene();
		FlushRenderingCommands();
		TArray<FLinearColor> Pixels;
		if (!TestTrue(TEXT("Read hybrid color and depth"), Camera->TextureTarget->GameThread_GetRenderTargetResource()->ReadLinearColorPixels(Pixels)
			&& Pixels.Num() == 1024)) { return FLinearColor::Black; }
		return Pixels[16 * 32 + 16];
	};
	// Yaw 180 turns the one-sided quad to face the reversed camera.
	const auto Present = [](UAcParticlePrimitive* Primitive, float X, float Alpha, float Yaw = 0.0f)
	{
		Primitive->Present(FTransform(FRotator(0, Yaw, 0), FVector(X, 0, 0)), FVector::ZeroVector,
			EAcParticleFacingMode::Fixed, nullptr, Alpha);
	};
	Present(Blue, 300, 1);
	Present(Red, 200, 1);
	Sample();
	Red->HideParticle();
	Present(Green, 250, 0.5f);
	Sample();
	Green->HideParticle();
	Present(GreenClip, 250, 0.3f);
	Sample();
	GreenClip->HideParticle();
	for (const FCase& Case : Cases)
	{
		for (float Alpha : {1.0f, 0.3f}) { Present(Case.Primitive, 200, Alpha); Sample(); }
		Case.Primitive->HideParticle();
	}
	TArray<UPrimitiveComponent*> HybridPrimitives = {Blue, Red, Green, GreenClip};
	for (const FCase& Case : Cases)
	{
		HybridPrimitives.Add(Case.Primitive);
	}
	if (!TestTrue(TEXT("hybrid particle pipelines finish precaching"), AcWaitForCapturePipelines(HybridPrimitives)))
	{
		return false;
	}
	AddCommand(new FFunctionLatentCommand([this, Fixture, Blue, Red, Green, GreenClip, Camera, Cases, Sample, Present, bPrepared = false]() mutable
	{
		if (!bPrepared) { bPrepared = true; return false; }
		const float BlueUnit = Sample().B;
		Present(Red, 200, 1);
		const float RedUnit = Sample().R;
		Red->HideParticle();
		TestTrue(TEXT("Hybrid references are visible"), RedUnit > 0.1f && BlueUnit > 0.1f);
		for (const FCase& Case : Cases)
		{
			Present(Case.Primitive, 200, 1);
			const FLinearColor Full = Sample();
			const float Raw = Case.Alpha / 255.0f;
			const bool bAccepted = Case.Alpha >= (Case.Palette ? 100 : 200);
			const bool bInverse = (Case.Surface & 0x300) == 0x200;
			const float Coverage = bInverse ? 1 - Raw : Raw;
			const float Source = Case.Surface & 0x300 ? Coverage : 1;
			const float Destination = Case.Surface & 0x10000 ? 1 : 1 - Coverage;
			TestTrue(*FString::Printf(TEXT("Hybrid %x alpha%d full blend/depth: %s"), Case.Surface, Case.Alpha, *Full.ToString()),
				FMath::IsNearlyEqual(Full.R, bAccepted ? RedUnit * Source : 0, 0.02f) &&
				FMath::IsNearlyEqual(Full.B, BlueUnit * (bAccepted ? Destination : 1), 0.02f) &&
				FMath::IsNearlyEqual(Full.A, bAccepted ? 200.0f : 300.0f, 1.0f));
			Present(Green, 250, 0.5f);
			const FLinearColor Occlusion = Sample();
			TestTrue(TEXT("Only accepted full-opacity fragments occlude later transparency"), bAccepted ? Occlusion.G < 0.01f : Occlusion.G > 0.1f);
			Green->HideParticle();
			Present(Case.Primitive, 200, 0.3f);
			const FLinearColor Fade = Sample();
			TestTrue(*FString::Printf(TEXT("Hybrid %x fade is raw-alpha over without depth: %s"), Case.Surface, *Fade.ToString()),
				FMath::IsNearlyEqual(Fade.R, RedUnit * Raw * 0.3f, 0.02f) &&
				FMath::IsNearlyEqual(Fade.B, BlueUnit * (1 - Raw * 0.3f), 0.02f) && FMath::IsNearlyEqual(Fade.A, 300.0f, 1.0f));
			Case.Primitive->HideParticle();
		}
		// The clip bucket stays first on both sides of the scene, even after fading.
		Present(Cases[1].Primitive, 200, 0.3f);
		Present(Green, 250, 0.5f);
		const FLinearColor Forward = Sample();
		Camera->SetWorldLocationAndRotation(FVector(500, 0, 0), FRotator(0, 180, 0));
		Present(Cases[1].Primitive, 200, 0.3f, 180);
		Present(Green, 250, 0.5f, 180);
		Present(Blue, -100, 1, 180);
		const FLinearColor Reverse = Sample();
		TestTrue(TEXT("Camera reversal preserves clip-before-ordinary bucket order"),
			Forward.G > 0.1f && FMath::IsNearlyEqual(Forward.R, Reverse.R, 0.02f) &&
			FMath::IsNearlyEqual(Forward.G, Reverse.G, 0.02f) && FMath::IsNearlyEqual(Forward.B, Reverse.B, 0.02f));
		Green->HideParticle();
		Present(GreenClip, 250, 0.3f, 180);
		const FLinearColor EarlyReverse = Sample();
		Camera->SetWorldLocationAndRotation(FVector::ZeroVector, FRotator::ZeroRotator);
		Present(Cases[1].Primitive, 200, 0.3f);
		Present(GreenClip, 250, 0.3f);
		Present(Blue, 300, 1);
		const FLinearColor EarlyForward = Sample();
		TestTrue(TEXT("Particles within the clip bucket still sort back-to-front per view"),
			EarlyForward.R > EarlyReverse.R + 0.02f && EarlyForward.G + 0.02f < EarlyReverse.G);
		return true;
	}));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
