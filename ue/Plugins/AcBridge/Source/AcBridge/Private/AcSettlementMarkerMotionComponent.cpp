#include "AcSettlementMarkerMotionComponent.h"

#include "AcBridgeSubsystem.h"
#include "AcPresentationFrameDomain.h"
#include "AcRuntimeContentArchive.h"
#include "AcRuntimeRigidAnimation.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Util/AcFrameMath.h"
#include "Util/AcManifest.h"

static constexpr uint32 MarkerSetupId = 0x02000BA5;
static constexpr uint32 MarkerAnimationId = 0x030008D0;

UAcSettlementMarkerMotionComponent::UAcSettlementMarkerMotionComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

UAcSettlementMarkerMotionComponent* UAcSettlementMarkerMotionComponent::Attach(
	UMeshComponent& SourceComponent, UStaticMeshComponent& FigureComponent,
	float AuthoredFootHeightCentimeters)
{
	UWorld* World = SourceComponent.GetWorld();
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcPresentationFrameDomain* Frames = Bridge ? Bridge->GetDomain<UAcPresentationFrameDomain>() : nullptr;
	const auto Frame = Frames ? Frames->GetPresentationFrame() : nullptr;
	const UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(&FigureComponent);
	if (!Frame || !Frame->bCoherent || !Frame->bInWorld || FigureComponent.GetWorld() != World
		|| (Instances && Instances->GetInstanceCount() != 1) || !FMath::IsFinite(AuthoredFootHeightCentimeters))
	{
		return nullptr;
	}
	UAcSettlementMarkerMotionComponent* Motion = NewObject<UAcSettlementMarkerMotionComponent>(
		FigureComponent.GetOwner(), NAME_None, RF_Transient);
	if (!Motion->ResolveSource(*Frame, SourceComponent.GetComponentLocation(), World->OriginLocation)
		|| !Motion->LoadMotion(AuthoredFootHeightCentimeters))
	{
		Motion->DestroyComponent();
		return nullptr;
	}
	Motion->Source = &SourceComponent;
	Motion->Figure = &FigureComponent;
	FigureComponent.GetOwner()->AddInstanceComponent(Motion);
	Motion->RegisterComponent();
	Motion->UpdateFigure();
	return Motion;
}

bool UAcSettlementMarkerMotionComponent::LoadMotion(float AuthoredFootHeightCentimeters)
{
	FString Error;
	const auto Archive = FAcRuntimeContentArchive::Load(
		AcUtil::AcLooseArtifactPath(TEXT("runtime-rig-corpus.accontent")), Error);
	TArray<uint8> Payload;
	FAcRuntimeRigidRigData Rig;
	FAcRuntimeRigidAnimationData::FClip Clip;
	if (!Archive || !Archive->Read(EAcRuntimeContentKind::Skeleton, MarkerSetupId, 0, Payload, Error)
		|| !FAcRuntimeRigidAnimation::DecodeRig(Payload, Rig, Error)
		|| Rig.SetupId != MarkerSetupId || Rig.Parts.Num() != 18
		|| !Archive->Read(EAcRuntimeContentKind::Animation, MarkerAnimationId, 0, Payload, Error)
		|| !FAcRuntimeRigidAnimation::DecodeClip(Payload, Clip, Error)
		|| Clip.AnimationId != MarkerAnimationId || Clip.PartCount != 18 || Clip.FrameCount <= 0)
	{
		return false;
	}
	// Original scalar fit: the native figure's resting feet start 941 cm above setup zero.
	// The authored footing is excluded from Figure and remains part of the fixed column.
	const FVector Lift(0.0, 0.0, 941.0 - AuthoredFootHeightCentimeters);
	const FTransform BindInverse = FTransform(Rig.Parts[0].BindTransform).Inverse();
	for (int32 Index = 0; Index < Clip.FrameCount; ++Index)
	{
		FTransform Motion = BindInverse * FTransform(Clip.Samples[Index * Clip.PartCount]);
		Motion.AddToTranslation(Lift);
		MotionFrames.Add(Motion);
	}
	return true;
}

bool UAcSettlementMarkerMotionComponent::SampleMotion(const AcObject& Object, FTransform& OutMotion) const
{
	if (Object.setup_id != MarkerSetupId || Object.playback_anim_id != MarkerAnimationId
		|| !(Object.playback_flags & AC_PLAYBACK_VALID) || !FMath::IsFinite(Object.playback_frame)
		|| Object.playback_frame < 0.0f || Object.playback_frame >= MotionFrames.Num())
	{
		return false;
	}
	const int32 Low = FMath::FloorToInt(Object.playback_frame);
	const int32 High = FMath::Min(Low + 1, MotionFrames.Num() - 1);
	OutMotion.Blend(MotionFrames[Low], MotionFrames[High], Object.playback_frame - Low);
	return true;
}

const FAcAnimatedObjectPresentationFrameV1* UAcSettlementMarkerMotionComponent::ResolveSource(
	const FAcCoherentPresentationFrameV1& Frame, const FVector& SourceLocation, const FIntVector& WorldOrigin)
{
	if (!Frame.bCoherent || !Frame.bInWorld)
	{
		return nullptr;
	}
	const FAcAnimatedObjectPresentationFrameV1* Published = Frame.FindObject(ObjectId);
	if (Frame.SourceEpoch == SourceEpoch && Published && Published->ObjectEpoch == ObjectEpoch)
	{
		return Published;
	}
	// A nearby teleport or reconnect can preserve the actor while replacing its published
	// lifetime. Hold during the gap, then recover the unique marker at this native placement.
	const FAcAnimatedObjectPresentationFrameV1* Match = nullptr;
	for (const FAcAnimatedObjectPresentationFrameV1& Candidate : Frame.Objects)
	{
		const AcObject& Object = Candidate.Object;
		if (Object.setup_id != MarkerSetupId || !Object.cell_id)
		{
			continue;
		}
		const FVector Position(
			((Object.cell_id >> 24) & 255) * 192.0 + Object.origin.x,
			((Object.cell_id >> 16) & 255) * 192.0 + Object.origin.y, Object.origin.z);
		if (AcUtil::AcWorldToUe(Position, WorldOrigin).Equals(SourceLocation, 1.0))
		{
			if (Match) { return nullptr; }
			Match = &Candidate;
		}
	}
	if (Match)
	{
		ObjectId = Match->Object.object_id;
		ObjectEpoch = Match->ObjectEpoch;
		SourceEpoch = Frame.SourceEpoch;
	}
	return Match;
}

void UAcSettlementMarkerMotionComponent::UpdateFigure()
{
	UMeshComponent* SourceComponent = Source.Get();
	UStaticMeshComponent* FigureComponent = Figure.Get();
	UWorld* World = GetWorld();
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcPresentationFrameDomain* Frames = Bridge ? Bridge->GetDomain<UAcPresentationFrameDomain>() : nullptr;
	const auto Frame = Frames ? Frames->GetPresentationFrame() : nullptr;
	if (!SourceComponent || !FigureComponent || !Frame)
	{
		return;
	}
	const FAcAnimatedObjectPresentationFrameV1* Published = ResolveSource(*Frame,
		SourceComponent->GetComponentLocation(), World->OriginLocation);
	FTransform Motion = FTransform::Identity;
	if (!Published || !SampleMotion(Published->Object, Motion))
	{
		return;
	}
	const FTransform Target = Motion * SourceComponent->GetComponentTransform();
	if (!bHasTransform || !Target.Equals(LastTransform))
	{
		if (UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(FigureComponent))
		{
			Instances->UpdateInstanceTransform(0, Target, true, true, true);
		}
		else
		{
			FigureComponent->SetWorldTransform(Target);
		}
		LastTransform = Target;
		bHasTransform = true;
	}
}

void UAcSettlementMarkerMotionComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	UpdateFigure();
}
