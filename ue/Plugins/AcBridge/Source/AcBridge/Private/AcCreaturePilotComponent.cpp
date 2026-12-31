#include "AcCreaturePilotComponent.h"
#include "CoreGlobals.h"
#include "AcAssetLibrary.h"
#include "AcBodyPipelines.h"
#include "AcCharacterLod.h"
#include "AcCharacterLodDomain.h"
#include "AcCreaturePilotPayload.h"
#include "AcCreaturePilotMaterial.h"
#include "AcCreaturePilotPayloadLoads.h"
#include "AcCreaturePilotSetComponent.h"
#include "AcCreaturePilotRegistration.h"
#include "AcCreatureVariantTint.h"
#include "AcCreaturePilotFx.h"
#include "AcCreaturePilotOwnedParts.h"
#include "AcCharacterPresentationDomain.h"
#include "AcBridgeLog.h"
#include "AcDomainProfile.h"
#include "AcBridgeSubsystem.h"
#include "AcEffectsDomain.h"
#include "AcObjectMirror.h"
#include "AcPresentationFrameDomain.h"
#include "AcRestoredOutfits.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "ImageUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/Archive.h"
#include "Stats/Stats.h"
#include "UObject/UObjectIterator.h"

static TAutoConsoleVariable<int32> CVarCreaturePilotFootProbe(
	TEXT("ac.CreaturePilot.FootProbe"), 0,
	TEXT("1 logs every remastered creature's actor, animation cursor and lowest bones (its feet) in world space each tick ")
	TEXT("(AC_FOOT_PROBE), on both the drawn body and the retail rig driving it: a foot-slide measure (#7283)."),
	ECVF_Default);

UAcCreaturePilotComponent::UAcCreaturePilotComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void UAcCreaturePilotComponent::Serialize(FArchive& Archive)
{
	if (Archive.IsPersistent())
	{
		UE_LOG(LogAcCharacter, Warning, TEXT("Refused persistent creature pilot pose serialization: %s"), *GetPathName());
		Archive.SetError(); return;
	}
	Super::Serialize(Archive);
}

bool UAcCreaturePilotComponent::InitializePilot(USkeletalMeshComponent& SourceComponent,
	uint32 ObjectId, const FString& Directory, FString& OutError)
{
	const TSharedRef<FAcCreaturePilotAuthored> Authored = MakeShared<FAcCreaturePilotAuthored>();
	USkeletalMesh* AuthoredMesh = LoadAuthored(Directory,*Authored,OutError);
	AuthoredDirectory = Directory;
	if (!AuthoredMesh) { return false; }
	// An audition owns its load: its body, which it cuts under worn layers as a registration does, and its surface.
	FAcCreaturePilotShared Shared;
	Shared.Surface = TSharedPtr<const FAcCreaturePilotSurface>(Authored, &Authored->Surface);
	Shared.Render = TSharedPtr<const FAcRuntimeSkeletalMeshData>(Authored, &Authored->Split.Render);
	Shared.BoundsBasis = &Authored->BoundsBasis;
	Shared.Markings = Authored->Markings;
	if (!InitializePilot(SourceComponent,ObjectId,Authored->Bones,Authored->Grips,AuthoredMesh,OutError,Authored->Fit,
		Authored->BoneMap.GetPtrOrNull(),&Authored->Split,Shared))
	{
		return false;
	}
	AuditionBody = TSharedPtr<const FAcCreaturePilotSplit>(Authored, &Authored->Split);
	AuditionMesh = AuthoredMesh;
	UAcEffectsDomain::InvalidateNativePresentationFor(*this);
	return true;
}

USkeletalMesh* UAcCreaturePilotComponent::LoadAuthored(const FString& Directory, FAcCreaturePilotAuthored& OutAuthored,
	FString& OutError)
{
	FAcCreaturePilotPayloadRead Read;
	if (!AcCreaturePilotPayload::Read(Directory,Read,OutError)) { return nullptr; }
	USkeletalMesh* Mesh = AcCreaturePilotPayload::Build(Read,OutError);
	if (!Mesh) { return nullptr; }
	OutAuthored = MoveTemp(Read.Authored);
	return Mesh;
}

bool UAcCreaturePilotComponent::InitializePilot(USkeletalMeshComponent& SourceComponent,
	uint32 ObjectId, const FAcRuntimeSkeletalMeshData& Mesh, const FAcCreaturePilotGrips& AuthoredGrips,
	USkeletalMesh* AuthoredMesh, FString& OutError, const FAcCreaturePilotFitSettings& AuthoredFit,
	const FAcCreaturePilotBoneMap* BoneMap, const FAcCreaturePilotSplit* Split, const FAcCreaturePilotShared& Shared)
{
	FAcCreaturePilotShared Measured = Shared;
	if (!Measured.Surface.IsValid())
	{
		Measured.Surface = MakeShared<const FAcCreaturePilotSurface>(FAcCreaturePilotSurface::Measure(Mesh,
			BoneMap ? TConstArrayView<int32>(BoneMap->PartOfBone) : TConstArrayView<int32>()));
	}
	if (!Measured.Render.IsValid()) { Measured.Render = MakeShared<const FAcRuntimeSkeletalMeshData>(Split ? Split->Render : Mesh); }
	return InitializePilot(SourceComponent,ObjectId,Mesh.Bones,AuthoredGrips,AuthoredMesh,OutError,AuthoredFit,BoneMap,Split,Measured);
}

bool UAcCreaturePilotComponent::InitializePilot(USkeletalMeshComponent& SourceComponent,
	uint32 ObjectId, TConstArrayView<FAcRuntimeSkeletalBone> AuthoredBones, const FAcCreaturePilotGrips& AuthoredGrips,
	USkeletalMesh* AuthoredMesh, FString& OutError, const FAcCreaturePilotFitSettings& AuthoredFit,
	const FAcCreaturePilotBoneMap* BoneMap, const FAcCreaturePilotSplit* Split, const FAcCreaturePilotShared& Shared)
{
	UAcBridgeSubsystem* Bridge = GetWorld()->GetSubsystem<UAcBridgeSubsystem>();
	Mirror = Bridge ? Bridge->GetDomain<UAcObjectMirror>() : nullptr;
	Presentation = Bridge ? Bridge->GetDomain<UAcPresentationFrameDomain>() : nullptr;
	CharacterPresentation = Bridge ? Bridge->GetDomain<UAcCharacterPresentationDomain>() : nullptr;
	const auto Frame = Presentation.IsValid() ? Presentation->GetPresentationFrame() : nullptr;
	const auto* Object = Frame.IsValid() ? Frame->FindObject(ObjectId) : nullptr;
	if (!Mirror.IsValid() || !Object || !Frame->bCoherent || !Frame->bInWorld ||
		Mirror->FindMirroredActor(ObjectId) != SourceComponent.GetOwner())
	{ OutError = TEXT("pilot requires a current live target"); return false; }
	TargetObjectId = ObjectId;
	TargetSetupId = Object->Object.setup_id;
	TargetClassId = Object->Object.weenie_class_id;
	TargetSourceEpoch = Frame->SourceEpoch;
	USkeletalMesh* LocalMesh = SourceComponent.GetSkeletalMeshAsset();
	if (!LocalMesh || !LocalMesh->HasAnyFlags(RF_Transient))
	{ OutError = TEXT("source must be a transient Local runtime mesh"); return false; }
	const FVector Scale = SourceComponent.GetComponentScale();
	if (Scale.X <= 0 || !Scale.Equals(FVector(Scale.X),0.001))
	{ OutError = TEXT("pilot requires positive uniform instance scale"); return false; }
	SourceScale = Scale.X;
	TArray<FTransform> Bind;
	const FReferenceSkeleton& Reference = LocalMesh->GetRefSkeleton();
	const int32 PartCount = BoneMap ? BoneMap->LocalParts : 17;
	PartBones.Reset();
	for (int32 Part = 0; Part < PartCount; ++Part)
	{
		const int32 Bone = Reference.FindBoneIndex(FName(*FString::Printf(TEXT("Part%02d"),Part)));
		if (Bone == INDEX_NONE || Reference.GetParentIndex(Bone) != 0)
		{ OutError = TEXT("source has incompatible Local part skeleton"); return false; }
		PartBones.Add(Bone);
		// The fit works in the Local rig's own unscaled space, so one calibration serves every
		// instance; the component draws it at the instance's scale.
		Bind.Add(Reference.GetRefBonePose()[Bone]);
	}
	if (Reference.FindBoneIndex(FName(*FString::Printf(TEXT("Part%02d"),PartCount))) != INDEX_NONE)
	{ OutError = FString::Printf(TEXT("source Local rig has more than the %d parts the payload binds"),PartCount); return false; }
	if (BoneMap)
	{
		if (!InitializeFit(AuthoredBones, Bind, OutError, FAcCreaturePilotLayout::Drudge(), BoneMap, Split, Shared)) { return false; }
	}
	else
	{
		// Two retail humanoid part orders share the 17-part count; binding the wrong one swaps
		// head, hands and legs without any error, so an unrecognized rest pose is refused.
		const FAcCreaturePilotLayout* Layout = FAcCreaturePilotLayout::Detect(Bind);
		if (!Layout) { OutError = TEXT("source Local part layout is not a recognized humanoid order"); return false; }
		if (!InitializeFit(AuthoredBones, Bind, OutError, *Layout, nullptr, Split, Shared)) { return false; }
	}
	if (!AuthoredMesh) { return false; }
	if (AuthoredMesh->GetRefSkeleton().GetNum() != AuthoredBones.Num() + SeamGhosts.Num())
	{ OutError = TEXT("authored mesh does not match its seam split"); return false; }
	Grips = AuthoredGrips;
	FitSettings = AuthoredFit;
	// Its level of detail follows the crowd budget (#4527).
	if (UAcCharacterLodDomain* Lod = Bridge ? Bridge->GetDomain<UAcCharacterLodDomain>() : nullptr) { Lod->Register(*this); }
	SetSkeletalMesh(AuthoredMesh);
	// A see-through body (fx.json translucency) keeps only its front surface by testing its own custom depth
	// (M_CreaturePilotPbrTranslucent), while it is drawn.
	const TArray<FSkeletalMaterial>& BodyMaterials = AuthoredMesh->GetMaterials();
	const UMaterialInterface* BodyMaterial = BodyMaterials.IsEmpty() ? nullptr : BodyMaterials[0].MaterialInterface.Get();
	bSeeThroughBody = BodyMaterial && BodyMaterial->GetBlendMode() == BLEND_Translucent;
	SetRenderCustomDepth(bSeeThroughBody);
	AcBodyPipelines::Request(*this, Bridge ? Bridge->GetDomain<UAcAssetLibrary>() : nullptr);
	SetAbsolute(false,false,true);
	SetWorldScale3D(FVector(SourceScale));
	SourceMesh = LocalMesh;
	SourceReference = Reference;
	// Preparation must not change the existing presentation. The first tick
	// adopts the driver after the new binding has replaced the previous owner.
	SetVisibility(false);
	return true;
}

bool UAcCreaturePilotComponent::InitializeFit(const FAcRuntimeSkeletalMeshData& Mesh, TConstArrayView<FTransform> LocalBind,
	FString& OutError)
{
	FAcCreaturePilotShared Shared;
	Shared.Surface = MakeShared<const FAcCreaturePilotSurface>(FAcCreaturePilotSurface::Measure(Mesh, {}));
	Shared.Render = MakeShared<const FAcRuntimeSkeletalMeshData>(Mesh);
	return InitializeFit(Mesh.Bones, LocalBind, OutError, FAcCreaturePilotLayout::Drudge(), nullptr, nullptr, Shared);
}

bool UAcCreaturePilotComponent::InitializeFit(TConstArrayView<FAcRuntimeSkeletalBone> AuthoredBones,
	TConstArrayView<FTransform> LocalBind, FString& OutError, const FAcCreaturePilotLayout& Layout,
	const FAcCreaturePilotBoneMap* BoneMap, const FAcCreaturePilotSplit* Split, const FAcCreaturePilotShared& Shared)
{
	// Every pilot of a load binds that load's one measured surface (ADR 0057).
	if (!Shared.Surface.IsValid()) { OutError = TEXT("pilot needs its payload's measured surface"); return false; }
	const TSharedRef<const FAcCreaturePilotSurface> Surface = Shared.Surface.ToSharedRef();
	if (BoneMap ? !Fit.InitializeRigid(AuthoredBones, Surface, LocalBind, BoneMap->PartOfBone, OutError) ||
			!Fit.ShareTwist(BoneMap->TwistShareOfBone, OutError)
		: !Fit.Initialize(AuthoredBones, Surface, LocalBind, OutError, Layout)) { return false; }
	if (Split && Split->AuthoredBones != AuthoredBones.Num())
	{ OutError = TEXT("seam split is not of the authored mesh"); return false; }
	// Parts come apart only on a body cut at its joints; one drawn whole would stretch across an open joint. A
	// payload whose retail clips never throw a part (bones-2 keep_parts_attached) keeps every joint closed too.
	if (!Split || !Split->bSplit || (BoneMap && BoneMap->bKeepPartsAttached)) { Fit.KeepPartsAttached(); }
	SeamGhosts = Split ? Split->Ghosts : TArray<FIntPoint>();
	LodRule = Split ? Split->Lods : FAcCharacterLodRule();
	RenderBoneParts = AcCreaturePilotSeams::RenderBoneParts(Fit.GetBoneParts(), SeamGhosts);
	RenderData = Shared.Render;
	RenderCapStart = Split && !Split->CapStarts.IsEmpty() ? Split->CapStarts[0] : MAX_int32;
	bFarPayload = Shared.bFar;
	MarkingsCache = Shared.Markings ? Shared.Markings : MakeShared<FAcCreaturePilotMarkingsCache>();
	BoundsBasis = Shared.BoundsBasis ? *Shared.BoundsBasis
		: Split ? FAcRuntimeSkeletalMesh::MakeBoundsBasis(Split->Render)
		: RenderData.IsValid() ? FAcRuntimeSkeletalMesh::MakeBoundsBasis(*RenderData) : FAcRuntimeSkeletalBoundsBasis();
	return true;
}

bool UAcCreaturePilotComponent::AdoptDriver(USkeletalMeshComponent* Driver, FString& OutError)
{
	if (Driver && !RefreshSourceBinding(*Driver,OutError)) { return false; }
	if (Driver != Source.Get())
	{
		RestoreSource();
		Source = Driver;
		LastPose.Reset();
		if (Driver)
		{
			bSourceMainPass = Driver->bRenderInMainPass;
			bSourceDepthPass = Driver->bRenderInDepthPass;
			bSourceShadow = Driver->CastShadow;
			bSourceRayTracing = Driver->bVisibleInRayTracing;
			UE_LOG(LogAcCharacter, Verbose, TEXT("AC_CREATURE_PILOT following object=0x%08X host=%s"),
				TargetObjectId,*GetNameSafe(Driver->GetOwner()));
		}
	}
	if (!Driver) { SetVisibility(false); return true; }
	// This component belongs to its own transient actor, not to the disposable
	// mirror host. Follow the driver's interpolated world transform explicitly.
	// Its scale is the instance scale RefreshSourceBinding just checked, so the authored creature
	// draws at the instance's size as the Local one does.
	SetWorldTransform(Driver->GetComponentTransform());
	SetVisibility(Driver->IsVisible() && !Driver->GetOwner()->IsHidden());
	PresentWornLayers(*Driver);
	// The streamer writes per-primitive presentation onto the mirrored driver: index 1 is the
	// night character glow outdoors and a building's object ambient, and its lighting channels
	// pick a dungeon occupant's own flat ambient (AcWorldStreamerEnvCells.cpp). Drawn in the
	// driver's place, the pilot takes the same values (#3204, #4221).
	SetLightingChannels(Driver->LightingChannels.bChannel0, Driver->LightingChannels.bChannel1,
		Driver->LightingChannels.bChannel2);
	const TArray<float>& Wanted = Driver->GetCustomPrimitiveData().Data;
	for (int32 Index = 0; Index < FMath::Max(Wanted.Num(), GetCustomPrimitiveData().Data.Num()); ++Index)
	{
		const float Value = Wanted.IsValidIndex(Index) ? Wanted[Index] : 0.0f;
		const TArray<float>& Held = GetCustomPrimitiveData().Data;
		if (!Held.IsValidIndex(Index) || Held[Index] != Value) { SetCustomPrimitiveDataFloat(Index, Value); }
	}
	return true;
}

bool UAcCreaturePilotComponent::RefreshSourceBinding(USkeletalMeshComponent& Driver, FString& OutError)
{
	if (!Driver.GetComponentScale().Equals(FVector(SourceScale),0.001))
	{ OutError = TEXT("source scale changed; reattach to recalibrate"); return false; }
	USkeletalMesh* Mesh = Driver.GetSkeletalMeshAsset();
	if (!Mesh)
	{
		if (!bWaitingForSource)
		{ UE_LOG(LogAcCharacter, Display, TEXT("AC_CREATURE_PILOT holding last pose while runtime driver is unavailable")); }
		bWaitingForSource = true;
		LastPose.Reset();
		return true;
	}
	if (!Mesh->HasAnyFlags(RF_Transient))
	{ OutError = TEXT("source is not a transient Local runtime mesh"); return false; }
	if (bWaitingForSource)
	{ UE_LOG(LogAcCharacter, Display, TEXT("AC_CREATURE_PILOT runtime driver available; validating binding")); }
	bWaitingForSource = false;
	if (Mesh == SourceMesh.Get()) { return true; }
	// The runtime cache can replace a mesh when the motion changes. Pointer
	// identity is not rig identity: retain the fit only for the same part bones
	// and placement frames. The snapshot stays memory-only under Serialize's gate.
	// An outfit adds seam bones after the parts, which the fit never reads. One
	// built after the pilot attached must not drop it to the Local body (#9372).
	const FReferenceSkeleton& Reference = Mesh->GetRefSkeleton();
	const FName NextPart(*FString::Printf(TEXT("Part%02d"), PartBones.Num()));
	if (Reference.FindBoneIndex(NextPart) != SourceReference.FindBoneIndex(NextPart))
	{ OutError = TEXT("source part count changed; reattach to recalibrate"); return false; }
	TArray<int32, TInlineAllocator<64>> FitBones(PartBones);
	FitBones.Add(0);
	for (const int32 Bone : FitBones)
	{
		if (!Reference.IsValidIndex(Bone) || !SourceReference.IsValidIndex(Bone) ||
			Reference.GetBoneName(Bone) != SourceReference.GetBoneName(Bone) ||
			Reference.GetParentIndex(Bone) != SourceReference.GetParentIndex(Bone) ||
			!Reference.GetRefBonePose()[Bone].Equals(SourceReference.GetRefBonePose()[Bone],0.000001))
		{ OutError = TEXT("source part skeleton or placement frames changed; reattach to recalibrate"); return false; }
	}
	SourceMesh = Mesh;
	LastPose.Reset();
	UE_LOG(LogAcCharacter, Display, TEXT("AC_CREATURE_PILOT retained fit across compatible runtime mesh replacement"));
	return true;
}

void UAcCreaturePilotComponent::ReleaseAttachments()
{
	if (Mirror.IsValid())
	{
		for (const uint32 ChildId : SeatedChildren) { Mirror->ClearPresentationTransformOverride(ChildId); }
	}
	SeatedChildren.Reset();
}

void UAcCreaturePilotComponent::SeatAttachments(const FAcCoherentPresentationFrameV1& Frame)
{
	TSet<uint32> Seated;
	if (Mirror.IsValid())
	{
		for (const FAcObjectAttachmentV1& Attachment : bReviewFrozen ? ReviewFrozenAttachments : Frame.Attachments)
		{
			if (Attachment.ParentId != TargetObjectId) { continue; }
			// Never hold an item that has left this creature while reviewing an old pose.
			if (bReviewFrozen && !Frame.Attachments.ContainsByPredicate([&](const FAcObjectAttachmentV1& Current)
				{ return Current.ObjectId == Attachment.ObjectId && Current.ParentId == TargetObjectId &&
					Current.ParentPart == Attachment.ParentPart && Current.LocationId == Attachment.LocationId; })) { continue; }
			int32 Side = 0, Bone = INDEX_NONE;
			FQuat PartFromBone;
			// The client says which part the child rides; only hands are re-seated. Anything else
			// (a back-slung item, a hook) keeps the client's world transform through the mirror.
			if (!Fit.HandBasis(static_cast<int32>(Attachment.ParentPart),Side,Bone,PartFromBone) || !SeatsHand(Side)) { continue; }
			AActor* Child = Mirror->FindMirroredActor(Attachment.ObjectId);
			if (!Child || !GetSkinnedAsset() || Bone >= GetNumBones()) { continue; }
			const FTransform World = AcSeatCreatureAttachment(GetBoneTransform(Bone),PartFromBone,
				Attachment,Grips.Hand[Side],Child->GetActorScale3D());
			// The mirror re-applies the override on its own tick; setting it here as well keeps
			// this frame's render coherent with the pose just applied.
			Mirror->SetPresentationTransformOverride(Attachment.ObjectId,World);
			Child->SetActorTransform(World,false,nullptr,ETeleportType::TeleportPhysics);
			if (!SeatedChildren.Contains(Attachment.ObjectId))
			{
				UE_LOG(LogAcCharacter,Display,TEXT("AC_CREATURE_PILOT seated child=0x%08X on %s hand of object=0x%08X (part %u, location %u)"),
					Attachment.ObjectId,Side == 0 ? TEXT("left") : TEXT("right"),TargetObjectId,Attachment.ParentPart,Attachment.LocationId);
			}
			Seated.Add(Attachment.ObjectId);
		}
		for (const uint32 ChildId : SeatedChildren)
		{
			if (!Seated.Contains(ChildId))
			{
				Mirror->ClearPresentationTransformOverride(ChildId);
				UE_LOG(LogAcCharacter,Display,TEXT("AC_CREATURE_PILOT released child=0x%08X to client presentation"),ChildId);
			}
		}
	}
	SeatedChildren = MoveTemp(Seated);
}

void UAcCreaturePilotComponent::PresentWornLayers(USkeletalMeshComponent& Driver)
{
	USkeletalMesh* DriverMesh = Driver.GetSkeletalMeshAsset();
	const FAcRestoredOutfitCompose* Outfit =
		CharacterPresentation.IsValid() && DriverMesh ? CharacterPresentation->FindRestoredOutfit(*DriverMesh) : nullptr;
	const int32 FirstWorn = Outfit ? Outfit->FirstWornSlot : INDEX_NONE;
	const bool bWorn = DriverMesh && FirstWorn != INDEX_NONE;
	Driver.SetRenderInMainPass(bWorn && bSourceMainPass);
	Driver.SetRenderInDepthPass(bWorn && bSourceDepthPass);
	Driver.SetCastShadow(bWorn && bSourceShadow);
	Driver.SetVisibleInRayTracing(bWorn && bSourceRayTracing);
	if (bWorn && (!bDriverSectionsHidden || WornDriverMesh.Get() != DriverMesh))
	{
		ShowDriverSections(Driver);
		for (int32 Lod = 0; Lod < DriverMesh->GetLODNum(); ++Lod)
		{
			for (int32 Slot = 0; Slot < FMath::Min(FirstWorn, DriverMesh->GetMaterials().Num()); ++Slot)
			{
				Driver.ShowMaterialSection(Slot, INDEX_NONE, false, Lod);
			}
		}
		bDriverSectionsHidden = true;
		WornDriverMesh = DriverMesh;
	}
	else if (!bWorn && bDriverSectionsHidden)
	{
		ShowDriverSections(Driver);
	}
	const uint64 WornParts = Outfit ? Outfit->WornParts : 0;
	if (WornParts != AppliedWornParts && (SetOwner.IsValid() || AuditionBody))
	{
		bool bNothingLeft = false;
		USkeletalMesh* Body = FindCoveredBody(WornParts, bNothingLeft);
		if (bNothingLeft != bBodyWhollyCovered)
		{
			bBodyWhollyCovered = bNothingLeft;
			SetRenderInMainPass(!bNothingLeft);
			SetRenderInDepthPass(!bNothingLeft);
			SetCastShadow(!bNothingLeft);
			SetVisibleInRayTracing(!bNothingLeft);
			SetRenderCustomDepth(bSeeThroughBody && !bNothingLeft);
		}
		if (Body && Body != GetSkinnedAsset())
		{
			// The tint and markings copy rides the material slots; keep it across the mesh change.
			const TArray<TObjectPtr<UMaterialInterface>> Overrides = OverrideMaterials;
			SetSkeletalMesh(Body, false);
			for (int32 Slot = 0; Slot < Overrides.Num(); ++Slot)
			{
				if (Overrides[Slot])
				{
					SetMaterial(Slot, Overrides[Slot]);
				}
			}
			LastPose.Reset();
			UE_LOG(LogAcCharacter, Display, TEXT("AC_CREATURE_PILOT object=0x%08X draws under worn parts 0x%llX"),
				TargetObjectId, WornParts);
		}
		AppliedWornParts = WornParts;
	}
}

USkeletalMesh* UAcCreaturePilotComponent::FindCoveredBody(uint64 WornParts, bool& bOutNothingLeft)
{
	bOutNothingLeft = false;
	if (SetOwner.IsValid())
	{
		return SetOwner->FindCoveredMesh(WornParts, RenderBoneParts, bOutNothingLeft);
	}
	return AuditionBody && AuditionMesh ? AuditionBodies.Find(*AuditionBody, *AuditionMesh, AuthoredDirectory, WornParts,
		RenderBoneParts, bOutNothingLeft) : nullptr;
}

void UAcCreaturePilotComponent::ShowDriverSections(USkeletalMeshComponent& Driver)
{
	if (const USkeletalMesh* DriverMesh = Driver.GetSkeletalMeshAsset())
	{
		for (int32 Lod = 0; Lod < DriverMesh->GetLODNum(); ++Lod)
		{
			Driver.ShowAllMaterialSections(Lod);
		}
	}
	bDriverSectionsHidden = false;
	WornDriverMesh.Reset();
}

void UAcCreaturePilotComponent::RestoreSource()
{
	ReleaseAttachments();
	if (USkeletalMeshComponent* Driver = Source.Get())
	{
		if (bDriverSectionsHidden)
		{
			ShowDriverSections(*Driver);
		}
		Driver->SetRenderInMainPass(bSourceMainPass);
		Driver->SetRenderInDepthPass(bSourceDepthPass);
		Driver->SetCastShadow(bSourceShadow);
		Driver->SetVisibleInRayTracing(bSourceRayTracing);
	}
}

void UAcCreaturePilotComponent::Fail(const FString& Error)
{
	UE_LOG(LogAcCharacter, Warning, TEXT("AC_CREATURE_PILOT failed; restoring source: %s"), *Error);
	bFailed = true;
	SetVisibility(false);
	RestoreSource();
}

bool UAcCreaturePilotComponent::HasCurrentTarget(const FAcCoherentPresentationFrameV1& Frame) const
{
	const FAcAnimatedObjectPresentationFrameV1* Object = Frame.FindObject(TargetObjectId);
	if (!Object)
	{
		Object = Frame.DyingCreatures.Find(TargetObjectId);
	}
	// ObjectEpoch also changes when movement toggles static placement. The setup
	// manager reconciles epochs; a single-instance audition follows compatible
	// mirror replacements instead of treating every turn as a despawn.
	return Frame.bInWorld && Frame.SourceEpoch == TargetSourceEpoch && Object &&
		Object->Object.cell_id != 0 && Object->Object.setup_id == TargetSetupId && Object->Object.weenie_class_id == TargetClassId;
}

void UAcCreaturePilotComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	{
		QUICK_SCOPE_CYCLE_COUNTER(STAT_AcCreaturePilot_EngineTick);
		Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	}
	if (bFailed) { return; }
	// Every way out of this tick (hidden, failed, posed) leaves drool, flares and bindings matching what is drawn.
	ON_SCOPE_EXIT { QUICK_SCOPE_CYCLE_COUNTER(STAT_AcCreaturePilot_Drool); UpdateDrool(DeltaTime); UpdateFlares(); UpdateBindings(DeltaTime); };
	UpdateEmissiveStrength();
	if (!AcCreaturePilotRemastered(GetWorld()))
	{ SetVisibility(false); RestoreSource(); Source.Reset(); return; }
	const auto Frame = Presentation.IsValid() ? Presentation->GetPresentationFrame() : nullptr;
	if (!Frame.IsValid() || !Frame->bCoherent) { SetVisibility(false); ReleaseAttachments(); return; }
	if (!HasCurrentTarget(*Frame))
	{ Fail(TEXT("selected target left the world or changed identity; reattach explicitly")); return; }
	ASkeletalMeshActor* Host = Mirror.IsValid() ? Cast<ASkeletalMeshActor>(Mirror->FindMirroredActor(TargetObjectId)) : nullptr;
	if (!Host && Mirror.IsValid() && Frame->DyingCreatures.Contains(TargetObjectId))
	{
		Host = Cast<ASkeletalMeshActor>(Mirror->FindDyingCreatureActor(TargetObjectId));
	}
	USkeletalMeshComponent* Driver = Host ? Host->GetSkeletalMeshComponent() : nullptr;
	FString SourceError;
	bool bAdopted;
	{
		QUICK_SCOPE_CYCLE_COUNTER(STAT_AcCreaturePilot_AdoptDriver);
		bAdopted = AdoptDriver(Driver,SourceError);
	}
	if (!bAdopted) { Fail(SourceError); return; }
	if (!Driver || bWaitingForSource) { ReleaseAttachments(); return; }
	const TArray<FTransform>& SourcePose = Driver->GetComponentSpaceTransforms();
	TArray<FTransform> Pose;
	for (const int32 Bone : PartBones)
	{
		if (!SourcePose.IsValidIndex(Bone)) { HoldPose(TEXT("source pose is not ready")); return; }
		Pose.Add(SourcePose[Bone]);
	}
	if (bReviewRecording && !bReviewFrozen)
	{
		FAcCreatureReviewSample Sample;
		Sample.Pose = Pose;
		Sample.World = GetComponentTransform();
		Sample.Time = GetWorld()->GetTimeSeconds();
		for (const auto& Attachment : Frame->Attachments)
		{
			if (Attachment.ParentId == TargetObjectId) { Sample.Attachments.Add(Attachment); }
		}
		ReviewPlayback.Record(MoveTemp(Sample));
	}
	ReviewPlayback.Advance(DeltaTime);
	if (const auto* Selected = ReviewPlayback.Selected())
	{
		bReviewFrozen = true;
		ReviewFrozenPose = Selected->Pose;
		ReviewFrozenWorld = Selected->World;
		ReviewFrozenAttachments = Selected->Attachments;
	}
	ReviewLastAttachments.Reset();
	for (const auto& Attachment : Frame->Attachments)
	{
		if (Attachment.ParentId == TargetObjectId) { ReviewLastAttachments.Add(Attachment); }
	}
	bReviewEquipmentChanged = bReviewFrozen && (ReviewLastAttachments.Num() != ReviewFrozenAttachments.Num() ||
		ReviewFrozenAttachments.ContainsByPredicate([&](const FAcObjectAttachmentV1& Held)
		{
			return !ReviewLastAttachments.ContainsByPredicate([&](const FAcObjectAttachmentV1& Live)
			{ return Held.ObjectId == Live.ObjectId && Held.ParentPart == Live.ParentPart && Held.LocationId == Live.LocationId; });
		}));
	if (HasFrozenReviewPose())
	{
		Pose = ReviewFrozenPose;
		SetWorldTransform(ReviewFrozenWorld);
	}
	// A bow or crossbow sits in the client's LeftHand wield location; a shield or an off-hand
	// weapon uses another. The fit then keeps the hands' spread so the arrow stays on the bow.
	const bool bLauncher = (bReviewFrozen ? ReviewFrozenAttachments : ReviewLastAttachments).ContainsByPredicate(
		[](const FAcObjectAttachmentV1& Attachment) { return Attachment.LocationId == AcLeftHandWieldLocation; });
	if (bLauncher != bLauncherInLeftHand) { bLauncherInLeftHand = bLauncher; bReviewDirty = true; }
	if (IsPoseDue())
	{
		QUICK_SCOPE_CYCLE_COUNTER(STAT_AcCreaturePilot_ApplyPose);
		ApplyPose(Pose);
	}
	if (CVarCreaturePilotFootProbe.GetValueOnGameThread() != 0)
	{
		LogFootProbe(*Driver);
	}
	// A held pose is still a fitted pose: the weapon stays on the independent hand until the
	// pilot itself stops presenting. Only a pilot with no accepted pose yet has no hand to seat
	// on, and a pilot hidden with its creature (AdoptDriver mirrors the driver's visibility) must
	// not keep a visible child parked on an invisible hand.
	{
		QUICK_SCOPE_CYCLE_COUNTER(STAT_AcCreaturePilot_VariantTint);
		UpdateVariantTint();
		UpdateFace();
	}
	{
		QUICK_SCOPE_CYCLE_COUNTER(STAT_AcCreaturePilot_Markings);
		UpdateMarkings();
	}
	if (LastPose.IsEmpty() || !IsVisible()) { ReleaseAttachments(); return; }
	QUICK_SCOPE_CYCLE_COUNTER(STAT_AcCreaturePilot_SeatAttachments);
	SeatAttachments(*Frame);
}

static TAutoConsoleVariable<int32> CVarCreaturePilotPoseRate(
	TEXT("ac.CreaturePilot.PoseRate"), 1,
	TEXT("1 (default) re-solves a remastered creature's pose less often where it costs nothing to see: every 4th ")
	TEXT("frame at the last comfort screen size or once it has not been drawn lately; the selected target every frame. ")
	TEXT("0 solves every creature every frame (A/B). Players and NPCs: ac.CharacterPoseRate."),
	ECVF_Default);

/** The lowest few bones of a mesh's reference pose (its feet), lowest first. */
static TArray<int32> FindLowestBones(const FReferenceSkeleton& Reference, int32 Count)
{
	const TArray<FTransform>& Local = Reference.GetRefBonePose();
	TArray<FTransform> Component;
	Component.SetNum(Local.Num());
	TArray<int32> Bones;
	for (int32 Index = 0; Index < Local.Num(); ++Index)
	{
		const int32 Parent = Reference.GetParentIndex(Index);
		Component[Index] = Parent >= 0 ? Local[Index] * Component[Parent] : Local[Index];
		Bones.Add(Index);
	}
	Bones.Sort([&Component](int32 Left, int32 Right)
	{
		return Component[Left].GetTranslation().Z < Component[Right].GetTranslation().Z;
	});
	Bones.SetNum(FMath::Min(Count, Bones.Num()));
	return Bones;
}

/** Each listed bone's world position (cm), as "x,y,z" joined by ';'. */
static FString DescribeBones(const USkinnedMeshComponent& Component, TConstArrayView<int32> Bones)
{
	const TArray<FTransform>& Space = Component.GetComponentSpaceTransforms();
	const FTransform& World = Component.GetComponentTransform();
	FString Out;
	for (const int32 Bone : Bones)
	{
		if (!Space.IsValidIndex(Bone))
		{
			continue;
		}
		const FVector Location = World.TransformPosition(Space[Bone].GetTranslation());
		Out += FString::Printf(TEXT("%s%d:%.1f,%.1f,%.1f"), Out.IsEmpty() ? TEXT("") : TEXT(";"), Bone, Location.X,
			Location.Y, Location.Z);
	}
	return Out;
}

void UAcCreaturePilotComponent::LogFootProbe(const USkeletalMeshComponent& Driver) const
{
	// #7283: measure foot slide on the drawn body itself (the pilot) and on the retail rig that drives it.
	const USkinnedAsset* Authored = GetSkinnedAsset();
	const USkinnedAsset* Retail = Driver.GetSkinnedAsset();
	if (!Authored || !Retail)
	{
		return;
	}
	const TArray<int32> PilotFeet = FindLowestBones(Authored->GetRefSkeleton(), 4);
	const TArray<int32> RetailFeet = FindLowestBones(Retail->GetRefSkeleton(), 4);
	const FVector Actor = Driver.GetComponentLocation();
	FString Cursor = TEXT("none");
	if (const UAcCharacterPresentationDomain* Characters = CharacterPresentation.Get())
	{
		if (const FAcActorMirrorState* State = Characters->GetPresentationStates().Find(TargetObjectId))
		{
			Cursor = FString::Printf(TEXT("0x%08X,%.3f,%.2f,%d"), State->DisplayAnimationCursor.Node.AnimationId,
				State->DisplayAnimationCursor.Cursor, State->DisplayAnimationCursor.Node.SignedFps,
				static_cast<int32>(State->DisplayAnimationCursor.Mode));
		}
	}
	UE_LOG(LogAcCharacter, Display, TEXT("AC_FOOT_PROBE obj=0x%08X t=%.4f frame=%llu actor=%.1f,%.1f,%.1f cursor=%s pilot=%s retail=%s"),
		TargetObjectId, FPlatformTime::Seconds(), GFrameCounter, Actor.X, Actor.Y, Actor.Z, *Cursor,
		*DescribeBones(*this, PilotFeet), *DescribeBones(Driver, RetailFeet));
}

bool UAcCreaturePilotComponent::IsPoseDue() const
{
	if (CVarCreaturePilotPoseRate.GetValueOnGameThread() == 0 || LastPose.IsEmpty() || bWaitingForPose || bReviewDirty ||
		bReviewRecording || bReviewFrozen)
	{
		return true;
	}
	// The player's selected target keeps every frame wherever it stands, as a selected player or NPC does (#4702).
	if (const UAcCharacterPresentationDomain* Characters = CharacterPresentation.Get();
		Characters && Characters->IsAlwaysFullyPosed(TargetObjectId))
	{
		return true;
	}
	return AcCharacterLod::IsPoseDue(GFrameCounter, TargetObjectId,
		AcCharacterLod::PoseInterval(GetPoseLevel(), WasRecentlyRendered(0.2f)));
}

int32 UAcCreaturePilotComponent::GetPoseLevel() const
{
	// The character LOD budget forces the level of every creature it places (0 lets the engine pick).
	return GetForcedLOD() > 0 ? FMath::Max(GetForcedLOD() - 1, PoseLevel) : INDEX_NONE;
}

static TAutoConsoleVariable<int32> CVarCreatureVariantTint(
	TEXT("ac.CreatureVariantTint"), 1,
	TEXT("1 tints authored creatures toward the live retail variant's colour (palette.json); 0 draws the authored colours."));

static TAutoConsoleVariable<float> CVarCreatureEmissiveStrength(
	TEXT("ac.CreatureEmissiveStrength"), 1.0f,
	TEXT("Multiplier on authored creatures' emissive.png glow (their eyes); 1 draws it as authored. A capture knob."));

void UAcCreaturePilotComponent::UpdateEmissiveStrength()
{
	const float Strength = FMath::Max(0.0f, CVarCreatureEmissiveStrength.GetValueOnGameThread());
	// Slot 0 is this pilot's tint copy, or else the authored instance its kind shares; a review
	// contrast material can stand in for either for a while.
	UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(GetMaterial(0));
	if (!Material) { return; }
	// A material not pushed to yet may still carry another pilot's or an earlier value: push once.
	if (EmissiveMaterial.Get() == Material && Strength == AppliedEmissiveStrength) { return; }
	Material->SetScalarParameterValue(TEXT("EmissiveStrength"),Strength);
	EmissiveMaterial = Material;
	AppliedEmissiveStrength = Strength;
}

void UAcCreaturePilotComponent::NoteDetailScreenSize(double ScreenSize, double CoarsestBelow, double NowSeconds)
{
	DetailScreenSize = ScreenSize;
	DetailCoarsestBelow = CoarsestBelow;
	DetailMeasuredSeconds = NowSeconds;
}

bool UAcCreaturePilotComponent::WantsNearPayload(bool bNearNow, double NowSeconds) const
{
	if (NowSeconds - DetailMeasuredSeconds > 1.0) { return true; }
	return DetailScreenSize > 0.0 && DetailScreenSize >= DetailCoarsestBelow * (bNearNow ? 0.85 : 1.15);
}

void UAcCreaturePilotComponent::SwapPayload(USkeletalMesh& Mesh, const FAcCreaturePilotSplit& Split,
	const FAcCreaturePilotShared& Shared)
{
	// Every tier is the same skeleton (the authored bones, then the seam ghosts): the fit, its pose and the part each bone
	// rides carry over. What was built from the drawn level is the new one's.
	RenderData = Shared.Render;
	RenderCapStart = !Split.CapStarts.IsEmpty() ? Split.CapStarts[0] : MAX_int32;
	LodRule = Split.Lods;
	if (Shared.BoundsBasis) { BoundsBasis = *Shared.BoundsBasis; }
	// Every tier reads the one surface the payload measured, so the fit binds the new load's: holding the old one's would
	// keep that whole load alive (#4799).
	if (Shared.Surface.IsValid()) { Fit.RebindSurface(Shared.Surface.ToSharedRef()); }
	bFarPayload = Shared.bFar;
	// The new load's markings: the old load's go with it.
	MarkingsCache = Shared.Markings ? Shared.Markings : MakeShared<FAcCreaturePilotMarkingsCache>();
	bMarkingsResolved = false;
	// Under worn layers it draws the new mesh's cut body (its set's, already the new load's).
	bool bNothingLeft = false;
	USkeletalMesh* Body = AppliedWornParts != 0 ? FindCoveredBody(AppliedWornParts, bNothingLeft) : &Mesh;
	const TArray<TObjectPtr<UMaterialInterface>> Overrides = OverrideMaterials;
	SetSkeletalMesh(Body ? Body : &Mesh, false);
	for (int32 Slot = 0; Slot < Overrides.Num(); ++Slot)
	{
		if (Overrides[Slot]) { SetMaterial(Slot, Overrides[Slot]); }
	}
	// The tint copy keeps its tints, face and markings, and takes the new load's maps.
	const TArray<FSkeletalMaterial>& Materials = Mesh.GetMaterials();
	const UMaterialInstance* Authored = Materials.IsEmpty() ? nullptr : Cast<UMaterialInstance>(Materials[0].MaterialInterface.Get());
	if (TintMaterial && Authored)
	{
		for (const FTextureParameterValue& Value : Authored->TextureParameterValues)
		{
			TintMaterial->SetTextureParameterValue(Value.ParameterInfo.Name, Value.ParameterValue);
		}
	}
	LastPose.Reset();
	UE_LOG(LogAcCharacter, Verbose, TEXT("AC_CREATURE_PILOT object=0x%08X draws its payload %s"), TargetObjectId,
		bFarPayload ? TEXT("far") : TEXT("near"));
}

UMaterialInstanceDynamic* UAcCreaturePilotComponent::FindOrCreateTintMaterial()
{
	if (TintMaterial || (!Palette.IsSet() && !Faces.IsSet())) { return TintMaterial; }
	// Instances share the authored material; each pilot tints its own copy of it.
	// A dynamic instance cannot parent another, so copy the authored instance's textures
	// onto a fresh instance of its master.
	const USkinnedAsset* Asset = GetSkinnedAsset();
	UMaterialInstance* Authored = Asset && !Asset->GetMaterials().IsEmpty()
		? Cast<UMaterialInstance>(Asset->GetMaterials()[0].MaterialInterface.Get()) : nullptr;
	if (!Authored || !Authored->Parent) { return nullptr; }
	TintMaterial = UMaterialInstanceDynamic::Create(Authored->Parent,this);
	TintMaterial->CopyParameterOverrides(Authored);
	SetMaterial(0,TintMaterial);
	if (Palette.IsSet())
	{
		const FAcCreaturePilotTintRegion* Regions = Palette->Regions;
		TintMaterial->SetVectorParameterValue(TEXT("TintRegions"),
			FLinearColor(Regions[0].Reach,Regions[1].Reach,Regions[2].Reach,Regions[3].Reach));
	}
	return TintMaterial;
}

void UAcCreaturePilotComponent::UpdateFace()
{
	if (!bFacesLoaded)
	{
		bFacesLoaded = true;
		FString Error;
		if (!AcLoadCreaturePilotFaces(AuthoredDirectory,Faces,Error))
		{ UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT object=0x%08X keeps its authored face: %s"),TargetObjectId,*Error); }
	}
	// The review panel swaps this component's materials for its contrast views; leave the face where it is until the
	// panel restores them.
	if (!Faces.IsSet() || bReviewRecording) { return; }
	const UAcBridgeSubsystem* Bridge = GetWorld() ? GetWorld()->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcCharacterPresentationDomain* Characters = Bridge ? Bridge->GetDomain<UAcCharacterPresentationDomain>() : nullptr;
	// Until the frame's texture overrides are known, keep whatever face is drawn.
	// A look swapping no part draws its setup's own face part, whose texture may differ (faces-2 setup_surfaces).
	const bool bOwnParts = Characters && !Characters->FindSwappedParts(TargetObjectId).ContainsByPredicate(
		[](uint32 Gfx) { return Gfx != 0; });
	const TOptional<uint32> Drawn = Characters ? Characters->FindDrawnTexture(TargetObjectId,
		bOwnParts ? Faces->SurfaceFor(TargetSetupId) : Faces->Surface) : TOptional<uint32>();
	if (!Drawn.IsSet()) { return; }
	const int32 Tile = Faces->FindTile(Drawn.GetValue());
	if (bFaceResolved && Tile == AppliedFaceTile) { return; }
	// The authored face needs no copy of the material; a tile does.
	UMaterialInstanceDynamic* Material = Tile != INDEX_NONE || TintMaterial ? FindOrCreateTintMaterial() : nullptr;
	if (Material)
	{
		Material->SetScalarParameterValue(TEXT("FaceOn"),Tile != INDEX_NONE ? 1.0f : 0.0f);
		Material->SetVectorParameterValue(TEXT("FaceRect"),
			FLinearColor(Faces->Rect.X,Faces->Rect.Y,Faces->Rect.Z,Faces->Rect.W));
		Material->SetVectorParameterValue(TEXT("FaceTiles"),
			FLinearColor(static_cast<float>(FMath::Max(Tile,0)),static_cast<float>(Faces->Tiles.Num()),0.0f,0.0f));
	}
	else if (Tile != INDEX_NONE) { return; }
	AppliedFaceTile = Tile;
	bFaceResolved = true;
	UE_LOG(LogAcCharacter,Verbose,TEXT("AC_CREATURE_PILOT object=0x%08X face 0x%08X: %s"),TargetObjectId,Drawn.GetValue(),
		Tile != INDEX_NONE ? *FString::Printf(TEXT("tile %d"),Tile) : TEXT("authored"));
}

void UAcCreaturePilotComponent::UpdateVariantTint()
{
	if (!bPaletteLoaded)
	{
		bPaletteLoaded = true;
		FString Error;
		if (!AcLoadCreaturePilotPalette(AuthoredDirectory,Palette,Error))
		{ UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT object=0x%08X keeps authored colours: %s"),TargetObjectId,*Error); }
		FAcCreaturePilotOwnedParts Owned;
		if (Palette.IsSet() && AcLoadCreaturePilotOwnedParts(AuthoredDirectory,Owned,Error))
		{
			Owned.GfxByPart.GetKeys(OwnedPartIndices);
		}
	}
	// The review panel swaps this component's materials for its contrast views; leave the tint
	// where it is until the panel restores them.
	if (!Palette.IsSet() || bReviewRecording) { return; }
	const UAcBridgeSubsystem* Bridge = GetWorld() ? GetWorld()->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcCharacterPresentationDomain* Characters = Bridge ? Bridge->GetDomain<UAcCharacterPresentationDomain>() : nullptr;
	const uint32 Revision = Characters ? Characters->GetRuntimeColorRevision(TargetObjectId) : 0;
	const bool bVariantTint = CVarCreatureVariantTint.GetValueOnGameThread() != 0;
	if (TintMaterial && Revision == AppliedColorRevision && bVariantTint == bAppliedVariantTint)
	{
		return;
	}
	AppliedColorRevision = Revision;
	bAppliedVariantTint = bVariantTint;
	// Each region follows the retail palette ranges that paint the same feature. Until the Local body
	// has a measured colour there, draw the authored one rather than guess.
	FLinearColor Tints[FAcCreaturePilotPalette::RegionCount];
	FLinearColor LiveClothColor(0.0f,0.0f,0.0f,0.0f);
	bool bChanged = !TintMaterial;
	for (int32 Region = 0; Region < FAcCreaturePilotPalette::RegionCount; ++Region)
	{
		const FAcCreaturePilotTintRegion& TintRegion = Palette->Regions[Region];
		const TOptional<FLinearColor> Live = Characters && TintRegion.Reach > 0
			? Characters->FindRuntimeColorMean(TargetObjectId,TintRegion.Ranges,OwnedPartIndices) : TOptional<FLinearColor>();
		Tints[Region] = Live.IsSet() && bVariantTint
			? AcCreatureRegionTint(Live.GetValue(),TintRegion.Reference,TintRegion.Authored,TintRegion.Curve) : FLinearColor::White;
		if (Region == 1 && Live.IsSet() && bVariantTint)
		{
			const float Peak = FMath::Max3(Live->R,Live->G,Live->B);
			if (Peak > 0.001f)
			{
				LiveClothColor = FLinearColor(Live->R / Peak,Live->G / Peak,Live->B / Peak,1.0f);
			}
		}
		bChanged |= !Tints[Region].Equals(AppliedTints[Region],0.002f);
	}
	bChanged |= !LiveClothColor.Equals(AppliedLiveClothColor,0.002f);
	const TOptional<FLinearColor> LiveEyes = Characters && bVariantTint && Palette->Eyes.Reach > 0
		? Characters->FindRuntimeColorMean(TargetObjectId,Palette->Eyes.Ranges,OwnedPartIndices) : TOptional<FLinearColor>();
	const FLinearColor EyeTint = AcCreatureEyeTint(*Palette,LiveEyes);
	bChanged |= !EyeTint.Equals(AppliedEyeTint,0.002f);
	if (!bChanged || !FindOrCreateTintMaterial()) { return; }
	static const FName TintParameters[FAcCreaturePilotPalette::RegionCount] =
		{TEXT("TintSkin"),TEXT("TintCloth"),TEXT("TintMetal"),TEXT("TintLeather")};
	for (int32 Region = 0; Region < FAcCreaturePilotPalette::RegionCount; ++Region)
	{
		TintMaterial->SetVectorParameterValue(TintParameters[Region],Tints[Region]);
		AppliedTints[Region] = Tints[Region];
	}
	TintMaterial->SetVectorParameterValue(TEXT("LiveClothColor"),LiveClothColor);
	AppliedLiveClothColor = LiveClothColor;
	TintMaterial->SetVectorParameterValue(TEXT("TintEyes"),EyeTint);
	AppliedEyeTint = EyeTint;
}

void UAcCreaturePilotComponent::HoldPose(const FString& Error)
{
	if (LastPose.IsEmpty()) { SetVisibility(false); }
	if (!bWaitingForPose)
	{ UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT holding pose; will retry: %s"),*Error); }
	bWaitingForPose = true;
}

bool UAcCreaturePilotComponent::HasPresentedSourcePose() const
{
	const USkeletalMeshComponent* Driver = Source.Get();
	if (!Driver || !Mirror.IsValid() || Mirror->FindMirroredActor(TargetObjectId) != Driver->GetOwner() ||
		LastPose.IsEmpty() || LastPose.Num() != PartBones.Num())
	{
		return false;
	}
	const TArray<FTransform>& SourcePose = Driver->GetComponentSpaceTransforms();
	for (int32 Index = 0; Index < PartBones.Num(); ++Index)
	{
		const int32 Bone = PartBones[Index];
		if (!SourcePose.IsValidIndex(Bone) || !LastPose[Index].Equals(SourcePose[Bone], 0.000001))
		{
			return false;
		}
	}
	return true;
}

bool UAcCreaturePilotComponent::ApplyPose(const TArray<FTransform>& Pose)
{
	// The falling water can still be settling after the source comes to rest.
	bool bChanged = WaterPose.IsValid() || bReviewDirty || bWaitingForPose || LastPose.Num() != Pose.Num();
	for (int32 Index = 0; !bChanged && Index < Pose.Num(); ++Index) { bChanged = !Pose[Index].Equals(LastPose[Index],0.000001); }
	if (bChanged)
	{
		const bool bProfile = AcDomainProfile::IsEnabled();
		double SolveMs = 0, RefreshMs = 0;
		TArray<FTransform> Targets, Rendered;
		FAcCreaturePilotPartMotion PartMotion;
		FString Error;
		// Fit the independent head along the current Local pelvis-to-head direction in memory.
		bool bSolved;
		{
			QUICK_SCOPE_CYCLE_COUNTER(STAT_AcCreaturePilot_Solve);
			AcDomainProfile::FScopedMs Scope(bProfile,SolveMs);
			FAcCreaturePilotFitSettings Settings = FitSettings;
			Settings.bKeepHandSpread = bLauncherInLeftHand;
			bSolved = Fit.Solve(Pose, Targets, Error,true,true,Settings,&PartMotion);
		}
		if (!bSolved)
		{
			HoldPose(Error);
			return false;
		}
		if (WaterPose)
		{
			WaterPose->Apply(Targets, GetComponentTransform(), GetWorld()->GetTimeSeconds());
			// A punch can separate the arm parts. Re-express the water pose
			// in the attached frame so each cut edge also follows its island.
			if (!PartMotion.IsEmpty() && !SeamGhosts.IsEmpty())
			{
				for (int32 Bone = 0; Bone < Targets.Num(); ++Bone)
				{
					const int32 Part = Fit.GetBoneParts()[Bone];
					PartMotion.Attached[Bone] = Targets[Bone].GetRelativeTransform(PartMotion.Motion[Part]);
				}
			}
		}
		// Seam ghosts follow their island's part, so a part retail carries away comes off whole (#4491).
		{
			QUICK_SCOPE_CYCLE_COUNTER(STAT_AcCreaturePilot_PoseRender);
			AcCreaturePilotSeams::PoseRender(Targets, PartMotion, Fit.GetBoneParts(), SeamGhosts, Rendered);
		}
		if (BoneSpaceTransforms.Num() != Rendered.Num())
		{ HoldPose(TEXT("independent pose buffer is not ready")); return false; }
		if (bWaitingForPose)
		{ UE_LOG(LogAcCharacter, Display, TEXT("AC_CREATURE_PILOT pose recovered")); }
		bWaitingForPose = false;
		USkeletalMesh& AuthoredMesh = *CastChecked<USkeletalMesh>(GetSkinnedAsset());
		const FReferenceSkeleton& Reference = AuthoredMesh.GetRefSkeleton();
		for (int32 Index = 0; Index < Rendered.Num(); ++Index)
		{
			const int32 Parent = Reference.GetParentIndex(Index);
			BoneSpaceTransforms[Index] = Parent >= 0 ? Rendered[Index].GetRelativeTransform(Rendered[Parent]) : Rendered[Index];
		}
		// A runtime mesh has no physics asset, so the engine bounds every pose with the mesh's
		// rest-pose bounds. The fitted poses follow live source motion and are not known up
		// front, so widen the (shared, grow-only) bounds by each one before it renders: a raised
		// arm, wing or tail must not be culled while on screen (#2458).
		{
			QUICK_SCOPE_CYCLE_COUNTER(STAT_AcCreaturePilot_Bounds);
			FAcRuntimeSkeletalMesh::IncludeBounds(AuthoredMesh, FAcRuntimeSkeletalMesh::MeasureComponentPose(BoundsBasis, Rendered));
		}
		{
			QUICK_SCOPE_CYCLE_COUNTER(STAT_AcCreaturePilot_Refresh);
			AcDomainProfile::FScopedMs Scope(bProfile,RefreshMs);
			MarkRefreshTransformDirty(); RefreshBoneTransforms(); LastPose = Pose; LastFitted = Targets;
			bReviewDirty = false;
		}
		if (bProfile)
		{
			UE_LOG(LogAcCharacter,Display,TEXT("[creature-prof] object=0x%08X solve=%.3f refresh=%.3f ms"),
				TargetObjectId,SolveMs,RefreshMs);
		}
	}
	return true;
}

FString UAcCreaturePilotComponent::GetPayloadName() const
{
	if (AuthoredDirectory.IsEmpty())
	{
		return FString();
	}
	FString Normalized = AuthoredDirectory;
	FPaths::NormalizeDirectoryName(Normalized);
	return FPaths::GetCleanFilename(Normalized);
}

void UAcCreaturePilotComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	UAcEffectsDomain::InvalidateNativePresentationFor(*this);
	DestroyDrool();
	DestroyFlares();
	DestroyBindings();
	ReleaseAttachments();
	RestoreSource();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

UAcCreaturePilotComponent* UAcCreaturePilotComponent::FindPresenting(const UWorld& World, uint32 ObjectId)
{
	if (ObjectId == 0) { return nullptr; }
	for (TObjectIterator<UAcCreaturePilotComponent> It; It; ++It)
	{
		if (It->TargetObjectId == ObjectId && It->IsPresentingIn(World)) { return *It; }
	}
	return nullptr;
}

void UAcCreaturePilotComponent::GetPresenting(const UWorld& World, TMap<uint32, const UAcCreaturePilotComponent*>& OutByObject)
{
	for (TObjectIterator<UAcCreaturePilotComponent> It; It; ++It)
	{
		if (It->TargetObjectId != 0 && It->IsPresentingIn(World)) { OutByObject.Add(It->TargetObjectId, *It); }
	}
}

bool UAcCreaturePilotComponent::IsPresentingIn(const UWorld& World) const
{
	return !bFailed && IsRegistered() && IsVisible() && GetWorld() == &World;
}
