#include "AcDefaultAnimatedSceneryComponent.h"

#include "AcCharacterPresentationDomain.h"
#include "AcRuntimeAnimSequence.h"
#include "AcWorldStreamerHelpers.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Util/AcMeshCollision.h"

// Retail generates landscape scenery only on its full-detail landblocks next to the viewer, so an
// ambient orbiter (the circling birds, setups 0x02000493/0x02000494: two quads about half a metre
// across) never draws far away there, and the one that carries a degrade (0x020005AC) stops at 450 m.
// Mattekar streams scenery over a much wider window, so without a limit every one of the thousands
// in it ran a skeletal pose, a spin and a render-transform update while a few pixels wide (#3816).
// A rig large enough to read further out keeps a proportionally longer distance.
static constexpr float AmbientMinimumDrawDistanceCm = 45000.0f;
static constexpr float AmbientDrawDistancePerBoundsRadius = 40.0f;

UAcDefaultAnimatedSceneryComponent::UAcDefaultAnimatedSceneryComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
}

bool UAcDefaultAnimatedSceneryComponent::ResolveDefaultAnimation(
	UAcCharacterPresentationDomain& Presentation, uint32 ModelId,
	FVector3f& OutAngularVelocity, bool& bOutPending)
{
	OutAngularVelocity = FVector3f::ZeroVector;
	bOutPending = false;
	if (!Presentation.HasRuntimeDefaultAnimation(ModelId))
	{
		return false;
	}
	USkeletalMesh* Mesh = nullptr;
	const UAnimSequence* Sequence =
		Presentation.ResolveRuntimeDefaultAnimation(ModelId, Mesh, &bOutPending);
	if (Sequence == nullptr || Mesh == nullptr)
	{
		return false;
	}
	if (const UAcRuntimeAnimSequence* RuntimeSequence = Cast<UAcRuntimeAnimSequence>(Sequence))
	{
		OutAngularVelocity = RuntimeSequence->GetStaticAngularVelocity();
	}
	return true;
}

UAcDefaultAnimatedSceneryComponent* UAcDefaultAnimatedSceneryComponent::CreateBound(
	UAcCharacterPresentationDomain& Presentation, AActor& Owner, uint32 ModelId,
	const FVector3f& AngularVelocity)
{
	UAcDefaultAnimatedSceneryComponent* Component = NewObject<UAcDefaultAnimatedSceneryComponent>(&Owner);
	if (Component == nullptr)
	{
		return nullptr;
	}
	Component->SetMobility(EComponentMobility::Movable);
	if (!Presentation.BindRuntimeDefaultAnimation(*Component, ModelId))
	{
		Component->DestroyComponent();
		return nullptr;
	}
	Component->StaticAngularVelocity = FVector(AngularVelocity);
	Component->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
	Component->bEnableUpdateRateOptimizations = true;
	// Presentation only: a runtime rig has no physics asset, so it opts out of the camera (#2804). A static
	// placement keeps its collision on the hidden static mesh (PresentOver).
	Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	AcUtil::OptOutOfCameraCollision(*Component);
	Component->SetGenerateOverlapEvents(false);
	Component->SetCanEverAffectNavigation(false);
	Component->bCastShadowAsTwoSided = true;
	AcWorldStreamerPrivate::TagSourceModel(*Component, ModelId);
	return Component;
}

void UAcDefaultAnimatedSceneryComponent::PresentOver(UStaticMeshComponent& Static)
{
	SetupAttachment(&Static);
	SetRelativeTransform(FTransform::Identity);
	// Per-primitive data the streamer already wrote (an interior cell's ambient glow) presents here.
	const TArray<float>& Data = Static.GetCustomPrimitiveData().Data;
	for (int32 Index = 0; Index < Data.Num(); ++Index)
	{
		SetCustomPrimitiveDataFloat(Index, Data[Index]);
	}
	Static.SetVisibility(false);
	// Hidden, it still occludes the camera and audio for the skeletal rig (AcUtil::IsOpaqueCameraBlocker).
	Static.ComponentTags.AddUnique(AcUtil::CameraProxyTag);
}

void UAcDefaultAnimatedSceneryComponent::LimitAmbientDrawDistance()
{
	SetCullDistance(FMath::Max(AmbientMinimumDrawDistanceCm,
		AmbientDrawDistancePerBoundsRadius * static_cast<float>(Bounds.SphereRadius)));
}

void UAcDefaultAnimatedSceneryComponent::OptOutOfSkinCache()
{
	// Both are needed. A mesh that supports ray tracing forces the skin cache on, ignoring Disabled,
	// unless the primitive is out of the ray tracing scene (engine fork patch
	// fix/skin-cache-respects-rt-visibility, docs/building-ue.md); out of it, it also gets no separate
	// ray-tracing entry (RayTracingLODIndex -1), which was rebuilt every few frames.
	// The trade: these rigs cast no ray-traced (MegaLights) shadows. An authored replacement draws
	// static parts on the PartNN sockets, whose transforms come from the CPU pose, so it is unaffected.
	const USkinnedAsset* Asset = GetSkinnedAsset();
	SkinCacheUsage.Init(ESkinCacheUsage::Disabled, Asset ? FMath::Max(Asset->GetLODNum(), 1) : 1);
	bVisibleInRayTracing = false;
}

bool UAcDefaultAnimatedSceneryComponent::WasDrawnRecently() const
{
	return WasRecentlyRendered(1.0f) || WasAttachedChildRecentlyRendered(1.0f);
}

void UAcDefaultAnimatedSceneryComponent::SetPoseNeededByLights(bool bNeeded)
{
	bPoseNeededByLights = bNeeded;
	if (bNeeded)
	{
		SetComponentTickEnabled(true);
	}
}

bool UAcDefaultAnimatedSceneryComponent::WasAttachedChildRecentlyRendered(float Seconds) const
{
	for (const USceneComponent* Child : GetAttachChildren())
	{
		const UPrimitiveComponent* Primitive = Cast<UPrimitiveComponent>(Child);
		if (Primitive && Primitive->WasRecentlyRendered(Seconds))
		{
			return true;
		}
	}
	return false;
}

void UAcDefaultAnimatedSceneryComponent::TickComponent(
	float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	// Skip the entire skeletal tick once the instance has been offscreen long enough that the
	// superclass would itself stop advancing the pose. With OnlyTickPoseWhenRendered the pose is
	// only ticked while USkinnedMeshComponent considers the mesh recently rendered, which it does
	// for 1.0s after the last draw (bRecentlyRendered = GetLastRenderTime() > TimeSeconds - 1.0f).
	// So the superclass's per-frame bookkeeping (LOD status, cloth/tick-group registration state,
	// queued anim-event dispatch) runs for every instance even though the pose eval is already
	// gated -- and a region holds thousands of these with only a handful on screen. Gating the
	// Super call on that same 1.0s window keeps the pose/anim phase identical to before (an
	// instance offscreen longer than 1.0s ticked no pose either way) while dropping the
	// bookkeeping for the many instances that have been offscreen longer. WasRecentlyRendered()
	// reads the render-thread-driven LastRenderTime from the persistent scene proxy, which keeps
	// drawing and updating that timestamp independently of this tick, so a returning instance is
	// seen drawn again with no tick of its own.
	// An authored replacement hides this rig and draws its parts on the PartNN sockets instead, so
	// an attached child's draw counts as this rig's; bones then refresh while hidden so they move.
	// An instance that stays offscreen turns its tick off altogether: thousands of them paid the
	// per-frame dispatch for this early-out, and on a tick interval UE's cooldown scheduling
	// instead (#3816). The world streamer, which creates every one, turns it back on once it draws
	// again (UAcWorldStreamer::WakeAnimatedScenery, a slice of its rigs each frame).
	const bool bDrawn = WasRecentlyRendered(1.0f);
	if (!bPoseNeededByLights && !bDrawn && !WasAttachedChildRecentlyRendered(1.0f))
	{
		SetComponentTickEnabled(false);
		return;
	}
	VisibilityBasedAnimTickOption = bDrawn && !bPoseNeededByLights
		? EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered
		: EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	// Update rate optimization rates a rig by its own draw: a hidden one is excluded from its owner's
	// tracker and so falls to the non-rendered rate (about 15 Hz), and an authored child on its
	// sockets then moves in visible steps (#4233). Only a rig that draws itself (the ambient orbiters
	// this exists for) keeps it. Both flags are read each frame, so switching them here is safe.
	bEnableUpdateRateOptimizations = bDrawn && !bPoseNeededByLights;
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	// Apply the retail SetOmega world-frame spin only while actually on screen (the original 0.2s
	// window) and only for models that carry an angular velocity.
	const double Speed = StaticAngularVelocity.Length();
	if (Speed <= UE_SMALL_NUMBER || !(WasRecentlyRendered(0.2f) || WasAttachedChildRecentlyRendered(0.2f)))
	{
		return;
	}

	const FVector Axis = StaticAngularVelocity / Speed;
	const double Angle = Speed * FMath::Min(DeltaTime, 0.1f);
	SetWorldRotation(FQuat(Axis, Angle) * GetComponentQuat(), false, nullptr,
		ETeleportType::TeleportPhysics);
}
