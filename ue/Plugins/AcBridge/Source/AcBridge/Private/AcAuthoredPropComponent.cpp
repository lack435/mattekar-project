#include "AcAuthoredPropComponent.h"
#include "AcAuthoredCompositeComponent.h"
#include "AcRuntimeRigidAnimation.h"
#include "AcSetupPartTable.h"
#include "AcAuthoredPropCatalog.h"
#include "AcChestFinish.h"
#include "AcShoWallScrolls.h"
#include "AcWallTorchComponent.h"
#include "AcAuthoredPropPolicy.h"
#include "AcContainedWaterComponent.h"
#include "AcDefaultAnimatedSceneryComponent.h"
#include "AcDungeonAmbientChannels.h"
#include "AcEffectsDomain.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcGroundWindow.h"
#include "AcPropFireProfiles.h"
#include "AcParticles.h"
#include "AcPartFollowerComponent.h"
#include "AcSetupLightService.h"
#include "AcWallArtAmbient.h"
#include "AcSettlementMarkerMotionComponent.h"
#include "AcOlthoiAcidBasinMotion.h"
#include "AcOlthoiAcidGeyserMotion.h"
#include "AcTownDecorationAssets.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcPrimitiveDataSlots.h"
#include "AcRestingPropSettleComponent.h"
#include "AcWorldTeardownHelpers.h"
#include "AcWorldStreamer.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Util/AcMeshGeometry.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MattekarRenditionSubsystem.h"
#include "UObject/UObjectIterator.h"
#include "Util/AcFrameMath.h"
#include "Util/AcMeshCollision.h"

static const FName EggMucusTag(TEXT("OlthoiEggMucus"));

static void ConfigureEggPart(UStaticMeshComponent& Part, const UMeshComponent& Source, const FString& Name)
{
	Part.SetCastShadow(Name == TEXT("chitin"));
	const bool bMucus = Name == TEXT("mucus");
	if (bMucus || Name == TEXT("brood"))
	{
		const FVector Absolute = Source.GetComponentLocation() + FVector(Source.GetWorld()->OriginLocation);
		const uint32 Seed = GetTypeHash(FIntVector(Absolute.GridSnap(1.)));
		Part.SetScalarParameterValueOnMaterials(TEXT("EggPhase"), (Seed & 0xffff) / 65536.f);
	}
	if (bMucus)
	{
		Part.ComponentTags.Add(EggMucusTag);
		Part.SetTranslucentSortPriority(1);
		Part.SetBoundsScale(2.4f);
	}
}

UAcAuthoredPropComponent::UAcAuthoredPropComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	PrimaryComponentTick.TickInterval = 1.f / 30.f;
}

void UAcAuthoredPropComponent::Attach(UMeshComponent& Mesh, uint32 ModelId, bool bResting, bool bNoDraw, uint32 WeenieClassId,
	const UMeshComponent* RoomShell, FName Finish, uint32 MirrorObjectId)
{
	AcShoWallScrolls::Attach(Mesh, ModelId);
	const auto Role = AcAuthoredProp::Role(ModelId);
	// A bare part or a static composite has no server object to supply its finish.
	if (Finish.IsNone())
	{
		switch (ModelId)
		{
		case 0x01002ED8:
		case 0x01002ED9: Finish = TEXT("filigree"); break;
		case 0x01003F7B:
		case 0x01003F7C: Finish = TEXT("reliquary"); break;
		default: break;
		}
	}
	// The static route is already served by the World Art catalog.
	if (Role == AcAuthoredProp::ERole::DarkCrystalSpire && !Mesh.IsA<USkeletalMeshComponent>())
	{
		return;
	}
	const uint32 SignClassId = Role == AcAuthoredProp::ERole::RoadArrowSign ? WeenieClassId : 0;
	TInlineComponentArray<UAcAuthoredPropComponent*> Existing(Mesh.GetOwner());
	for (auto* Component : Existing)
	{
		if (Component->Source != &Mesh) { continue; }
		Component->MirrorObjectId = MirrorObjectId;
		const bool bFanMovedRooms = Role == AcAuthoredProp::ERole::OlthoiCeilingFan &&
			RoomShell && RoomShell != Component->RoomShell.Get();
		if (RoomShell || Component->Identity != ModelId) { Component->RoomShell = RoomShell; }
		const bool bIdentityChanged = Component->Identity != ModelId;
		if (bIdentityChanged || Component->SignWeenieClassId != SignClassId || Component->ChestFinish != Finish || bFanMovedRooms)
		{
			Component->Restore();
			Component->ClearParts();
			Component->Identity = ModelId;
			Component->ChestFinish = Finish;
			Component->SignWeenieClassId = SignClassId;
			if (bIdentityChanged)
			{
				Component->bHasPaletteTint = false;
				Component->PaletteCosDelta = 0.f;
				Component->PaletteSinFactor = 0.f;
			}
			Component->SetComponentTickInterval((Role == AcAuthoredProp::ERole::WallLantern || Role == AcAuthoredProp::ERole::StandingLantern || Role == AcAuthoredProp::ERole::StoneBrazier || Role == AcAuthoredProp::ERole::GharundimHangingLantern || AcAuthoredProp::IsFortFixture(Role)) ? 0.f :
				(AcAuthoredProp::IsHearth(Role) ||
				AcAuthoredProp::HasForgeHeat(Role) || Role == AcAuthoredProp::ERole::FlamePillar ||
				AcFire::FindPropFire(Role).OwnLight ? 1.f / 30.f : .25f));
			Component->bLoadAttempted = false;
			Component->KeepsSourceReason = nullptr;
			Component->PresentationLoad.Reset();
		}
		const bool bStoppedResting = Component->bRestingPose && !bResting;
		if (Component->bRestingPose != bResting) { Component->SupportRetrySeconds = 5.f; }
		Component->bRestingPose = bResting;
		if (Component->bSourceNoDraw != bNoDraw)
		{
			Component->bSourceNoDraw = bNoDraw;
			Component->bSourceVisible = !bNoDraw;
			if (bNoDraw) { Component->Restore(); Component->UpdateHeat(false); Component->UpdateFlames(false); }
		}
		// Held/pending poses must restore in the mirror call, without waiting for the static-prop tick.
		if (bStoppedResting) { Component->Restore(); Component->UpdateHeat(false); Component->UpdateFlames(false); }
		return;
	}
	if (Role == AcAuthoredProp::ERole::None)
	{
		// A composite Setup with no kit of its own can still have parts that do (#4467).
		UAcAuthoredCompositeComponent::Attach(Mesh, ModelId, bResting, bNoDraw, RoomShell, Finish);
		return;
	}
	// Only DressCellProp supplies a room. A loose item or live creature can share a fixture setup.
	if (AcAuthoredProp::RequiresOlthoiCellPlacement(Role) && !RoomShell) { return; }
	auto* Component = NewObject<UAcAuthoredPropComponent>(Mesh.GetOwner());
	Component->Source = &Mesh;
	Component->Identity = ModelId;
	Component->MirrorObjectId = MirrorObjectId;
	Component->ChestFinish = Finish;
	Component->SignWeenieClassId = SignClassId;
	Component->RoomShell = RoomShell;
	// Static props only need prompt visibility/settings synchronization. Hearth
	// emission retains its smoother update rate; mesh LOD selection stays on the renderer.
	if (!AcAuthoredProp::IsHearth(Role) && !AcAuthoredProp::HasForgeHeat(Role) &&
		Role != AcAuthoredProp::ERole::WallLantern && Role != AcAuthoredProp::ERole::GharundimHangingLantern &&
		Role != AcAuthoredProp::ERole::FlamePillar)
	// Behind character select whole towns of props come and go together: they must not all tick in one frame.
	{ Component->SetComponentTickInterval(AcGroundWindow::IsScene() ? FMath::FRandRange(.2f, .3f) : .25f); }
	// A prop that casts its own firelight (the wood stove) flickers it smoothly, as a hearth does.
	if (AcFire::FindPropFire(Role).OwnLight) { Component->SetComponentTickInterval(1.f / 30.f); }
	// Sample the latest available source intensity every frame.
	if (Role == AcAuthoredProp::ERole::WallLantern || Role == AcAuthoredProp::ERole::StandingLantern || Role == AcAuthoredProp::ERole::StoneBrazier || Role == AcAuthoredProp::ERole::GharundimHangingLantern || AcAuthoredProp::IsFortFixture(Role)) { Component->SetComponentTickInterval(0.f); }
	Component->bRestingPose = bResting;
	Component->bSourceNoDraw = bNoDraw;
	Component->bSourceVisible = Mesh.IsVisible() && !bNoDraw;
	if (Role == AcAuthoredProp::ERole::OlthoiAcidBasin) { Component->SetComponentTickInterval(0.f); }
	Component->Phase = static_cast<float>(GetTypeHash(Mesh.GetPathName()) % 20000) / 100.f;
	Mesh.GetOwner()->AddInstanceComponent(Component);
	Component->RegisterComponent();
}

void UAcAuthoredPropComponent::SetPaletteTint(const UMeshComponent& Source, float CosDelta, float SinFactor)
{
	const AActor* Owner = Source.GetOwner();
	if (!Owner)
	{
		return;
	}
	TInlineComponentArray<UAcAuthoredPropComponent*> Existing(Owner);
	for (UAcAuthoredPropComponent* Component : Existing)
	{
		if (Component->Source != &Source)
		{
			continue;
		}
		if (Component->bHasPaletteTint &&
			FMath::IsNearlyEqual(Component->PaletteCosDelta, CosDelta, 1e-4f) &&
			FMath::IsNearlyEqual(Component->PaletteSinFactor, SinFactor, 1e-4f))
		{
			return;
		}
		Component->bHasPaletteTint = true;
		Component->PaletteCosDelta = CosDelta;
		Component->PaletteSinFactor = SinFactor;
		for (UStaticMeshComponent* Part : Component->Parts)
		{
			if (IsValid(Part))
			{
				Part->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::PaletteCosDelta, CosDelta);
				Part->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::PaletteSinFactor, SinFactor);
			}
		}
		return;
	}
}

UMeshComponent* UAcAuthoredPropComponent::FindFireplaceNear(const USceneComponent& Fire)
{
	// A fireplace's fire stands about 1.2 m from the fireplace's origin, in its mouth.
	constexpr double ReachCm = 200.;
	UMeshComponent* Nearest = nullptr;
	double NearestSquared = ReachCm * ReachCm;
	for (TObjectIterator<UAcAuthoredPropComponent> It; It; ++It)
	{
		if (It->GetWorld() != Fire.GetWorld() || AcAuthoredProp::Role(It->Identity) != AcAuthoredProp::ERole::Fireplace ||
			!IsValid(It->Source) || It->Source->IsA<UInstancedStaticMeshComponent>())
		{
			continue;
		}
		const double Squared = FVector::DistSquared(It->Source->GetComponentLocation(), Fire.GetComponentLocation());
		if (Squared < NearestSquared)
		{
			NearestSquared = Squared;
			Nearest = It->Source;
		}
	}
	return Nearest;
}

UMeshComponent* UAcAuthoredPropComponent::FindFireHostNear(const USceneComponent& Fire, uint32& OutIdentity,
	AcAuthoredProp::ERole OnlyRole)
{
	UMeshComponent* Nearest = nullptr;
	double NearestSquared = TNumericLimits<double>::Max();
	for (TObjectIterator<UAcAuthoredPropComponent> It; It; ++It)
	{
		const double Reach = AcAuthoredProp::FireHostReachCm(AcAuthoredProp::Role(It->Identity));
		if (Reach <= 0. || (OnlyRole != AcAuthoredProp::ERole::None && AcAuthoredProp::Role(It->Identity) != OnlyRole) ||
			It->GetWorld() != Fire.GetWorld() || !IsValid(It->Source) ||
			It->Source->IsA<UInstancedStaticMeshComponent>())
		{
			continue;
		}
		const double Squared = It->FireHostDistanceSquared(Fire.GetComponentLocation());
		if (Squared < Reach * Reach && Squared < NearestSquared)
		{
			NearestSquared = Squared;
			Nearest = It->Source;
			OutIdentity = It->Identity;
		}
	}
	return Nearest;
}

double UAcAuthoredPropComponent::FireHostDistanceSquared(const FVector& Where) const
{
	const FTransform& Frame = Source->GetComponentTransform();
	const AcAuthoredProp::ERole KitRole = AcAuthoredProp::Role(Identity);
	const AcFire::FPropFire PropFire = AcFire::FindPropFire(KitRole);
	if (!AcAuthoredProp::FireHostReachesSeats(KitRole) || !PropFire.Profile || PropFire.Seats.IsEmpty())
	{
		return FVector::DistSquared(Frame.GetLocation(), Where);
	}
	// Each bowl's fire seat as UpdatePropFire places it: the seat in the parts' frame (PartMount carries the tall twin's
	// 1.37x), the fire's base over it.
	const FTransform Mount = PartMount() * Frame;
	double Nearest = TNumericLimits<double>::Max();
	for (const FVector& Seat : PropFire.Seats)
	{
		Nearest = FMath::Min(Nearest, FVector::DistSquared(Mount.TransformPosition(Seat + PropFire.Profile->Base), Where));
	}
	return Nearest;
}

UMeshComponent* UAcAuthoredPropComponent::FindKitNear(const USceneComponent& Near, AcAuthoredProp::ERole Role, double ReachCm)
{
	for (TObjectIterator<UAcAuthoredPropComponent> It; It; ++It)
	{
		if (It->GetWorld() == Near.GetWorld() && AcAuthoredProp::Role(It->Identity) == Role && IsValid(It->Source) &&
			FVector::DistSquared2D(It->Source->GetComponentLocation(), Near.GetComponentLocation()) < ReachCm * ReachCm)
		{
			return It->Source;
		}
	}
	return nullptr;
}

void UAcAuthoredPropComponent::SetFireplaceBurning(const UMeshComponent& Fireplace, const UObject& Fire, bool bBurning)
{
	TInlineComponentArray<UAcAuthoredPropComponent*> Replacements(Fireplace.GetOwner());
	for (UAcAuthoredPropComponent* Replacement : Replacements)
	{
		if (Replacement->Source != &Fireplace) { continue; }
		if (bBurning) { Replacement->BurningGameFires.Add(&Fire); }
		else { Replacement->BurningGameFires.Remove(&Fire); }
	}
}

bool UAcAuthoredPropComponent::IsFireplaceBurning()
{
	for (auto It = BurningGameFires.CreateIterator(); It; ++It)
	{
		if (!It->IsValid()) { It.RemoveCurrent(); }
	}
	return !BurningGameFires.IsEmpty();
}

void UAcAuthoredPropComponent::SetHoldsFireLights(const UMeshComponent& Source, bool bHolds)
{
	TInlineComponentArray<UAcAuthoredPropComponent*> Replacements(Source.GetOwner());
	for (UAcAuthoredPropComponent* Replacement : Replacements)
	{
		if (Replacement->Source != &Source) { continue; }
		if (bHolds)
		{
			// Parts drawn since the last call (a rendition swap rebuilds them) lose theirs too.
			Replacement->UnshadowedParts.RemoveAll([](const TWeakObjectPtr<UStaticMeshComponent>& Part) { return !Part.IsValid(); });
			for (UStaticMeshComponent* Part : Replacement->Parts)
			{
				if (IsValid(Part) && Part->CastShadow)
				{
					Part->SetCastShadow(false);
					Replacement->UnshadowedParts.Add(Part);
				}
			}
			continue;
		}
		for (const TWeakObjectPtr<UStaticMeshComponent>& Part : Replacement->UnshadowedParts)
		{
			if (Part.IsValid()) { Part->SetCastShadow(true); }
		}
		Replacement->UnshadowedParts.Reset();
	}
}

bool UAcAuthoredPropComponent::HasVisibleReplacement(const AActor& Owner, uint32 ModelId, const FVector& Location)
{
	TInlineComponentArray<const UAcAuthoredPropComponent*> Replacements;
	Owner.GetComponents(Replacements);
	return HasVisibleReplacement(Replacements, ModelId, Location);
}

bool UAcAuthoredPropComponent::HasVisibleReplacement(TConstArrayView<const UAcAuthoredPropComponent*> Replacements,
	uint32 ModelId, const FVector& Location)
{
	for (const UAcAuthoredPropComponent* Replacement : Replacements)
	{
		if (Replacement->Identity == ModelId && Replacement->bApplied && IsValid(Replacement->Source) &&
			Replacement->Source->GetComponentLocation().Equals(Location, 0.1) &&
			!Replacement->Parts.IsEmpty() && Replacement->Parts[0]->IsVisible())
		{
			return true;
		}
	}
	return false;
}

bool UAcAuthoredPropComponent::ClaimsRestingSource(const UMeshComponent& Source)
{
	const AActor* Owner = Source.GetOwner();
	if (!Owner)
	{
		return false;
	}
	TInlineComponentArray<UAcAuthoredPropComponent*> Replacements;
	Owner->GetComponents(Replacements);
	for (const UAcAuthoredPropComponent* Replacement : Replacements)
	{
		if (Replacement->Source == &Source && Replacement->bRestingPose && !Replacement->bSourceNoDraw)
		{
			return true;
		}
	}
	return false;
}

bool UAcAuthoredPropComponent::HasSettledSupport(const AActor& Owner)
{
	TInlineComponentArray<const UAcAuthoredPropComponent*> Replacements;
	Owner.GetComponents(Replacements);
	for (const UAcAuthoredPropComponent* Replacement : Replacements)
	{
		if (Replacement->bApplied && Replacement->bSupportSettled)
		{
			return true;
		}
	}
	return false;
}

bool UAcAuthoredPropComponent::IsSupportPart(const UPrimitiveComponent& Part)
{
	const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(&Part);
	if (!Mesh || !Mesh->GetOwner())
	{
		return false;
	}
	const TInlineComponentArray<UAcAuthoredPropComponent*> Replacements(Mesh->GetOwner());
	for (const UAcAuthoredPropComponent* Replacement : Replacements)
	{
		if (AcAuthoredProp::IsSupportSurface(AcAuthoredProp::Role(Replacement->Identity)) &&
			Replacement->Parts.Contains(Mesh))
		{
			return true;
		}
	}
	return false;
}

void UAcAuthoredPropComponent::RefreshSettledSupport(AActor& Owner)
{
	TInlineComponentArray<UAcAuthoredPropComponent*> Replacements;
	Owner.GetComponents(Replacements);
	for (UAcAuthoredPropComponent* Replacement : Replacements)
	{
		if (IsValid(Replacement) && Replacement->bApplied && IsValid(Replacement->Source) && !Replacement->Parts.IsEmpty())
		{
			Replacement->SupportRetrySeconds = FMath::Max(Replacement->SupportRetrySeconds, 2.f);
			Replacement->SupportCountdown = 0.f;
			Replacement->SettleOnTable();
		}
	}
}

bool UAcAuthoredPropComponent::LiftResting(const UMeshComponent& Source, double Cm)
{
	const AActor* Owner = Source.GetOwner();
	if (!Owner || !ClaimsRestingSource(Source))
	{
		return false;
	}
	TInlineComponentArray<UAcAuthoredPropComponent*> Replacements;
	Owner->GetComponents(Replacements);
	for (UAcAuthoredPropComponent* Replacement : Replacements)
	{
		if (Replacement->Source != &Source)
		{
			continue;
		}
		for (UStaticMeshComponent* Part : Replacement->Parts)
		{
			if (Part) { Part->AddWorldOffset(FVector(0.0, 0.0, Cm - Replacement->FloorLiftCm)); }
		}
		Replacement->FloorLiftCm = Cm;
	}
	return true;
}

void UAcAuthoredPropComponent::Release(UMeshComponent& Source)
{
	const AActor* Owner = Source.GetOwner();
	if (!Owner)
	{
		return;
	}
	TInlineComponentArray<UAcAuthoredPropComponent*> Replacements;
	Owner->GetComponents(Replacements);
	for (UAcAuthoredPropComponent* Replacement : Replacements)
	{
		if (Replacement->Source == &Source)
		{
			Replacement->DestroyComponent();
		}
	}
}

// Hide native part-swap followers individually. They share the rig with the replacement's own
// parts (including the settlement marker's 17 server swaps, #3380).
// These jars are round and stand in rows at one heading: each is drawn turned its own way, so the herbs against the
// teal glass and the honey glaze's runs never repeat along a row.
static bool IsTurnedByPlace(AcAuthoredProp::ERole Role)
{
	return Role == AcAuthoredProp::ERole::TealJar || Role == AcAuthoredProp::ERole::HoneyJar;
}

static FTransform PlaceTurn(const FVector& Location, const UWorld& World)
{
	FVector Absolute = Location + FVector(World.OriginLocation);
	// Settling onto the drawn table can move the source in height before or after its parts load.
	Absolute.Z = 0.;
	const uint32 Turn = GetTypeHash(FIntVector(Absolute.GridSnap(1.))) % 360;
	return FTransform(FRotator(0., Turn, 0.));
}

static void SetPartFollowersHidden(const USceneComponent& Source, bool bHidden)
{
	for (USceneComponent* Child : Source.GetAttachChildren())
	{
		if (UAcPartFollowerComponent* Follower = Cast<UAcPartFollowerComponent>(Child))
		{
			Follower->SetHiddenInGame(bHidden);
		}
	}
}

void UAcAuthoredPropComponent::Restore()
{
	const bool bWasApplied = bApplied;
	const bool bSupportSurface = AcAuthoredProp::IsSupportSurface(AcAuthoredProp::Role(Identity));
	UpdateFlowerFrost(false);
	if (AcidMotion) { AcidMotion->Update(false, false, 0.f); }
	if (GeyserMotion) { GeyserMotion->Update(false, false, 0.f); }
	if (UStaticMeshComponent* Proxy = ReleasedSilkProxy.Get())
	{
		Proxy->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
	}
	ReleasedSilkProxy.Reset();
	if (IsValid(Source))
	{
		Source->ComponentTags.Remove(AcUtil::CameraProxyTag);
		AcUtil::RestoreSourceCamera(*Source, bSourceBlockedCamera);
	}
	if (bApplied && IsValid(Source))
	{
		Source->SetVisibility(bSourceVisible);
		Source->SetHiddenInGame(bSourceHidden, false);
		SetPartFollowersHidden(*Source, false);
	}
	for (UStaticMeshComponent* Part : Parts)
	{
		if (IsValid(Part))
		{
			const bool bWasQueryable = Part->IsVisible() && CollisionEnabledHasQuery(Part->GetCollisionEnabled());
			Part->SetVisibility(false);
			Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			if (bSupportSurface && bWasQueryable)
			{
				UAcRestingPropSettleComponent::NotifySurfaceChanged(*Part);
			}
		}
	}
	if (bWasApplied && bSupportSurface && IsValid(Source))
	{
		UAcRestingPropSettleComponent::NotifySurfaceChanged(*Source);
	}
	// The retail lantern lights from its own light point again.
	for (const TPair<TWeakObjectPtr<UPointLightComponent>, FVector>& Native : NativeLightLocations)
	{
		if (UPointLightComponent* Light = Native.Key.Get()) { Light->SetRelativeLocation(Native.Value); }
	}
	NativeLightLocations.Reset();
	UpdateStandingLantern(false, false);
	UpdateStoneBrazier(false, false);
	UpdatePropFire(false);
	// A chandelier's or fort fixture's server flames come back too (UpdateFlames, UpdateFortFixture).
	ReplaceRetailFlames(false);
	UpdateHangingLantern(false);
	UpdateLampHaze(false);
	UpdateFlamePillar(false);
	UpdateChandelierSway(false, false);
	bSupportSettled = false;
	bApplied = false;
}

void UAcAuthoredPropComponent::RefreshPlacementAmbient(const AActor& Owner)
{
	const bool bOutdoors = UAcSetupLightService::IsOutdoorPlacement(Owner);
	TInlineComponentArray<UAcAuthoredPropComponent*> Props(&Owner);
	for (UAcAuthoredPropComponent* Prop : Props)
	{
		if (!AcAuthoredProp::IsGreatStandard(AcAuthoredProp::Role(Prop->Identity))) { continue; }
		for (UStaticMeshComponent* Part : Prop->Parts)
		{
			if (IsValid(Part)) { AcWallArtAmbient::Select(*Part, Prop->Identity, bOutdoors); }
		}
	}
}

void UAcAuthoredPropComponent::ClearParts()
{
	ClearFlowerFrost();
	if (AcidMotion) { AcidMotion->DestroyComponent(); AcidMotion = nullptr; }
	if (GeyserMotion) { GeyserMotion->DestroyComponent(); GeyserMotion = nullptr; }
	UpdateStoneBrazier(false, false);
	ReplaceRetailFlames(false);
	ShowDarkLights(false, {});
	for (UAcFireComponent* Fire : Fires) { if (IsValid(Fire)) { Fire->DestroyComponent(); } }
	Fires.Reset();
	for (UPointLightComponent* Light : FireLights) { if (IsValid(Light)) { Light->DestroyComponent(); } }
	FireLights.Reset();
	if (MarkerMotion) { MarkerMotion->DestroyComponent(); MarkerMotion = nullptr; }
	for (UAcContainedWaterComponent* Water : Waters) { if (IsValid(Water)) { Water->DestroyComponent(); } }
	Waters.Reset();
	UpdateFlames(false);
	if (HearthFire)
	{
		UAcFireComponent::Retire(*HearthFire);
		HearthFire->DestroyComponent();
		HearthFire = nullptr;
	}
	if (FlameCups)
	{
		UAcFireComponent::Retire(*FlameCups);
		FlameCups->DestroyComponent();
		FlameCups = nullptr;
	}
	if (DropChain)
	{
		DropChain->DestroyComponent();
		DropChain = nullptr;
	}
	if (LampHaze) { LampHaze->DestroyComponent(); LampHaze = nullptr; }
	bChandelierSwaying = false;
	for (UPointLightComponent* Light : Lights) { if (IsValid(Light)) { Light->DestroyComponent(); } }
	const bool bSupportSurface = AcAuthoredProp::IsSupportSurface(AcAuthoredProp::Role(Identity));
	for (UStaticMeshComponent* Part : Parts)
	{
		if (IsValid(Part))
		{
			if (bSupportSurface && Part->IsVisible() && CollisionEnabledHasQuery(Part->GetCollisionEnabled()))
			{
				Part->SetVisibility(false);
				Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				UAcRestingPropSettleComponent::NotifySurfaceChanged(*Part);
			}
			UAcFireComponent::Retire(*Part);
			Part->DestroyComponent();
		}
	}
	Lights.Reset();
	if (HangingLanternService) { HangingLanternService->Reset(); }
	Parts.Reset();
	HeatMaterials.Reset();
	LastPrimitiveData.Reset();
}

bool UAcAuthoredPropComponent::PrepareAssets()
{
	if (AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::RoadArrowSign && SignWeenieClassId == 0)
	{
		return false;
	}
	if (!PresentationLoad.IsRequested())
	{
		const auto Role = AcAuthoredProp::Role(Identity);
		TArray<FSoftObjectPath> Paths;
		for (const FString& Part : AcAuthoredPropCatalog::PropParts(Identity, RoomShell.Get(), *Source))
		{
			Paths.Add(AcTownDecorationAssets::ObjectPath(ChestFinish.IsNone() ? AcAuthoredPropCatalog::PropAsset(Role, Part) :
				AcChestFinish::MeshPath(ChestFinish, Role == AcAuthoredProp::ERole::ChestLid)));
		}
		for (const TPair<FName, FString>& Slot : AcChestFinish::SlotMaterials(ChestFinish))
		{
			Paths.Add(AcTownDecorationAssets::ObjectPath(Slot.Value));
		}
		if (const FString OverridePath = AcAuthoredPropCatalog::RoleMaterialOverridePath(Role); !OverridePath.IsEmpty())
		{
			Paths.Add(AcTownDecorationAssets::ObjectPath(OverridePath));
		}
		if (Role == AcAuthoredProp::ERole::RoadArrowSign)
		{
			Paths.Add(AcTownDecorationAssets::ObjectPath(AcAuthoredPropCatalog::RoadSignMaterialPath(SignWeenieClassId)));
		}
		if (Role == AcAuthoredProp::ERole::Chandelier)
		{
			Paths.Add(AcTownDecorationAssets::ObjectPath(
				TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/M_ChandelierFlame")));
			Paths.Add(AcTownDecorationAssets::ObjectPath(AcAuthoredPropCatalog::PropAsset(Role, TEXT("link-chain"))));
			// Optional: without the fire kit the retail flames keep M_ChandelierFlame.
			Paths.Append(UAcFireComponent::AssetPaths());
		}
		if (Role == AcAuthoredProp::ERole::StandingLantern)
		{
			for (const TCHAR* Name : {TEXT("M_OutputFilter"), TEXT("M_NativeHidden")})
			{ Paths.Add(AcTownDecorationAssets::ObjectPath(FString(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/StandingLantern/")) + Name)); }
			Paths.Append(UAcFireComponent::AssetPaths());
		}
		if (Role == AcAuthoredProp::ERole::StoneBrazier)
		{
			Paths.Add(AcTownDecorationAssets::ObjectPath(
				TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/StoneBrazier/M_NativeHidden")));
			Paths.Append(UAcFireComponent::AssetPaths());
		}
		// A fort fixture's fire is optional: without it the fixture's own flame stays. So is a
		// hearth's own fire, and a prop's (AcFire::FindPropFire).
		if (AcAuthoredProp::IsFortFixture(Role) || AcAuthoredProp::IsHearth(Role) || AcFire::FindPropFire(Role).Profile)
		{
			Paths.Append(UAcFireComponent::AssetPaths());
		}
		if (AcAuthoredProp::HoldsWater(Role))
		{
			Paths.Append(UAcContainedWaterComponent::AssetPaths());
		}
		if (Role == AcAuthoredProp::ERole::OlthoiAcidGeyser)
		{
			Paths.Append(UAcOlthoiAcidGeyserMotion::AssetPaths());
		}
		if (Role == AcAuthoredProp::ERole::FloralPedestal)
		{
			AppendFlowerFrostAssets(Paths);
		}
		PresentationLoad.Request(Paths);
	}
	return PresentationLoad.IsComplete();
}

FName UAcAuthoredPropComponent::PartSocket(const UMeshComponent& Source, const FString& Part)
{
	const FName Socket(*Part);
	return Source.DoesSocketExist(Socket) ? Socket : NAME_None;
}

FTransform UAcAuthoredPropComponent::RestingMount(uint32 Identity)
{
	AcAuthoredProp::FPartFrame Frame;
	if (AcAuthoredProp::RestingPartFrameOverride(Identity, Frame))
	{
		// AC -> UE under C=(x,-y,z)*100, the quaternion conjugated by C (AcUtil::PlacementWorldTransform).
		const FQuat Rotation = FQuat(Frame.Rotation[1], -Frame.Rotation[2], Frame.Rotation[3], -Frame.Rotation[0]).GetNormalized();
		const FVector Origin(Frame.Origin[0] * AcUtil::AcToUe, -Frame.Origin[1] * AcUtil::AcToUe, Frame.Origin[2] * AcUtil::AcToUe);
		return FTransform(Rotation, Origin).Inverse();
	}
	// Any other placement of a kit's model mounts through its fitted Setup's bake (#4467): a bare part draws in its
	// GfxObj's own frame, a twin Setup in its own bake of the same part.
	const uint32 Fitted = AcAuthoredProp::FittedSetup(Identity);
	// A kit fitted to its bare part (the fireplace): a twin setup mounts it on its own part frame.
	if ((Fitted >> 24) == 0x01 && (Identity >> 24) == 0x02)
	{
		const FAcRuntimeRigidRigData* Own = AcSetupPartTable::Find(Identity);
		return Own && Own->Parts.Num() == 1 && AcAuthoredProp::OriginalPart(Own->Parts[0].GfxId) == Fitted ?
			AcSetupPartTable::PartTransform(Own->Parts[0]) : FTransform::Identity;
	}
	const FAcRuntimeRigidRigData* FittedParts = Fitted != 0 && Fitted != Identity ? AcSetupPartTable::Find(Fitted) : nullptr;
	if (!FittedParts || FittedParts->Parts.Num() != 1)
	{
		return FTransform::Identity;
	}
	const FAcRuntimeRigidPart& FittedPart = FittedParts->Parts[0];
	FTransform Placed = FTransform::Identity;
	if ((Identity >> 24) == 0x02)
	{
		const FAcRuntimeRigidRigData* Own = AcSetupPartTable::Find(Identity);
		// A twin Setup may place a copy of the fitted part under another id (#4882).
		if (!Own || Own->Parts.Num() != 1 || AcAuthoredProp::OriginalPart(Own->Parts[0].GfxId) != FittedPart.GfxId)
		{
			return FTransform::Identity;
		}
		Placed = AcSetupPartTable::PartTransform(Own->Parts[0]);
	}
	else if (AcAuthoredProp::OriginalPart(Identity) != FittedPart.GfxId)
	{
		return FTransform::Identity;
	}
	return AcSetupPartTable::PartTransform(FittedPart).Inverse() * Placed;
}

FTransform UAcAuthoredPropComponent::PartMount() const
{
	if (AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::FarmedSnowPine)
	{
		static constexpr double Widths[] = {.85, .88, .84, .89, .85, .87};
		static constexpr double Heights[] = {.99, .97, 1.02, .98, 1.01, 1.015};
		static constexpr double Yaws[] = {0., 13., -26., 19., -8., 32.};
		const uint32 Index = AcAuthoredPropCatalog::FarmedPineVariation(*Source);
		// The tall pine shares the short one's footprint. Fit the 2.75 m crowns to its 4.32 m leader about the root.
		const double Height = Heights[Index] * (Identity == 0x02000BD1 ? 1.57 : 1.0);
		return FTransform(FRotator(0., Yaws[Index], 0.), FVector::ZeroVector, FVector(Widths[Index], Widths[Index], Height));
	}
	if (AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::FloorGrating)
	{
		// The square floor panels meet on a metre grid, with a few centimetres of placement drift.
		// Leave off-grid and inclined runs in their native frame. Only the draw moves.
		const FTransform Frame = Source->GetComponentTransform();
		const FVector Absolute = Frame.GetLocation() + FVector(GetWorld()->OriginLocation);
		const auto Drift = [](double Coordinate)
		{
			const double Delta = FMath::GridSnap(Coordinate, 100.) - Coordinate;
			return FMath::Abs(Delta) <= 6. ? Delta : 0.;
		};
		if (Frame.GetRotation().GetAxisZ().Z > .999)
		{
			return FTransform(Frame.InverseTransformVector(FVector(Drift(Absolute.X), Drift(Absolute.Y), 0.)));
		}
		return FTransform::Identity;
	}
	if (AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::FortTorch)
	{
		return FTransform(FQuat::Identity, FVector(0, -18.4, -35.5), FVector(1.4));
	}
	// Retail's tall brazier 0x02000355 is the coal brazier's model 1.37x larger, standing on the same origin.
	if (AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::TallBrazier)
	{
		return FTransform(FQuat::Identity, FVector::ZeroVector, FVector(1.37));
	}
	// The bare torch sits where UAcWallTorchComponent seats the same kit on the same model.
	if (AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::BareWallTorch)
	{
		return FTransform(UAcWallTorchComponent::MountOffset());
	}
	FTransform Mount = RestingMount(Identity);
	// The potter's existing rug clears the Three Makers deck by one centimetre.
	if (Identity == 0x02000E8A &&
		(Source->GetComponentLocation() + FVector(GetWorld()->OriginLocation)).Equals(FVector(833257., -347537.25, 7294.4), 3.))
	{
		Mount.AddToTranslation(Source->GetComponentTransform().InverseTransformVector(FVector::UpVector));
	}
	// The stone dais's drawn top stands at 99 cm, under retail's 99.75, while retail sets what stands on it at
	// 1.00 m (the stacked fountains' top tiers, candelabras, ~150 kinds over 667 daises): stretched to a 100 cm top,
	// they rest on it instead of floating a centimetre or more.
	if (AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::StoneDais)
	{
		Mount = FTransform(FQuat::Identity, FVector::ZeroVector, FVector(1., 1., 100. / 99.)) * Mount;
	}
	// A server-moved jar keeps retail's heading, and LoadParts turns each instance of an instanced one.
	if (const AcAuthoredProp::ERole Role = AcAuthoredProp::Role(Identity); IsTurnedByPlace(Role) &&
		!Source->IsA<USkeletalMeshComponent>() && !Source->IsA<UInstancedStaticMeshComponent>())
	{
		Mount = PlaceTurn(Source->GetComponentLocation(), *GetWorld()) * Mount;
	}
	return Mount;
}

bool UAcAuthoredPropComponent::LoadParts()
{
	const auto Role = AcAuthoredProp::Role(Identity);
	UMaterialInterface* RoleMaterial = nullptr;
	if (const FString OverridePath = AcAuthoredPropCatalog::RoleMaterialOverridePath(Role); !OverridePath.IsEmpty())
	{
		RoleMaterial = AcTownDecorationAssets::Resolve<UMaterialInterface>(OverridePath);
		if (!RoleMaterial)
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("Missing authored prop material %s; retaining source visuals"), *OverridePath);
			return false;
		}
	}
	UMaterialInterface* SignMaterial = nullptr;
	if (Role == AcAuthoredProp::ERole::RoadArrowSign)
	{
		// A landblock-only placement has no server identity. Unknown/custom sign types
		// retain their native presentation rather than showing the wrong destination.
		if (Source->IsA<UInstancedStaticMeshComponent>() || SignWeenieClassId == 0)
		{
			KeepsSourceReason = TEXT("road sign without a destination");
			return false;
		}
		SignMaterial = AcTownDecorationAssets::Resolve<UMaterialInterface>(AcAuthoredPropCatalog::RoadSignMaterialPath(SignWeenieClassId));
		if (!SignMaterial) { return false; }
	}
	// This kit is authored in one native Part00 frame. A static scenery fallback
	// has only setup/instance origins and must retain its native presentation.
	if (Role == AcAuthoredProp::ERole::FlamePillar &&
		(Source->IsA<UInstancedStaticMeshComponent>() || !Source->DoesSocketExist(TEXT("Part00"))))
	{
		KeepsSourceReason = TEXT("placement the kit does not fit");
		return false;
	}
	if (Role == AcAuthoredProp::ERole::DarkCrystalSpire && !Source->DoesSocketExist(TEXT("Part00")))
	{
		KeepsSourceReason = TEXT("placement the kit does not fit");
		return false;
	}
	// The native program/light belongs to one env-cell actor. A shared scenery
	// instance cannot associate its program and light with each separate copy.
	if ((Role == AcAuthoredProp::ERole::OlthoiAcidBasin || Role == AcAuthoredProp::ERole::OlthoiAcidGeyser) &&
		Source->IsA<UInstancedStaticMeshComponent>())
	{
		KeepsSourceReason = TEXT("placement the kit does not fit");
		return false;
	}
	if (Role == AcAuthoredProp::ERole::OlthoiAcidGeyser && !UAcOlthoiAcidGeyserMotion::AreAssetsReady()) { return false; }
	if (Role == AcAuthoredProp::ERole::StandingLantern &&
		(!AcTownDecorationAssets::Resolve<UMaterialInterface>(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/StandingLantern/M_OutputFilter")) ||
		 !AcTownDecorationAssets::Resolve<UMaterialInterface>(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/StandingLantern/M_NativeHidden"))))
	{ return false; }
	TArray<TPair<FName, UMaterialInterface*>> ChestSlots;
	for (const TPair<FName, FString>& Slot : AcChestFinish::SlotMaterials(ChestFinish))
	{
		UMaterialInterface* Material = AcTownDecorationAssets::Resolve<UMaterialInterface>(Slot.Value);
		if (!Material) { return false; }
		ChestSlots.Emplace(Slot.Key, Material);
	}
	const auto Names = AcAuthoredPropCatalog::PropParts(Identity, RoomShell.Get(), *Source);
	// Keep the entire native loop if even one panel cannot follow its own bone.
	if (AcAuthoredProp::IsAnimatedSilk(Role))
	{
		for (const FString& Name : Names)
		{
			if (PartSocket(*Source, Name).IsNone())
			{
				KeepsSourceReason = TEXT("placement the kit does not fit");
				return false;
			}
		}
	}
	// The brazier's fire is part of its bundle: without the fire kit it stays wholly native.
	if (Role == AcAuthoredProp::ERole::StoneBrazier &&
		(!AcTownDecorationAssets::Resolve<UMaterialInterface>(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/StoneBrazier/M_NativeHidden")) ||
		 !UAcFireComponent::AreAssetsReady()))
	{
		return false;
	}
	// An empty tub reads worse than retail's: without the water kit a vessel stays wholly native.
	if (AcAuthoredProp::HoldsWater(Role) && !UAcContainedWaterComponent::AreAssetsReady())
	{
		return false;
	}
	TArray<UStaticMesh*> Meshes;
	for (const FString& Part : Names)
	{
		const FString Name = ChestFinish.IsNone() ? AcAuthoredPropCatalog::PropAsset(Role, Part) :
			AcChestFinish::MeshPath(ChestFinish, Role == AcAuthoredProp::ERole::ChestLid);
		auto* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(Name);
		if (!Mesh || Mesh->GetStaticMaterials().IsEmpty() ||
			Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Finish) { return !Finish.MaterialInterface; }))
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("Missing authored prop %s; retaining source visuals"), *Name);
			return false;
		}
		Meshes.Add(Mesh);
	}
	const FTransform Mount = PartMount();
	// An instanced source is landblock scenery (AdvanceScenery): each placement's particle program
	// is a separate component on the shared landblock actor, at that placement's transform but not
	// linked to its HISM instance. The whole-world scenery export carries a single
	// authored-prop role, FlamePillar (refused above); fixtures that move lights or restyle
	// particles by owner (chandelier, standing lantern, stone brazier) are EnvCell statics, one
	// actor each. Re-scan landblock_scenery.bin before building per-instance fixture handling
	// (#3563, #3606 were closed as unreachable).
	const auto* Instances = Cast<UInstancedStaticMeshComponent>(Source);
	// Skeletal NPCs for single-part props pose bone Part00 directly (e.g. 0x030008E9 rotates creepy-statue 25985
	// and font-guardian 29730 180 deg about Z; 0x03000921 seats archery-target 24140 at origin rather than its
	// 72.7 cm default placement offset). Attach to Part00 and undo the fitted Setup's Part00 bind transform so
	// skeletal copies follow the live animation while static placements keep the baked Setup frame.
	const bool bPart00Rig = (Role == AcAuthoredProp::ERole::GauntletArena ||
		Role == AcAuthoredProp::ERole::CreepyStatue || Role == AcAuthoredProp::ERole::FontGuardian ||
		Role == AcAuthoredProp::ERole::ArcheryTarget || Role == AcAuthoredProp::ERole::DirectivesCache) &&
		Source->IsA<USkeletalMeshComponent>();
	const FName Part00Socket(TEXT("Part00"));
	const bool bAttachPart00 = bPart00Rig && Source->DoesSocketExist(Part00Socket);
	FTransform PartRelativeMount = Mount;
	if (bAttachPart00 && Role != AcAuthoredProp::ERole::GauntletArena)
	{
		const uint32 Fitted = AcAuthoredProp::FittedSetup(Identity);
		if (const FAcRuntimeRigidRigData* FittedParts = Fitted != 0 ? AcSetupPartTable::Find(Fitted) : nullptr;
			FittedParts && FittedParts->Parts.Num() == 1)
		{
			PartRelativeMount = AcSetupPartTable::PartTransform(FittedParts->Parts[0]).Inverse();
		}
	}
	TArray<UStaticMeshComponent*> Weathered;
	for (int32 Index = 0; Index < Meshes.Num(); ++Index)
	{
		UStaticMeshComponent* Part = Instances
			? NewObject<UInstancedStaticMeshComponent>(GetOwner())
			: NewObject<UStaticMeshComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(Part);
		Part->SetupAttachment(Source, bAttachPart00 ? Part00Socket : PartSocket(*Source, Names[Index]));
		Part->SetMobility(EComponentMobility::Movable);
		Part->SetStaticMesh(Meshes[Index]);
		for (const TPair<FName, UMaterialInterface*>& Slot : ChestSlots)
		{
			Part->SetMaterialByName(Slot.Key, Slot.Value);
		}
		if (AcChestFinish::HasStainedSlots(ChestFinish))
		{
			Part->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::ChestLid, Role == AcAuthoredProp::ERole::ChestLid ? 1.f : 0.f);
		}
		if (bHasPaletteTint)
		{
			Part->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::PaletteCosDelta, PaletteCosDelta);
			Part->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::PaletteSinFactor, PaletteSinFactor);
		}
		if (FrameFinish) { Part->SetMaterial(0, FrameFinish); }
		if (RoleMaterial) { Part->SetMaterial(0, RoleMaterial); }
		if (SignMaterial) { Part->SetMaterial(0, SignMaterial); }
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetCollisionResponseToAllChannels(ECR_Ignore);
		if (AcAuthoredProp::IsSupportSurface(Role))
		{
			AcUtil::PrepareCameraBody(*Part);
		}
		if (!Instances)
		{
			Part->SetRelativeTransform(AcAuthoredPropCatalog::OrientPart(Role, Names[Index], PartRelativeMount));
			Part->AddWorldOffset(FVector(0.0, 0.0, FloorLiftCm));
		}
		if (AcAuthoredProp::IsFortFixture(Role))
		{
			Part->ComponentTags.Add(TEXT("MattekarLampGlow"));
			Part->SetCastShadow(Role == AcAuthoredProp::ERole::FortBrazier && Names[Index] == TEXT("iron"));
			if (Names[Index] != TEXT("flame")) { Part->SetCollisionResponseToChannel(ECC_Camera, ECR_Block); }
		}
		if (Role == AcAuthoredProp::ERole::StandingLantern)
		{
			Part->SetCastShadow(Names[Index] == TEXT("iron"));
			Part->ComponentTags.Add(TEXT("MattekarLampGlow"));
		}
		if (Role == AcAuthoredProp::ERole::StoneBrazier)
		{
			Part->SetCastShadow(Names[Index] == TEXT("stone") || Names[Index] == TEXT("fuel"));
		}
		if (Role == AcAuthoredProp::ERole::OlthoiAcidBasin)
		{
			Part->SetCastShadow(Index < 2 || Index >= 5);
			if (Names[Index] == TEXT("roots"))
			{
				Part->SetAffectDistanceFieldLighting(false);
				Part->SetAffectDynamicIndirectLighting(false);
			}
		}
		if (Role == AcAuthoredProp::ERole::OlthoiAcidGeyser)
		{
			Part->SetCastShadow(Names[Index] != TEXT("liquid"));
		}
		if (AcAuthoredProp::IsFittedFlowstone(Role))
		{
			Part->SetCastShadow(Names[Index].EndsWith(TEXT("_calcite")));
		}
		if (Role == AcAuthoredProp::ERole::OlthoiHiveEgg)
		{
			ConfigureEggPart(*Part, *Source, Names[Index]);
		}
		// The dripstone's glow sits deep in a bore beside the native light: no shadow and no
		// distance field, or the light it stands in front of would be cut off by it.
		// Glowing coals light themselves and sit inside their baskets: no shadow of their own. A part borrowing another's
		// finish carries a '__' suffix (the square coal pit's 'coal_pedestal_embers__pit'): its stem decides, as the
		// importer's material lookup does.
		FString Stem = Names[Index];
		Names[Index].Split(TEXT("__"), &Stem, nullptr);
		if (Stem.EndsWith(TEXT("_embers")))
		{
			Part->SetCastShadow(false);
		}
		// The coal brazier's light burns among its bowls (AcFire::CoalBrazierLightCm): its own iron must not
		// shadow the hall beneath it (#3668).
		if (Role == AcAuthoredProp::ERole::CoalBrazier || Role == AcAuthoredProp::ERole::TallBrazier ||
			AcAuthoredProp::IsGlowingMushroom(Identity))
		{
			Part->SetCastShadow(false);
		}
		if (AcAuthoredProp::IsOlthoiRoomFixture(Role) && Names[Index].EndsWith(TEXT("_glow")))
		{
			Part->SetCastShadow(false);
			Part->SetAffectDistanceFieldLighting(false);
		}
		// The hidden native prop is the camera body (CameraProxyTag); its replacement opts out.
		if (Part->GetCollisionResponseToChannel(ECC_Camera) != ECR_Block) { AcUtil::OptOutOfCameraCollision(*Part); }
		Part->SetGenerateOverlapEvents(false);
		Part->SetCanEverAffectNavigation(false);
		Part->SetVisibility(false);
		// The retained fixture light sits inside this housing. Its cage must not
		// shadow the lamp itself; surrounding geometry still receives source shadows.
		if (Role == AcAuthoredProp::ERole::WallLantern || Role == AcAuthoredProp::ERole::GharundimHangingLantern ||
			Role == AcAuthoredProp::ERole::GharundimLamp || Role == AcAuthoredProp::ERole::ShoLantern ||
			Role == AcAuthoredProp::ERole::ShoLanternVariant || Role == AcAuthoredProp::ERole::BareCupSconce)
		{
			Part->SetCastShadow(false);
			Part->ComponentTags.Add(TEXT("MattekarLampGlow"));
		}
		if (AcAuthoredProp::IsThinLightHousing(Role))
		{
			// Both flags: a distance field with no cards would turn every Lumen hit on it into a gap.
			Part->SetAffectDistanceFieldLighting(false);
			Part->SetAffectDynamicIndirectLighting(false);
		}
		Part->ComponentTags.Add(TEXT("MattekarAuthoredProp"));
		if (FrameFinish || Role == AcAuthoredProp::ERole::FloorGrating)
		{
			AcDungeonAmbientChannels::SelectArchitecture(*Part);
		}
		else if (Role == AcAuthoredProp::ERole::BracedTimberStairs)
		{
			// These steps carry the walking surface through rooms lit by the native shell ambient.
			const FLightingChannels Channels = Source->LightingChannels;
			Part->SetLightingChannels(Channels.bChannel0, Channels.bChannel1, Channels.bChannel2);
		}
		else if (AcAuthoredProp::IsGreatStandard(Role))
		{
			AcWallArtAmbient::Select(*Part, Identity, UAcSetupLightService::IsOutdoorPlacement(*GetOwner()));
		}
		else
		{
			AcDungeonAmbientChannels::SelectProp(*Part);
		}
		Part->RegisterComponent();
		if (Instances)
		{
			auto* Replacement = CastChecked<UInstancedStaticMeshComponent>(Part);
			for (int32 I = 0; I < Instances->GetInstanceCount(); ++I)
			{
				FTransform Transform;
				Instances->GetInstanceTransform(I, Transform, false);
				const FTransform InstanceMount = IsTurnedByPlace(Role)
					? PlaceTurn(Source->GetComponentTransform().TransformPosition(Transform.GetLocation()), *GetWorld()) * Mount
					: Mount;
				Replacement->AddInstance(AcAuthoredPropCatalog::OrientPart(Role, Names[Index], InstanceMount) * Transform);
			}
		}
		if (((AcAuthoredProp::IsHearth(Role) || Role == AcAuthoredProp::ERole::FortBrazier) &&
			(Names[Index] == TEXT("char") || Names[Index] == TEXT("ember"))) ||
			(AcAuthoredProp::HasForgeHeat(Role) &&
			(Names[Index] == TEXT("coal") || Names[Index] == TEXT("liquid"))))
		{
			HeatMaterials.Add(Part->CreateAndSetMaterialInstanceDynamic(0));
		}
		else if ((Role == AcAuthoredProp::ERole::StandingLantern && Names[Index] == TEXT("glass")) ||
			(Role == AcAuthoredProp::ERole::StoneBrazier && Names[Index] != TEXT("stone")))
		{ HeatMaterials.Add(Part->CreateAndSetMaterialInstanceDynamic(0)); }
		else if (Role == AcAuthoredProp::ERole::GharundimSmithFurnace)
		{
			const int32 CoalSlot = Part->GetMaterialIndex(TEXT("GH_furnace_coal"));
			if (CoalSlot != INDEX_NONE) { HeatMaterials.Add(Part->CreateAndSetMaterialInstanceDynamic(CoalSlot)); }
		}
		else if (Role == AcAuthoredProp::ERole::ShoForge || Role == AcAuthoredProp::ERole::ShoLantern ||
			Role == AcAuthoredProp::ERole::ShoLanternVariant)
		{
			// Per-primitive heat/light gates survive weather and quality wrappers
			// without allocating a glazing/coal material per fixture.
			Weathered.Add(Part);
		}
		else { Weathered.Add(Part); }
		Parts.Add(Part);
	}
	if (Role == AcAuthoredProp::ERole::OlthoiAcidBasin)
	{
		AcidMotion = NewObject<UAcOlthoiAcidBasinMotion>(GetOwner());
		GetOwner()->AddInstanceComponent(AcidMotion);
		if (!AcidMotion->Initialize(*Source, Parts)) { ClearParts(); return false; }
		AcidMotion->RegisterComponent();
		SetComponentTickInterval(0.f);
	}
	if (Role == AcAuthoredProp::ERole::OlthoiAcidGeyser)
	{
		GeyserMotion = NewObject<UAcOlthoiAcidGeyserMotion>(GetOwner());
		GetOwner()->AddInstanceComponent(GeyserMotion);
		if (!GeyserMotion->Initialize(*Source, *Parts.Last())) { ClearParts(); return false; }
		GeyserMotion->RegisterComponent();
		SetComponentTickInterval(0.f);
	}
	// The kit's fire burns in place of a fort fixture's flame while UpdateFortFixture shows it
	// (the native light lit and Effects Remastered). The torch is the shared wall torch kit at
	// the fort's scale.
	if (AcAuthoredProp::IsFortFixture(Role) && Parts.Num() == 4)
	{
		UAcFireComponent::ReplaceFlame(*Parts[3],
			Role == AcAuthoredProp::ERole::FortTorch ? AcFire::WallTorch() : AcFire::FortBrazier());
	}
	// The standing lantern's fire burns in place of its flame mesh while UpdateStandingLantern
	// shows it (the native light lit and Effects on).
	if (Role == AcAuthoredProp::ERole::StandingLantern && Parts.Num() == 3)
	{
		UAcFireComponent::ReplaceFlame(*Parts[2], AcFire::StandingLantern());
	}
	if (AcAuthoredProp::IsHearth(Role) && !Instances && UAcFireComponent::AreAssetsReady())
	{
		HearthFire = NewObject<UStaticMeshComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(HearthFire);
		HearthFire->SetupAttachment(Source);
		// In the kit's frame, as its parts stand: a twin setup's part frame (the fireplace 0x02000BC8, RestingMount).
		HearthFire->SetRelativeTransform(PartMount());
		HearthFire->SetMobility(EComponentMobility::Movable);
		HearthFire->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		HearthFire->SetCanEverAffectNavigation(false);
		AcUtil::OptOutOfCameraCollision(*HearthFire);
		HearthFire->SetVisibility(false);
		HearthFire->RegisterComponent();
		UAcFireComponent::ReplaceFlame(*HearthFire, Role == AcAuthoredProp::ERole::SwampFireplace ? AcFire::SwampHearth() :
			AcAuthoredProp::BurnsOwnHearthFire(Identity) ? AcFire::Fireplace() : AcFire::FireplaceSmoulder());
	}
	// A placed chandelier's own program drives its cups. An instanced one would keep the retail
	// flame (its program is not linked to its HISM instance), but retail places none.
	const int32 Fuel = Names.IndexOfByKey(TEXT("fuel"));
	if (Role == AcAuthoredProp::ERole::Chandelier && !Instances && Parts.IsValidIndex(Fuel) && UAcFireComponent::AreAssetsReady())
	{
		AddChandelierFlames(*Parts[Fuel]);
	}
	if (Role == AcAuthoredProp::ERole::Chandelier && !Instances) { PlaceChandelierChain(); }
	AddContainedWater();
	if (Role == AcAuthoredProp::ERole::FloralPedestal)
	{
		AddFlowerFrost();
	}
	// The hung kettle and the chandelier sway every frame (UpdateHangingKettle, UpdateChandelierSway): at the
	// fixtures' 30 Hz they stepped.
	if (Role == AcAuthoredProp::ERole::CookingTripod || (Role == AcAuthoredProp::ERole::Chandelier && !Instances))
	{
		SetComponentTickInterval(0.f);
	}
	// Gate-carrying finishes take a placed source's weather wrapper, which carries its landblock
	// coverage (#2770): an outdoor placement gets wet, an env cell's stays dry. A mirrored object's
	// own weather pass wraps the new parts instead. Heat-driven parts keep their animated material.
	UAcWorldStreamer::BindPlacedPartsWeather(*Source, Weathered, TEXT("AuthoredPropExterior"));
	if (Role == AcAuthoredProp::ERole::AlchemyForge && !Parts.IsEmpty())
	{
		UAcWorldStreamer::RegisterWinterFixture(*Parts[0]);
	}
	UE_LOG(LogAcWorldStream, Verbose, TEXT("Authored prop 0x%08X bound to %s (%d parts; source collision retained)"),
		Identity, *Source->GetPathName(), Parts.Num());
	return true;
}

void UAcAuthoredPropComponent::UpdateHeat(bool bEnabled)
{
	if (AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::GharundimSmithFurnace ||
		AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::ShoForge)
	{
		UpdateSmithHeat(bEnabled);
		return;
	}
	const bool bForge = AcAuthoredProp::HasForgeHeat(AcAuthoredProp::Role(Identity));
	const bool bSalvaging = AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::SalvagingForge;
	const bool bAlchemy = AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::AlchemyForge;
	const bool bSwamp = AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::SwampFireplace;
	if (!bForge && !AcAuthoredProp::IsHearth(AcAuthoredProp::Role(Identity))) { return; }
	for (UMaterialInstanceDynamic* Material : HeatMaterials)
	{
		if (Material) { Material->SetScalarParameterValue(TEXT("HeatEnabled"), bEnabled ? (bSwamp ? .20f : 1.f) : 0.f); }
	}
	const auto* Controller = GetWorld()->GetFirstPlayerController();
	const auto* Camera = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
	bEnabled &= Camera != nullptr && !GetOwner()->IsHidden();
	TArray<FTransform, TInlineAllocator<8>> Nearby;
	if (bEnabled)
	{
		const auto* Instances = Cast<UInstancedStaticMeshComponent>(Source);
		const int32 Count = Instances ? Instances->GetInstanceCount() : 1;
		for (int32 I = 0; I < Count && Nearby.Num() < 8; ++I)
		{
			FTransform Transform = Source->GetComponentTransform();
			if (Instances) { Instances->GetInstanceTransform(I, Transform, true); }
			if (FVector::DistSquared(Camera->GetCameraLocation(), Transform.GetLocation()) < 2500 * 2500)
			{ Nearby.Add(Transform); }
		}
	}
	// A hearth's own fire burns where its lights do, only near the camera: the swamp hearth's
	// while the game lights its own fire (whose drawing it replaces), a fireplace's smoulder
	// while the game lights none in it.
	// A fireplace burning its own program (0x02000BC8) burns its full fire while that program is lit, as the swamp hearth.
	const bool bOwnProgram = bSwamp || AcAuthoredProp::BurnsOwnHearthFire(Identity);
	bool bOwnFireLit = false;
	if (bOwnProgram)
	{
		TInlineComponentArray<UAcParticleComponent*> Emitters(GetOwner());
		for (const UAcParticleComponent* Emitter : Emitters)
		{
			bOwnFireLit |= Emitter->IsAttachedTo(Source) && Emitter->IsLit();
		}
	}
	if (HearthFire)
	{
		const bool bShown = !Nearby.IsEmpty() && (bOwnProgram ? bOwnFireLit : !IsFireplaceBurning());
		HearthFire->SetVisibility(bShown);
		if (AcAuthoredProp::BurnsOwnHearthFire(Identity)) { ReplaceRetailFlames(bShown); }
	}
	// The twin has no light of its own: the hearth's pair lights it only while its fire burns (#4589), the kit's fire
	// drawn or not.
	if (AcAuthoredProp::BurnsOwnHearthFire(Identity) && !bOwnFireLit) { Nearby.Reset(); }
	// The lights stand in the kit's frame, as its parts and fire do: a twin's part frame (RestingMount).
	const FTransform Mount = PartMount();
	while (Lights.Num() > Nearby.Num() * 2)
	{
		Lights.Last()->DestroyComponent();
		Lights.Pop();
	}
	for (int32 I = 0; I < Nearby.Num() * 2; ++I)
	{
		const bool bSpill = (I % 2) != 0;
		if (!Lights.IsValidIndex(I))
		{
			auto* Light = NewObject<UPointLightComponent>(GetOwner());
			GetOwner()->AddInstanceComponent(Light);
			Light->SetupAttachment(Source);
			Light->SetMobility(EComponentMobility::Movable);
			Light->SetLightColor(bSwamp ? FLinearColor(1.f, .12f, .008f) : bAlchemy ? FLinearColor(.12f, 1.f, .28f) :
				bForge ? FLinearColor(1.f, .22f, .045f) : FLinearColor(1.f, .24f, .055f));
			Light->SetIntensityUnits(ELightUnits::Lumens);
			Light->SetAttenuationRadius(bSwamp ? (bSpill ? 480.f : 290.f) : bForge ? (bSpill ? 300.f : 190.f) : (bSpill ? 900.f : 400.f));
			Light->SetSourceRadius(bForge ? (bSpill ? 30.f : 18.f) : (bSpill ? 85.f : 24.f));
			Light->SetCastShadows(true);
			Light->bAffectTranslucentLighting = false;
			Light->ComponentTags.Add(bForge ? TEXT("MattekarForgeLight") : TEXT("MattekarHearthLight"));
			Light->RegisterComponent();
			Lights.Add(Light);
		}
		const double Time = GetWorld()->GetTimeSeconds() + Phase + I / 2 * 17.3;
		const double Flicker = AcAuthoredProp::Flicker(Time);
		const double Shimmer = 1 + .035 * FMath::Sin(Time * 1.7) + .025 * FMath::Sin(Time * 2.8);
		// An open salvaging crucible throws more heat over its lip than the enclosed oven.
		Lights[I]->SetIntensity(static_cast<float>(bSwamp ? (bSpill ? 1700 : 1300) * Flicker : bAlchemy ? (bSpill ? 400 : 240) * Shimmer :
			bSalvaging ? (bSpill ? 900 : 480) * Shimmer :
			bForge ? (bSpill ? 360 : 160) * Shimmer :
			(bSpill ? 2200 * (.5 + .5 * Flicker) : 1600 * Flicker)));
		const FVector Local = bSwamp ? (bSpill ? FVector(1, 12, -88) : FVector(1, -35, -103)) :
			(bSalvaging || bAlchemy) ? (bSpill ? FVector(0, -63, 190) : FVector(0, 0, 177)) :
			bForge ? (bSpill ? FVector(0, -158, 135) : FVector(0, -115, 143)) :
			(bSpill ? FVector(-130, 0, -65) : FVector(-43, 0, -98));
		Lights[I]->SetWorldLocation(Nearby[I / 2].TransformPosition(Mount.TransformPosition(Local)));
	}
}

void UAcAuthoredPropComponent::TickComponent(float Dt, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Dt, Type, Tick);
	if (!IsValid(Source)) { ClearParts(); DestroyComponent(); return; }
	if (FollowLampAlone()) { return; }
	const auto* Game = GetWorld()->GetGameInstance();
	const auto* Rendition = Game ? Game->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
	bool bArt = false;
	bool bEffects = false;
	if (Rendition)
	{
		for (const auto& Family : Rendition->GetStatusSnapshotRef().Families)
		{
			const bool bRemastered = Family.Effective == EMattekarRenditionChoiceV1::Remastered;
			if (Family.Family == EMattekarRenditionFamily::WorldArt) { bArt = bRemastered; }
			// Built-in fixture effects follow the user's request, like AcHoltburgFixtureComponent;
			// the catalog's aggregate effective Effects value can be Classic without a provider.
			if (Family.Family == EMattekarRenditionFamily::Effects)
			{ bEffects = Family.Requested == EMattekarRenditionChoiceV1::Remastered; }
		}
	}
	bArtInEffect = bArt;
	Present(Dt, bArt, bEffects);
	Settle();
}

void UAcAuthoredPropComponent::Present(float DeltaSeconds, bool bArt, bool bEffects)
{
	const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Source);
	const USkeletalMeshComponent* Skeletal = Cast<USkeletalMeshComponent>(Source);
	const bool bHasMesh = (Static && Static->GetStaticMesh()) || (Skeletal && Skeletal->GetSkeletalMeshAsset());
	bArt &= bRestingPose && !bSourceNoDraw && bHasMesh && AcAuthoredProp::Role(Identity) != AcAuthoredProp::ERole::None &&
		IsRoomAllowed();
	if (bArt && (RoomShell.IsValid() || FrameFinish)) { RefreshFrameFinish(); }
	if (bArt && !bLoadAttempted && PrepareAssets())
	{
		bLoadAttempted = true;
		// The housing rule ran when the light was attached, before this lamp's lantern existed.
		if (LoadParts() && AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::ViamontianStreetLamp)
		{
			if (UAcEffectsDomain* Effects = UAcEffectsDomain::Find(*this)) { Effects->RefreshFixtureHousing(*GetOwner()); }
		}
	}
	bArt &= !Parts.IsEmpty();
	if (!bArt) { Restore(); UpdateHeat(false); UpdateFlames(false); return; }
	if (Identity == 0x02000BA5 && !MarkerMotion && Parts.Num() == 2)
	{
		MarkerMotion = UAcSettlementMarkerMotionComponent::Attach(*Source, *Parts[1],
			AcUtil::Lod0GeometryBox(*Parts[1]->GetStaticMesh()).Min.Z);
	}
	const AcAuthoredProp::ERole CurrentRole = AcAuthoredProp::Role(Identity);
	const bool bSupportSurface = AcAuthoredProp::IsSupportSurface(CurrentRole);
	const bool bWasApplied = bApplied;
	if (!bApplied)
	{
		bSourceVisible = Source->IsVisible();
		bSourceHidden = Source->bHiddenInGame;
		SupportRetrySeconds = 5.f;
	}
	Source->SetVisibility(false);
	// Skeletal composition refreshes Visibility every frame. Hide only its shell,
	// leaving the retained smoke primitives and attached replacement independent.
	// Composition can rebuild followers on any frame, so hide them every tick.
	if (Skeletal) { Source->SetHiddenInGame(true, false); SetPartFollowersHidden(*Source, true); }
	const bool bAnimatedSilk = AcAuthoredProp::IsAnimatedSilk(CurrentRole);
	if (bAnimatedSilk && Source->IsA<UAcDefaultAnimatedSceneryComponent>())
	{
		// PresentOver keeps the hidden static placement as the rig's camera proxy. A
		// standalone rig has none. Restore only a proxy whose response we changed.
		UStaticMeshComponent* Proxy = Cast<UStaticMeshComponent>(Source->GetAttachParent());
		if (Proxy && Proxy->ComponentHasTag(AcUtil::CameraProxyTag) &&
			!Proxy->ComponentHasTag(AcUtil::ArtPreviewCameraBodyTag) &&
			Proxy->GetCollisionResponseToChannel(ECC_Camera) == ECR_Block)
		{
			ReleasedSilkProxy = Proxy;
			Proxy->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
		}
	}
	if (bSupportSurface || bAnimatedSilk)
	{
		// Supporting furniture answers through the drawn tabletop or shelf (#8444).
		// Silk panels have no camera body, including their hidden skeletal source.
		Source->ComponentTags.Remove(AcUtil::CameraProxyTag);
		AcUtil::ReleaseSourceCamera(*Source, bSourceBlockedCamera);
	}
	else if (bSourceVisible && !bSourceHidden && !GetOwner()->IsHidden())
	{
		// Camera and audio occlusion still query the hidden original geometry.
		Source->ComponentTags.AddUnique(AcUtil::CameraProxyTag);
	}
	else { Source->ComponentTags.Remove(AcUtil::CameraProxyTag); }
	const TArray<float>& PrimitiveData = Source->GetCustomPrimitiveData().Data;
	const bool bDataChanged = PrimitiveData != LastPrimitiveData;
	const bool bFortFixture = AcAuthoredProp::IsFortFixture(CurrentRole);
	const bool bStoneBrazier = CurrentRole == AcAuthoredProp::ERole::StoneBrazier;
	const bool bAcidBasin = CurrentRole == AcAuthoredProp::ERole::OlthoiAcidBasin;
	for (int32 PartIndex = 0; PartIndex < Parts.Num(); ++PartIndex)
	{
		UStaticMeshComponent* Part = Parts[PartIndex];
		const bool bWasQueryable = Part->IsVisible() && CollisionEnabledHasQuery(Part->GetCollisionEnabled());
		// The light/Effects gate below owns fort flame visibility. Do not briefly
		// enable an unlit flame and rebuild its render state twice every tick.
		if ((!bFortFixture || !Parts.IsValidIndex(3) || Part != Parts[3]) &&
			(CurrentRole != AcAuthoredProp::ERole::StandingLantern || Parts.Num() != 3 || Part != Parts[2]) &&
			(!bStoneBrazier || PartIndex < 2) && (!bAcidBasin || PartIndex < 3 || PartIndex >= 5))
		{
			const bool bShowPart = bEffects || !Part->ComponentHasTag(EggMucusTag);
			Part->SetVisibility(bSourceVisible && !bSourceHidden && !bHideShoLanternHousing && bShowPart);
		}
		if (bFortFixture || bSupportSurface)
		{
			const bool bEnableQuery = Part->IsVisible() && !GetOwner()->IsHidden() &&
				Part->GetCollisionResponseToChannel(ECC_Camera) == ECR_Block;
			const ECollisionEnabled::Type Wanted = bEnableQuery
				? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision;
			if (Part->GetCollisionEnabled() != Wanted)
			{
				Part->SetCollisionEnabled(Wanted);
			}
		}
		if (bSupportSurface)
		{
			const bool bIsQueryable = Part->IsVisible() && CollisionEnabledHasQuery(Part->GetCollisionEnabled());
			if (bWasQueryable != bIsQueryable)
			{
				UAcRestingPropSettleComponent::NotifySurfaceChanged(*Part);
			}
		}
		if (bDataChanged)
		{
			for (int32 Index = 0; Index < FMath::Max(PrimitiveData.Num(), LastPrimitiveData.Num()); ++Index)
			{
				// The stained wood owns its strap contact, and palette-tinted props their live hue shift.
				// The housing rule writes 0 on the street lamp's lantern itself; its hidden source has no such glow.
				if ((Index == AcPrimitiveDataSlots::FixtureGlow && CurrentRole == AcAuthoredProp::ERole::ViamontianStreetLamp) ||
					(Index == AcPrimitiveDataSlots::ChestLid && AcChestFinish::HasStainedSlots(ChestFinish)) ||
					((Index == AcPrimitiveDataSlots::PaletteCosDelta || Index == AcPrimitiveDataSlots::PaletteSinFactor) && bHasPaletteTint))
				{
					continue;
				}
				Part->SetCustomPrimitiveDataFloat(Index, PrimitiveData.IsValidIndex(Index) ? PrimitiveData[Index] : 0.f);
			}
		}
	}
	LastPrimitiveData = PrimitiveData;
	bApplied = true;
	if (!bWasApplied && bSupportSurface)
	{
		UAcRestingPropSettleComponent::NotifySurfaceChanged(*Source);
	}
	if (!LastSupportTransform.Equals(Source->GetComponentTransform()))
	{
		LastSupportTransform = Source->GetComponentTransform();
		SupportRetrySeconds = 5.f;
		SupportCountdown = 0.f;
	}
	if (SupportRetrySeconds > 0.f)
	{
		SupportRetrySeconds -= DeltaSeconds;
		SupportCountdown -= DeltaSeconds;
		if (SupportCountdown <= 0.f) { SettleOnTable(); RetryShoLantern(); SupportCountdown = .5f; }
	}
	UpdateHeat(bEffects && bSourceVisible && !bSourceHidden);
	// This is a counted room light, like prefab torches, independent of Effects styling.
	UpdateHangingLantern(bSourceVisible && !bSourceHidden && !GetOwner()->IsHidden());
	UpdateStandingLantern(true, bEffects && bSourceVisible && !bSourceHidden && !GetOwner()->IsHidden());
	UpdateStoneBrazier(true, bEffects && bSourceVisible && !bSourceHidden && !GetOwner()->IsHidden());
	UpdatePropFire(bEffects && bSourceVisible && !bSourceHidden && !GetOwner()->IsHidden());
	UpdateLamp();
	UpdateLampHaze(bEffects && bSourceVisible && !bSourceHidden && !GetOwner()->IsHidden());
	UpdateShoLantern();
	UpdateFortFixture(bEffects && bSourceVisible && !bSourceHidden && !GetOwner()->IsHidden());
	UpdateFlames(bEffects && bSourceVisible && !bSourceHidden && !GetOwner()->IsHidden());
	UpdateFlowerFrost(bEffects && bSourceVisible && !bSourceHidden && !GetOwner()->IsHidden());
	UpdateFlamePillar(bSourceVisible && !bSourceHidden && !GetOwner()->IsHidden());
	UpdateHangingKettle(bSourceVisible && !bSourceHidden && !GetOwner()->IsHidden());
	UpdateChandelierSway(bSourceVisible && !bSourceHidden && !GetOwner()->IsHidden(), bEffects);
	if (AcidMotion)
	{
		AcidMotion->Update(bSourceVisible && !bSourceHidden && !GetOwner()->IsHidden(), bEffects, DeltaSeconds);
	}
	if (GeyserMotion)
	{
		GeyserMotion->Update(bSourceVisible && !bSourceHidden && !GetOwner()->IsHidden(), bEffects, DeltaSeconds);
	}
}

void UAcAuthoredPropComponent::PostInitProperties()
{
	Super::PostInitProperties();
	UAcSetupLightService::NoteOwnerPartsChanged();
}

void UAcAuthoredPropComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	UAcSetupLightService::NoteOwnerPartsChanged();
	PresentationLoad.Reset();
	if (!AcWorldTeardown::IsWorldTearingDown(GetWorld()))
	{
		Restore();
		ClearParts();
	}
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
