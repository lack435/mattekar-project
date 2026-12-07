// The player's blows on the elemental weapon effects (#3276): melee strikes, ranged blows matched to the
// projectile that landed them, their impact systems, and ac.WeaponElementHit.

#include "AcWeaponElementDomain.h"
#include "AcWeaponElementDomainInternal.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcObjectMirror.h"
#include "AcWeaponElement.h"
#include "AcWeaponElementPlacement.h"
#include "AcWeaponElementWorld.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/IConsoleManager.h"
#include "NiagaraComponent.h"

// How many creatures struck lately a killing blow's line is matched against.
static constexpr int32 AcRecentStruckCount = 8;

void UAcWeaponElementDomain::HandleCombatHit(const FAcUiCombatHit& Hit)
{
	// Only a blow the player landed: not one they took or missed (evaded; a resist is an evaded line of prose).
	if (!Hit.bOutgoing || Hit.bEvasion)
	{
		return;
	}
	const FAcUiSelection* Selection = UiModel && UiModel->GetSelection().bValid && UiModel->GetSelection().bHasTarget
		? &UiModel->GetSelection() : nullptr;
	int64 Struck = Hit.OtherIid;
	if (Hit.bText)
	{
		// A killing blow (#3276): the creature whose name the line carries, the longest when several fit (a "Drudge
		// Skulker" over a "Drudge"), as floating combat text places its skull.
		const FString* Best = nullptr;
		const auto Consider = [&Hit, &Best, &Struck](int64 Id, const FString& Name)
		{
			if (Id > 0 && !Name.IsEmpty() && (!Best || Name.Len() > Best->Len()) &&
				Hit.Text.Contains(Name, ESearchCase::CaseSensitive))
			{
				Best = &Name;
				Struck = Id;
			}
		};
		// Between creatures of the same name, the selection, then the one struck last.
		if (Struck <= 0)
		{
			if (Selection)
			{
				Consider(Selection->SelectedIid, Selection->Name);
			}
			for (int32 Index = RecentStruck.Num() - 1; Index >= 0; --Index)
			{
				Consider(RecentStruck[Index].Key, RecentStruck[Index].Value);
			}
		}
		// The blow already counted when the client also reported its damage this frame.
		if (PendingStrikes.ContainsByPredicate([Struck](const TPair<uint32, bool>& Pending)
			{
				return static_cast<int64>(Pending.Key) == Struck;
			}))
		{
			return;
		}
	}
	else if (Struck <= 0 && Selection && Selection->Name == Hit.Name)
	{
		// The attacker's record names the creature but carries no id: the player's selection is the creature struck
		// when its name agrees, as floating combat text finds it.
		Struck = Selection->SelectedIid;
	}
	if (Struck <= 0 || Struck > MAX_uint32)
	{
		return;
	}
	PendingStrikes.Emplace(static_cast<uint32>(Struck), Hit.bCritical);
	if (!Hit.bText && !Hit.Name.IsEmpty())
	{
		RecentStruck.RemoveAll([Struck](const TPair<uint32, FString>& Known)
		{
			return static_cast<int64>(Known.Key) == Struck;
		});
		RecentStruck.Emplace(static_cast<uint32>(Struck), Hit.Name);
		if (RecentStruck.Num() > AcRecentStruckCount)
		{
			RecentStruck.RemoveAt(0);
		}
	}
}

void UAcWeaponElementDomain::NoteStrike(uint32 HolderId, const AActor& Target, uint32 TargetId, bool bCritical,
	double Now)
{
	for (TPair<uint64, FPresentation>& Pair : Presentations)
	{
		FPresentation& Presentation = Pair.Value;
		const UNiagaraComponent* Component = Presentation.Component.Get();
		if (!Component || HolderId == 0 || Mirror->GetHolder(static_cast<uint32>(Pair.Key >> 32)) != HolderId ||
			FVector::DistSquared(Component->GetComponentLocation(), Target.GetActorLocation()) >
				AcStrikeReachCm * AcStrikeReachCm)
		{
			continue;
		}
		// Each weapon's blow lands where its own blade crossed the creature's skeleton in its last few poses, unless
		// those belong to another holder or the blade has jumped since (this runs before Present resets them).
		const bool bHistory = AcBladeHistoryHolds(Presentation.RecentHands, Presentation.RecentHolder, HolderId,
			Component->GetComponentLocation());
		const AcWeaponElementWorld::FStrikeSpot Spot = AcWeaponElementWorld::PickStrikeSpot(Target,
			bHistory ? TConstArrayView<FVector>(Presentation.RecentHands) : TConstArrayView<FVector>(),
			bHistory ? TConstArrayView<FVector>(Presentation.RecentTips) : TConstArrayView<FVector>());
		Presentation.HitTargetId = TargetId;
		Presentation.HitBone = Spot.Bone;
		Presentation.HitLocal = Spot.Local;
		Presentation.HitLocalBone = Spot.LocalBone;
		Presentation.HitPoint = AcWeaponElementWorld::GetStrikePoint(Target, Spot);
		Presentation.HitBonePoint = AcWeaponElementWorld::GetStrikeBonePoint(Target, Spot);
		Presentation.HitSeconds = Now;
		Presentation.bHitCritical = bCritical;
		AddRecentBlow(Presentation, {TargetId, Spot.Bone, Spot.LocalBone, Presentation.HitBonePoint, Now});
	}
}

void UAcWeaponElementDomain::AddRecentBlow(FPresentation& Presentation, const FRecentBlow& Blow)
{
	Presentation.RecentBlows.Insert(Blow, 0);
	if (Presentation.RecentBlows.Num() > AcWeaponElement::RecentHitCount)
	{
		Presentation.RecentBlows.SetNum(AcWeaponElement::RecentHitCount);
	}
}

/** True while a blade whose recent starts are Hands, last held by Holder, is a projectile in the air: nobody holds it
 *  and it moved in its last frame, or it has only one pose, as an arrow has at most frame rates: it covers more than a
 *  teleport's jump each frame, which starts its history afresh. A weapon lying on the ground keeps still. */
static bool AcIsInFlight(const TArray<FVector>& Hands, uint32 Holder)
{
	return Holder == 0 && !Hands.IsEmpty() && (Hands.Num() == 1 ||
		FVector::DistSquared(Hands.Last(), Hands[Hands.Num() - 2]) >= AcFlightStepCm * AcFlightStepCm);
}

/** True while a blade whose recent starts are Hands, last held by Holder, is a projectile at Now: in the air, or come to
 *  rest where it struck within a moment of when it last flew (FlewSeconds, negative when it never has). An arrow that
 *  missed, or a dropped weapon, lying still takes no later blow. */
static bool AcIsProjectile(const TArray<FVector>& Hands, uint32 Holder, double FlewSeconds, double Now)
{
	return Holder == 0 && !Hands.IsEmpty() && (AcIsInFlight(Hands, Holder) ||
		(FlewSeconds >= 0.0 && Now - FlewSeconds <= AcFlightMemorySeconds));
}

/** True when a projectile last seen from Tail to Head, loosed by the player when bLoosedByPlayer, was the player's and
 *  reached Target: its line run on past its head passes through Target's drawn bounds (with a margin), so a miss that
 *  flew past or another archer's arrow is not taken for the hit. */
/** True when the line of a projectile last seen from Tail to Head, run on Reach past its head, passes within a margin
 *  of Target's drawn bounds. */
static bool AcFlightLineMeets(const AActor& Target, const FVector& Tail, const FVector& Head, double Reach)
{
	const FBox Bounds = Target.GetComponentsBoundingBox(true, true);
	const FBox Near = (Bounds.IsValid ? Bounds : FBox(Target.GetActorLocation(), Target.GetActorLocation()))
		.ExpandBy(AcFlightNearCm);
	const FVector Past = Head + (Head - Tail).GetSafeNormal() * Reach;
	return Near.IsInside(Head) || FMath::LineBoxIntersection(Near, Tail, Past, Past - Tail);
}

static bool AcFlightStruck(const AActor& Target, bool bLoosedByPlayer, const FVector& Tail, const FVector& Head)
{
	return bLoosedByPlayer && AcFlightLineMeets(Target, Tail, Head, AcFlightPastCm);
}

void UAcWeaponElementDomain::NoteFlight(const FPresentation& Presentation, double Now)
{
	// Kept whatever its element: an arrow whose element has no world system still struck, and draws nothing.
	if (!Presentation.bFlightSpent &&
		AcIsProjectile(Presentation.RecentHands, Presentation.RecentHolder, Presentation.FlewSeconds, Now))
	{
		RecentFlights.Add({Presentation.Element, Presentation.Tint, Presentation.RecentHands, Presentation.RecentTips,
			Presentation.bLoosedByPlayer, Now});
	}
}

bool UAcWeaponElementDomain::NoteRangedStrike(uint32 HolderId, const AActor& Target, uint32 TargetId, bool bCritical,
	double Now, bool bWaited)
{
	// The projectile that struck: the shooter's, still in the air with its line reaching the creature, or one that
	// vanished there a moment ago, the nearest. Any element: one without a world system still takes the hit, so a
	// frost arrow from a Fire Bow does not burn.
	double Nearest = TNumericLimits<double>::Max();
	FPresentation* Flying = nullptr;
	int32 Vanished = INDEX_NONE;
	bool bInAir = false;
	for (TPair<uint64, FPresentation>& Pair : Presentations)
	{
		FPresentation& Presentation = Pair.Value;
		// Only the shooter's own arrows heading for this creature keep the hit waiting: another archer's, or one loosed
		// at another creature, is not this blow's. One come to rest where it struck still takes it.
		if (Presentation.bFlightSpent || !Presentation.bLoosedByPlayer ||
			!AcIsProjectile(Presentation.RecentHands, Presentation.RecentHolder, Presentation.FlewSeconds, Now))
		{
			continue;
		}
		const double Distance = FVector::DistSquared(Presentation.RecentTips.Last(), Target.GetActorLocation());
		bInAir |= AcIsInFlight(Presentation.RecentHands, Presentation.RecentHolder) &&
			AcFlightLineMeets(Target, Presentation.RecentHands.Last(), Presentation.RecentTips.Last(),
				FMath::Sqrt(Distance) + AcFlightPastCm);
		if (AcFlightStruck(Target, Presentation.bLoosedByPlayer, Presentation.RecentHands.Last(),
				Presentation.RecentTips.Last()) && Distance < Nearest)
		{
			Nearest = Distance;
			Flying = &Presentation;
		}
	}
	for (int32 Index = 0; Index < RecentFlights.Num(); ++Index)
	{
		const FFlight& Flight = RecentFlights[Index];
		const double Distance = FVector::DistSquared(Flight.Heads.Last(), Target.GetActorLocation());
		if (AcFlightStruck(Target, Flight.bLoosedByPlayer, Flight.Tails.Last(), Flight.Heads.Last()) &&
			Distance < Nearest)
		{
			Nearest = Distance;
			Flying = nullptr;
			Vanished = Index;
		}
	}
	if (Flying)
	{
		Flying->bFlightSpent = true;
		PlayImpact(Flying->Element, Flying->Tint, Target, TargetId, bCritical, Flying->RecentHands, Flying->RecentTips,
			Now);
		return true;
	}
	if (Vanished != INDEX_NONE)
	{
		const FFlight Flight = MoveTemp(RecentFlights[Vanished]);
		RecentFlights.RemoveAt(Vanished);
		PlayImpact(Flight.Element, Flight.Tint, Target, TargetId, bCritical, Flight.Tails, Flight.Heads, Now);
		return true;
	}
	// An arrow on its way may yet arrive. With none, a plain arrow struck, in the element of the launcher that loosed
	// it (a Fire Bow's arrows burn), along the line from the launcher to the creature's chest.
	if (bInAir && !bWaited)
	{
		return false;
	}
	// Why no projectile was taken for this hit (log LogAcObjectMirror Verbose): every unheld effect and remembered
	// flight, whether it flew, how far its head was from the creature's drawn bounds and whether it was the player's.
	if (UE_LOG_ACTIVE(LogAcObjectMirror, Verbose))
	{
		const FBox Bounds = Target.GetComponentsBoundingBox(true, true);
		const auto Gap = [&Bounds](const FVector& Point)
		{
			return Bounds.IsValid ? FMath::Sqrt(Bounds.ComputeSquaredDistanceToPoint(Point)) : -1.0;
		};
		FString Candidates;
		for (const TPair<uint64, FPresentation>& Pair : Presentations)
		{
			const FPresentation& Presentation = Pair.Value;
			if (Presentation.RecentHolder != 0 || Presentation.RecentHands.IsEmpty())
			{
				continue;
			}
			const int32 Poses = Presentation.RecentHands.Num();
			const double Step = Poses > 1
				? FVector::Dist(Presentation.RecentHands.Last(), Presentation.RecentHands[Poses - 2]) : -1.0;
			Candidates += FString::Printf(
				TEXT(" live[0x%08X poses=%d step=%.0f flight=%d flew_ago=%.2f loosed=%d spent=%d gap=%.0f]"),
				static_cast<uint32>(Pair.Key >> 32), Poses, Step,
				AcIsInFlight(Presentation.RecentHands, Presentation.RecentHolder) ? 1 : 0,
				Presentation.FlewSeconds >= 0.0 ? Now - Presentation.FlewSeconds : -1.0,
				Presentation.bLoosedByPlayer ? 1 : 0, Presentation.bFlightSpent ? 1 : 0,
				Gap(Presentation.RecentTips.Last()));
		}
		for (const FFlight& Flight : RecentFlights)
		{
			Candidates += FString::Printf(TEXT(" gone[age=%.2f poses=%d loosed=%d gap=%.0f meets=%d]"),
				Now - Flight.Seconds, Flight.Heads.Num(), Flight.bLoosedByPlayer ? 1 : 0, Gap(Flight.Heads.Last()),
				AcFlightLineMeets(Target, Flight.Tails.Last(), Flight.Heads.Last(), AcFlightPastCm) ? 1 : 0);
		}
		UE_LOG(LogAcObjectMirror, Verbose, TEXT("AC_WEAPON_ELEMENT ranged blow on 0x%08X unmatched (waited %d):%s"),
			TargetId, bWaited ? 1 : 0, Candidates.IsEmpty() ? TEXT(" none") : *Candidates);
	}
	for (const TPair<uint64, FPresentation>& Pair : Presentations)
	{
		const FPresentation& Presentation = Pair.Value;
		const UNiagaraComponent* Component = Presentation.Component.Get();
		if (Component && HolderId != 0 && Mirror->GetHolder(static_cast<uint32>(Pair.Key >> 32)) == HolderId)
		{
			EnsureElementLoaded(Presentation.Element);
			if (WorldSystems.IsValidIndex(Presentation.Element) && WorldSystems[Presentation.Element])
			{
				const FVector Launcher = Component->GetComponentLocation();
				const FVector Chest = AcWeaponElementWorld::GetStrikePoint(Target, {});
				PlayImpact(Presentation.Element, Presentation.Tint, Target, TargetId, bCritical,
					TConstArrayView<FVector>(&Launcher, 1), TConstArrayView<FVector>(&Chest, 1), Now);
				break;
			}
		}
	}
	return true;
}

void UAcWeaponElementDomain::PlayImpact(uint8 Element, const FLinearColor& Tint, const AActor& Target, uint32 TargetId,
	bool bCritical, TConstArrayView<FVector> Tails, TConstArrayView<FVector> Heads, double Now)
{
	EnsureElementLoaded(Element);
	UWorld* World = Target.GetWorld();
	UNiagaraSystem* System = WorldSystems.IsValidIndex(Element) ? WorldSystems[Element].Get() : nullptr;
	AWorldSettings* Settings = World ? World->GetWorldSettings() : nullptr;
	if (!System || !Settings || Tails.IsEmpty() || Heads.IsEmpty())
	{
		return;
	}
	// The line runs on past the head's last pose, into the creature it was about to enter.
	TArray<FVector> Reached;
	Reached.Reserve(Heads.Num());
	for (int32 Index = 0; Index < Heads.Num(); ++Index)
	{
		const FVector& Tail = Tails[FMath::Min(Index, Tails.Num() - 1)];
		Reached.Add(Heads[Index] + (Heads[Index] - Tail).GetSafeNormal() * AcFlightPastCm);
	}
	const AcWeaponElementWorld::FStrikeSpot Spot = AcWeaponElementWorld::PickStrikeSpot(Target, Tails, Reached);
	FImpact& Impact = Impacts.AddDefaulted_GetRef();
	Impact.TargetId = TargetId;
	Impact.Bone = Spot.Bone;
	Impact.Local = Spot.Local;
	Impact.LocalBone = Spot.LocalBone;
	Impact.Point = AcWeaponElementWorld::GetStrikePoint(Target, Spot);
	Impact.BonePoint = AcWeaponElementWorld::GetStrikeBonePoint(Target, Spot);
	Impact.Seconds = Now;
	Impact.bCritical = bCritical;
	// Facing the way the projectile flew, level, so a layer that reads the blade's frame or the wielder's facing sees
	// the shot's direction; and placed back along its flight, where a held weapon would be: the strike layers find the
	// wound's outer side from the effect toward the struck point, so an effect on the wound has none.
	const FVector Flight = (Reached.Last() - Tails.Last()).GetSafeNormal2D();
	const FVector Facing = Flight.IsNearlyZero() ? FVector::ForwardVector : Flight;
	UNiagaraComponent* Component = NewObject<UNiagaraComponent>(Settings);
	Component->SetAutoActivate(false);
	Component->SetAutoDestroy(false);
	Component->SetTickBehavior(ENiagaraTickBehavior::ForceTickLast);
	Component->SetWorldLocationAndRotation(Impact.Point - Facing * AcPlayHitAheadCm, Facing.Rotation());
	Component->RegisterComponentWithWorld(World);
	Component->SetAsset(System);
	// The full blow, whatever the strength of the weapon that loosed it: the projectile carries the element.
	AcWeaponElement::SetIntensity(*Component, 1.0f);
	AcWeaponElement::SetStrength(*Component, 1.0f);
	AcWeaponElement::SetTint(*Component, Tint);
	AcWeaponElement::SetFacing(*Component, Facing);
	FVector GroundNormal{FVector::UpVector};
	AcWeaponElement::SetGround(*Component, GetGroundBelow(*Component, Target, GroundNormal));
	AcWeaponElement::SetGroundNormal(*Component, GroundNormal);
	AcWeaponElement::SetHit(*Component, FVector4f(FVector3f(Impact.Point), 0.0f), Impact.BonePoint, bCritical);
	// A ranged blow's system plays this blow alone.
	const FVector4f Only(FVector3f(Impact.BonePoint), 0.0f);
	AcWeaponElement::SetRecentHits(*Component, TConstArrayView<FVector4f>(&Only, 1));
	// Only the player's blows are reported, and the player's effects stay full on every quality tier (#4568).
	Component->SetAllowScalability(false);
	Component->Activate(true);
	Impact.Component = Component;
	UE_LOG(LogAcObjectMirror, Verbose, TEXT("AC_WEAPON_ELEMENT ranged %s blow on 0x%08X at %s (bone %s, %d poses)%s"),
		AcWeaponElement::GetName(static_cast<EAcWeaponElement>(Element)), TargetId, *Impact.Point.ToCompactString(),
		*Spot.Bone.ToString(), Heads.Num(), bCritical ? TEXT(", critical") : TEXT(""));
}

void UAcWeaponElementDomain::TickImpacts(double Now)
{
	for (int32 Index = 0; Index < Impacts.Num();)
	{
		FImpact& Impact = Impacts[Index];
		UNiagaraComponent* Component = Impact.Component.Get();
		if (!Component || Now - Impact.Seconds >= AcImpactSeconds)
		{
			if (Component)
			{
				Component->DestroyComponent();
			}
			Impacts.RemoveAt(Index);
			continue;
		}
		if (Now - Impact.Seconds < AcFollowHitSeconds)
		{
			if (const AActor* Target = Mirror->FindMirroredActor(Impact.TargetId))
			{
				const AcWeaponElementWorld::FStrikeSpot Spot{Impact.Bone, Impact.Local, Impact.LocalBone};
				Impact.Point = AcWeaponElementWorld::GetStrikePoint(*Target, Spot);
				Impact.BonePoint = AcWeaponElementWorld::GetStrikeBonePoint(*Target, Spot);
			}
		}
		const float Age = static_cast<float>(Now - Impact.Seconds);
		AcWeaponElement::SetHit(*Component, FVector4f(FVector3f(Impact.Point), Age), Impact.BonePoint, Impact.bCritical);
		const FVector4f Only(FVector3f(Impact.BonePoint), Age);
		AcWeaponElement::SetRecentHits(*Component, TConstArrayView<FVector4f>(&Only, 1));
		++Index;
	}
}

int32 UAcWeaponElementDomain::PlayHit(uint32 ObjectId, bool bCritical)
{
	int32 Count = 0;
	for (TPair<uint64, FPresentation>& Pair : Presentations)
	{
		FPresentation& Presentation = Pair.Value;
		const UNiagaraComponent* Component = Presentation.Component.Get();
		const UWorld* World = Component ? Component->GetWorld() : nullptr;
		if (World && (ObjectId == 0 || static_cast<uint32>(Pair.Key >> 32) == ObjectId))
		{
			Presentation.HitPoint = Component->GetComponentLocation() + Presentation.Facing * AcPlayHitAheadCm;
			// A pretend creature with a limb of about the reach a blow steps out (AcWeaponElementWorld::StrikeOutCm).
			Presentation.HitBonePoint = Presentation.HitPoint + Presentation.Facing * AcWeaponElementWorld::StrikeOutCm * 0.5;
			Presentation.HitTargetId = 0;
			Presentation.HitSeconds = World->GetTimeSeconds();
			Presentation.bHitCritical = bCritical;
			AddRecentBlow(Presentation, {0, NAME_None, FVector::ZeroVector, Presentation.HitBonePoint,
				Presentation.HitSeconds});
			++Count;
		}
	}
	return Count;
}

static FAutoConsoleCommandWithWorldAndArgs GAcWeaponElementHitCommand(
	TEXT("ac.WeaponElementHit"),
	TEXT("Play a strike on the elemental weapon effects now (User.Hit, #3276), as if the wielder struck a creature an ")
	TEXT("arm's length ahead, for review and capture. Args: [object id] (0x hex or decimal, 0 for every live effect) ")
	TEXT("[crit] (a critical hit)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		UAcWeaponElementDomain* Domain = Bridge ? Bridge->GetDomain<UAcWeaponElementDomain>() : nullptr;
		if (!Domain)
		{
			UE_LOG(LogAcObjectMirror, Warning, TEXT("ac.WeaponElementHit: no bridge in this world"));
			return;
		}
		uint32 ObjectId = 0;
		if (!Args.IsEmpty())
		{
			TCHAR* End = nullptr;
			const uint64 Parsed = FCString::Strtoui64(*Args[0], &End, 0);
			if (!End || *End != 0 || Parsed > MAX_uint32)
			{
				UE_LOG(LogAcObjectMirror, Warning, TEXT("ac.WeaponElementHit: '%s' is not an object id"), *Args[0]);
				return;
			}
			ObjectId = static_cast<uint32>(Parsed);
		}
		const bool bCritical = Args.Num() > 1 && Args[1] == TEXT("crit");
		UE_LOG(LogAcObjectMirror, Display, TEXT("ac.WeaponElementHit: %d effect(s)%s"), Domain->PlayHit(ObjectId, bCritical),
			bCritical ? TEXT(", critical") : TEXT(""));
	}));
