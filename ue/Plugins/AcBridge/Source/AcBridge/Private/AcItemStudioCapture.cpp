#include "AcItemStudioCapture.h"

#include "AcCaptureBackground.h"
#include "AcCaptureStreaming.h"
#if WITH_EDITOR
#include "TextureCompiler.h"
#endif
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Materials/MaterialInstance.h"
#include "MaterialShared.h"
#include "RenderingThread.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Engine/Engine.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "SceneInterface.h"
#include "UObject/StrongObjectPtr.h"
#endif

FAcStudioStage::~FAcStudioStage()
{
	for (UTexture* Texture : Textures)
	{
		if (IsValid(Texture))
		{
			Texture->ReleaseResource();
		}
	}
	for (AActor* Actor : Actors)
	{
		if (IsValid(Actor))
		{
			Actor->Destroy();
		}
	}
}

bool AcPrepareStudioMaterial(UMaterialInterface& Material, EShaderPlatform ShaderPlatform, FString& OutError)
{
	// IsComplete() on a dynamic instance does not check its parent. This resolves the parent's resource
	// and finishes only this material's shaders, before scene proxies can select a fallback material.
	Material.EnsureIsComplete();
	const FMaterialResource* Resource = Material.GetMaterialResource(ShaderPlatform);
	if (!Resource || !Resource->IsGameThreadShaderMapComplete())
	{
		OutError = FString::Printf(TEXT("material '%s' has no complete shader map; check the shader compile log "
			"and retry (no capture was saved)"), *Material.GetName());
		return false;
	}
	return true;
}

bool AcPrepareStudioMaterials(const UStaticMesh& Mesh, EShaderPlatform ShaderPlatform, FString& OutError)
{
	for (const FStaticMaterial& Slot : Mesh.GetStaticMaterials())
	{
		UMaterialInterface* Material = Slot.MaterialInterface;
		if (!Material)
		{
			OutError = TEXT("the item has a missing material; no capture was saved");
			return false;
		}
		if (!AcPrepareStudioMaterial(*Material, ShaderPlatform, OutError))
		{
			return false;
		}
	}
	return true;
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemStudioMaterialReadinessTest,
	"Mattekar.ItemStudio.MaterialReadiness",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FAcItemStudioMaterialReadinessTest::RunTest(const FString&)
{
	TStrongObjectPtr<UStaticMesh> Mesh(NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient));
	UMaterial* Parent = NewObject<UMaterial>(Mesh.Get(), NAME_None, RF_Transient);
	// A fresh shader map, deliberately not precompiled: the same state as an on-demand first load.
	Parent->ForceRecompileForRendering(EMaterialShaderPrecompileMode::None);
	UMaterialInstanceDynamic* Instance = UMaterialInstanceDynamic::Create(Parent, Mesh.Get());
	Mesh->GetStaticMaterials().Add(FStaticMaterial(Instance));
	const FMaterialResource* Resource = Instance->GetMaterialResource(GMaxRHIShaderPlatform);
	if (!TestNotNull(TEXT("The fresh parent has a material resource"), Resource))
	{
		return false;
	}
	TestTrue(TEXT("The dynamic instance reports complete without checking its parent"), Instance->IsComplete());
	TestFalse(TEXT("The parent shader map is not ready for capture"), Resource->IsGameThreadShaderMapComplete());
	FString Error;
	TestTrue(TEXT("Studio preparation finishes the parent's shaders"),
		AcPrepareStudioMaterials(*Mesh, GMaxRHIShaderPlatform, Error));
	TestTrue(TEXT("The parent shader map is now complete"), Resource->IsGameThreadShaderMapComplete());
	TestTrue(TEXT("An immediate repeat stays ready"), AcPrepareStudioMaterials(*Mesh, GMaxRHIShaderPlatform, Error));
	Mesh->GetStaticMaterials()[0].MaterialInterface = nullptr;
	TestFalse(TEXT("A missing material cannot silently draw a fallback"),
		AcPrepareStudioMaterials(*Mesh, GMaxRHIShaderPlatform, Error));
	TestFalse(TEXT("A failed preparation explains why"), Error.IsEmpty());
	return true;
}
#endif

AStaticMeshActor* AcSpawnStudioMesh(UWorld& World, UStaticMesh& Mesh, int32 Lod, FAcStudioStage& Stage)
{
	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags |= RF_Transient;
	AStaticMeshActor* Actor = World.SpawnActor<AStaticMeshActor>(GAcItemStudioOrigin, FRotator::ZeroRotator, Parameters);
	UStaticMeshComponent* Component = Actor ? Actor->GetStaticMeshComponent() : nullptr;
	if (!Component)
	{
		return nullptr;
	}
	Stage.Actors.Add(Actor);
	Component->SetMobility(EComponentMobility::Movable);
	Component->SetStaticMesh(&Mesh);
	// Never chosen by distance: the studio shows the LOD asked for, the mesh Pick and the marks read.
	Component->SetForcedLodModel(Lod + 1);
	Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Component->SetVisibleInSceneCaptureOnly(true);
	return Actor;
}

static void AcConfigureStudioCapture(USceneCaptureComponent2D& Capture, AcItemStudio::EView View, double Exposure)
{
	using AcItemStudio::EView;
	// The character preview's isolation: no world sun, sky, fog or reflections, unity exposure.
	// The regions view is a base colour capture of false-colour materials (AcApplyRegionMaterials).
	Capture.CaptureSource = View == EView::BaseColor || View == EView::Regions ? SCS_BaseColor
		: View == EView::Normal ? SCS_Normal : SCS_FinalColorLDR;
	Capture.FOVAngle = GAcItemStudioFieldOfView;
	Capture.PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
	Capture.ShowFlags.SetAtmosphere(false);
	Capture.ShowFlags.SetBloom(false);
	Capture.ShowFlags.SetDirectionalLights(false);
	Capture.ShowFlags.SetEyeAdaptation(false);
	Capture.ShowFlags.SetFog(false);
	// The world's sky light and reflection captures stay out too, so a shot does not depend on the level or the
	// time of day (polished metal therefore reflects nothing: stripes is the view for its surface).
	Capture.ShowFlags.SetReflectionEnvironment(false);
	Capture.ShowFlags.SetSkyLighting(false);
	Capture.ShowFlags.SetVolumetricFog(false);
	Capture.ShowFlags.SetMotionBlur(false);
	Capture.ShowFlags.SetTemporalAA(false);
	FPostProcessSettings& Post = Capture.PostProcessSettings;
	Post.bOverride_AutoExposureMethod = true;
	Post.AutoExposureMethod = AEM_Manual;
	Post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	Post.AutoExposureApplyPhysicalCameraExposure = false;
	Post.bOverride_AutoExposureBias = true;
	Post.AutoExposureBias = static_cast<float>(Exposure);
	Post.bOverride_VignetteIntensity = true;
	Post.VignetteIntensity = 0.0f;
	Post.bOverride_DynamicGlobalIlluminationMethod = true;
	Post.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::None;
	Post.bOverride_ReflectionMethod = true;
	Post.ReflectionMethod = EReflectionMethod::None;
	Capture.bAlwaysPersistRenderingState = true;
}

/**
 * A striped environment reflected by the surface: per pixel, the camera ray reflected about the captured world
 * normal, striped by its elevation. Flat panels reflect straight bands; waves, creases and facets break them
 * (a car body's zebra check). Lightly shaded by facing so the form still reads.
 */
static void AcStripeImage(const TArray<FLinearColor>& Normals, const FTransform& Camera, int32 Size, TArrayView64<FColor> OutPixels)
{
	constexpr double StripesPerHalfTurn = 9.0;
	const FVector Forward = Camera.GetUnitAxis(EAxis::X);
	const FVector Right = Camera.GetUnitAxis(EAxis::Y);
	const FVector Up = Camera.GetUnitAxis(EAxis::Z);
	const double TanHalf = FMath::Tan(FMath::DegreesToRadians(GAcItemStudioFieldOfView * 0.5));
	for (int32 Y = 0; Y < Size; ++Y)
	{
		for (int32 X = 0; X < Size; ++X)
		{
			const int64 Index = static_cast<int64>(Y) * Size + X;
			const FLinearColor& Encoded = Normals[Index];
			const FVector Normal = FVector(Encoded.R * 2.0 - 1.0, Encoded.G * 2.0 - 1.0, Encoded.B * 2.0 - 1.0).GetSafeNormal();
			if (Normal.IsNearlyZero())
			{
				continue;
			}
			const double U = ((X + 0.5) / Size * 2.0 - 1.0) * TanHalf;
			const double V = (1.0 - (Y + 0.5) / Size * 2.0) * TanHalf;
			const FVector Ray = (Forward + Right * U + Up * V).GetSafeNormal();
			const FVector Reflected = Ray - Normal * (2.0 * FVector::DotProduct(Ray, Normal));
			const double Elevation = FMath::Asin(FMath::Clamp(FVector::DotProduct(Reflected, Up), -1.0, 1.0));
			const double Phase = Elevation / UE_PI * StripesPerHalfTurn + 64.0;
			const bool bBright = Phase - FMath::FloorToDouble(Phase) < 0.5;
			const double Facing = 0.45 + 0.55 * FMath::Abs(FVector::DotProduct(Ray, Normal));
			const uint8 Level = static_cast<uint8>(FMath::Clamp((bBright ? 235.0 : 28.0) * Facing, 0.0, 255.0));
			OutPixels[Index] = FColor(Level, Level, Level, 255);
		}
	}
}

/**
 * Lays a lit picture over the studio's ground: each pixel keeps its own colour and adds the ground by Share
 * (AcCaptureBackgroundShare), the share of the black background the scene let through (an opaque surface none, a
 * translucent crystal some, an additive glow all, which only adds light).
 */
static void AcLayOverGround(TArrayView64<FColor> Pixels, TConstArrayView64<float> Share, const FColor& Ground)
{
	for (int64 Index = 0; Index < Pixels.Num(); ++Index)
	{
		const float Through = Share[Index];
		const FColor& Pixel = Pixels[Index];
		const auto Lay = [Through](uint8 Own, uint8 Behind)
		{
			return static_cast<uint8>(FMath::Min(255, FMath::RoundToInt32(Own + Behind * Through)));
		};
		Pixels[Index] = FColor(Lay(Pixel.R, Ground.R), Lay(Pixel.G, Ground.G), Lay(Pixel.B, Ground.B), 255);
	}
}

bool AcSpawnStudioCamera(UWorld& World, const FTransform& Transform, const AcItemStudio::FOptions& Options,
	FAcStudioStage& Stage, FAcStudioCamera& OutCamera)
{
	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags |= RF_Transient;
	AActor* CaptureActor = World.SpawnActor<AActor>(Parameters);
	if (!CaptureActor)
	{
		return false;
	}
	Stage.Actors.Add(CaptureActor);
	USceneCaptureComponent2D* Capture = NewObject<USceneCaptureComponent2D>(CaptureActor, NAME_None, RF_Transient);
	CaptureActor->SetRootComponent(Capture);
	CaptureActor->AddInstanceComponent(Capture);
	// Registering resets ShowFlags to the class defaults (USceneCaptureComponent::OnRegister), so the
	// studio's isolation is set after it: before, the world's sky ambient and sun lit every shot.
	Capture->bCaptureEveryFrame = false;
	Capture->bCaptureOnMovement = false;
	Capture->RegisterComponent();
	AcConfigureStudioCapture(*Capture, Options.View, Options.Exposure);
	Capture->SetWorldTransform(Transform);
	OutCamera.Capture = Capture;
	OutCamera.Size = FMath::Clamp(Options.Size, 256, 2048);
	OutCamera.RenderSize = OutCamera.Size * 2;
	OutCamera.bStripes = Options.Lighting == AcItemStudio::ELighting::Stripes && Options.View == AcItemStudio::EView::Lit;
	OutCamera.PictureSource = OutCamera.bStripes ? SCS_Normal : Capture->CaptureSource.GetValue();
	OutCamera.Picture = NewObject<UTextureRenderTarget2D>(Capture, NAME_None, RF_Transient);
	OutCamera.Picture->InitCustomFormat(OutCamera.RenderSize, OutCamera.RenderSize,
		OutCamera.bStripes ? PF_A32B32G32R32F : PF_B8G8R8A8, !OutCamera.bStripes);
	OutCamera.Background = NewObject<UTextureRenderTarget2D>(Capture, NAME_None, RF_Transient);
	OutCamera.Background->InitCustomFormat(OutCamera.RenderSize, OutCamera.RenderSize, PF_A32B32G32R32F, true);
	Stage.Textures.Add(OutCamera.Picture);
	Stage.Textures.Add(OutCamera.Background);
	return true;
}

/**
 * One panel, Shown alone. The other studio meshes stand in the same place, and a mesh left out of the capture's
 * show-only list still casts shadows, so they leave the scene for the shot: a Classic blade's shadow read as black
 * patches on the Remastered one (#2964). Shown keeps its own self-shadowing.
 */
bool AcCaptureStudio(const FAcStudioCamera& Camera, double FarthestSubject, UPrimitiveComponent& Shown,
	TConstArrayView<UPrimitiveComponent*> Meshes, const AcItemStudio::FOptions& Options, FImage& OutImage,
	UPrimitiveComponent* ShownEffect)
{
	for (UPrimitiveComponent* Mesh : Meshes)
	{
		Mesh->SetVisibility(Mesh == &Shown);
	}
	USceneCaptureComponent2D* Capture = Camera.Capture;
	Capture->ClearShowOnlyComponents();
	Capture->ShowOnlyComponent(&Shown);
	if (ShownEffect)
	{
		Capture->ShowOnlyComponent(ShownEffect);
	}
	const int32 RenderSize = Camera.RenderSize;
	const bool bStripes = Camera.bStripes;
	UTextureRenderTarget2D* Target = Camera.Picture;
	Capture->TextureTarget = Target;
	Capture->CaptureSource = Camera.PictureSource;
	// A payload's textures are created on first use: in the editor they compile asynchronously, then upload on
	// the render thread. Let this item's land, and its effect's (only their own, so unrelated compile work never
	// stalls a shot), or the first shot of an item draws it black.
#if WITH_EDITOR
	TArray<UMaterialInterface*> Materials;
	Shown.GetUsedMaterials(Materials);
	if (ShownEffect)
	{
		ShownEffect->GetUsedMaterials(Materials);
	}
	TArray<UTexture*> Textures;
	for (UMaterialInterface* Material : Materials)
	{
		if (const UMaterialInstance* Instance = Cast<UMaterialInstance>(Material))
		{
			for (const FTextureParameterValue& Parameter : Instance->TextureParameterValues)
			{
				if (Parameter.ParameterValue)
				{
					Textures.AddUnique(Parameter.ParameterValue);
				}
			}
		}
	}
	FTextureCompilingManager::Get().FinishCompilation(Textures);
#endif
	// At full resolution, not the mips the game camera's distance wanted (#4323).
	AcStreamInCaptureTextures(*Capture);
	if (!AcWaitForCapturePipelines(*Capture))
	{
		return false;
	}
	FlushRenderingCommands();
	// The first capture of a fresh view state can come back unexposed; discard one.
	Capture->CaptureScene();
	if (!AcWaitForCapturePipelines(*Capture))
	{
		return false;
	}
	Capture->CaptureScene();
	FImage Rendered;
	if (bStripes)
	{
		TArray<FLinearColor> Normals;
		FTextureRenderTargetResource* NormalResource = Target->GameThread_GetRenderTargetResource();
		if (!NormalResource || !NormalResource->ReadLinearColorPixels(Normals) || Normals.Num() != RenderSize * RenderSize)
		{
			return false;
		}
		Rendered.Init(RenderSize, RenderSize, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		AcStripeImage(Normals, Capture->GetComponentTransform(), RenderSize, Rendered.AsBGRA8());
	}
	else if (!FImageUtils::GetRenderTargetImage(Target, Rendered) || Rendered.Format != ERawImageFormat::BGRA8)
	{
		return false;
	}
	// Everything past the subject is background: paint it one flat colour, so the item reads cleanly and
	// shots line up.
	// The regions view's grey means "does not recolour", so its ground is dark too.
	const FColor Ground = Options.Lighting == AcItemStudio::ELighting::Stripes || Options.View == AcItemStudio::EView::Normal ||
		Options.View == AcItemStudio::EView::Regions ? FColor(8, 8, 10) : FColor(74, 76, 80);
	TArrayView64<FColor> Pixels = Rendered.AsBGRA8();
	// The second target is free once the picture is read back; it holds the scene colour or the depth.
	UTextureRenderTarget2D* Background = Camera.Background;
	Capture->TextureTarget = Background;
	if (Camera.PictureSource == SCS_FinalColorLDR)
	{
		// A lit picture's empty background is black; the ground shows through by the share of it the scene lets
		// through, so translucent surfaces keep their place over it (#3142).
		TArray<float> Share;
		if (!AcCaptureBackgroundShare(*Capture, *Background, Rendered.GetNumPixels(), Share))
		{
			return false;
		}
		AcLayOverGround(Pixels, Share, Ground);
	}
	else
	{
		// The G-buffer views (base colour, normals, stripes) have no translucent surfaces to keep.
		Capture->CaptureSource = SCS_SceneDepth;
		Capture->CaptureScene();
		TArray<FLinearColor> Depths;
		FTextureRenderTargetResource* DepthResource = Background->GameThread_GetRenderTargetResource();
		if (!DepthResource || !DepthResource->ReadLinearColorPixels(Depths) || Depths.Num() != Rendered.GetNumPixels())
		{
			return false;
		}
		for (int64 Index = 0; Index < Pixels.Num(); ++Index)
		{
			Pixels[Index] = Depths[Index].R > FarthestSubject ? Ground : FColor(Pixels[Index].R, Pixels[Index].G, Pixels[Index].B, 255);
		}
	}
	Rendered.ResizeTo(OutImage, Camera.Size, Camera.Size, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	return true;
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemStudioTranslucentTest,
	"Mattekar.ItemStudio.Translucent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

// A translucent surface with nothing behind it (a retail crystal on the Classic mesh) writes no depth, yet it draws
// over the ground rather than being painted over as background (#3142).
bool FAcItemStudioTranslucentTest::RunTest(const FString&)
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
	// A half-clear red crystal, lit by its own glow so the test needs no studio lights.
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
	FAcStudioStage Stage;
	AStaticMeshActor* Actor = AcSpawnStudioMesh(*World, *Cube, 0, Stage);
	UStaticMeshComponent* Component = Actor ? Actor->GetStaticMeshComponent() : nullptr;
	if (!TestNotNull(TEXT("the crystal is placed"), Component))
	{
		return false;
	}
	Component->SetMaterial(0, Crystal);
	AcItemStudio::FOptions Options;
	Options.Size = 256;
	FAcStudioCamera Camera;
	const FTransform Eye(FRotator::ZeroRotator, GAcItemStudioOrigin - FVector(400.0, 0.0, 0.0));
	FImage Shot;
	UPrimitiveComponent* Meshes[] = {Component};
	if (!TestTrue(TEXT("the studio camera is placed"), AcSpawnStudioCamera(*World, Eye, Options, Stage, Camera)) ||
		!TestTrue(TEXT("the crystal is captured"), AcCaptureStudio(Camera, 450.0, *Component, Meshes, Options, Shot)))
	{
		return false;
	}
	const TArrayView64<const FColor> Pixels = Shot.AsBGRA8();
	const FColor Centre = Pixels[static_cast<int64>(Shot.SizeY / 2) * Shot.SizeX + Shot.SizeX / 2];
	const FColor Corner = Pixels[0];
	TestTrue(FString::Printf(TEXT("the crystal draws (centre %s)"), *Centre.ToString()), Centre.R > Centre.G + 40);
	TestTrue(FString::Printf(TEXT("the ground shows through it (centre %s)"), *Centre.ToString()), Centre.G > 20);
	// The ground is grey, and the picture is linear until the shot is encoded, so it lands lighter than its value.
	TestTrue(FString::Printf(TEXT("empty background is the grey ground (corner %s)"), *Corner.ToString()),
		Corner.G > 40 && FMath::Max3(Corner.R, Corner.G, Corner.B) - FMath::Min3(Corner.R, Corner.G, Corner.B) <= 8);
	return true;
}
#endif
