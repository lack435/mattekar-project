#include "AcWaterOwnershipService.h"

#include "AcBridgeLog.h"
#include "AcQuietVolcanicGround.h"
#include "AcWaterTerrainGrid.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerWaterParticipants.h"
#include "MattekarRenditionSubsystem.h"

#include "Components/MeshComponent.h"
#include "Engine/Texture2D.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"

UAcWorldStreamer& UAcWaterOwnershipService::GetStreamer() const
{
	return *CastChecked<UAcWorldStreamer>(GetOuter());
}

void UAcWaterOwnershipService::BumpRevision()
{
	if (++Revision == 0) { Revision = 1; }
}

void UAcWaterOwnershipService::RegisterRenditionParticipant(
	UMattekarRenditionSubsystem* InRenditionSubsystem)
{
	RenditionSubsystem = InRenditionSubsystem;
	if (!RenditionSubsystem || RenditionParticipant.IsValid()) { return; }
	TSharedRef<FAcTerrainWaterRenditionParticipant> Participant =
		MakeShared<FAcTerrainWaterRenditionParticipant>(GetStreamer());
	FString Error;
	if (!RenditionSubsystem->RegisterParticipant(Participant, Error))
	{
		UE_LOG(LogAcWorldStream, Error,
			TEXT("Terrain-water rendition participant registration failed: %s"), *Error);
		return;
	}
	RenditionParticipant = Participant;
}

void UAcWaterOwnershipService::UnregisterRenditionParticipant()
{
	if (!RenditionSubsystem || !RenditionParticipant.IsValid()) { return; }
	FString Error;
	if (!RenditionSubsystem->UnregisterParticipant(
			RenditionParticipant->GetParticipantId(), Error))
	{
		UE_LOG(LogAcWorldStream, Warning,
			TEXT("Terrain-water rendition participant unregistration failed: %s"), *Error);
	}
	RenditionParticipant.Reset();
}

void UAcWaterOwnershipService::SetLifecycleSink(
	TFunction<bool(const FAcWaterLandblockLifecycleEventV1&)> InSink)
{
	check(IsInGameThread());
	LifecycleSink = MoveTemp(InSink);
}

void UAcWaterOwnershipService::ClearLifecycleSink()
{
	check(IsInGameThread());
	LifecycleSink = {};
}

bool UAcWaterOwnershipService::PublishLifecycle(
	EAcWaterLandblockLifecycleV1 Kind, uint32 Landblock, uint64 StreamGeneration)
{
	if (!LifecycleSink) { return true; }
	return LifecycleSink({Kind, Landblock, StreamGeneration});
}

uint64 UAcWaterOwnershipService::AllocateOwnerEpoch()
{
	const uint64 Result = NextOwnerEpoch++;
	if (NextOwnerEpoch == 0) { NextOwnerEpoch = 1; }
	return Result != 0 ? Result : AllocateOwnerEpoch();
}

bool UAcWaterOwnershipService::HasResources(
	const FAcWaterTerrainOwnershipBindingV1& Binding) const
{
	const FAcWaterOwnershipResourceState* State =
		ResourceStates.Find(Binding.BoundLandblock);
	const TObjectPtr<UTexture2D>* Coverage =
		CoverageValidityTextures.Find(Binding.BoundLandblock);
	const TObjectPtr<UTexture2D>* Boundary =
		RouteBoundaryTextures.Find(Binding.BoundLandblock);
	const TObjectPtr<UTexture2D>* Shore =
		ShoreDistanceTextures.Find(Binding.BoundLandblock);
	return State != nullptr && Coverage != nullptr && Coverage->Get() != nullptr &&
		Boundary != nullptr && Boundary->Get() != nullptr &&
		Shore != nullptr && Shore->Get() != nullptr &&
		State->AcwmArtifactIdentity == Binding.AcwmArtifactIdentity &&
		State->CandidateGeneration == Binding.CandidateGeneration &&
		State->StreamGeneration == Binding.StreamGeneration &&
		State->OwnerEpoch == Binding.OwnerEpoch;
}

void UAcWaterOwnershipService::RemoveResources(uint32 BoundLandblock)
{
	const bool bHadResources = ResourceStates.Contains(BoundLandblock);
	if (FAcWaterOwnershipResourceState* State = ResourceStates.Find(BoundLandblock))
	{
		if (State->TerrainSurface.IsValid())
		{
			AcQuietVolcanicGround::Write(*State->TerrainSurface, [bDedicated = State->bDedicated](UMaterialInstanceDynamic& Material)
			{
				Material.SetScalarParameterValue(TEXT("WaterWakeOwner"), 0.0f);
				if (bDedicated)
				{
					Material.SetScalarParameterValue(TEXT("WaterDedicatedOwner"), 0.0f);
				}
			});
			if (State->bDedicated)
			{
				State->TerrainSurface->MarkRenderStateDirty(); // its cutout closes: see WriteMaterialState
			}
		}
	}
	ResourceStates.Remove(BoundLandblock);
	CoverageValidityTextures.Remove(BoundLandblock);
	RouteBoundaryTextures.Remove(BoundLandblock);
	ShoreDistanceTextures.Remove(BoundLandblock);
	if (bHadResources) { BumpRevision(); }
}

bool UAcWaterOwnershipService::InstallResources(const FAcWaterTerrainOwnershipBindingV1& Binding,
	UTexture2D& CoverageTexture, UTexture2D& BoundaryTexture, UTexture2D& ShoreTexture,
	FString& OutError)
{
	RemoveResources(Binding.BoundLandblock);
	FAcWaterOwnershipResourceState& State =
		ResourceStates.Add(Binding.BoundLandblock);
	State.AcwmArtifactIdentity = Binding.AcwmArtifactIdentity;
	State.CandidateGeneration = Binding.CandidateGeneration;
	State.StreamGeneration = Binding.StreamGeneration;
	State.OwnerEpoch = Binding.OwnerEpoch;
	CoverageValidityTextures.Add(Binding.BoundLandblock, &CoverageTexture);
	RouteBoundaryTextures.Add(Binding.BoundLandblock, &BoundaryTexture);
	ShoreDistanceTextures.Add(Binding.BoundLandblock, &ShoreTexture);
	if (!WriteMaterialState(Binding, State, false, OutError))
	{
		RemoveResources(Binding.BoundLandblock);
		return false;
	}
	BumpRevision();
	return true;
}

UMaterialInstanceDynamic* UAcWaterOwnershipService::ResolveTerrainMid(uint32 BoundLandblock, FAcWaterOwnershipResourceState& State)
{
	AActor* Actor = GetStreamer().GetTerrainActorForBiome(BoundLandblock);
	// Regional dressing and shader tier changes can replace slot zero while this binding is live.
	UMeshComponent* Mesh = State.TerrainSurface.Get();
	if (Actor && (!Mesh || Mesh->GetOwner() != Actor))
	{
		Mesh = Actor->FindComponentByClass<UMeshComponent>();
		State.TerrainSurface = Mesh;
	}
	if (!Mesh)
	{
		return nullptr;
	}
	if (UMaterialInstanceDynamic* Existing = Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0)))
	{
		return Existing;
	}
	UMaterialInterface* Parent = Mesh->GetMaterial(0);
	if (!Parent)
	{
		return nullptr;
	}
	UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(Parent, Mesh);
	if (Mid)
	{
		AcQuietVolcanicGround::SetMaterial(*Mesh, *Mid);
	}
	return Mid;
}

bool UAcWaterOwnershipService::WriteMaterialState(
	const FAcWaterTerrainOwnershipBindingV1& Binding,
	FAcWaterOwnershipResourceState& State, bool bDedicated, FString& OutError)
{
	OutError.Reset();
	UMaterialInstanceDynamic* Mid = ResolveTerrainMid(Binding.BoundLandblock, State);
	const TObjectPtr<UTexture2D>* Coverage =
		CoverageValidityTextures.Find(Binding.BoundLandblock);
	const TObjectPtr<UTexture2D>* Boundary =
		RouteBoundaryTextures.Find(Binding.BoundLandblock);
	const TObjectPtr<UTexture2D>* Shore =
		ShoreDistanceTextures.Find(Binding.BoundLandblock);
	if (!Mid || !Coverage || !Coverage->Get() || !Boundary || !Boundary->Get() || !Shore || !Shore->Get())
	{
		OutError = TEXT("water ownership material binding requires terrain MID and exact textures");
		return false;
	}
	float ExistingOwner = 0.0f;
	if (!Mid->GetScalarParameterValue(
			FMaterialParameterInfo(TEXT("WaterDedicatedOwner")), ExistingOwner))
	{
		OutError = TEXT("terrain material lacks the ADR 0031 WaterDedicatedOwner parameter");
		return false;
	}
	const float Width = static_cast<float>(Binding.MaximumXcm - Binding.MinimumXcm);
	const float Height = static_cast<float>(Binding.MaximumYcm - Binding.MinimumYcm);
	if (Width <= 0.0f || Height <= 0.0f)
	{
		OutError = TEXT("water ownership material transform is empty");
		return false;
	}
	FLinearColor OwnershipScale;
	FLinearColor OwnershipOffset;
	AcWaterTerrainGrid::ComputeWaterOwnershipUv(Binding, OwnershipScale, OwnershipOffset);
	AcQuietVolcanicGround::Write(*State.TerrainSurface, [&](UMaterialInstanceDynamic& Material)
	{
		Material.SetTextureParameterValue(TEXT("WaterCoverageValidity"), Coverage->Get());
		Material.SetTextureParameterValue(TEXT("WaterRouteBoundary"), Boundary->Get());
		Material.SetTextureParameterValue(TEXT("WaterShoreDistance"), Shore->Get());
		Material.SetVectorParameterValue(TEXT("WaterOwnershipScaleOffset"), FLinearColor(
			OwnershipScale.R, OwnershipScale.G, OwnershipOffset.R, OwnershipOffset.G));
		Material.SetVectorParameterValue(TEXT("WaterOwnershipScale"), OwnershipScale);
		Material.SetVectorParameterValue(TEXT("WaterOwnershipOffset"), OwnershipOffset);
		Material.SetScalarParameterValue(TEXT("WaterDedicatedOwner"), bDedicated ? 1.0f : 0.0f);
		Material.SetScalarParameterValue(TEXT("WaterWakeOwner"), static_cast<float>(Binding.WakeOwner));
		Material.SetScalarParameterValue(TEXT("WaterFlowMapValid"), 1.0f);
	});
	State.bDedicated = bDedicated;
	if ((ExistingOwner > 0.5f) != bDedicated && State.TerrainSurface.IsValid())
	{
		// The owner opens or closes the ground's cutout under the water. A material parameter alone leaves
		// the shadow pages the ground already drew in place, so have it drawn into them again.
		State.TerrainSurface->MarkRenderStateDirty();
	}
	// Ownership-cut diagnostic (the #1009 invisible-water regression was silent end to end):
	// which terrain MID received the owner write and the mapping constants the splat shader uses.
	UE_LOG(LogAcWorldStream, Verbose,
		TEXT("water ownership diag landblock=0x%08X dedicated=%d mid=%s parent=%s ")
		TEXT("scale=(%.6f,%.6f) offset=(%.6f,%.6f) grid=%u gutter=%d"),
		Binding.BoundLandblock, bDedicated ? 1 : 0, *Mid->GetName(),
		Mid->Parent ? *Mid->Parent->GetName() : TEXT("null"),
		OwnershipScale.R, OwnershipScale.G, OwnershipOffset.R, OwnershipOffset.G,
		Binding.GridSide, AcWaterTerrainGrid::WaterOwnershipGutter(Binding.GridSide));
	return true;
}

bool UAcWaterOwnershipService::CommitDedicated(
	const FAcWaterTerrainOwnershipBindingV1& Binding, FString& OutError)
{
	FAcWaterOwnershipResourceState& State =
		ResourceStates.FindChecked(Binding.BoundLandblock);
	const bool bWasDedicated = State.bDedicated;
	if (!WriteMaterialState(Binding, State, true, OutError))
	{
		return false;
	}
	if (!bWasDedicated) { BumpRevision(); }
	return true;
}

bool UAcWaterOwnershipService::Restore(
	const FAcWaterTerrainOwnershipBindingV1& Binding, FString& OutError)
{
	check(IsInGameThread());
	OutError.Reset();
	FAcWaterOwnershipResourceState* State =
		ResourceStates.Find(Binding.BoundLandblock);
	if (!State || !HasResources(Binding))
	{
		return true;
	}
	const bool bWasDedicated = State->bDedicated;
	if (!WriteMaterialState(Binding, *State, false, OutError))
	{
		return false;
	}
	if (bWasDedicated) { BumpRevision(); }
	return true;
}

bool UAcWaterOwnershipService::CanRestore(
	const FAcWaterTerrainOwnershipBindingV1& Binding)
{
	check(IsInGameThread());
	FAcWaterOwnershipResourceState* State =
		ResourceStates.Find(Binding.BoundLandblock);
	if (!State || !HasResources(Binding))
	{
		return true;
	}
	UMaterialInstanceDynamic* Mid = ResolveTerrainMid(Binding.BoundLandblock, *State);
	float Owner = 0.0f;
	return Mid && Mid->GetScalarParameterValue(
		FMaterialParameterInfo(TEXT("WaterDedicatedOwner")), Owner);
}

bool UAcWaterOwnershipService::IsDedicated(
	const FAcWaterTerrainOwnershipBindingV1& Binding) const
{
	const FAcWaterOwnershipResourceState* State =
		ResourceStates.Find(Binding.BoundLandblock);
	return State && HasResources(Binding) && State->bDedicated;
}

bool UAcWaterOwnershipService::GetTextures(
	const FAcWaterTerrainOwnershipBindingV1& Binding,
	UTexture2D*& OutCoverageValidity, UTexture2D*& OutRouteBoundary,
	UTexture2D*& OutShoreDistance) const
{
	OutCoverageValidity = nullptr;
	OutRouteBoundary = nullptr;
	OutShoreDistance = nullptr;
	if (!HasResources(Binding))
	{
		return false;
	}
	OutCoverageValidity = CoverageValidityTextures.FindChecked(Binding.BoundLandblock).Get();
	OutRouteBoundary = RouteBoundaryTextures.FindChecked(Binding.BoundLandblock).Get();
	OutShoreDistance = ShoreDistanceTextures.FindChecked(Binding.BoundLandblock).Get();
	return OutCoverageValidity != nullptr && OutRouteBoundary != nullptr &&
		OutShoreDistance != nullptr;
}

FLinearColor UAcWaterOwnershipService::GetNeighborOwners(uint32 BoundLandblock) const
{
	auto IsNeighborDedicated = [this](int32 X, int32 Y)
	{
		if (X < 0 || X > 0xff || Y < 0 || Y > 0xff)
		{
			return 0.0f;
		}
		const uint32 Word = (static_cast<uint32>(X) << 8) | static_cast<uint32>(Y);
		const FAcWaterOwnershipResourceState* Neighbor = ResourceStates.Find(Word);
		return Neighbor && Neighbor->bDedicated ? 1.0f : 0.0f;
	};
	const int32 X = static_cast<int32>((BoundLandblock >> 8) & 0xff);
	const int32 Y = static_cast<int32>(BoundLandblock & 0xff);
	return FLinearColor(
		IsNeighborDedicated(X - 1, Y), IsNeighborDedicated(X + 1, Y),
		IsNeighborDedicated(X, Y - 1), IsNeighborDedicated(X, Y + 1));
}

bool UAcWaterOwnershipService::Release(
	const FAcWaterTerrainOwnershipBindingV1& Binding)
{
	check(IsInGameThread());
	if (HasResources(Binding))
	{
		FString RestoreError;
		if (!Restore(Binding, RestoreError))
		{
			return false;
		}
		RemoveResources(Binding.BoundLandblock);
	}
	return true;
}

void UAcWaterOwnershipService::ResetResources()
{
	ResourceStates.Reset();
	CoverageValidityTextures.Reset();
	RouteBoundaryTextures.Reset();
	ShoreDistanceTextures.Reset();
}

void UAcWaterOwnershipService::Reset()
{
	ResourceStates.Empty();
	CoverageValidityTextures.Empty();
	RouteBoundaryTextures.Empty();
	ShoreDistanceTextures.Empty();
	RenditionSubsystem = nullptr;
}
