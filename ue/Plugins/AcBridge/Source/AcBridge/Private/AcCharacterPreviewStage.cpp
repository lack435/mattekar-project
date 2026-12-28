#include "AcCharacterPreviewStage.h"

#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterPresentationDomain.h"
#include "AcEffectsDomain.h"
#include "AcObjectMirror.h"
#include "AcParticlePresentation.h"
#include "AcParticles.h"
#include "AcPreWorldCreationAppearance.h"
#include "AcPreWorldPresentationPolicy.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "Components/PointLightComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Animation/SkeletalMeshActor.h"
#include "Engine/PointLight.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

/** Sets the stage's capture onto the page under it (AcPreviewFigureAssetGen): exposed, tonemapped, premultiplied. */
static const TCHAR* const GAcPreviewFigureMaterialPath = TEXT("/Game/Mattekar/UI/M_PreviewFigure.M_PreviewFigure");
/**
 * The figure material's exposure of the capture's scene colour. The lights are as bright as the Inventory
 * portrait's final-colour capture needs; this brings the stage's figure down onto the material's tone curve.
 */
static constexpr float GAcPreviewFigureExposure = 0.625f;

/**
 * The figure's own meshes' bounds. Never its particles (an Umbraen's crown and smoke): they move every frame, and in
 * the bounds they set the camera bobbing with them (#2911).
 */
static FBox FigureBounds(AActor& Actor)
{
	FBox Bounds(ForceInit);
	Actor.ForEachComponent<UPrimitiveComponent>(true, [&Bounds](const UPrimitiveComponent* Primitive)
	{
		if (Primitive->IsRegistered() && !Primitive->IsA<UAcParticlePrimitive>())
		{
			Bounds += Primitive->Bounds.GetBox();
		}
	});
	return Bounds;
}

/** Bounds a standing figure could have: between 20 cm and 10 m tall. */
static bool IsPlausibleFigure(const FBox& Bounds)
{
	if (!Bounds.IsValid)
	{
		return false;
	}
	const FVector Centre = Bounds.GetCenter();
	const FVector Extent = Bounds.GetExtent();
	return !Centre.ContainsNaN() && !Extent.ContainsNaN() && Extent.Z >= 10.0 && Extent.Z <= 500.0;
}

FVector AcCharacterPreview::FocusPoint(
	AActor* Actor, const FVector& FallbackOrigin, EAcCharacterPreviewFraming Framing, uint32 HeritageKey)
{
	if (Framing == EAcCharacterPreviewFraming::Face)
	{
		return FallbackOrigin + FVector(0.0, 0.0, AcPreWorldCreationAppearance::FaceFramingHeight(HeritageKey));
	}
	if (Actor == nullptr)
	{
		return FallbackOrigin + FVector(0.0, 0.0, 145.0);
	}
	const FBox Bounds = FigureBounds(*Actor);
	if (IsPlausibleFigure(Bounds))
	{
		return FVector(
			FallbackOrigin.X, FallbackOrigin.Y,
			Bounds.GetCenter().Z);
	}
	return FallbackOrigin + FVector(0.0, 0.0, 145.0);
}

void AcCharacterPreview::ConfigureCapture(USceneCaptureComponent2D& Capture)
{
	Capture.CaptureSource =
		ESceneCaptureSource::SCS_FinalColorLDR;
	Capture.FOVAngle = AC_PREWORLD_PREVIEW_FOV_DEGREES;
	// The show flags go in as settings, never straight into ShowFlags: every (re)register runs
	// UpdateShowFlags, which copies the archetype's flags back and re-applies only these settings.
	// A global re-register (a scalability or custom-depth change mid-session) used to hand the stage
	// back the world's sun, sky light and eye adaptation, and the doll came out near white (#7463).
	// With EyeAdaptation off this preview stays at unity exposure even when the world volume owns
	// histogram bounds/speeds: the renderer ignores both bounds and bias. Temporal AA's history
	// smears behind a figure that turns under the pointer: FXAA instead.
	static const TCHAR* const DisabledShowFlags[] = {
		TEXT("Atmosphere"), TEXT("Bloom"), TEXT("DirectionalLights"), TEXT("EyeAdaptation"), TEXT("Fog"),
		TEXT("ReflectionEnvironment"), TEXT("SkyLighting"), TEXT("VolumetricFog"), TEXT("TemporalAA")};
	TArray<FEngineShowFlagsSetting> ShowFlagSettings;
	ShowFlagSettings.Reserve(UE_ARRAY_COUNT(DisabledShowFlags));
	for (const TCHAR* const FlagName : DisabledShowFlags)
	{
		FEngineShowFlagsSetting& Setting = ShowFlagSettings.AddDefaulted_GetRef();
		Setting.ShowFlagName = FlagName;
		Setting.Enabled = false;
	}
	Capture.SetShowFlagSettings(ShowFlagSettings);
	// Own the post-process fields that UAcLightingController's unbound ExposureGradeVolume
	// sets, so returning to char-select after being in world -- the volume persists and stays
	// enabled out of world -- cannot pull the world's grade into this SCS_FinalColorLDR
	// preview. A capture's own PostProcessSettings override world volumes for its view. These
	// are the preview's ORIGINAL values (engine/project defaults), so the common first-visit
	// preview is unchanged; only the two fields the volume actually shifts from default need
	// pinning -- exposure (histogram is the project default, and eye adaptation is off above,
	// so bias 0 stays neutral against the volume's -5.6 EV) and vignette (engine default 0.4
	// vs the volume's 0). The volume's tonemap/film/bloom values are themselves the engine
	// defaults, and bloom is disabled by show flag above, so they cannot alter this preview.
	FPostProcessSettings& PreviewPP = Capture.PostProcessSettings;
	PreviewPP.bOverride_AutoExposureMethod = true;
	PreviewPP.AutoExposureMethod = AEM_Histogram;
	PreviewPP.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	PreviewPP.AutoExposureApplyPhysicalCameraExposure = true;
	PreviewPP.bOverride_AutoExposureBias = true;
	PreviewPP.AutoExposureBias = 0.0f;
	PreviewPP.bOverride_VignetteIntensity = true;
	PreviewPP.VignetteIntensity = 0.4f;
	// Neutralise the shadow-grade and local-exposure overrides that ExposureGradeVolume drives
	// in Night/Dungeon Bright modes so returning to character select never tints the preview.
	PreviewPP.bOverride_ColorGammaShadows = true;
	PreviewPP.ColorGammaShadows = FVector4(1.0, 1.0, 1.0, 1.0);
	PreviewPP.bOverride_ColorCorrectionShadowsMax = true;
	PreviewPP.ColorCorrectionShadowsMax = 0.09f;
	PreviewPP.bOverride_LocalExposureHighlightContrastScale = true;
	PreviewPP.LocalExposureHighlightContrastScale = 1.0f;
	PreviewPP.bOverride_LocalExposureShadowContrastScale = true;
	PreviewPP.LocalExposureShadowContrastScale = 1.0f;
	// No Lumen in a view of one small figure: its GI and reflections cost a scene's worth of render
	// thread every frame and add nothing the three lights don't.
	PreviewPP.bOverride_DynamicGlobalIlluminationMethod = true;
	PreviewPP.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::None;
	PreviewPP.bOverride_ReflectionMethod = true;
	PreviewPP.ReflectionMethod = EReflectionMethod::None;
	// Captured on a change (the owner calls CaptureScene), never every frame: a full scene render of a
	// still figure each frame is what made the pre-world slow (review 15).
	Capture.bCaptureEveryFrame = false;
	Capture.bCaptureOnMovement = false;
}

/** The stage's lights and its figure share this channel and no other (AcCharacterPreview::LightByStageAlone). */
static void SetStageLightingChannel(UPrimitiveComponent& Primitive)
{
	const FLightingChannels& Channels = Primitive.LightingChannels;
	if (Channels.bChannel0 || Channels.bChannel1 || !Channels.bChannel2)
	{
		Primitive.SetLightingChannels(false, false, true);
	}
}

void AcCharacterPreview::LightByStageAlone(AActor& Actor)
{
	Actor.ForEachComponent<UPrimitiveComponent>(true, [](UPrimitiveComponent* Primitive)
	{
		SetStageLightingChannel(*Primitive);
	});
}

static APointLight* SpawnPreviewLight(UWorld& World, const FVector& Location, float Intensity,
	const FLinearColor& Color)
{
	APointLight* Light = World.SpawnActor<APointLight>(Location, FRotator::ZeroRotator);
	if (Light && Light->PointLightComponent)
	{
		UPointLightComponent* Component = Light->PointLightComponent;
		Component->SetLightingChannels(false, false, true);
		Component->SetUseInverseSquaredFalloff(false);
		Component->SetLightFalloffExponent(8.0f);
		Component->SetIntensity(Intensity);
		Component->SetAttenuationRadius(900.0f);
		Component->SetLightColor(Color);
		// A point light's shadow is six cube faces a capture; the figure alone gains little from it.
		Component->SetCastShadows(false);
	}
	return Light;
}

void AcCharacterPreview::SpawnLights(UWorld& World, const FVector& Origin, TObjectPtr<APointLight>& InOutKey,
	TObjectPtr<APointLight>& InOutFill, TObjectPtr<APointLight>& InOutRim)
{
	// Brightness comes from these lights alone: the capture's exposure is locked (eye adaptation off), so
	// no exposure bias can dim it. Retail's skins are pale and its cloth dark, so the light is soft and even
	// (a light skin must not clip to white while a dark tunic still reads): a warm-white key high front-left,
	// a broad neutral fill from the camera's side at most of the key, and a faint cool rim behind and above
	// the figure so its silhouette reads against the page under it.
	if (!InOutKey)
	{
		InOutKey = SpawnPreviewLight(World, Origin + FVector(170.0, -120.0, 190.0), 5.2f,
			FLinearColor(1.0f, 0.95f, 0.88f));
	}
	if (!InOutFill)
	{
		InOutFill = SpawnPreviewLight(World, Origin + FVector(220.0, 90.0, 110.0), 3.6f,
			FLinearColor(0.92f, 0.94f, 1.0f));
	}
	if (!InOutRim)
	{
		InOutRim = SpawnPreviewLight(World, Origin + FVector(-130.0, 70.0, 230.0), 6.0f,
			FLinearColor(0.80f, 0.86f, 1.0f));
	}
}

AcCharacterPreview::FView AcCharacterPreview::FitView(TConstArrayView<FBox> Parts, float Aspect, float HorizontalFovDegrees)
{
	constexpr double Fill = 0.94;
	FBox Bounds(ForceInit);
	for (const FBox& Part : Parts)
	{
		Bounds += Part;
	}
	FView View;
	View.LookAt = Bounds.IsValid ? Bounds.GetCenter() : FVector::ZeroVector;
	const double TanHorizontal = FMath::Tan(FMath::DegreesToRadians(0.5 * HorizontalFovDegrees)) * Fill;
	const double TanVertical = TanHorizontal / FMath::Max(0.05, static_cast<double>(Aspect));
	double Distance = 1.0;
	for (const FBox& Part : Parts)
	{
		const FVector Centre = Part.GetCenter() - View.LookAt;
		const FVector Extent = Part.GetExtent();
		// The camera stands at LookAt + (Distance, 0, 0): a point nearer by X is that much less deep. Up and down the
		// part's front edge decides.
		Distance = FMath::Max(Distance, Centre.X + Extent.X + (FMath::Abs(Centre.Z) + Extent.Z) / TanVertical);
		// Across, the part's outline from above is the ellipse in its box: the point of it that needs the most room.
		// A skirt has no cloth in the box's front corners, and fitting those stood its wearer smaller than others.
		Distance = FMath::Max(Distance,
			Centre.X + FMath::Abs(Centre.Y) / TanHorizontal + FMath::Sqrt(FMath::Square(Extent.X) + FMath::Square(Extent.Y / TanHorizontal)));
	}
	View.Distance = Distance;
	return View;
}

/** The first stage's spot, far below the world; each further stage stands this far along -Y from the last. */
static const FVector GAcPreviewStageOrigin(0.0, 0.0, -100000.0);
static constexpr double GAcPreviewStageSpacing = 2000.0;

/** The stages holding a spot now, by slot (a destroyed stage's slot frees itself). */
static TArray<TWeakObjectPtr<const UAcCharacterPreviewStage>> GAcPreviewStageSlots;

FVector UAcCharacterPreviewStage::ClaimOrigin()
{
	if (Slot == INDEX_NONE)
	{
		Slot = GAcPreviewStageSlots.IndexOfByPredicate([](const TWeakObjectPtr<const UAcCharacterPreviewStage>& Holder)
		{
			return !Holder.IsValid();
		});
		if (Slot == INDEX_NONE)
		{
			Slot = GAcPreviewStageSlots.Add(this);
		}
		else
		{
			GAcPreviewStageSlots[Slot] = this;
		}
	}
	return GAcPreviewStageOrigin - FVector(0.0, GAcPreviewStageSpacing * Slot, 0.0);
}

void UAcCharacterPreviewStage::Update(UWorld& World, UAcBridgeSubsystem& Subsystem, uint32 SetupId, uint64 Generation,
	const FAcCharacterPreviewComposition& Composition, float Dt)
{
	// The target follows the size the preview is presented at (a 512 target shown at 720 blurs), Supersample times
	// over: the figure material's bilinear read averages each presented pixel's texels, the capture's only
	// anti-aliasing. A tall preview (the barber's fills its window's height) gets a tall target in proportion.
	const int32 Width = AcPreWorldPreviewTargetEdge(PresentedWidth) * Supersample;
	const float Aspect = PresentedWidth > 1.0f && PresentedHeight > 1.0f ? PresentedHeight / PresentedWidth : 1.0f;
	const int32 Height = FMath::Clamp(FMath::RoundToInt32(static_cast<float>(Width) * Aspect), 64, MaxTargetHeight);
	if (Target == nullptr)
	{
		Target = NewObject<UTextureRenderTarget2D>(this);
		// Scene colour with the figure's coverage inverted in alpha: alpha 1 (nothing drawn) until the first capture.
		Target->RenderTargetFormat = RTF_RGBA16f;
		Target->ClearColor = FLinearColor(0.0f, 0.0f, 0.0f, 1.0f);
		Target->InitAutoFormat(Width, Height);
		Target->UpdateResourceImmediate(true);
	}
	else if (Target->SizeX != Width || Target->SizeY != Height)
	{
		Target->ResizeTarget(Width, Height);
	}
	if (FigureMaterial == nullptr)
	{
		if (UMaterialInterface* Figure = LoadObject<UMaterialInterface>(nullptr, GAcPreviewFigureMaterialPath))
		{
			FigureMaterial = UMaterialInstanceDynamic::Create(Figure, this);
			FigureMaterial->SetTextureParameterValue(TEXT("Figure"), Target);
			FigureMaterial->SetScalarParameterValue(TEXT("Exposure"), GAcPreviewFigureExposure);
		}
	}
	const FVector Origin = ClaimOrigin();
	if (Capture == nullptr)
	{
		const FVector LookTarget = AcCharacterPreview::FocusPoint(Actor, Origin, Framing, FramedHeritage);
		const FVector CameraLocation = LookTarget + FVector(Distance, 0.0, 0.0);
		Capture = World.SpawnActor<ASceneCapture2D>(CameraLocation,
			FRotationMatrix::MakeFromX(LookTarget - CameraLocation).Rotator());
		if (Capture != nullptr)
		{
			USceneCaptureComponent2D* CaptureComponent = Capture->GetCaptureComponent2D();
			CaptureComponent->TextureTarget = Target;
			AcCharacterPreview::ConfigureCapture(*CaptureComponent);
			// Scene colour and coverage, not the final picture: the figure material tonemaps it and sets it onto
			// the page, so there is no backdrop to frame it (#2911).
			CaptureComponent->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
		}
	}
	AcCharacterPreview::SpawnLights(World, Origin, KeyLight, FillLight, RimLight);
	// CharacterPresentation lets go of every rig when the world resets (DetachAllRuntimeSkeletalBindings): a figure
	// that lost its mesh stands again, as does one for another setup.
	const ASkeletalMeshActor* Skeletal = Cast<ASkeletalMeshActor>(Actor);
	const bool bLostMesh = Skeletal != nullptr && (Skeletal->GetSkeletalMeshComponent() == nullptr ||
		Skeletal->GetSkeletalMeshComponent()->GetSkeletalMeshAsset() == nullptr);
	if (Actor != nullptr && (AppliedSetupId != SetupId || bLostMesh))
	{
		ClearHighlight();
		Actor->Destroy();
		Actor = nullptr;
		AppliedGeneration = 0u;
		AppliedSetupId = 0u;
	}
	UAcObjectMirror* Mirror = Subsystem.GetDomain<UAcObjectMirror>();
	UAcCharacterPresentationDomain* CharacterPresentation = Subsystem.GetDomain<UAcCharacterPresentationDomain>();
	UAcEffectsDomain* Effects = Subsystem.GetDomain<UAcEffectsDomain>();
	if (Actor == nullptr && Mirror != nullptr)
	{
		Actor = Mirror->SpawnPreWorldPreviewActor(SetupId, FTransform(FRotator::ZeroRotator, Origin));
		if (Actor != nullptr)
		{
			AppliedSetupId = SetupId;
			// A new figure is captured whatever else stayed the same (the same dress on a respawned rig).
			CapturedKey.Reset();
			bEmittersPending = true;
			EmitterRetrySecondsLeft = 0.0f;
		}
	}
	if (Actor != nullptr && Effects != nullptr && bEmittersPending)
	{
		EmitterRetrySecondsLeft -= Dt;
		if (EmitterRetrySecondsLeft <= 0.0f)
		{
			AttachEmitters(*Effects);
		}
	}
	// Retail's barber room draws the figure at size 1 before a fixed camera, which a larger one would leave.
	const double Scale = BarberEnvironmentSetupId ? 1.0 : FigureScale;
	if (Actor != nullptr)
	{
		Actor->SetActorRotation(FRotator(0.0, YawDegrees, 0.0));
		Actor->SetActorScale3D(FVector(Scale));
	}
	UpdateBarberEnvironment(World, Subsystem, Origin);
	if (Capture && BarberEnvironmentSetupId && Framing == EAcCharacterPreviewFraming::Face)
	{
		// Retail faces along its +Y. The stage's figure faces the existing -X view, so the room turns with the view.
		// Tumerok and Olthoi use the lower, further camera (re/wire/ui-barber.md).
		const bool bLower = FramedHeritage == 6 || FramedHeritage == 12 || FramedHeritage == 13;
		const double ZoomScale = Distance / AcPreWorldCreationAppearance::FaceFramingDistance(FramedHeritage);
		Capture->SetActorLocationAndRotation(Origin + (bLower ? FVector(80.0 * ZoomScale, 0.0, 150.0)
			: FVector(65.0 * ZoomScale, 0.0, 170.0)), FRotator(0.0, 180.0, 0.0));
	}
	else if (Capture != nullptr && Framing == EAcCharacterPreviewFraming::Fill)
	{
		// The whole figure edge to edge in the target's shape: its parts as they stand now (the doll's figure never
		// turns).
		TArray<FBox> Parts;
		if (const UAcRuntimeSkeletalCacheDomain* SkeletalCache = Subsystem.GetDomain<UAcRuntimeSkeletalCacheDomain>())
		{
			CollectPosedFigureParts(*SkeletalCache, Parts);
		}
		FBox Bounds(ForceInit);
		for (const FBox& Part : Parts)
		{
			Bounds += Part;
		}
		if (!IsPlausibleFigure(Bounds))
		{
			// An imported rig: its meshes' bounds, round about its upright axis (a turn does not zoom).
			Bounds = Actor != nullptr ? FigureBounds(*Actor) : FBox(ForceInit);
			if (!IsPlausibleFigure(Bounds))
			{
				// A figure about 1.8 m tall standing on the stage's spot.
				Bounds = FBox::BuildAABB(Origin + FVector(0.0, 0.0, 90.0), FVector(40.0, 40.0, 90.0));
			}
			FVector Centre = FVector::ZeroVector;
			FVector Extent = FVector::ZeroVector;
			Bounds.GetCenterAndExtents(Centre, Extent);
			const double Across = FMath::Max(Extent.X, Extent.Y);
			Parts.Reset();
			Parts.Add(FBox::BuildAABB(Centre, FVector(Across, Across, Extent.Z)));
		}
		const float TargetAspect = Target != nullptr && Target->SizeY > 0
			? static_cast<float>(Target->SizeX) / static_cast<float>(Target->SizeY) : 1.0f;
		const float FieldOfView = BarberEnvironmentSetupId ? 45.0f : AC_PREWORLD_PREVIEW_FOV_DEGREES;
		const AcCharacterPreview::FView View = AcCharacterPreview::FitView(Parts, TargetAspect, FieldOfView);
		const double ZoomedDistance = View.Distance * Distance / DefaultDistance;
		Capture->SetActorLocationAndRotation(View.LookAt + FVector(ZoomedDistance, 0.0, 0.0), FRotator(0.0, 180.0, 0.0));
	}
	else if (Capture != nullptr)
	{
		// The camera stands on +X looking back along -X, so the screen's right is world -Y.
		const FVector PanOffset = FVector(0.0, -PanHorizontal, PanVertical) * Scale;
		const double ViewDistance = Distance * Scale;
		// A tall view frames its top square as a square view would and shows what is below in the rest: the face
		// stays where the face framing puts it and the body continues under it. The field of view is horizontal,
		// so the view spans this much across at the camera's distance.
		const double Across = 2.0 * ViewDistance * FMath::Tan(FMath::DegreesToRadians(AC_PREWORLD_PREVIEW_FOV_DEGREES * 0.5));
		const double TallRatio = Target && Target->SizeX > 0
			? static_cast<double>(Target->SizeY) / static_cast<double>(Target->SizeX) : 1.0;
		const FVector TallDrop(0.0, 0.0, -0.5 * Across * FMath::Max(TallRatio - 1.0, 0.0));
		FVector Focus = AcCharacterPreview::FocusPoint(Actor, Origin, Framing, FramedHeritage);
		if (Framing == EAcCharacterPreviewFraming::Face)
		{
			// A face's height is given for a figure of size 1; the body's focus comes from the figure as it stands.
			Focus = Origin + (Focus - Origin) * Scale;
		}
		const FVector LookTarget = Focus + PanOffset + TallDrop;
		const FVector CameraLocation = LookTarget + FVector(ViewDistance, 0.0, 0.0);
		Capture->SetActorLocationAndRotation(CameraLocation,
			FRotationMatrix::MakeFromX(LookTarget - CameraLocation).Rotator());
	}
	Characters = CharacterPresentation;
	const uint32 BodyRevision = CharacterPresentation != nullptr ? CharacterPresentation->GetPreviewBodyRevision() : 0u;
	if (Actor != nullptr && CharacterPresentation != nullptr &&
		(AppliedGeneration != Generation || AppliedBodyRevision != BodyRevision) &&
		CharacterPresentation->ApplyPreviewComposition(Actor, SetupId, Composition.PartSwaps,
			Composition.TextureOverrides, Composition.PaletteShifts, Composition.Palettes,
			Composition.PartTextureChanges, 0u, /*bCharacter=*/true))
	{
		AppliedGeneration = Generation;
		AppliedBodyRevision = BodyRevision;
		// A new dress brings new armour pieces: the lit parts are lit again on them.
		bHighlightDirty = bHighlightDirty || !HighlightParts.IsEmpty();
	}
	USceneCaptureComponent2D* CaptureComponent = Capture != nullptr ? Capture->GetCaptureComponent2D() : nullptr;
	if (CaptureComponent)
	{
		CaptureComponent->FOVAngle = BarberEnvironmentSetupId ? 45.0f : AC_PREWORLD_PREVIEW_FOV_DEGREES;
	}
	// Capture on a change only: the camera, the figure's turn or dress, or the target's size. A change keeps it
	// capturing a moment longer while the figure's textures stream in.
	const FString CaptureKey = FString::Printf(TEXT("%.2f|%.2f|%.2f|%.2f|%.2f|%d|%dx%d|%llu|%u|%d"), YawDegrees, Distance, Scale,
		PanHorizontal, PanVertical, static_cast<int32>(Framing), Target ? Target->SizeX : 0, Target ? Target->SizeY : 0,
		static_cast<unsigned long long>(AppliedGeneration), AppliedBodyRevision, Actor != nullptr ? 1 : 0);
	if (CaptureKey != CapturedKey)
	{
		CapturedKey = CaptureKey;
		SettleSecondsLeft = SettleSeconds;
	}
	if (bHighlightDirty && Actor != nullptr)
	{
		ApplyHighlight();
	}
	if (bCaptureRequested)
	{
		// A copy's pose and an overlay reach the renderer at the end of the frame: a few frames' captures see them.
		bCaptureRequested = false;
		SettleSecondsLeft = FMath::Max(SettleSecondsLeft, RequestedCaptureSeconds);
	}
	// The figure's own particle emitters (an Umbraen's shadow crown, an Undead's flame) keep moving after a change
	// settles: while any runs, capture at a modest rate so they stay alive without a scene render every frame.
	bool bEmittersRunning = false;
	TArray<UAcParticleComponent*> Emitters;
	if (Actor != nullptr)
	{
		Actor->GetComponents<UAcParticleComponent>(Emitters, true);
		for (UAcParticleComponent* Emitter : Emitters)
		{
			if (!Emitter)
			{
				continue;
			}
			// Seen only through this stage's capture (an emitter the effects domain attaches late included), it
			// faces, culls and picks its detail against that camera, not the world's a kilometre away (#2911).
			Emitter->SetPrivateViewer(CaptureComponent);
			// A finished finite emitter stops ticking: only a ticking one still moves. (Emitters are never
			// activated, so IsActive() says nothing: gating on it left the crown frozen, or unseen when it
			// attached after the settle.)
			bEmittersRunning = bEmittersRunning || Emitter->IsComponentTickEnabled();
		}
	}
	EmitterCaptureSecondsLeft -= Dt;
	const bool bEmitterFrameDue = bEmittersRunning && EmitterCaptureSecondsLeft <= 0.0f;
	if ((SettleSecondsLeft > 0.0f || bEmitterFrameDue) && CaptureComponent != nullptr && Actor != nullptr &&
		AppliedGeneration != 0u)
	{
		SettleSecondsLeft -= Dt;
		EmitterCaptureSecondsLeft = EmitterCaptureSeconds;
		// Emitters tick after this: without it an eye's glow trails a turned head by a frame (#10017).
		for (UAcParticleComponent* Emitter : Emitters)
		{
			if (Emitter && Emitter->IsComponentTickEnabled())
			{
				Emitter->RedrawInPlace();
			}
		}
		// The capture shows this stage's figure alone, never another stage's. Gathered for every capture: a
		// particle makes its geometry when it is first born, after the figure was dressed.
		CaptureComponent->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
		CaptureComponent->ClearShowOnlyComponents();
		CaptureComponent->ShowOnlyActorComponents(Actor, true);
		if (BarberEnvironment)
		{
			CaptureComponent->ShowOnlyActorComponents(BarberEnvironment, true);
		}
		// A new dress (or a new armour piece) brings the world's shared materials again.
		IsolateFigureMaterials();
		// ...and parts that are lit by the world's lights until put on the stage's channel.
		AcCharacterPreview::LightByStageAlone(*Actor);
		if (BarberEnvironment)
		{
			AcCharacterPreview::LightByStageAlone(*BarberEnvironment);
		}
		// The lit copy stands as the figure stands now (its idle moves it).
		RefreshHighlightPose();
		CaptureComponent->CaptureScene();
	}
}

void UAcCharacterPreviewStage::SetBarberEnvironment(uint32 SetupId)
{
	if (SetupId != BarberEnvironmentSetupId)
	{
		BarberEnvironmentSetupId = SetupId;
		RequestCapture();
	}
}

void UAcCharacterPreviewStage::UpdateBarberEnvironment(UWorld& World, UAcBridgeSubsystem& Subsystem,
	const FVector& Origin)
{
	if (AppliedBarberEnvironmentSetupId == BarberEnvironmentSetupId)
	{
		return;
	}
	if (BarberEnvironment)
	{
		BarberEnvironment->Destroy();
		BarberEnvironment = nullptr;
	}
	AppliedBarberEnvironmentSetupId = 0u;
	UAcAssetLibrary* Assets = Subsystem.GetDomain<UAcAssetLibrary>();
	if (!BarberEnvironmentSetupId || !Assets)
	{
		return;
	}
	bool bPending = false;
	UStaticMesh* Mesh = Assets->ResolveStreamedMesh(BarberEnvironmentSetupId, &bPending);
	if (bPending)
	{
		return;
	}
	AppliedBarberEnvironmentSetupId = BarberEnvironmentSetupId;
	if (Mesh)
	{
		FActorSpawnParameters Parameters;
		Parameters.ObjectFlags |= RF_Transient;
		BarberEnvironment = World.SpawnActor<AStaticMeshActor>(Origin, FRotator(0.0, -90.0, 0.0), Parameters);
		if (BarberEnvironment)
		{
			UStaticMeshComponent* Component = BarberEnvironment->GetStaticMeshComponent();
			Component->SetMobility(EComponentMobility::Movable);
			Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Component->SetCanEverAffectNavigation(false);
			Component->SetStaticMesh(Mesh);
			RequestCapture();
		}
	}
}

UMaterialInterface* UAcCharacterPreviewStage::GetFigureMaterial() const
{
	return FigureMaterial;
}

void UAcCharacterPreviewStage::AttachEmitters(UAcEffectsDomain& Effects)
{
	// The stage retries its figure's emitters itself: the effects domain retries a runtime particle mesh that is
	// still building only in world, and the creator stands before it (a cold start showed no crown, #2911).
	TArray<TWeakObjectPtr<UAcParticleComponent>> Attached;
	Effects.AttachParticleEmitters(Actor, AppliedSetupId, &Attached, &bEmittersPending);
	if (bEmittersPending)
	{
		// All or none, as the domain's own retry: a partial set would be attached again beside itself.
		for (const TWeakObjectPtr<UAcParticleComponent>& Weak : Attached)
		{
			if (UAcParticleComponent* Emitter = Weak.Get())
			{
				Emitter->DestroyComponent();
			}
		}
		EmitterRetrySecondsLeft = EmitterRetrySeconds;
	}
}

void UAcCharacterPreviewStage::Teardown()
{
	ClearHighlight();
	HighlightParts.Reset();
	HighlightIntensity = 0.0f;
	bHighlightDirty = false;
	bCaptureRequested = false;
	for (AActor* Spawned : {static_cast<AActor*>(Actor), static_cast<AActor*>(BarberEnvironment),
		static_cast<AActor*>(Capture), static_cast<AActor*>(KeyLight),
		static_cast<AActor*>(FillLight), static_cast<AActor*>(RimLight)})
	{
		if (Spawned != nullptr)
		{
			Spawned->Destroy();
		}
	}
	Actor = nullptr;
	BarberEnvironment = nullptr;
	Capture = nullptr;
	KeyLight = nullptr;
	FillLight = nullptr;
	RimLight = nullptr;
	Target = nullptr;
	FigureMaterial = nullptr;
	bEmittersPending = false;
	AppliedGeneration = 0u;
	AppliedSetupId = 0u;
	AppliedBarberEnvironmentSetupId = 0u;
	// The framing follows the owner (it sets it), so a new preview starts from that framing's view.
	ResetView();
	CapturedKey.Reset();
	SettleSecondsLeft = 0.0f;
	if (GAcPreviewStageSlots.IsValidIndex(Slot) && GAcPreviewStageSlots[Slot].Get() == this)
	{
		GAcPreviewStageSlots[Slot].Reset();
	}
	Slot = INDEX_NONE;
}

void UAcCharacterPreviewStage::SetDefaultYawDegrees(float InDegrees)
{
	DefaultYawDegrees = AcPreWorldNormalizePreviewYaw(InDegrees);
	YawDegrees = DefaultYawDegrees;
}

void UAcCharacterPreviewStage::RequestCapture()
{
	bCaptureRequested = true;
}

void UAcCharacterPreviewStage::Rotate(float DeltaDegrees)
{
	YawDegrees = AcPreWorldNormalizePreviewYaw(YawDegrees + DeltaDegrees);
}

void UAcCharacterPreviewStage::Pan(float DeltaHorizontal, float DeltaVertical)
{
	PanHorizontal = AcPreWorldClampPreviewPan(PanHorizontal + DeltaHorizontal, Distance);
	PanVertical = AcPreWorldClampPreviewPan(PanVertical + DeltaVertical, Distance);
}

void UAcCharacterPreviewStage::Zoom(float Notches)
{
	Distance = AcPreWorldZoomPreviewDistance(Distance, Notches);
	// A closer view shows less: the pan stays inside what the new distance allows.
	PanHorizontal = AcPreWorldClampPreviewPan(PanHorizontal, Distance);
	PanVertical = AcPreWorldClampPreviewPan(PanVertical, Distance);
}

void UAcCharacterPreviewStage::ResetView()
{
	YawDegrees = DefaultYawDegrees;
	Distance = Framing == EAcCharacterPreviewFraming::Face
		? AcPreWorldCreationAppearance::FaceFramingDistance(FramedHeritage) : DefaultDistance;
	PanHorizontal = 0.0f;
	PanVertical = 0.0f;
}

void UAcCharacterPreviewStage::SetFraming(EAcCharacterPreviewFraming InFraming, uint32 HeritageKey)
{
	// The face is framed again for a new heritage: each heritage's head sits elsewhere (#2198).
	const bool bNewFace = InFraming == EAcCharacterPreviewFraming::Face && HeritageKey != FramedHeritage;
	FramedHeritage = HeritageKey;
	if (InFraming == Framing && !bNewFace)
	{
		return;
	}
	Framing = InFraming;
	ResetView();
}

FString UAcCharacterPreviewStage::DescribeCamera() const
{
	return FString::Printf(TEXT("%.1f,%.1f,%.1f,%.1f,%d"), YawDegrees, Distance, PanHorizontal, PanVertical,
		Target ? Target->SizeX : 0);
}
