#include "AcCreaturePilotSetComponent.h"
#include "AcEffectsDomain.h"
#include "AcCharacterPresentationDomain.h"
#include "AcCreatureAppearance.h"
#include "AcCreaturePilotComponent.h"
#include "AcCreaturePilotRegistration.h"
#include "AcBridgeSubsystem.h"
#include "AcBridgeLog.h"
#include "AcObjectMirror.h"
#include "AcPresentationFrameDomain.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include "Serialization/Archive.h"

UAcCreaturePilotSetComponent::UAcCreaturePilotSetComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UAcCreaturePilotSetComponent::Serialize(FArchive& Archive)
{
	if (Archive.IsPersistent())
	{
		UE_LOG(LogAcCharacter,Warning,TEXT("Refused persistent creature setup binding serialization: %s"),*GetPathName());
		Archive.SetError(); return;
	}
	Super::Serialize(Archive);
}

bool UAcCreaturePilotSetComponent::Matches(const AcObject& Object, uint32 SetupId, uint32 PlayerId, uint32 ClassId,
	const FSHAHash* CorpseAppearance, const FSHAHash* ObjectAppearance, TOptional<float> CorpseScale)
{
	if (SetupId == 0 || Object.setup_id != SetupId || Object.object_id == PlayerId || Object.cell_id == 0) { return false; }
	if (ClassId == 0 || Object.weenie_class_id == ClassId) { return true; }
	// A corpse is a new object of the generic Corpse template. Its identity is its own
	// client appearance, which may differ from the living creature's (the Olthoi castes'
	// does), so rows record a corpse's appearance. No spatial, name or dying-actor
	// heuristic associates it with the creature.
	return Object.weenie_class_id == AcCorpseWeenieClassId && CorpseAppearance && ObjectAppearance &&
		*CorpseAppearance == *ObjectAppearance && (!CorpseScale.IsSet() || Object.scale == CorpseScale.GetValue());
}

bool UAcCreaturePilotSetComponent::IsExcluded(const AcObject& Object, const TArray<FAcCreaturePilotException>& Exceptions,
	const FSHAHash* ObjectAppearance)
{
	if (Exceptions.IsEmpty()) { return false; }
	if (Object.weenie_class_id != AcCorpseWeenieClassId)
	{
		return Exceptions.ContainsByPredicate([&Object](const FAcCreaturePilotException& Exception)
		{ return Exception.ClassId == Object.weenie_class_id; });
	}
	// Wait for the corpse's identity rather than drawing the setup body and then
	// switching to the exception's.
	if (!ObjectAppearance) { return true; }
	return Exceptions.ContainsByPredicate([&Object,ObjectAppearance](const FAcCreaturePilotException& Exception)
	{
		return Exception.CorpseAppearance.IsSet() && Exception.CorpseAppearance.GetValue() == *ObjectAppearance &&
			(!Exception.CorpseScale.IsSet() || Object.scale == Exception.CorpseScale.GetValue());
	});
}

bool UAcCreaturePilotSetComponent::Initialize(uint32 SourceId, const FString& Directory, FString& OutError)
{
	UAcBridgeSubsystem* Bridge = GetWorld()->GetSubsystem<UAcBridgeSubsystem>();
	Mirror = Bridge ? Bridge->GetDomain<UAcObjectMirror>() : nullptr;
	Presentation = Bridge ? Bridge->GetDomain<UAcPresentationFrameDomain>() : nullptr;
	const auto Frame = Presentation.IsValid() ? Presentation->GetPresentationFrame() : nullptr;
	const auto* Object = Frame.IsValid() ? Frame->FindObject(SourceId) : nullptr;
	if (!Mirror.IsValid() || !Frame.IsValid() || !Frame->bCoherent || !Frame->bInWorld || !Object ||
		!Matches(Object->Object,Object->Object.setup_id,Frame->PlayerGuid))
	{ OutError = TEXT("setup mapping requires a live non-player target"); return false; }
	ASkeletalMeshActor* Host = Cast<ASkeletalMeshActor>(Mirror->FindMirroredActor(SourceId));
	if (!Host) { OutError = TEXT("setup mapping requires a skeletal target"); return false; }
	Authored = FAcCreaturePilotPayloadLoads::Load(Directory,OutError);
	if (!Authored || !AcLoadCreaturePilotOwnedParts(Directory,OwnedParts,OutError)) { return false; }
	AuthoredMesh = Authored->SkeletalMesh.Get();
	UAcCreaturePilotComponent* Pilot = CreatePilot(*Host->GetSkeletalMeshComponent(),SourceId,OutError);
	if (!Pilot) { return false; }
	TargetSetupId = Object->Object.setup_id;
	SourceEpoch = Frame->SourceEpoch;
	Instances.Add(SourceId,{Pilot});
	UE_LOG(LogAcCharacter,Display,TEXT("AC_CREATURE_PILOT setup mapping installed setup=0x%08X source=0x%08X"),TargetSetupId,SourceId);
	return true;
}

FAcCreaturePilotShared UAcCreaturePilotSetComponent::SharedLoad() const
{
	// Every pilot of this load binds its one surface, body and bounds basis rather than copying and walking them again.
	FAcCreaturePilotShared Shared;
	if (Authored)
	{
		Shared.Surface = TSharedPtr<const FAcCreaturePilotSurface>(Authored, &Authored->Surface);
		Shared.Render = TSharedPtr<const FAcRuntimeSkeletalMeshData>(Authored, &Authored->Split.Render);
		Shared.BoundsBasis = &Authored->BoundsBasis;
		Shared.Markings = Authored->Markings;
		Shared.bFar = Authored->Tier == EAcCreaturePayloadTier::Far;
	}
	return Shared;
}

UAcCreaturePilotComponent* UAcCreaturePilotSetComponent::CreatePilot(USkeletalMeshComponent& Driver, uint32 ObjectId, FString& OutError)
{
	UAcCreaturePilotComponent* Pilot = NewObject<UAcCreaturePilotComponent>(GetOwner(),NAME_None,RF_Transient);
	const FAcCreaturePilotShared Shared = SharedLoad();
	if (!Authored || !Pilot->InitializePilot(Driver,ObjectId,Authored->Bones,Authored->Grips,AuthoredMesh,OutError,Authored->Fit,
		Authored->BoneMap.GetPtrOrNull(),&Authored->Split,Shared))
	{
		Pilot->DestroyComponent();
		return nullptr;
	}
	Pilot->AuthoredDirectory = Authored->Directory;
	Pilot->SetOwner = this;
	Pilot->AddTickPrerequisiteComponent(this);
	Pilot->RegisterComponent();
	UAcEffectsDomain::InvalidateNativePresentationFor(*Pilot);
	return Pilot;
}

bool UAcCreaturePilotSetComponent::InitializeSetup(uint32 SetupId, const FString& Directory,
	const TSharedRef<FAcCreaturePilotPayloadLoads>& Loads, FString& OutError, uint32 ClassId,
	const FSHAHash* CorpseAppearance, TOptional<float> CorpseScale, const TArray<FAcCreaturePilotException>& Exceptions)
{
	UAcBridgeSubsystem* Bridge = GetWorld()->GetSubsystem<UAcBridgeSubsystem>();
	Mirror = Bridge ? Bridge->GetDomain<UAcObjectMirror>() : nullptr;
	Presentation = Bridge ? Bridge->GetDomain<UAcPresentationFrameDomain>() : nullptr;
	Characters = Bridge ? Bridge->GetDomain<UAcCharacterPresentationDomain>() : nullptr;
	if (!Mirror.IsValid() || !Presentation.IsValid() || SetupId == 0 || Directory.IsEmpty())
	{ OutError = TEXT("setup mapping requires presentation domains, a setup ID and a payload directory"); return false; }
	if (!AcLoadCreaturePilotOwnedParts(Directory,OwnedParts,OutError)) { return false; }
	PayloadDirectory = Directory;
	PayloadLoads = Loads;
	TargetSetupId = SetupId;
	TargetClassId = ClassId;
	TargetCorpseAppearance = CorpseAppearance ? TOptional<FSHAHash>(*CorpseAppearance) : TOptional<FSHAHash>();
	TargetCorpseScale = CorpseScale;
	TargetExceptions = Exceptions;
	return true;
}

bool UAcCreaturePilotSetComponent::MatchesTarget(const AcObject& Object, uint32 PlayerId) const
{
	const FSHAHash* ObjectAppearance = Characters.IsValid() ? Characters->FindCorpseAppearance(Object.object_id) : nullptr;
	return Matches(Object,TargetSetupId,PlayerId,TargetClassId,TargetCorpseAppearance.GetPtrOrNull(),ObjectAppearance,TargetCorpseScale) &&
		!IsExcluded(Object,TargetExceptions,ObjectAppearance);
}

bool UAcCreaturePilotSetComponent::AllowsWornClothing(uint32 ObjectId, const USkeletalMeshComponent* Driver) const
{
	if (!Characters.IsValid())
	{
		return true;
	}
	// A payload authored for a look that swaps in creature-only parts models them itself (parts.json).
	if (!OwnedParts.GfxByPart.IsEmpty() && OwnedParts.OwnsEverySwap(Characters->FindSwappedParts(ObjectId)))
	{
		return true;
	}
	return Characters->AllowsRemasteredCreature(ObjectId, Driver ? Driver->GetSkeletalMeshAsset() : nullptr);
}

USkeletalMesh* UAcCreaturePilotSetComponent::FindCoveredMesh(uint64 WornParts, TConstArrayView<int32> BoneParts,
	bool& bOutNothingLeft)
{
	bOutNothingLeft = false;
	if (!Authored || !AuthoredMesh)
	{
		return AuthoredMesh;
	}
	return CoveredBodies.Find(Authored->Split, *AuthoredMesh, Authored->Directory, WornParts, BoneParts, bOutNothingLeft);
}

void UAcCreaturePilotSetComponent::ClearInstances()
{
	for (auto& Entry : Instances)
	{ if (Entry.Value.Pilot.IsValid()) { Entry.Value.Pilot->DestroyComponent(); } }
	Instances.Reset();
}

bool UAcCreaturePilotSetComponent::FInstance::NeedsRebind(const USkeletalMeshComponent* Driver) const
{
	if (Pilot.IsValid()) { return Pilot->HasFailed(); }
	const USkeletalMesh* Mesh = Driver ? Driver->GetSkeletalMeshAsset() : nullptr;
	if (!Mesh) { return false; }
	// A rejected input waits for an actual change, avoiding allocation/log churn
	// for an unsupported rig. Failed active pilots get one fresh calibration first.
	return RejectedDriver.Get() != Driver || RejectedMesh.Get() != Mesh ||
		!RejectedScale.Equals(Driver->GetComponentScale(),0.001) ||
		bRejectedTransient != Mesh->HasAnyFlags(RF_Transient);
}

void UAcCreaturePilotSetComponent::FInstance::RecordRejection(USkeletalMeshComponent& Driver)
{
	RejectedDriver = &Driver;
	RejectedMesh = Driver.GetSkeletalMeshAsset();
	RejectedScale = Driver.GetComponentScale();
	bRejectedTransient = RejectedMesh.IsValid() && RejectedMesh->HasAnyFlags(RF_Transient);
}

void UAcCreaturePilotSetComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime,TickType,ThisTickFunction);
	const double Now = FPlatformTime::Seconds();
	// Before any way out of this tick, so a body waits on only while the loop below still asks for it.
	AwaitedBodies.ShowAll(Mirror.Get());
	// A payload nothing has drawn for a while goes, so creatures out of the window cost no memory (#4776).
	const auto ReleaseWhenIdle = [this,Now]()
	{
		if (Authored && PayloadLoads && Now - LastNeededSeconds > ReleaseSeconds) { ReleasePayload(); }
	};
	if (!AcCreaturePilotRemastered(GetWorld())) { ClearInstances(); ReleaseWhenIdle(); return; }
	const auto Frame = Presentation.IsValid() ? Presentation->GetPresentationFrame() : nullptr;
	if (!Frame.IsValid() || !Frame->bCoherent) { return; }
	if (!Frame->bInWorld || !(SourceEpoch == Frame->SourceEpoch))
	{ ClearInstances(); SourceEpoch = Frame->SourceEpoch; }
	if (!Frame->bInWorld || !Mirror.IsValid()) { ReleaseWhenIdle(); return; }
	for (auto It = Instances.CreateIterator(); It; ++It)
	{
		if (Frame->DyingCreatures.Contains(It.Key()) && Mirror->FindDyingCreatureActor(It.Key()) &&
			It.Value().Pilot.IsValid() && !It.Value().Pilot->HasFailed())
		{
			continue;
		}
		const auto* Object = Frame->FindObject(It.Key());
		const auto* Host = Cast<ASkeletalMeshActor>(Mirror->FindMirroredActor(It.Key()));
		const auto* Driver = Host ? Host->GetSkeletalMeshComponent() : nullptr;
		// No ObjectEpoch check: it also moves when a creature settles into or leaves static
		// placement, and the mirror then respawns the host. A live pilot follows the new host
		// (AdoptDriver) as a single-instance audition does, keeping its review state (#3188).
		// A setup change fails MatchesTarget; leaving the world drops the object from the frame.
		// A creature whose clothing has no remaster yet goes back to its Local rendition (ADR 0056 section 4).
		if (!Object || !MatchesTarget(Object->Object,Frame->PlayerGuid) || It.Value().NeedsRebind(Driver) ||
			!AllowsWornClothing(It.Key(),Driver))
		{
			if (It.Value().Pilot.IsValid()) { It.Value().Pilot->DestroyComponent(); }
			It.RemoveCurrent();
		}
	}
	// The creatures still bound above are all this registration's.
	bool bNeeded = !Instances.IsEmpty();
	for (const auto& Object : Frame->Objects)
	{
		const uint32 Id = Object.Object.object_id;
		if (Instances.Contains(Id) || !MatchesTarget(Object.Object,Frame->PlayerGuid)) { continue; }
		bNeeded = true;
		ASkeletalMeshActor* Host = Cast<ASkeletalMeshActor>(Mirror->FindMirroredActor(Id));
		if (!Host || !AllowsWornClothing(Id,Host->GetSkeletalMeshComponent())) { continue; }
		// Asked for as soon as the creature has an actor, so the payload is mostly in by the time its Local body is.
		const bool bLoaded = EnsurePayload();
		if (!Host->GetSkeletalMeshComponent()->GetSkeletalMeshAsset()) { continue; }
		// A creature already seen keeps its Local rendition while the payload loads, and any does for good when it failed.
		if (!bLoaded)
		{
			AwaitPayload(*Frame,Id,*Host->GetSkeletalMeshComponent(),Now);
			continue;
		}
		FString Error;
		UAcCreaturePilotComponent* Pilot = CreatePilot(*Host->GetSkeletalMeshComponent(),Id,Error);
		if (!Pilot)
		{
			FInstance Rejected;
			Rejected.RecordRejection(*Host->GetSkeletalMeshComponent());
			Instances.Add(Id,MoveTemp(Rejected));
			UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT setup binding rejected object=0x%08X: %s"),Id,*Error);
			continue;
		}
		Instances.Add(Id,{Pilot});
		UE_LOG(LogAcCharacter,Display,TEXT("AC_CREATURE_PILOT setup binding attached object=0x%08X template=%u as=%s"),Id,
			TargetClassId,Object.Object.weenie_class_id == AcCorpseWeenieClassId ? TEXT("corpse") : TEXT("creature"));
	}
	if (bNeeded) { LastNeededSeconds = Now; }
	else { ReleaseWhenIdle(); }
	UpdateResidency(Now);
}

void UAcCreaturePilotSetComponent::AwaitPayload(const FAcCoherentPresentationFrameV1& Frame, uint32 ObjectId,
	USkeletalMeshComponent& Driver, double NowSeconds)
{
	const FAcActorMirrorState* State = Characters.IsValid() ? Characters->GetPresentationStates().Find(ObjectId) : nullptr;
	if (bPayloadFailed || !PayloadLoads || !State)
	{
		return;
	}
	TArray<uint32> HeldItems;
	for (const FAcObjectAttachmentV1& Attachment : Frame.Attachments)
	{
		if (Attachment.ParentId == ObjectId)
		{
			HeldItems.Add(Attachment.ObjectId);
		}
	}
	AwaitedBodies.Wait(ObjectId, Driver, State->BodyPresentedFrame == GFrameCounter, HeldItems, Mirror.Get(), NowSeconds);
}

void UAcCreaturePilotSetComponent::UpdateResidency(double NowSeconds)
{
	// An audition owns its Near load for its whole life.
	if (!PayloadLoads || !Authored || !AuthoredMesh) { return; }
	const bool bNearNow = Authored->Tier == EAcCreaturePayloadTier::Near;
	// The payload ranks for the Near budget by its most prominent creature that wants it Near.
	double Prominence = -1.0;
	for (const auto& Entry : Instances)
	{
		if (Entry.Value.Pilot.IsValid() && Entry.Value.Pilot->GetNearPayloadHeldUntil() > NowSeconds)
		{
			PayloadLoads->HoldNear(PayloadDirectory, Entry.Value.Pilot->GetNearPayloadHeldUntil());
		}
		if (Entry.Value.Pilot.IsValid() && Entry.Value.Pilot->WantsNearPayload(bNearNow, NowSeconds))
		{
			Prominence = FMath::Max(Prominence, Entry.Value.Pilot->GetDetailScreenSize());
		}
	}
	if (Prominence >= 0.0) { PayloadLoads->NoteNearWanted(PayloadDirectory, NowSeconds, Prominence); }
	const EAcCreaturePayloadTier Wanted = PayloadLoads->WantedTier(PayloadDirectory);
	const bool bWantedFailed = Wanted == EAcCreaturePayloadTier::Far ? bFarFailed : bNearFailed;
	if (Wanted == Authored->Tier || bWantedFailed) { return; }
	bool bPending = false;
	FString Error;
	const TSharedPtr<const FAcCreaturePilotAuthored> Next = PayloadLoads->Request(PayloadDirectory, Wanted, bPending, Error);
	if (!Next || !Next->SkeletalMesh.IsValid())
	{
		if (!bPending)
		{
			(Wanted == EAcCreaturePayloadTier::Far ? bFarFailed : bNearFailed) = true;
			UE_LOG(LogAcCharacter, Warning, TEXT("AC_CREATURE_PILOT registration setup=0x%08X template=%u keeps its %s payload: %s"),
				TargetSetupId, TargetClassId, bNearNow ? TEXT("near") : TEXT("far"), *Error);
		}
		return;
	}
	// The set's load and covered bodies first: a pilot under worn layers cuts its body from the new mesh.
	Authored = Next;
	AuthoredMesh = Next->SkeletalMesh.Get();
	CoveredBodies.Reset();
	const FAcCreaturePilotShared Shared = SharedLoad();
	for (const auto& Entry : Instances)
	{
		if (Entry.Value.Pilot.IsValid()) { Entry.Value.Pilot->SwapPayload(*AuthoredMesh, Authored->Split, Shared); }
	}
	UE_LOG(LogAcCharacter, Display, TEXT("AC_CREATURE_PILOT registration setup=0x%08X template=%u (%s) now %s"), TargetSetupId,
		TargetClassId, *FPaths::GetCleanFilename(PayloadDirectory), Wanted == EAcCreaturePayloadTier::Far ? TEXT("far") : TEXT("near"));
}

bool UAcCreaturePilotSetComponent::EnsurePayload()
{
	if (Authored && AuthoredMesh) { return true; }
	if (bPayloadFailed || !PayloadLoads) { return false; }
	// A creature first shows its payload Far, sharpening once Near lands (ADR 0057); a tier that failed gives way to the
	// other.
	EAcCreaturePayloadTier Tier = PayloadLoads->WantedTier(PayloadDirectory);
	if (Tier == EAcCreaturePayloadTier::Far ? bFarFailed : bNearFailed)
	{
		Tier = Tier == EAcCreaturePayloadTier::Far ? EAcCreaturePayloadTier::Near : EAcCreaturePayloadTier::Far;
	}
	bool bPending = false;
	FString Error;
	const TSharedPtr<const FAcCreaturePilotAuthored> Loaded = PayloadLoads->Request(PayloadDirectory,Tier,bPending,Error);
	if (Loaded && Loaded->SkeletalMesh.IsValid())
	{
		Authored = Loaded;
		AuthoredMesh = Loaded->SkeletalMesh.Get();
		return true;
	}
	if (bPending) { return false; }
	(Tier == EAcCreaturePayloadTier::Far ? bFarFailed : bNearFailed) = true;
	if (bFarFailed && bNearFailed)
	{
		bPayloadFailed = true;
		UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT registration setup=0x%08X template=%u unavailable: %s"),
			TargetSetupId,TargetClassId,*Error);
	}
	return false;
}

void UAcCreaturePilotSetComponent::ReleasePayload()
{
	// An audition owns its load for its whole life.
	if (!PayloadLoads) { return; }
	ClearInstances();
	CoveredBodies.Reset();
	Authored.Reset();
	AuthoredMesh = nullptr;
	UE_LOG(LogAcCharacter,Display,TEXT("AC_CREATURE_PILOT payload released setup=0x%08X template=%u (%s): no creature for %.0f s"),
		TargetSetupId,TargetClassId,*FPaths::GetCleanFilename(PayloadDirectory),ReleaseSeconds);
}

void UAcCreaturePilotSetComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	AwaitedBodies.ShowAll(Mirror.Get());
	ClearInstances();
	Authored.Reset();
	AuthoredMesh = nullptr;
	CoveredBodies.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
