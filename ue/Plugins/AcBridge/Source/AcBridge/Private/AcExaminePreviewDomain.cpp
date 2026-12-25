#include "AcExaminePreviewDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcCharacterPresentationDomain.h"
#include "AcEffectsDomain.h"
#include "AcFrameContext.h"
#include "AcInventoryDomain.h"
#include "AcInventoryHelpers.h"
#include "AcItemReplacementComponent.h"
#include "AcLobbyDomain.h"
#include "AcObjectMirror.h"
#include "AcObjectShot.h"
#include "AcOwnPrimitiveData.h"
#include "AcStaticParticles.h"
#include "AcStaticWeaponElementComponent.h"
#include "AcTargetHud.h"
#include "AcTargetHudDomain.h"
#include "AcUiInventoryModel.h"
#include "AcWeatherDomain.h"
#include "AcWorldNameQuery.h"
#include "AcWorldStreamer.h"
#include "AcWorldTooltipDomain.h"
#include "AcParticlePresentation.h"
#include "AcCharacterPreviewStage.h"
#include "AcPrimitiveDataSlots.h"
#include "Components/PointLightComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/PointLight.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Kit/AcUiItemSlot.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "MattekarPlayerSettings.h"
#include "Util/AcSurfaceMath.h"

static TAutoConsoleVariable<float> CVarExaminePreviewExposureEV(
	TEXT("ac.ExaminePreview.ExposureEV"), 0.0f,
	TEXT("#8701: stops the examine preview is exposed above its default: it is lit by its own studio light, never the "
		"world's."),
	ECVF_Default);

/** The character preview's figure material (AcPreviewFigureAssetGen): scene colour exposed, tone-mapped and set onto the
 *  plate by its coverage. */
static const TCHAR* const GAcExaminePreviewFigurePath = TEXT("/Game/Mattekar/UI/M_PreviewFigure.M_PreviewFigure");
/** The figure material's exposure: an effect's sprites reach it at their own brightness (a scene colour capture runs no
 *  exposure, so their inverse exposure is 1), and this sets them on its tone curve where the world's sets them. */
static constexpr float GAcExaminePreviewFigureExposure = 1.0f / 0.6f;
/** The live capture's edge in texels: about twice the preview as presented on a high-DPI screen (no AA of its own). */
static constexpr int32 GAcExaminePreviewTargetEdge = 384;
static constexpr double GAcExaminePreviewFieldOfView = 30.0;
static constexpr double GAcExaminePreviewPitch = 10.0;
static constexpr double GAcExaminePreviewFlatPitch = 40.0;
/** A pack item's stand-in stands this far above the player's feet: near enough to keep Niagara weapon effects within
 *  normal tick/cull range, while view-lighting channel isolation keeps every world light off it (#8728). */
static constexpr double GAcExaminePreviewStandInHeight = 220.0;

/** How long an object with only its icon to show waits before showing it (its actor may be a frame or two away). */
static constexpr float GAcExaminePreviewIconGraceSeconds = 0.5f;

EAcExaminePreviewSource AcExaminePreview::Choose(const FInputs& Inputs)
{
	if (!Inputs.bOptionOn || !Inputs.bDetailsShown || Inputs.Iid <= 0)
	{
		return EAcExaminePreviewSource::None;
	}
	if (Inputs.bLiveActor)
	{
		return EAcExaminePreviewSource::Live;
	}
	if (Inputs.bStandIn)
	{
		return EAcExaminePreviewSource::StandIn;
	}
	return Inputs.bIconKnown ? EAcExaminePreviewSource::Icon : EAcExaminePreviewSource::None;
}

int32 AcExaminePreview::TakeCaptureSteps(float Dt, float& InOutCarry)
{
	InOutCarry += FMath::Max(Dt, 0.0f);
	const int32 Steps = FMath::FloorToInt32(InOutCarry / CaptureSeconds);
	InOutCarry -= static_cast<float>(Steps) * CaptureSeconds;
	// A long hitch turns the figure by one step, not by the whole stall.
	return FMath::Min(Steps, 1);
}

FViewLightingChannels AcExaminePreview::StudioViewLightingChannels()
{
	FViewLightingChannels Channels;
	Channels.bViewChannel0 = false;
	Channels.bViewChannel1 = true;
	return Channels;
}

void AcExaminePreview::ConfigureCapture(USceneCaptureComponent2D& Capture)
{
	Capture.bCaptureEveryFrame = false;
	Capture.bCaptureOnMovement = false;
	Capture.FOVAngle = GAcExaminePreviewFieldOfView;
	Capture.PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
	// Scene colour with its coverage, exposed and tone-mapped by the figure material. Not the final picture: its post
	// pass fed an effect's sprites many times too bright (a flame's smoke and cool edges a white-blue), and its
	// coverage is lost.
	Capture.CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
	// #8728: isolate the preview capture from external world lights (portals, torches, lamp posts, nearby spell/weapon
	// lights, and directional lights even in Shipping builds) via view-lighting channel 1. World lights stay on view
	// channel 0 and only the preview's own studio lights share view channel 1, so zero component lighting-channel swaps
	// or proxy rebuilds are needed on the live subject. External FX simple lights are excluded by PRM_UseShowOnlyList;
	// a subject's own Niagara simple lights are not filtered by ViewLightingChannels (tracked in #9100).
	Capture.ViewLightingChannels = StudioViewLightingChannels();
	// The preview's studio light lights it, never the world's sun, sky or reflections: under those a lone object lacks
	// the bounce light the world gives it, and a face in the world came out near black. What would draw the world's air
	// in front of a lone object or smear a turning one stays off. Settings, not ShowFlags: a re-register resets
	// ShowFlags and re-applies only these (#7463).
	static const TCHAR* const DisabledShowFlags[] = {TEXT("Atmosphere"), TEXT("Bloom"), TEXT("DirectionalLights"),
		TEXT("EyeAdaptation"), TEXT("Fog"), TEXT("MotionBlur"), TEXT("ReflectionEnvironment"), TEXT("SkyLighting"),
		TEXT("VolumetricFog"), TEXT("TemporalAA")};
	TArray<FEngineShowFlagsSetting> ShowFlagSettings;
	for (const TCHAR* const FlagName : DisabledShowFlags)
	{
		FEngineShowFlagsSetting& Setting = ShowFlagSettings.AddDefaulted_GetRef();
		Setting.ShowFlagName = FlagName;
		Setting.Enabled = false;
	}
	Capture.SetShowFlagSettings(ShowFlagSettings);
	// No Lumen for one small object: its scene would be the whole world's, a frame's worth of render thread.
	FPostProcessSettings& Post = Capture.PostProcessSettings;
	Post.bOverride_DynamicGlobalIlluminationMethod = true;
	Post.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::None;
	Post.bOverride_ReflectionMethod = true;
	Post.ReflectionMethod = EReflectionMethod::None;
}

void AcExaminePreview::ConfigureStudioLight(UPointLightComponent& Light)
{
	Light.SetMobility(EComponentMobility::Movable);
	// Light every primitive in the capture regardless of its AcDungeonAmbientChannels mask (native 0, Remastered
	// architecture 0+1, authored prop 0+2, occupant 0+1+2, or preview-only channel 2).
	Light.SetLightingChannels(true, true, true);
	// #8728: only the examine preview's view-lighting channel sees these lights, never the main player view.
	Light.ViewLightingChannels = StudioViewLightingChannels();
	// Lumen direct lighting ignores ViewLightingChannelMask: keep these lights out of GI and reflections too.
	Light.bAffectGlobalIllumination = false;
	Light.bAffectReflection = false;
	Light.SetIndirectLightingIntensity(0.0f);
	Light.SetVisibility(false);
	// SpawnActor already created the initial FLightSceneProxy with default ViewLightingChannels (channel 0);
	// rebuild the proxy so it carries channel 1 and the GI/reflection exclusions.
	Light.MarkRenderStateDirty();
}

AcExaminePreview::FScopedAmbientGlowSuppression::FScopedAmbientGlowSuppression(
	TConstArrayView<UPrimitiveComponent*> Components)
{
	for (UPrimitiveComponent* Component : Components)
	{
		if (!Component || AcOwnPrimitiveData::IsOwned(*Component))
		{
			continue;
		}
		const TArray<float>& Data = Component->GetCustomPrimitiveData().Data;
		if (Data.IsValidIndex(AcPrimitiveDataSlots::InteriorAmbient) &&
			Data[AcPrimitiveDataSlots::InteriorAmbient] != 0.0f)
		{
			Saved.Add({Component, Data[AcPrimitiveDataSlots::InteriorAmbient]});
			Component->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::InteriorAmbient, 0.0f);
		}
	}
}

AcExaminePreview::FScopedAmbientGlowSuppression::~FScopedAmbientGlowSuppression()
{
	for (const FEntry& Entry : Saved)
	{
		if (IsValid(Entry.Component))
		{
			Entry.Component->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::InteriorAmbient, Entry.Value);
		}
	}
}

void UAcExaminePreviewDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
}

void UAcExaminePreviewDomain::Deinitialize()
{
	Teardown();
	Subsystem = nullptr;
}

void UAcExaminePreviewDomain::OnBridgeLost()
{
	Teardown();
}

void UAcExaminePreviewDomain::Teardown()
{
	Park();
	if (LiveCapture)
	{
		LiveCapture->Destroy();
		LiveCapture = nullptr;
	}
	for (TObjectPtr<APointLight>* Light : {&KeyLight, &FillLight, &RimLight})
	{
		if (*Light)
		{
			(*Light)->Destroy();
			*Light = nullptr;
		}
	}
	LiveTarget = nullptr;
	LiveFigure = nullptr;
	LiveCapturedId = 0;
}

void UAcExaminePreviewDomain::Park()
{
	ParkLive();
	// Its effects (a fire staff's flame) would simulate on unseen.
	DestroyStandIn();
	if (UAcTargetHudWidget* Widget = ShownOn.Get())
	{
		Widget->ClearExaminePreview();
	}
	ShownOn.Reset();
	Source = EAcExaminePreviewSource::None;
	ShownIid = 0;
	StandInAppearance = FAcNativeObjectAppearance();
}

void UAcExaminePreviewDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	const UAcTargetHudDomain* TargetHud = Subsystem ? Subsystem->GetDomain<UAcTargetHudDomain>() : nullptr;
	UAcTargetHudWidget* Widget = TargetHud ? TargetHud->GetHudWidget() : nullptr;
	const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	const int64 Iid = Widget ? Widget->GetDisplayedIid() : 0;
	const bool bWanted = Ctx.bInWorld && World && Widget && Settings && Settings->GetExaminePreview() &&
		Widget->IsShowingDetails() && Iid > 0 && Iid <= MAX_uint32;
	if (!bWanted)
	{
		if (Source != EAcExaminePreviewSource::None || ShownIid != 0)
		{
			Park();
		}
		return;
	}
	if (ShownOn.Get() != Widget)
	{
		Park();
		ShownOn = Widget;
	}
	int32 Steps = AcExaminePreview::TakeCaptureSteps(Dt, CaptureCarry);
	ShownSeconds += FMath::Max(Dt, 0.0f);
	if (Iid != ShownIid)
	{
		// A new object: its own front, framed for its own size, captured at once. The preview's room is held from the
		// first frame, drawing nothing until the object's own model is drawn, so the plate neither jumps nor flashes
		// the last object or an icon on the way.
		ShownIid = Iid;
		ShownSeconds = 0.0f;
		LiveYawDegrees = 0.0f;
		LiveRadius = 0.0;
		bFirstCapture = true;
		Widget->HoldExaminePreviewRoom();
		Steps = FMath::Max(Steps, 1);
	}
	if (Steps == 0)
	{
		return;
	}
	const uint32 ObjectId = static_cast<uint32>(Iid);

	// What can be shown, best first (Choose): the live actor, else a stand-in from the native model (an item in a pack),
	// else the icon.
	FAcObjectShotSubject Subject;
	FString Error;
	const bool bLive = AcGatherObjectShotSubject(*World, ObjectId, true, Subject, Error) && Subject.Subject != nullptr &&
		!Subject.Components.IsEmpty();
	const UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>();
	FAcNativeObjectAppearance Appearance;
	const bool bStandIn = !bLive && Lobby && Lobby->CopyNativeObjectAppearance(ObjectId, Appearance) &&
		Appearance.SetupId != 0u;
	AcExaminePreview::FInputs Inputs;
	Inputs.bOptionOn = true;
	Inputs.bDetailsShown = true;
	Inputs.Iid = Iid;
	Inputs.bLiveActor = bLive;
	Inputs.bStandIn = bStandIn;
	Inputs.bIconKnown = true;
	const EAcExaminePreviewSource Next = AcExaminePreview::Choose(Inputs);
	if (Next != Source)
	{
		// Another source for the same object (a pack item dropped, now live): shown from its own first capture on.
		LiveCapturedId = 0u;
	}
	if (Next != EAcExaminePreviewSource::StandIn)
	{
		DestroyStandIn();
	}
	else
	{
		if (Appearance.Signature != StandInAppearance.Signature || Appearance.SetupId != StandInAppearance.SetupId)
		{
			StandInAppearance = MoveTemp(Appearance);
		}
		AActor* Standing = UpdateStandIn(*World, Ctx.PlayerGuid);
		if (!Standing || !AcGatherActorShotSubject(*World, *Standing, Subject))
		{
			// It stands, dresses or loads its meshes: nothing yet, the room held.
			LiveCapturedId = 0u;
			Source = Next;
			Widget->HoldExaminePreviewRoom();
			return;
		}
	}
	Source = Next;
	if (Next != EAcExaminePreviewSource::Live && Next != EAcExaminePreviewSource::StandIn)
	{
		ParkLive();
	}
	else
	{
		// A capture reaches the target at the end of the frame that asks for it: until this object's first has, the
		// target still holds the last object's (or nothing).
		const bool bCaptured = LiveCapturedId == ObjectId;
		if (UAcItemReplacementComponent::IsHiddenForLoad(*Subject.Subject))
		{
			// Its Remastered mesh still loads (the world draws nothing of it meanwhile): nothing yet here either.
			LiveCapturedId = 0u;
			Widget->HoldExaminePreviewRoom();
			return;
		}
		if (UpdateLive(*World, Subject, Steps) && LiveFigure)
		{
			LiveCapturedId = ObjectId;
			if (bCaptured)
			{
				Widget->SetExaminePreviewFigure(LiveFigure);
			}
			else
			{
				Widget->HoldExaminePreviewRoom();
			}
			return;
		}
	}
	// No model to show: the icon, once the object has had a moment for its actor to appear (a model a frame later would
	// otherwise swap in over the icon). With none, the room stays held, empty, so the plate keeps its height.
	if (ShownSeconds < GAcExaminePreviewIconGraceSeconds || !ShowIcon(*Widget, Iid))
	{
		Widget->HoldExaminePreviewRoom();
		if (Next == EAcExaminePreviewSource::Icon && ShownSeconds >= GAcExaminePreviewIconGraceSeconds)
		{
			Source = EAcExaminePreviewSource::None;
		}
	}
}

/** The capture's target: scene colour with the subject's coverage inverted in alpha, cleared to none. */
static UTextureRenderTarget2D* AcCreateExamineTarget(UObject& Outer)
{
	UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(&Outer);
	Target->RenderTargetFormat = RTF_RGBA16f;
	Target->ClearColor = FLinearColor(0.0f, 0.0f, 0.0f, 1.0f);
	Target->InitAutoFormat(GAcExaminePreviewTargetEdge, GAcExaminePreviewTargetEdge);
	Target->UpdateResourceImmediate(true);
	return Target;
}

/** A capture of the show-only list into Target, as the character preview stage captures its figure. */
static ASceneCapture2D* AcSpawnExamineCapture(UWorld& World, UTextureRenderTarget2D& Target)
{
	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags |= RF_Transient;
	ASceneCapture2D* CaptureActor = World.SpawnActor<ASceneCapture2D>(Parameters);
	if (!CaptureActor)
	{
		return nullptr;
	}
	USceneCaptureComponent2D* Capture = CaptureActor->GetCaptureComponent2D();
	Capture->TextureTarget = &Target;
	AcExaminePreview::ConfigureCapture(*Capture);
	return CaptureActor;
}

/** The character preview stage's key, fill and rim (AcCharacterPreview::SpawnLights), about a figure this tall by half,
 *  their reach, and their offsets from its middle (on the stage, the camera stands on +X looking -X). */
static constexpr double GAcExaminePreviewStageHalfHeight = 90.0;
static constexpr double GAcExaminePreviewStageLightReach = 900.0;
static const FVector GAcExaminePreviewKeyOffset(170.0, -120.0, 100.0);
static const FVector GAcExaminePreviewFillOffset(220.0, 90.0, 20.0);
static const FVector GAcExaminePreviewRimOffset(-130.0, 70.0, 140.0);

/** The studio light, hidden until a capture shows it, isolated to the examine preview's view-lighting channel (#8728). */
static void AcSpawnExamineLights(UWorld& World, TObjectPtr<APointLight>& InOutKey, TObjectPtr<APointLight>& InOutFill,
	TObjectPtr<APointLight>& InOutRim)
{
	AcCharacterPreview::SpawnLights(World, FVector::ZeroVector, InOutKey, InOutFill, InOutRim);
	for (APointLight* Light : {InOutKey.Get(), InOutFill.Get(), InOutRim.Get()})
	{
		if (Light && Light->PointLightComponent)
		{
			AcExaminePreview::ConfigureStudioLight(*Light->PointLightComponent);
		}
	}
}

bool UAcExaminePreviewDomain::UpdateLive(UWorld& World, const FAcObjectShotSubject& Subject, int32 Steps)
{
	if (!LiveTarget)
	{
		LiveTarget = AcCreateExamineTarget(*this);
	}
	if (!LiveFigure)
	{
		UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, GAcExaminePreviewFigurePath);
		if (!Material)
		{
			return false;
		}
		LiveFigure = UMaterialInstanceDynamic::Create(Material, this);
		LiveFigure->SetTextureParameterValue(TEXT("Figure"), LiveTarget);
	}
	if (!LiveCapture)
	{
		LiveCapture = AcSpawnExamineCapture(World, *LiveTarget);
	}
	if (!LiveCapture)
	{
		return false;
	}
	if (!KeyLight || !FillLight || !RimLight)
	{
		AcSpawnExamineLights(World, KeyLight, FillLight, RimLight);
	}
	if (!KeyLight || !FillLight || !RimLight)
	{
		return false;
	}
	if (bFirstCapture)
	{
		bFirstCapture = false;
	}
	else
	{
		LiveYawDegrees = FMath::Fmod(LiveYawDegrees +
			static_cast<float>(Steps) * 360.0f * AcExaminePreview::CaptureSeconds / AcExaminePreview::TurnSeconds, 360.0f);
	}
	// AC objects face their local +Y; the mirror negates Y, so the actor faces its -Y (AcRenderObjectShot's front).
	const double FacingYaw = (-Subject.Subject->GetActorRightVector()).Rotation().Yaw;
	// The largest the object has stood while shown: a creature's swing does not pump the zoom.
	// Its half size from any side as the camera circles: its height, or its widest horizontal reach (a box's diagonal).
	const FVector Extent = Subject.Bounds.GetExtent();
	LiveRadius = FMath::Max(LiveRadius, FMath::Max3(2.0, Extent.Z, FVector2D(Extent.X, Extent.Y).Size()));
	const FVector Center = Subject.Bounds.GetCenter();
	// Filling the square, with room for the nearer half of the object looming larger than its middle.
	const double Distance = LiveRadius / FMath::Tan(FMath::DegreesToRadians(GAcExaminePreviewFieldOfView * 0.5)) * 1.15;
	// An object lying flat (a sword on the ground) is seen from higher up, or it reads as a line edge-on.
	const double Flatness = 1.0 - FMath::Clamp(Extent.Z / FMath::Max(FVector2D(Extent.X, Extent.Y).Size(), 1.0), 0.0, 1.0);
	const double Pitch = FMath::Lerp(GAcExaminePreviewPitch, GAcExaminePreviewFlatPitch, Flatness);
	const FVector Eye = Center + FRotator(Pitch, FacingYaw + LiveYawDegrees, 0.0).Vector() * Distance;
	// The drawn components change (a wield, a Remastered overlay standing in): gathered for each capture.
	USceneCaptureComponent2D* Capture = LiveCapture->GetCaptureComponent2D();
	Capture->SetWorldLocationAndRotation(Eye, (Center - Eye).Rotation());
	Capture->ClearShowOnlyComponents();
	for (UPrimitiveComponent* Component : Subject.Components)
	{
		Capture->ShowOnlyComponent(Component);
	}
	// The studio light, placed about the camera as the character stage's about its camera and scaled to the object
	// (positions and reach together, so it lights a dagger as it lights a figure), is in the scene only for the capture: CaptureScene sends the world's pending render state first (the lights shown) and queues the
	// capture, and the lights' hiding goes with the frame's end, before the player's view draws.
	const double LightScale = FMath::Max(LiveRadius / GAcExaminePreviewStageHalfHeight, 0.2);
	const FRotator CameraRotation = (Center - Eye).Rotation();
	const FVector TowardCamera = FRotator(0.0, CameraRotation.Yaw + 180.0, 0.0).Vector();
	const FVector CameraRight = FRotationMatrix(CameraRotation).GetUnitAxis(EAxis::Y);
	struct FPlacedLight
	{
		APointLight* Light = nullptr;
		FVector StageOffset{FVector::ZeroVector};
	};
	const FPlacedLight PlacedLights[] = {{KeyLight, GAcExaminePreviewKeyOffset}, {FillLight, GAcExaminePreviewFillOffset},
		{RimLight, GAcExaminePreviewRimOffset}};
	for (const FPlacedLight& Placed : PlacedLights)
	{
		// The stage's camera stands on its +X looking -X, so its right is the stage's -Y.
		const FVector Offset = TowardCamera * Placed.StageOffset.X - CameraRight * Placed.StageOffset.Y +
			FVector::UpVector * Placed.StageOffset.Z;
		UPointLightComponent* Component = Placed.Light->PointLightComponent;
		Component->SetWorldLocation(Center + Offset * LightScale);
		Component->SetAttenuationRadius(static_cast<float>(GAcExaminePreviewStageLightReach * LightScale));
		Component->SetVisibility(true);
	}
	LiveFigure->SetScalarParameterValue(TEXT("Exposure"),
		GAcExaminePreviewFigureExposure * FMath::Exp2(CVarExaminePreviewExposureEV.GetValueOnGameThread()));
	{
		// Suppress the world's exposure-scaled night/interior ambient glow (CPD slot 1) only during this capture.
		const AcExaminePreview::FScopedAmbientGlowSuppression SuppressAmbientGlow(Subject.Components);
		Capture->CaptureScene();
	}
	for (const FPlacedLight& Placed : PlacedLights)
	{
		Placed.Light->PointLightComponent->SetVisibility(false);
	}
	return true;
}

/** Takes the examine stand-in out of the weather (no snow or wet on it), as the character preview stage's figure. */
static void AcIsolateStandInMaterials(AActor& StandIn)
{
	// It stands in no weather: the values an indoor actor takes, with no snow kept on it (the character preview stage's
	// figure does the same). Each material a mesh takes later (a payload's, a recolour's) is caught at the next step.
	const float Response = AcSurfaceMath::LocalActorSurfaceResponse(true, 1.0f);
	const float SnowMode = static_cast<float>(AcSurfaceMath::LocalActorSnowMode(true, 0));
	StandIn.ForEachComponent<UMeshComponent>(true, [Response, SnowMode](UMeshComponent* Mesh)
	{
		if (Mesh->IsA<UAcParticlePrimitive>())
		{
			return;
		}
		for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
		{
			UMaterialInterface* Material = Mesh->GetMaterial(Slot);
			if (!Material)
			{
				continue;
			}
			UMaterialInstanceDynamic* Own = Cast<UMaterialInstanceDynamic>(Material);
			if (!Own || !UAcWorldStreamer::IsComponentOwnedMaterial(Material))
			{
				// A copy, not a child: a child would still follow what the world writes onto the shared instance.
				UMaterialInstance* Shared = Cast<UMaterialInstance>(Material);
				UMaterialInterface* Parent = Shared && Shared->Parent ? Shared->Parent.Get() : Material;
				Own = UMaterialInstanceDynamic::Create(Parent, Mesh);
				if (!Own)
				{
					continue;
				}
				if (Shared && Shared->Parent)
				{
					Own->CopyParameterOverrides(Shared);
				}
				Mesh->SetMaterial(Slot, Own);
			}
			float Current = 0.0f;
			if (!Own->GetScalarParameterValue(TEXT("SurfaceResponseStrength"), Current) || Current != Response)
			{
				Own->SetScalarParameterValue(TEXT("SurfaceResponseStrength"), Response);
				Own->SetScalarParameterValue(TEXT("SurfaceSnowHistory"), 0.0f);
				Own->SetScalarParameterValue(TEXT("SurfaceSnowHistoryMode"), SnowMode);
			}
		}
	});
}

AActor* UAcExaminePreviewDomain::UpdateStandIn(UWorld& World, uint32 PlayerId)
{
	UAcObjectMirror* Mirror = Subsystem ? Subsystem->GetDomain<UAcObjectMirror>() : nullptr;
	UAcCharacterPresentationDomain* Presentation = Subsystem ? Subsystem->GetDomain<UAcCharacterPresentationDomain>() : nullptr;
	const AActor* Player = Mirror && PlayerId ? Mirror->FindMirroredActor(PlayerId) : nullptr;
	if (!Presentation || !Player)
	{
		return nullptr;
	}
	const FAcNativeObjectAppearance& Appearance = StandInAppearance;
	if (StandIn && StandInSetupId != Appearance.SetupId)
	{
		DestroyStandIn();
	}
	// Keep the stand-in near the player so Niagara weapon effects stay within normal tick/cull distance; view-lighting
	// channel isolation keeps every world light off it (#8728).
	const FVector Spot = Player->GetActorLocation() + FVector(0.0, 0.0, GAcExaminePreviewStandInHeight);
	if (!StandIn)
	{
		// Null while its mesh still loads: asked again next step.
		StandIn = Mirror->SpawnPreWorldPreviewActor(Appearance.SetupId, FTransform(Spot));
		if (!StandIn)
		{
			return nullptr;
		}
		StandIn->SetActorEnableCollision(false);
		// Never in the player's own view, whatever it grows later (an effect's primitives as they present): the sweep
		// below makes each primitive capture-only for the other captures as it comes.
		if (APlayerController* Controller = World.GetFirstPlayerController())
		{
			Controller->HiddenActors.AddUnique(StandIn);
		}
		StandInSetupId = Appearance.SetupId;
		bStandInDressed = false;
		// Its setup's own effects as a placed copy of it draws them (a gem's glow), and its Remastered weapon element
		// (which examination mode leaves to its caller); none for most items.
		if (UAcEffectsDomain* Effects = Subsystem->GetDomain<UAcEffectsDomain>())
		{
			if (UAcStaticParticleComponent* Program =
				Effects->AttachStaticParticleProgram(StandIn, Appearance.SetupId, 0u, /*bExamination*/ true))
			{
				UAcStaticWeaponElementComponent::Attach(*Program, Appearance.SetupId);
			}
		}
	}
	// The rain and roof depth views draw every scene primitive: kept out of them, it is no roof over the player.
	if (UAcWeatherDomain* Weather = Subsystem->GetDomain<UAcWeatherDomain>())
	{
		Weather->SetHiddenFromDepthCaptures(*StandIn, true);
	}
	StandIn->SetActorLocation(Spot);
	if (!bStandInDressed || StandInSignature != Appearance.Signature)
	{
		// The world's dress for it (its palettes, textures, and the Remastered model for its weenie, ADR 0045).
		StandInSignature = Appearance.Signature;
		bStandInDressed = Presentation->ApplyPreviewComposition(StandIn, Appearance.SetupId, Appearance.PartSwaps,
			Appearance.TextureOverrides, Appearance.PaletteShifts, Appearance.Palettes, Appearance.PartTextureChanges,
			Appearance.WeenieClassId);
	}
	// The Remastered item the world draws for this model, as the mirror gives a dropped one each frame (a no-op for a
	// model with none, or with Remastered items off).
	if (const AStaticMeshActor* Static = Cast<AStaticMeshActor>(StandIn))
	{
		if (UStaticMeshComponent* Mesh = Static->GetStaticMeshComponent())
		{
			UAcItemReplacementComponent::Attach(*Mesh, Appearance.SetupId, 0u, false, false, true, Appearance.WeenieClassId);
		}
	}
	// Drawn only by captures (the preview's own frames it alone by its show-only list), with no shadow or distance-field
	// lighting on the world around the player, its overlay and effects included as they come.
	StandIn->ForEachComponent<UPrimitiveComponent>(true, [](UPrimitiveComponent* Primitive)
	{
		if (!Primitive->bVisibleInSceneCaptureOnly)
		{
			Primitive->SetVisibleInSceneCaptureOnly(true);
		}
		if (Primitive->CastShadow)
		{
			Primitive->SetCastShadow(false);
		}
		if (Primitive->bAffectDistanceFieldLighting)
		{
			Primitive->SetAffectDistanceFieldLighting(false);
		}
		if (Primitive->bAffectDynamicIndirectLighting)
		{
			Primitive->SetAffectDynamicIndirectLighting(false);
		}
	});
	AcIsolateStandInMaterials(*StandIn);
	return bStandInDressed ? StandIn.Get() : nullptr;
}

void UAcExaminePreviewDomain::DestroyStandIn()
{
	if (StandIn)
	{
		UAcWeatherDomain* Weather = Subsystem ? Subsystem->GetDomain<UAcWeatherDomain>() : nullptr;
		if (Weather)
		{
			Weather->SetHiddenFromDepthCaptures(*StandIn, false);
		}
		UWorld* World = StandIn->GetWorld();
		if (APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr)
		{
			Controller->HiddenActors.Remove(StandIn);
		}
		StandIn->Destroy();
		StandIn = nullptr;
	}
	StandInSetupId = 0u;
	StandInSignature = 0u;
	bStandInDressed = false;
}

void UAcExaminePreviewDomain::ParkLive()
{
	// Hold no components alive between showings.
	if (LiveCapture)
	{
		LiveCapture->GetCaptureComponent2D()->ClearShowOnlyComponents();
	}
}

bool UAcExaminePreviewDomain::ShowIcon(UAcTargetHudWidget& Widget, int64 Iid) const
{
	UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetInventoryDomain() : nullptr;
	if (!Inventory)
	{
		return false;
	}
	FAcUiInventoryItem Item;
	const UAcUiInventoryModel* Model = Subsystem->GetInventoryModel();
	bool bKnown = Model && Model->FindItem(Iid, Item);
	if (!bKnown)
	{
		// A world object the tooltip has named: its icon as the named answer gave it.
		const UAcWorldTooltipDomain* Tooltip = Subsystem->GetDomain<UAcWorldTooltipDomain>();
		const FAcWorldNameEntry* Entry = Tooltip ? Tooltip->GetNameQuery().Find(static_cast<uint32>(Iid)) : nullptr;
		if (Entry && Entry->IconDid != 0u)
		{
			Item = FAcUiInventoryItem();
			Item.Iid = Iid;
			Item.Name = Entry->Name;
			Item.ItemType = Entry->ItemType;
			Item.BaseIconDid = Entry->IconDid;
			Item.UnderlayIconDid = Entry->UnderlayIconDid;
			Item.OverlayIconDid = Entry->OverlayIconDid;
			bKnown = true;
		}
	}
	if (!bKnown || Item.BaseIconDid == 0)
	{
		return false;
	}
	Widget.SetExaminePreviewIcon(AcInventoryHelpers::ItemArt(Item, [Inventory](int64 Did, bool bRequired)
	{
		return Inventory->ResolveItemIcon(static_cast<uint32>(Did), bRequired);
	}, Inventory));
	return true;
}
