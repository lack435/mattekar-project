#include "AcAuthoredCompositeComponent.h"

#include "AcAuthoredPropComponent.h"
#include "AcAuthoredPropPolicy.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCragstoneStructures.h"
#include "AcDungeonAmbientChannels.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcItemReplacement.h"
#include "AcPartFollowerComponent.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeRigidAnimation.h"
#include "AcSetupPartTable.h"
#include "AcWorldStreamer.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MattekarRenditionSubsystem.h"
#include "Util/AcMeshCollision.h"

static bool PresentsPart(const UAcAuthoredPropComponent& Presenter, TConstArrayView<TObjectPtr<UStaticMeshComponent>> Parts)
{
	const UMeshComponent* Presented = Presenter.GetSource();
	return Presented && Parts.ContainsByPredicate([Presented](const TObjectPtr<UStaticMeshComponent>& Part)
	{
		return Part.Get() == Presented;
	});
}

static UAcRuntimeContentCacheDomain* FindSetupContent(const UWorld* World)
{
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge ? Bridge->GetDomain<UAcRuntimeContentCacheDomain>() : nullptr;
}

static UAcWorldStreamer* FindWeather(const UWorld* World)
{
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
}

// A rig the server re-parts draws a follower in place of a part, which the part table does not know. Bone names
// a single part; NAME_None asks about any.
static bool HasPartFollowers(const USceneComponent& Rig, FName Bone = NAME_None)
{
	return Rig.GetAttachChildren().ContainsByPredicate([Bone](const USceneComponent* Child)
	{
		return Child && Child->IsA<UAcPartFollowerComponent>() && (Bone.IsNone() || Child->GetAttachSocketName() == Bone);
	});
}

static bool HasKit(uint32 Gfx)
{
	return Gfx != 0 && AcAuthoredProp::Role(Gfx) != AcAuthoredProp::ERole::None;
}

UAcAuthoredCompositeComponent::UAcAuthoredCompositeComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	// Ahead of the parts' own presenters (TG_PostUpdateWork), which sample the part meshes this gates.
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
	PrimaryComponentTick.TickInterval = .25f;
}

bool UAcAuthoredCompositeComponent::HasRoledPart(const FAcRuntimeRigidRigData& Parts)
{
	// A single-part Setup is a twin of its part's fitted Setup, not a composite.
	if (Parts.Parts.Num() < 2)
	{
		return false;
	}
	return Parts.Parts.ContainsByPredicate([](const FAcRuntimeRigidPart& Part) { return HasKit(Part.GfxId); });
}

bool UAcAuthoredCompositeComponent::IsOwnedElsewhere(const UMeshComponent& Source, uint32 SetupId)
{
	// The same owners UAcItemReplacementComponent defers to (#4291): a town remaster that draws its own model
	// for the static or keeps it out of the main pass; and Cragstone's structures, which own theirs by Setup.
	return AcCragstoneStructures::FamilyFor(SetupId) != AcCragstoneStructures::EFamily::None ||
		!AcItemReplacement::FindPayload(SetupId).IsEmpty() ||
		!Source.bRenderInMainPass || UAcHoltburgPresentationComponent::ReplacesSource(Source);
}

FName UAcAuthoredCompositeComponent::PartBone(int32 PartIndex)
{
	// The runtime rig's bone per part (FAcRuntimeSkeletalAssembler::BuildPartGeometry), also its socket.
	return FName(*FString::Printf(TEXT("Part%02d"), PartIndex));
}

USkeletalMeshComponent* UAcAuthoredCompositeComponent::GetRig() const
{
	return Cast<USkeletalMeshComponent>(Source);
}

const UObject* UAcAuthoredCompositeComponent::GetDrawnAsset() const
{
	if (const USkeletalMeshComponent* Rig = GetRig())
	{
		return Rig->GetSkeletalMeshAsset();
	}
	const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Source);
	return Static ? Static->GetStaticMesh() : nullptr;
}

void UAcAuthoredCompositeComponent::Attach(UMeshComponent& Mesh, uint32 SetupId, bool bResting, bool bNoDraw,
	const UMeshComponent* RoomShell, FName ChestFinish)
{
	// An instanced batch cannot hide one placement's merged mesh.
	const bool bSplittable = (Mesh.IsA<UStaticMeshComponent>() && !Mesh.IsA<UInstancedStaticMeshComponent>()) ||
		Mesh.IsA<USkeletalMeshComponent>();
	if (!bSplittable || (SetupId >> 24) != 0x02 || !Mesh.GetOwner())
	{
		return;
	}
	TInlineComponentArray<UAcAuthoredCompositeComponent*> Existing(Mesh.GetOwner());
	for (UAcAuthoredCompositeComponent* Component : Existing)
	{
		if (Component->Source != &Mesh) { continue; }
		// Take the incoming flags first: a teardown restores the source against the current no-draw state.
		const bool bPoseChanged = Component->bResting != bResting || Component->bNoDraw != bNoDraw;
		Component->bResting = bResting;
		Component->bNoDraw = bNoDraw;
		Component->RoomShell = RoomShell;
		if (Component->SetupId != SetupId || Component->ChestFinish != ChestFinish)
		{
			Component->Teardown();
			Component->SetupId = SetupId;
			Component->ChestFinish = ChestFinish;
			Component->bFailed = false;
		}
		else if (bPoseChanged && !bResting)
		{
			// No longer wanted (a recoloured object, a held pose): the split goes now, not on the next tick (#4564).
			Component->Teardown();
		}
		else if (bPoseChanged)
		{
			Component->ForwardPose();
		}
		return;
	}
	// A Setup another presenter owns by its identity never splits (the town-remaster test needs the static).
	if (AcCragstoneStructures::FamilyFor(SetupId) != AcCragstoneStructures::EFamily::None ||
		!AcItemReplacement::FindPayload(SetupId).IsEmpty())
	{
		return;
	}
	const FAcRuntimeRigidRigData* Parts = AcSetupPartTable::Find(SetupId);
	if (!Parts || !HasRoledPart(*Parts))
	{
		return;
	}
	auto* Component = NewObject<UAcAuthoredCompositeComponent>(Mesh.GetOwner());
	Component->Source = &Mesh;
	Component->SetupId = SetupId;
	Component->ChestFinish = ChestFinish;
	Component->RoomShell = RoomShell;
	Component->bResting = bResting;
	Component->bNoDraw = bNoDraw;
	Mesh.GetOwner()->AddInstanceComponent(Component);
	Component->RegisterComponent();
}

void UAcAuthoredCompositeComponent::Release(const UMeshComponent& Mesh)
{
	if (!Mesh.GetOwner()) { return; }
	TInlineComponentArray<UAcAuthoredCompositeComponent*> Existing(Mesh.GetOwner());
	for (UAcAuthoredCompositeComponent* Component : Existing)
	{
		// Destroying tears the split down and shows the source whole (OnComponentDestroyed).
		if (Component->Source == &Mesh) { Component->DestroyComponent(); }
	}
}

void UAcAuthoredCompositeComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!IsValid(Source)) { Teardown(); DestroyComponent(); return; }
	const UGameInstance* Game = GetWorld()->GetGameInstance();
	const UMattekarRenditionSubsystem* Rendition = Game ? Game->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
	bool bArt = false;
	if (Rendition)
	{
		for (const auto& Family : Rendition->GetStatusSnapshotRef().Families)
		{
			if (Family.Family == EMattekarRenditionFamily::WorldArt)
			{
				bArt = Family.Effective == EMattekarRenditionChoiceV1::Remastered;
			}
		}
	}
	Present(bArt);
}

void UAcAuthoredCompositeComponent::Present(bool bArt)
{
	if (IsOwnedElsewhere(*Source, SetupId)) { Teardown(); return; }
	if (SplitAsset.IsValid() && GetDrawnAsset() != SplitAsset.Get()) { Teardown(); }
	USkeletalMeshComponent* Rig = GetRig();
	// Unwanted, the split goes entirely: a part's own presenter restores its part when it leaves Remastered,
	// which no gate here could keep hidden. It is rebuilt when wanted again.
	if (!bArt || !bResting || bNoDraw || !GetDrawnAsset() || (Rig && HasPartFollowers(*Rig)))
	{
		Teardown();
		return;
	}
	if (PartMeshes.IsEmpty() && !BuildParts())
	{
		Restore();
		return;
	}
	if (Rig)
	{
		// The rig stays drawn, so its own visibility (the mirror's no-draw, a held pose) gates the parts live.
		// Composition can show every bone again when it recomposes the rig: hide the parts' bones every tick.
		SetPartBonesHidden(true);
		const bool bShown = Rig->IsVisible() && !Rig->bHiddenInGame && !GetOwner()->IsHidden();
		for (UStaticMeshComponent* Part : PartMeshes)
		{
			Part->SetHiddenInGame(!bShown);
		}
		bApplied = true;
		return;
	}
	if (!bApplied)
	{
		bSourceVisible = Source->IsVisible();
		bSourceHidden = Source->bHiddenInGame;
	}
	Source->SetVisibility(false);
	// Camera and audio occlusion still query the hidden merged mesh, the composite's only collision.
	if (bSourceVisible && !bSourceHidden && !GetOwner()->IsHidden())
	{
		Source->ComponentTags.AddUnique(AcUtil::CameraProxyTag);
	}
	else
	{
		Source->ComponentTags.Remove(AcUtil::CameraProxyTag);
	}
	// The parts' own presenters use Visibility for their kits; this gate stays out of their way.
	for (UStaticMeshComponent* Part : PartMeshes)
	{
		Part->SetHiddenInGame(!bSourceVisible || bSourceHidden);
	}
	bApplied = true;
}

bool UAcAuthoredCompositeComponent::BuildParts()
{
	if (bFailed) { return false; }
	UAcRuntimeContentCacheDomain* Content = FindSetupContent(GetWorld());
	const FAcRuntimeRigidRigData* Parts = AcSetupPartTable::Find(SetupId);
	if (!Content || !Parts)
	{
		bFailed = true;
		return false;
	}
	const USkeletalMeshComponent* Rig = GetRig();
	TArray<UStaticMesh*> Meshes;
	Meshes.Init(nullptr, Parts->Parts.Num());
	bool bPending = false;
	for (int32 Index = 0; Index < Parts->Parts.Num(); ++Index)
	{
		const uint32 Gfx = Parts->Parts[Index].GfxId;
		// A rig keeps drawing its kitless parts itself.
		if (Gfx == 0 || (Rig && !HasKit(Gfx)) || Content->IsStaticMeshEmptyByDesign(Gfx, 0))
		{
			continue;
		}
		if (Rig && !Rig->DoesSocketExist(PartBone(Index)))
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("composite 0x%08X keeps its rig: it has no bone for part %d"), SetupId, Index);
			bFailed = true;
			return false;
		}
		Meshes[Index] = Content->FindBoundStaticMesh(Gfx);
		if (Meshes[Index]) { continue; }
		if (!Content->ContainsBoundStaticMesh(Gfx, 0))
		{
			// A part the corpus cannot draw: keep the source whole rather than draw the Setup with a hole.
			UE_LOG(LogAcWorldStream, Warning, TEXT("composite 0x%08X keeps its merged mesh: part GfxObj 0x%08X is not in the corpus"),
				SetupId, Gfx);
			bFailed = true;
			return false;
		}
		Content->RequestBoundStaticMesh(Gfx);
		bPending = true;
	}
	if (bPending) { return false; }
	BuildFrom(*Parts, Meshes);
	return !PartMeshes.IsEmpty();
}

void UAcAuthoredCompositeComponent::BuildFrom(const FAcRuntimeRigidRigData& Parts, TConstArrayView<UStaticMesh*> Meshes)
{
	AActor* Owner = GetOwner();
	SplitAsset = GetDrawnAsset();
	const bool bRig = GetRig() != nullptr;
	const bool bDungeonCell = AcDungeonAmbientChannels::IsInDungeonCell(*Source);
	for (int32 Index = 0; Index < Parts.Parts.Num() && Index < Meshes.Num(); ++Index)
	{
		const FAcRuntimeRigidPart& Retail = Parts.Parts[Index];
		if (!Meshes[Index] || (bRig && !HasKit(Retail.GfxId))) { continue; }
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(Owner);
		Owner->AddInstanceComponent(Part);
		if (bRig)
		{
			// The bone carries the part's frame and animation; the rig scales the part's vertices, not its bone.
			Part->SetupAttachment(Source, PartBone(Index));
			Part->SetMobility(EComponentMobility::Movable);
			Part->SetRelativeTransform(FTransform(FQuat::Identity, FVector::ZeroVector, FVector(Retail.Scale)));
		}
		else
		{
			Part->SetupAttachment(Source);
			Part->SetMobility(Source->Mobility);
			Part->SetRelativeTransform(AcSetupPartTable::PartTransform(Retail));
		}
		Part->SetStaticMesh(Meshes[Index]);
		// The source stays the collision and camera body; the parts only draw.
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetGenerateOverlapEvents(false);
		Part->SetCanEverAffectNavigation(false);
		Part->ComponentTags.Add(AcUtil::NoCameraCollisionTag);
		if (bDungeonCell) { Part->ComponentTags.Add(AcDungeonAmbientChannels::DungeonCellTag); }
		Part->LightingChannels = Source->LightingChannels;
		Part->CastShadow = Source->CastShadow;
		Part->bCastShadowAsTwoSided = Source->bCastShadowAsTwoSided;
		Part->SetHiddenInGame(true);
		Part->RegisterComponent();
		// A placed static's weather (#4476): its coverage, response and snow, before the part's presenter binds
		// its kit's gated weather to the part's wrapper. A mirrored object's own pass wraps the parts it sees.
		if (UAcWorldStreamer* Weather = !bRig ? FindWeather(GetWorld()) : nullptr)
		{
			Weather->ShareStaticSurfaceWeather(*Source, *Part);
		}
		PartMeshes.Add(Part);
		PartGfx.Add(Retail.GfxId);
		PartIndices.Add(Index);
	}
	ForwardPose();
	// The parts' presenters sample their part meshes after this gates them, every tick.
	TInlineComponentArray<UAcAuthoredPropComponent*> Presenters(Owner);
	for (UAcAuthoredPropComponent* Presenter : Presenters)
	{
		if (PresentsPart(*Presenter, PartMeshes)) { Presenter->AddTickPrerequisiteComponent(this); }
	}
}

void UAcAuthoredCompositeComponent::ForwardPose()
{
	for (int32 Index = 0; Index < PartMeshes.Num(); ++Index)
	{
		if (IsValid(PartMeshes[Index]))
		{
			UAcAuthoredPropComponent::Attach(*PartMeshes[Index], PartGfx[Index], bResting, bNoDraw, 0, RoomShell.Get(), ChestFinish);
		}
	}
}

void UAcAuthoredCompositeComponent::SetPartBonesHidden(bool bHidden)
{
	USkeletalMeshComponent* Rig = GetRig();
	if (!Rig || !Rig->GetSkeletalMeshAsset()) { return; }
	// A hidden bone leaves the evaluated set (USkeletalMeshComponent::GetRequiredBones) unless the rig refreshes
	// every bone, so a collapsed lid froze and its kit with it (#4481). Composition keeps a part-swapped rig the
	// same way for its followers. The option is re-asserted each tick: composition resets it on a recompose, and
	// a changed option alone does not rebuild the required bones.
	constexpr EVisibilityBasedAnimTickOption RefreshAll = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	const bool bTakeRefresh = bHidden && Rig->VisibilityBasedAnimTickOption != RefreshAll;
	if (bTakeRefresh)
	{
		if (!bForcedBoneRefresh)
		{
			PreviousTickOption = Rig->VisibilityBasedAnimTickOption;
			bForcedBoneRefresh = true;
		}
		Rig->VisibilityBasedAnimTickOption = RefreshAll;
	}
	bool bChanged = false;
	for (const int32 Index : PartIndices)
	{
		const FName Bone = PartBone(Index);
		if (Rig->GetBoneIndex(Bone) == INDEX_NONE || Rig->IsBoneHiddenByName(Bone) == bHidden) { continue; }
		// The collapsed bone still animates, carrying the part mesh on its socket.
		if (bHidden)
		{
			Rig->HideBoneByName(Bone, PBO_None);
			bChanged = true;
		}
		// A server part swap hid this bone for its follower (UAcCharacterPresentationDomain::ApplyRuntimeRigComposition):
		// that hide is composition's to undo.
		else if (!HasPartFollowers(*Rig, Bone))
		{
			Rig->UnHideBoneByName(Bone);
			bChanged = true;
		}
	}
	if (bTakeRefresh)
	{
		Rig->RecalcRequiredBones(Rig->GetPredictedLODLevel());
	}
	if (bChanged)
	{
		// A hide reaches the renderer only with the rig's next bone refresh, and a rig the character presentation
		// domain holds still never refreshes itself (bNoSkeletonUpdate, #3816): a closed chest drew its retail
		// body and lid inside the kit's until it opened. Refresh once, when the hidden set changes.
		Rig->RefreshBoneTransforms();
	}
	if (!bHidden)
	{
		ReleaseBoneRefresh();
	}
}

void UAcAuthoredCompositeComponent::ReleaseBoneRefresh()
{
	USkeletalMeshComponent* Rig = GetRig();
	// A rig with followers keeps composition's option, and the saved one waits until they are gone (composition
	// does not reset it when the last one goes); otherwise it goes back to what it was.
	if (!bForcedBoneRefresh || !Rig || HasPartFollowers(*Rig))
	{
		return;
	}
	bForcedBoneRefresh = false;
	if (Rig->VisibilityBasedAnimTickOption == EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones)
	{
		Rig->VisibilityBasedAnimTickOption = PreviousTickOption;
	}
}

void UAcAuthoredCompositeComponent::Restore()
{
	if (!bApplied) { return; }
	if (GetRig())
	{
		SetPartBonesHidden(false);
	}
	else if (IsValid(Source))
	{
		// The object mirror hides a no-draw object itself, and only when the flag changes.
		Source->SetVisibility(bSourceVisible && !bNoDraw);
		Source->ComponentTags.Remove(AcUtil::CameraProxyTag);
	}
	for (UStaticMeshComponent* Part : PartMeshes)
	{
		if (IsValid(Part)) { Part->SetHiddenInGame(true); }
	}
	bApplied = false;
}

void UAcAuthoredCompositeComponent::Teardown()
{
	Restore();
	// Also when nothing is applied now: a split a follower tore down still owes the rig its option.
	ReleaseBoneRefresh();
	if (AActor* Owner = GetOwner())
	{
		TInlineComponentArray<UAcAuthoredPropComponent*> Presenters(Owner);
		for (UAcAuthoredPropComponent* Presenter : Presenters)
		{
			if (PresentsPart(*Presenter, PartMeshes)) { Presenter->DestroyComponent(); }
		}
	}
	for (UStaticMeshComponent* Part : PartMeshes)
	{
		if (IsValid(Part)) { Part->DestroyComponent(); }
	}
	PartMeshes.Reset();
	PartGfx.Reset();
	PartIndices.Reset();
	SplitAsset.Reset();
}

void UAcAuthoredCompositeComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	Teardown();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
