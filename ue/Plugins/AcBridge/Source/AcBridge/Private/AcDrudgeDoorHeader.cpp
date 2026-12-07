#include "AcDrudgeDoorHeader.h"
#include "AcBridgeSubsystem.h"
#include "AcDrudgeCitadel.h"
#include "AcObjectMirror.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcWorldStreamer.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"

static bool DoorAtMouth(AActor* Shell, const FVector& Door)
{
	if (!Shell || Shell->IsHidden()) { return false; }
	TInlineComponentArray<UStaticMeshComponent*> Parts(Shell);
	for (const UStaticMeshComponent* Part : Parts)
	{
		if (Part->ComponentHasTag(AcDrudgeCitadel::HallMouthTag) && Part->IsVisible() && !Part->bHiddenInGame &&
			FVector::DistSquared2D(Part->Bounds.Origin, Door) < 12. * 12. &&
			FMath::Abs(Part->Bounds.Origin.Z - Door.Z - 150.) < 8.)
		{
			return true;
		}
	}
	return false;
}

static bool HasDressedMouth(uint32 CellId, const FVector& Door, const UAcWorldStreamer& Streamer)
{
	if (DoorAtMouth(Streamer.FindEnvCellShellActor(CellId), Door)) { return true; }
	if (const FAcEnvCell* Host = Streamer.FindEnvCellData(CellId))
	{
		for (const FAcEnvCellPortal& Opening : Host->Portals)
		{
			if (Opening.OtherCell != 0xffff && DoorAtMouth(
				Streamer.FindEnvCellShellActor((CellId & 0xffff0000u) | Opening.OtherCell), Door))
			{
				return true;
			}
		}
	}
	return false;
}

static const FName HeaderBone(TEXT("Part02"));
static const FName HeaderMaterials[] = {TEXT("surface_0x08000CEF"), TEXT("surface_0x08000CF0")};

static void RestoreHeader(USkeletalMeshComponent& Rig, FAcActorMirrorState& State)
{
	if (UStaticMeshComponent* Insert = State.RecessedHeader.Get())
	{
		Insert->DestroyComponent();
	}
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(HeaderMaterials); ++Index)
	{
		const int32 Slot = Rig.GetMaterialIndex(HeaderMaterials[Index]);
		if ((State.HiddenHeaderSections & (1 << Index)) && Slot != INDEX_NONE)
		{
			Rig.ShowMaterialSection(Slot, INDEX_NONE, true, 0);
		}
	}
	State.RecessedHeader.Reset();
	State.HeaderRigMesh.Reset();
	State.HiddenHeaderSections = 0;
}

void AcDrudgeDoorHeader::Reconcile(AActor& Actor, const AcObject& Object, UAcBridgeSubsystem& Bridge, FAcActorMirrorState& State)
{
	ASkeletalMeshActor* Door = Cast<ASkeletalMeshActor>(&Actor);
	if (!Door) { return; }
	USkeletalMeshComponent& Rig = *Door->GetSkeletalMeshComponent();
	const UAcWorldStreamer* Streamer = Bridge.GetDomain<UAcWorldStreamer>();
	const bool bWanted = Object.setup_id == DoubleDoorSetup && !(Object.flags & AC_OBJ_NODRAW) &&
		!State.bSkeletalMeshPending && Streamer && HasDressedMouth(Object.cell_id, Rig.GetComponentLocation(), *Streamer);
	if (State.RecessedHeader.IsValid() || State.HiddenHeaderSections)
	{
		if (bWanted && State.RecessedHeader.IsValid() && State.HeaderRigMesh.Get() == Rig.GetSkeletalMeshAsset()) { return; }
		RestoreHeader(Rig, State);
	}
	if (!bWanted || !Rig.DoesSocketExist(HeaderBone)) { return; }
	UAcRuntimeContentCacheDomain* Content = Bridge.GetDomain<UAcRuntimeContentCacheDomain>();
	const UAcRuntimeSkeletalCacheDomain* Rigs = Bridge.GetDomain<UAcRuntimeSkeletalCacheDomain>();
	const FAcRuntimeSkeletalCompose* Compose = Rigs ? Rigs->FindSetupCompose(DoubleDoorSetup) : nullptr;
	if (!Content || !Compose || !Compose->PartGfx.IsValidIndex(2)) { return; }
	const uint32 Part = Compose->PartGfx[2];
	UStaticMesh* Mesh = Content->FindBoundStaticMesh(Part);
	if (!Mesh)
	{
		Content->RequestBoundStaticMesh(Part);
		return;
	}
	int32 Slots[UE_ARRAY_COUNT(HeaderMaterials)];
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(HeaderMaterials); ++Index)
	{
		Slots[Index] = Rig.GetMaterialIndex(HeaderMaterials[Index]);
		if (Slots[Index] == INDEX_NONE || Mesh->GetMaterialIndex(HeaderMaterials[Index]) == INDEX_NONE) { return; }
	}
	UStaticMeshComponent* Insert = NewObject<UStaticMeshComponent>(&Actor, NAME_None, RF_Transient);
	Insert->SetMobility(EComponentMobility::Movable);
	Insert->SetStaticMesh(Mesh);
	Insert->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Insert->SetGenerateOverlapEvents(false);
	Insert->SetCanEverAffectNavigation(false);
	Insert->bAffectDistanceFieldLighting = false;
	Insert->bAffectDynamicIndirectLighting = false;
	Insert->SetLightingChannels(Rig.LightingChannels.bChannel0, Rig.LightingChannels.bChannel1, Rig.LightingChannels.bChannel2);
	Insert->SetupAttachment(&Rig, HeaderBone);
	const FVector Scale = Compose->PartScales.IsValidIndex(2) ? FVector(Compose->PartScales[2]) : FVector::OneVector;
	Insert->SetRelativeScale3D(Scale * FVector(1., .2, 1.));
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(HeaderMaterials); ++Index)
	{
		Insert->SetMaterial(Mesh->GetMaterialIndex(HeaderMaterials[Index]), Rig.GetMaterial(Slots[Index]));
	}
	Insert->RegisterComponent();
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(HeaderMaterials); ++Index)
	{
		if (Rig.IsMaterialSectionShown(Slots[Index], 0))
		{
			State.HiddenHeaderSections |= 1 << Index;
			Rig.ShowMaterialSection(Slots[Index], INDEX_NONE, false, 0);
		}
	}
	State.RecessedHeader = Insert;
	State.HeaderRigMesh = Rig.GetSkeletalMeshAsset();
}

