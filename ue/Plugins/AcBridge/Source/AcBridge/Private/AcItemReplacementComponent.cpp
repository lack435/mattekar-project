#include "AcItemReplacementComponent.h"
#include "AcDungeonAmbientChannels.h"

#include "AcAuthoredPropComponent.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCreaturePilotRegistration.h"
#include "AcEffectsDomain.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcItemReplacement.h"
#include "AcWorldStreamer.h"
#include "AcWorldTeardownHelpers.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "UObject/UObjectIterator.h"
#include "Util/AcMeshCollision.h"

// A/B review of Remastered items (development builds only): 1 follows the Characters setting, 0 presents
// every item Classic. Read each tick, so the swap is immediate.
#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<int32> CVarRemasteredItems(TEXT("ac.RemasteredItems"), 1,
	TEXT("1: Remastered items follow the Characters setting. 0: present Classic (A/B review)."));

static void AcToggleRemasteredItems()
{
	CVarRemasteredItems->Set(CVarRemasteredItems.GetValueOnGameThread() != 0 ? 0 : 1, ECVF_SetByConsole);
	UE_LOG(LogAcObjectMirror, Display, TEXT("Remastered items: %s"),
		CVarRemasteredItems.GetValueOnGameThread() != 0 ? TEXT("follow setting") : TEXT("Classic"));
}

static FAutoConsoleCommand CmdRemasteredItemsToggle(TEXT("ac.RemasteredItems.Toggle"),
	TEXT("Flip ac.RemasteredItems between Classic and the Characters setting."),
	FConsoleCommandDelegate::CreateStatic(&AcToggleRemasteredItems));

static TAutoConsoleVariable<int32> CVarRemasteredItemsTrace(TEXT("ac.RemasteredItems.Trace"), 0,
	TEXT("1: log AC_ITEM_DRAWN each time an item the player holds changes what it draws (classic, remastered or "
		"hidden), with the frame, so a swap can be checked frame by frame (#7413)."));
#endif

// How long an item hides while its Remastered mesh loads before it draws Classic instead (#7413). A first load takes
// a fraction of this; the rest covers a burst of items seen at once, which create one a frame.
static constexpr double AcItemMeshWaitSeconds = 2.0;

bool AcRemasteredItemsReviewedOff()
{
#if !UE_BUILD_SHIPPING
	return CVarRemasteredItems.GetValueOnGameThread() == 0;
#else
	return false;
#endif
}

UAcItemReplacementComponent::UAcItemReplacementComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	PrimaryComponentTick.TickInterval = 0.1f;
}

void UAcItemReplacementComponent::Attach(UStaticMeshComponent& Source, uint32 SetupId, uint32 PlacementVariant, bool bNoDraw,
	bool bHeldByPlayer, bool bMatchesSetupGeometry, uint32 WeenieClassId)
{
#if !UE_BUILD_SHIPPING
	// ac.RemasteredItems.Trace reads what each frame shows once every tick ran.
	static const FDelegateHandle TraceHook = FWorldDelegates::OnWorldPostActorTick.AddStatic(&TraceAfterTick);
#endif
	AActor* Owner = Source.GetOwner();
	if (!Owner)
	{
		return;
	}
	TInlineComponentArray<UAcItemReplacementComponent*> Existing(Owner);
	for (UAcItemReplacementComponent* Component : Existing)
	{
		if (Component->Source != &Source)
		{
			continue;
		}
		if (Component->SetupId != SetupId || !bMatchesSetupGeometry)
		{
			// An overlay only fits the Setup geometry it was authored for.
			Component->bSourceVisible &= !bNoDraw;
			Component->DestroyComponent();
			break;
		}
		Component->PlacementVariant = PlacementVariant;
		Component->bPlayerHeld |= bHeldByPlayer;
		if (Component->bNoDraw != bNoDraw)
		{
			Component->bNoDraw = bNoDraw;
			if (bNoDraw)
			{
				// Restoring hands the source back hidden, as the no-draw object it now is.
				Component->bSourceVisible = false;
				Component->Restore();
			}
		}
		// A placed prop holds the object at rest: hand the source back in this call, before the prop's tick
		// records whether it was visible (it would record the hidden source and draw nothing).
		const bool bClaimed = UAcAuthoredPropComponent::ClaimsRestingSource(Source);
		const bool bClaimEnded = Component->bClaimedByProp && !bClaimed;
		Component->bClaimedByProp = bClaimed;
		if (bClaimed)
		{
			Component->Restore();
			return;
		}
		// Re-pose in the mirror's call so an equip/drop never shows a frame in the old pose; picked up off its
		// table, or shown again after a no-draw spell (the mirror shows the source before this call), the item takes
		// over in this call too rather than at its next (throttled) tick (#7413). A mesh that failed stays Classic
		// until the tick asks again; one still loading is asked for each frame, so it shows the frame it lands.
		const bool bClassicShowing = !Component->bApplied && Source.IsVisible() && !Component->bReportedFailure;
		const bool bMeshLoading = Component->MeshPendingSinceSeconds >= 0.0;
		if ((Component->bApplied && Component->PosedVariant != PlacementVariant) ||
			((bClaimEnded || bClassicShowing || bMeshLoading) && Component->IsWanted()))
		{
			Component->Present();
		}
		return;
	}
	if (!bMatchesSetupGeometry)
	{
		return;
	}
	// A weenie variant (the snowball the salvage bag's Setup also draws) wins over the Setup's own payload; a retail
	// variant keeps the object Classic.
	TOptional<FString> Variant = AcItemReplacement::FindWeeniePayload(SetupId, WeenieClassId);
	FString Directory = Variant ? MoveTemp(*Variant) : AcItemReplacement::FindPayload(SetupId);
	if (Directory.IsEmpty())
	{
		return;
	}
	UAcItemReplacementComponent* Component = NewObject<UAcItemReplacementComponent>(Owner);
	Component->Source = &Source;
	Component->Directory = MoveTemp(Directory);
	Component->SetupId = SetupId;
	Component->PlacementVariant = PlacementVariant;
	Component->bNoDraw = bNoDraw;
	Component->bPlayerHeld = bHeldByPlayer;
	Owner->AddInstanceComponent(Component);
	Component->RegisterComponent();
	// A wielded item's actor is new on every equip: present now, not at the first tick, which comes a frame or
	// more after the mirror shows the source (#7413).
	if (Component->IsWanted())
	{
		Component->Present();
	}
}

void UAcItemReplacementComponent::AttachStatic(UStaticMeshComponent& Source, uint32 ModelId)
{
	if ((ModelId >> 24) != 0x01)
	{
		Attach(Source, ModelId, 0, false, false);
		return;
	}
	const uint32 ItemSetupId = AcItemReplacement::FindPlacedItemSetup(ModelId);
	FString Payload = ItemSetupId != 0 ? AcItemReplacement::FindPayload(ItemSetupId) : FString();
	AActor* Owner = Source.GetOwner();
	if (!Owner || Payload.IsEmpty())
	{
		return;
	}
	UAcItemReplacementComponent* Component = NewObject<UAcItemReplacementComponent>(Owner);
	Component->Source = &Source;
	Component->Directory = MoveTemp(Payload);
	Component->SetupId = ItemSetupId;
	Component->PlacedGfxObjId = ModelId;
	Owner->AddInstanceComponent(Component);
	Component->RegisterComponent();
	if (Component->IsWanted())
	{
		Component->Present();
	}
}

void UAcItemReplacementComponent::SetRecolor(const UStaticMeshComponent& Source, const FString& Payload,
	TConstArrayView<UMaterialInterface*> Materials)
{
	const AActor* Owner = Source.GetOwner();
	if (!Owner)
	{
		return;
	}
	TInlineComponentArray<UAcItemReplacementComponent*> Existing(Owner);
	for (UAcItemReplacementComponent* Component : Existing)
	{
		if (Component->Source == &Source)
		{
			if (Component->Directory != Payload)
			{
				Component->SwitchPayload(Payload);
			}
			bool bSame = Component->Recolor.Num() == Materials.Num();
			for (int32 Index = 0; bSame && Index < Materials.Num(); ++Index)
			{
				bSame = Component->Recolor[Index] == Materials[Index];
			}
			if (!bSame)
			{
				Component->Recolor.Reset();
				for (UMaterialInterface* Material : Materials)
				{
					Component->Recolor.Add(Material);
				}
				Component->ApplyRecolor();
				Component->SetComponentTickEnabled(true);
			}
			return;
		}
	}
}

void UAcItemReplacementComponent::SwitchPayload(const FString& Payload)
{
	RetainDrawnLook();
	Directory = Payload;
	MeshPendingSinceSeconds = -1.0;
	Recolor.Reset();
	VariantMaterials.Reset();
	bVariantResolved = false;
	bReportedFailure = false;
	if (Replacement)
	{
		// The old payload's materials would sit on the new mesh's slots.
		Replacement->EmptyOverrideMaterials();
	}
	if (bApplied && IsWanted())
	{
		Present();
	}
	else
	{
		Restore();
	}
}

bool UAcItemReplacementComponent::WouldSwitchPayload(const UStaticMeshComponent& Source, const FString& Payload)
{
	const AActor* Owner = Source.GetOwner();
	if (!Owner)
	{
		return false;
	}
	TInlineComponentArray<UAcItemReplacementComponent*> Existing(Owner);
	for (const UAcItemReplacementComponent* Component : Existing)
	{
		if (Component->Source == &Source)
		{
			return Component->Directory != Payload;
		}
	}
	return false;
}

FString UAcItemReplacementComponent::FindDrawnPayload(const AActor& Owner)
{
	const UAcItemReplacementComponent* Component = Owner.FindComponentByClass<UAcItemReplacementComponent>();
	return Component && Component->bApplied ? Component->Directory : FString();
}

bool UAcItemReplacementComponent::IsHiddenForLoad(const AActor& Owner)
{
	const UAcItemReplacementComponent* Component = Owner.FindComponentByClass<UAcItemReplacementComponent>();
	return Component && Component->bApplied && Component->MeshPendingSinceSeconds >= 0.0;
}

void UAcItemReplacementComponent::ApplyRecolor()
{
	bFadeUnresolved = false;
	if (!Replacement)
	{
		return;
	}
	const UStaticMesh* Mesh = Replacement->GetStaticMesh();
	if (!Mesh)
	{
		return;
	}
	// One recoloured material per slot; a set that does not cover every slot is not this mesh's. Without one, an
	// alias's tinted surfaces are its default look.
	const int32 Slots = Mesh->GetStaticMaterials().Num();
	const bool bRecolored = Recolor.Num() == Slots;
	const bool bVariant = VariantMaterials.Num() == Slots;
	// The mirror's weather pass wraps the wanted finish; the wrapper still presents it (#2785).
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcWorldStreamer* Weather = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	for (int32 Slot = 0; Slot < Slots; ++Slot)
	{
		UMaterialInterface* Override =
			bRecolored ? Recolor[Slot].Get() : bVariant ? VariantMaterials[Slot].Get() : nullptr;
		UMaterialInterface* Wanted = Override ? Override : Mesh->GetMaterial(Slot);
		UMaterialInterface* Current = Replacement->GetMaterial(Slot);
		// A fade the effects owner holds over the wanted finish (a translucent weapon's steady dissolve,
		// the camera or portal fade) still presents it; replacing it every tick fought the fade (#3462).
		UMaterialInterface* Stable = UAcEffectsDomain::ResolveStableMaterial(this, Current);
		if (Current && !Stable)
		{
			// One of the fades, its source not resolved yet: the effects owner settles it, and a later tick looks again.
			bFadeUnresolved = true;
			continue;
		}
		if (Stable != Wanted && !(Weather && Stable && Weather->GetSurfaceWeatherSource(Stable) == Wanted))
		{
			// Null clears the override, so the authored mesh material shows again.
			Replacement->SetMaterial(Slot, Override);
		}
	}
}

void UAcItemReplacementComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!IsValid(Source))
	{
		DestroyComponent();
		return;
	}
	const bool bWanted = IsWanted();
	if (bWanted)
	{
		Present();
	}
	else
	{
		Restore();
	}
	// Awake while its mesh or its tinted look still loads or a fade holds a slot, and to ask again for a mesh that failed.
	SleepWhenIdle(*this, !bWanted || (bApplied && bVariantResolved && MeshPendingSinceSeconds < 0.0 && !bFadeUnresolved));
}

uint32 UAcItemReplacementComponent::GetSleepSignature() const
{
	using namespace AcPlacedSleep;
	if (!IsValid(Source))
	{
		return 0u;
	}
	// A placed prop or town remaster that takes the static adds its component to the actor (HashSource); a prop that
	// takes or leaves a mirrored object is noted by the mirror's call (Attach).
	uint32 Hash = Combine(HashSource(*Source), GetTypeHash(Directory));
	Hash = Combine(Hash, PlacementVariant);
	Hash = Combine(Hash, PosedVariant);
	Hash = Combine(Hash, (bNoDraw ? 1u : 0u) | (bApplied ? 2u : 0u) | (bSourceVisible ? 4u : 0u) | (bVariantResolved ? 8u : 0u) |
		(MeshPendingSinceSeconds >= 0.0 ? 16u : 0u) | (bClaimedByProp ? 32u : 0u));
	if (IsValid(Replacement))
	{
		Hash = Combine(Hash, Replacement->GetVisibleFlag() ? 1u : 0u);
		Hash = Combine(Hash, Replacement->GetStaticMesh());
		for (const UMaterialInterface* Material : Replacement->OverrideMaterials)
		{
			Hash = Combine(Hash, Material);
		}
	}
	return Hash;
}

void UAcItemReplacementComponent::TraceAfterTick(UWorld* World, ELevelTick TickType, float DeltaSeconds)
{
#if !UE_BUILD_SHIPPING
	if (CVarRemasteredItemsTrace.GetValueOnGameThread() == 0)
	{
		return;
	}
	for (TObjectIterator<UAcItemReplacementComponent> It; It; ++It)
	{
		if (It->GetWorld() == World)
		{
			It->TraceDrawn();
		}
	}
#endif
}

void UAcItemReplacementComponent::TraceDrawn()
{
#if !UE_BUILD_SHIPPING
	if (!bPlayerHeld || !IsValid(Source) || !GetOwner())
	{
		return;
	}
	// What the frame shows, once every tick ran: a source without its mesh yet draws nothing.
	const bool bClassic = Source->IsVisible() && Source->GetStaticMesh() && !GetOwner()->IsHidden();
	const TCHAR* Drawn = bClassic ? TEXT("classic")
		: Replacement && Replacement->IsVisible() && !GetOwner()->IsHidden() ? TEXT("remastered") : TEXT("nothing");
	if (Drawn != TracedDrawn)
	{
		TracedDrawn = Drawn;
		UE_LOG(LogAcObjectMirror, Display, TEXT("AC_ITEM_DRAWN frame=%llu setup=0x%08X drawn=%s"),
			static_cast<unsigned long long>(GFrameCounter), SetupId, Drawn);
	}
#endif
}

bool UAcItemReplacementComponent::IsWanted() const
{
	// A resting object with a placed prop draws as that prop (the same model, ADR 0045 item replacement);
	// the item takes over once it is held.
	// No payload: a Setup with materials, drawn in one it has no payload for (#4293).
	return IsValid(Source) && !Directory.IsEmpty() && !bNoDraw && !AcRemasteredItemsReviewedOff() &&
		AcCreaturePilotRemastered(GetWorld()) &&
		Source->GetStaticMesh() != nullptr && !UAcAuthoredPropComponent::ClaimsRestingSource(*Source) &&
		!IsTakenByTownRemaster(*Source);
}

bool UAcItemReplacementComponent::IsTakenByTownRemaster(const UStaticMeshComponent& Source)
{
	// A town remaster that draws its own model for a static (ReplaceSource: Holtburg's trade props, the Gharu'ndim
	// rooms) or suppresses it out of the main pass (the Sho corners, the Gharu'ndim terrace) owns it (#4291).
	return !Source.bRenderInMainPass || UAcHoltburgPresentationComponent::ReplacesSource(Source);
}

void UAcItemReplacementComponent::Present()
{
	if (PosedVariant != PlacementVariant)
	{
		bPoseValid = PlacedGfxObjId != 0 ? AcItemReplacement::FindPlacedPose(PlacedGfxObjId, Pose)
			: AcItemReplacement::FindPoseTransform(SetupId, PlacementVariant, Pose);
		PosedVariant = PlacementVariant;
		if (Replacement)
		{
			Replacement->SetRelativeTransform(Pose);
		}
	}
	// The mesh is prepared off the game thread on first sight (#4526): the item hides until it lands rather than draw
	// Classic and pop (#7413), and draws Classic only when the load fails or outlasts the wait.
	bool bMeshPending = false;
	UStaticMesh* Mesh = bPoseValid ? AcItemReplacement::RequestMesh(*this, Directory, bMeshPending) : nullptr;
	if (bMeshPending)
	{
		const UWorld* World = GetWorld();
		const double Now = World ? World->GetRealTimeSeconds() : 0.0;
		if (MeshPendingSinceSeconds < 0.0)
		{
			MeshPendingSinceSeconds = Now;
		}
		if (Now - MeshPendingSinceSeconds < AcItemMeshWaitSeconds)
		{
			TakeSource();
			if (Replacement)
			{
				Replacement->SetVisibility(false);
			}
			return;
		}
		UE_CLOG(!bReportedFailure, LogAcObjectMirror, Log,
			TEXT("AC_ITEM_REPLACEMENT setup 0x%08X draws Classic while its mesh loads (over %.1f s)"), SetupId,
			AcItemMeshWaitSeconds);
		bReportedFailure = true;
		Restore();
		return;
	}
	MeshPendingSinceSeconds = -1.0;
	if (!Mesh)
	{
		UE_CLOG(!bReportedFailure, LogAcObjectMirror, Log,
			TEXT("AC_ITEM_REPLACEMENT setup 0x%08X variant %u stays Classic (%s)"), SetupId, PlacementVariant,
			bPoseValid ? TEXT("mesh unavailable") : TEXT("no pose"));
		bReportedFailure = true;
		Restore();
		return;
	}
	// A mesh that outlasted the wait has landed: the item presents again at once when its source shows.
	bReportedFailure = false;
	if (!Replacement)
	{
		Replacement = NewObject<UStaticMeshComponent>(GetOwner(), NAME_None, RF_Transient);
		Replacement->SetMobility(EComponentMobility::Movable);
		Replacement->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		// Opted out of the camera (#2804): an item, wielded or dropped, never stops it.
		AcUtil::OptOutOfCameraCollision(*Replacement);
		// The payload's master is the creature one, whose offsets (fur, magma) no item payload can turn on. Left
		// evaluated, they redraw a still item in the velocity pass, and its shadows, every frame. One that moves still
		// writes velocity, from its transform.
		Replacement->SetEvaluateWorldPositionOffset(false);
		Replacement->SetupAttachment(Source);
		Replacement->SetRelativeTransform(Pose);
		// At rest the item is lit as an authored prop; held, the occupant pass moves it with its holder (#4221).
		Replacement->ComponentTags.Add(AcDungeonAmbientChannels::RestingPropTag);
		AcDungeonAmbientChannels::SelectOccupant(*Replacement, AcDungeonAmbientChannels::ReceiverFor(
			GetLightingChannelMaskForStruct(Source->LightingChannels)) == AcDungeonAmbientChannels::EReceiver::Occupant);
		Replacement->RegisterComponent();
	}
	if (Replacement->GetStaticMesh() != Mesh)
	{
		Replacement->SetStaticMesh(Mesh);
	}
	if (!bVariantResolved)
	{
		// The hue map prepares off the game thread (#4408): until it lands the item draws its authored materials,
		// and asks again on the next Present.
		bool bPending = false;
		VariantMaterials.Reset();
		for (UMaterialInterface* Material : AcItemReplacement::FindVariantMaterials(*this, Directory, SetupId, &bPending))
		{
			VariantMaterials.Add(Material);
		}
		bVariantResolved = !bPending;
	}
	ApplyRecolor();
	TakeSource();
	Replacement->SetVisibility(bSourceVisible);
}

void UAcItemReplacementComponent::TakeSource()
{
	if (!bApplied)
	{
		bSourceVisible = Source->IsVisible();
		bApplied = true;
	}
	Source->SetVisibility(false);
}

void UAcItemReplacementComponent::RetainDrawnLook() const
{
	UStaticMesh* Mesh = bPlayerHeld && Replacement ? Replacement->GetStaticMesh() : nullptr;
	if (!Mesh)
	{
		return;
	}
	// The mesh holds its authored materials; a recolour's or an alias's materials (cached weakly too) are held with
	// it, and they hold their prepared textures.
	TArray<UObject*> Look{Mesh};
	for (const TObjectPtr<UMaterialInterface>& Material : Recolor)
	{
		Look.Add(Material);
	}
	for (const TObjectPtr<UMaterialInterface>& Material : VariantMaterials)
	{
		Look.Add(Material);
	}
	AcItemReplacement::RetainLook(*this, Look);
}

void UAcItemReplacementComponent::Restore()
{
	if (bApplied && IsValid(Source))
	{
		Source->SetVisibility(bSourceVisible);
	}
	if (Replacement)
	{
		Replacement->SetVisibility(false);
	}
	bApplied = false;
}

void UAcItemReplacementComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	if (!AcWorldTeardown::IsWorldTearingDown(GetWorld()))
	{
		// A wielded item's actor goes when it is put away; it comes back as a new one on the next wield.
		RetainDrawnLook();
		Restore();
		if (IsValid(Replacement))
		{
			Replacement->DestroyComponent();
		}
	}
	Replacement = nullptr;
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
