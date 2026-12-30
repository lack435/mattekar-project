#include "AcCharacterSceneFigure.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterPresentationDomain.h"
#include "AcCharacterSceneCloak.h"
#include "AcCharacterSceneLights.h"
#include "AcCharacterSceneSpots.h"
#include "AcEffectsDomain.h"
#include "AcGarmentSeams.h"
#include "AcItemReplacementComponent.h"
#include "AcNativeDatDirectory.h"
#include "AcObjectMirror.h"
#include "AcParticlePresentation.h"
#include "AcRetainedPartAnimInstance.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcRuntimeSkeletalMesh.h"
#include "AcStaticParticles.h"
#include "AcStaticWeaponElementComponent.h"
#include "AcWorldStreamer.h"
#include "Algo/Compare.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/DecalComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"

/** How long until a figure's emitters are asked for again while a particle mesh is still building. */
static constexpr double EmitterRetrySeconds = 0.25;
/** The standing clip is a second long and made to be seen from across a room: this close, at a calm breath's pace. */
static constexpr float IdlePlayRate = 0.45f;
/** A person's head is this part in every retail body that has one. */
static constexpr int32 HeadPart = 16;
/** The head follows the camera this far round and no further, and this share of the way. */
static constexpr float LargestHeadTurn = 38.0f;
static constexpr float HeadTurnShare = 0.75f;
/** Past this the camera is behind the figure, which looks ahead. */
static constexpr float LostSightDegrees = 115.0f;
/** Bodies whose meshes stay loaded for the player to come back to. */
static constexpr int32 MostBodiesKept = 8;
/** A dressed body stands without what a driver has not compiled by then. */
static constexpr double LongestBodyCompileSeconds = 15.0;
/** Built by ue/Tools/character_contact_shadow_material.py. */
static const TCHAR* const ContactShadowPath =
	TEXT("/Game/Mattekar/RuntimeContent/CharacterScreens/M_CharacterContactShadow.M_CharacterContactShadow");
/** To face the other way round for what the other hand holds: about as long as it takes up a stance. */
static constexpr float StanceTurnSeconds = 0.2f;
/** A stone no further than this from a point of a sole is under it. */
static constexpr double SoleReachCm = 0.5;
/** About as long as a turned figure takes to stand on other stones. */
static constexpr float PavingRiseSeconds = 0.15f;
static const FName ContactShadowStrength(TEXT("Strength"));

static USkeletalMeshComponent* FindRig(AActor* Actor)
{
	const ASkeletalMeshActor* Skeletal = Cast<ASkeletalMeshActor>(Actor);
	return Skeletal ? Skeletal->GetSkeletalMeshComponent() : nullptr;
}

/** Something of the body is held back while its pipelines compile; they go before the town's. */
static bool IsCompiling(const FAcCharacterSceneBody& Body)
{
	bool bCompiling = false;
	const auto Look = [&bCompiling](const AActor* Actor)
	{
		TInlineComponentArray<UMeshComponent*> Meshes;
		if (Actor)
		{
			Actor->GetComponents(Meshes);
		}
		for (UMeshComponent* Mesh : Meshes)
		{
			bCompiling |= Mesh->CheckPSOPrecachingAndBoostPriority();
		}
	};
	Look(Body.Actor);
	for (const AActor* Held : Body.Held)
	{
		Look(Held);
	}
	return bCompiling;
}

/** The body's own bones, the root and its parts, without the seam ghosts an outfit appends. */
static int32 CountRigBones(const USkeletalMeshComponent& Rig)
{
	const USkeletalMesh* Mesh = Rig.GetSkeletalMeshAsset();
	return Mesh ? AcRigBoneCount(*Mesh) : 0;
}

static bool HasLostMesh(AActor* Actor)
{
	const USkeletalMeshComponent* Rig = FindRig(Actor);
	return Rig && !Rig->GetSkeletalMeshAsset();
}

void UAcCharacterSceneFigure::SetLook(TOptional<FAcComposedLook> InLook, const FAcCharacterSceneStance& InStance, int64 Key)
{
	PutAway(Next, NextKey, Look, bChanging && bNextWhole);
	Look = MoveTemp(InLook);
	Stance = InStance;
	if (Key != 0 && Key == ShownKey && Look && Shown.Actor && !bRestoring)
	{
		// Back to the one still standing.
		bChanging = bNextWhole = bTurnBack = false;
		return;
	}
	NextKey = Look ? Key : 0;
	if (const int32 Index = Ready.IndexOfByPredicate(
		[Key](const FAcCharacterSceneReadyBody& Other) { return Other.Key == Key; }); Key != 0 && Index != INDEX_NONE)
	{
		Next = MoveTemp(Ready[Index].Body);
		Ready.RemoveAt(Index);
	}
	bChanging = true;
	// Nobody needs no dressing.
	bNextWhole = !Look;
}

bool UAcCharacterSceneFigure::Holds(int64 Key) const
{
	return Key == ShownKey || (bChanging && Key == NextKey) ||
		Ready.ContainsByPredicate([Key](const FAcCharacterSceneReadyBody& Other) { return Other.Key == Key; });
}

void UAcCharacterSceneFigure::MakeReady(int64 Key, FAcComposedLook InLook)
{
	if (Key != 0 && !Holds(Key))
	{
		FAcCharacterSceneReadyBody& Body = Ready.AddDefaulted_GetRef();
		Body.Key = Key;
		Body.Look = MoveTemp(InLook);
	}
}

bool UAcCharacterSceneFigure::IsMakingReady() const
{
	return Ready.ContainsByPredicate([](const FAcCharacterSceneReadyBody& Other) { return !Other.bWhole; });
}

void UAcCharacterSceneFigure::KeepReady(TConstArrayView<int64> Keys)
{
	for (int32 Index = Ready.Num() - 1; Index >= 0; --Index)
	{
		if (!Keys.Contains(Ready[Index].Key))
		{
			Destroy(Ready[Index].Body);
			Ready.RemoveAt(Index);
		}
	}
}

void UAcCharacterSceneFigure::ForgetReady(bool bKeepShown)
{
	KeepReady({});
	NextKey = 0;
	ShownKey = bKeepShown ? ShownKey : 0;
}

void UAcCharacterSceneFigure::SetHidden(const FAcCharacterSceneBody& Body, bool bHidden)
{
	Body.Actor->SetActorHiddenInGame(bHidden);
	for (AActor* Held : Body.Held)
	{
		if (Held)
		{
			Held->SetActorHiddenInGame(bHidden);
		}
	}
}

void UAcCharacterSceneFigure::Present(const FAcCharacterSceneBody& Body) const
{
	UAcCharacterSceneLights::Receive(*Body.Actor, WritesCustomDepth(Body));
	for (AActor* Held : Body.Held)
	{
		if (Held)
		{
			UAcCharacterSceneLights::Receive(*Held, bCustomDepth);
		}
	}
}

void UAcCharacterSceneFigure::SetCustomDepth(bool bNeeded)
{
	if (bCustomDepth == bNeeded)
	{
		return;
	}
	bCustomDepth = bNeeded;
	const auto ApplyBody = [this, bNeeded](const FAcCharacterSceneBody& Body)
	{
		if (Body.Actor)
		{
			UAcCharacterSceneLights::SetCustomDepth(*Body.Actor, WritesCustomDepth(Body));
		}
		for (AActor* Held : Body.Held)
		{
			if (Held)
			{
				UAcCharacterSceneLights::SetCustomDepth(*Held, bNeeded);
			}
		}
	};
	ApplyBody(Shown);
	ApplyBody(Next);
	for (const FAcCharacterSceneReadyBody& Item : Ready)
	{
		ApplyBody(Item.Body);
	}
}

void UAcCharacterSceneFigure::AppendActors(TArray<const AActor*>& OutActors) const
{
	const auto AddBody = [&OutActors](const FAcCharacterSceneBody& Body)
	{
		if (Body.Actor)
		{
			OutActors.Add(Body.Actor);
		}
		for (const AActor* Held : Body.Held)
		{
			if (Held)
			{
				OutActors.Add(Held);
			}
		}
	};
	AddBody(Shown);
	AddBody(Next);
	for (const FAcCharacterSceneReadyBody& Item : Ready)
	{
		AddBody(Item.Body);
	}
}

void UAcCharacterSceneFigure::PutAway(
	FAcCharacterSceneBody& Body, int64& Key, const TOptional<FAcComposedLook>& Of, bool bWhole)
{
	if (Key != 0 && Of && bWhole && Body.Actor)
	{
		SetHidden(Body, true);
		FAcCharacterSceneReadyBody& Away = Ready.AddDefaulted_GetRef();
		Away.Body = MoveTemp(Body);
		Away.Look = *Of;
		Away.Key = Key;
		Away.bWhole = true;
		Body = FAcCharacterSceneBody();
	}
	else
	{
		Destroy(Body);
	}
	Key = 0;
}

void UAcCharacterSceneFigure::Turn(float DeltaDegrees)
{
	YawDegrees = FRotator::NormalizeAxis(YawDegrees + DeltaDegrees);
}

double UAcCharacterSceneFigure::FindStanceTurn(const FAcCharacterSceneStance& Of, double SpotTurn) const
{
	const double AtEase = Of.bMirrored ? -SpotTurn : SpotTurn;
	// Turned before a shield or crossbow comes up, and until it is down again: it passes beside the face.
	return Of.Turn ? FMath::Lerp(AtEase, *Of.Turn, FMath::SmoothStep(0.0, 0.5, Gestures.GetStanceShare())) : AtEase;
}

bool UAcCharacterSceneFigure::ChangesStance() const
{
	// A character stands at ease, and one gives way to another as they are.
	if (!bChanging || bRestoring || !Shown.Actor || !ShownLook || !Look || ShownKey != 0 || NextKey != 0)
	{
		return false;
	}
	const auto IsSame = [](const FAcComposedHeldItem& One, const FAcComposedHeldItem& Other)
	{
		return One.Appearance.WeenieClassId == Other.Appearance.WeenieClassId &&
			One.Appearance.SetupId == Other.Appearance.SetupId && One.PlacementId == Other.PlacementId;
	};
	return Stance.Style != ShownStance.Style || (ShownStance.Style != 0u && Look->Body.SetupId != ShownLook->Body.SetupId) ||
		!Algo::Compare(Look->Held, ShownLook->Held, IsSame);
}

double UAcCharacterSceneFigure::FindStandTurn(double SpotTurn) const
{
	return FindStanceTurn(ShownStance, SpotTurn) + TurnLeft;
}

void UAcCharacterSceneFigure::Clear()
{
	ForgetReady();
	SetLook(TOptional<FAcComposedLook>());
	Destroy(Shown);
	Kept.Empty();
	ShownLook.Reset();
	bChanging = bNextWhole = bTurnBack = bRestoring = false;
	bCustomDepth = true;
	YawDegrees = 0.0f;
}

void UAcCharacterSceneFigure::TakeNext(UAcBridgeSubsystem& Subsystem)
{
	if (!bChanging || !bNextWhole || WaitsForEase())
	{
		return;
	}
	bChanging = bNextWhole = false;
	ShownStance = Stance;
	if (bTurnBack)
	{
		bTurnBack = false;
		YawDegrees = 0.0f;
	}
	if (!Look)
	{
		Leave();
		return;
	}
	// A character stands in a body of its own, to come back to.
	if (NextKey == 0 && ShownKey == 0 && RedressShown(Subsystem))
	{
		ShownLook = Look;
		bStanceTaken = true;
		Destroy(Next);
		Reveal(Subsystem);
		return;
	}
	TakePose(Shown, Next);
	KeepAssets(Shown);
	PutAway(Shown, ShownKey, ShownLook, !bRestoring);
	bRestoring = false;
	ShownLook = Look;
	ShownKey = NextKey;
	NextKey = 0;
	Shown = MoveTemp(Next);
	Next = FAcCharacterSceneBody();
	bNewBody = true;
	TurnLeft = TurnLeftRate = 0.0f;
	Reveal(Subsystem);
}

void UAcCharacterSceneFigure::Leave()
{
	KeepAssets(Shown);
	PutAway(Shown, ShownKey, ShownLook, !bRestoring);
	ShownLook.Reset();
	bRestoring = false;
}

void UAcCharacterSceneFigure::Reveal(UAcBridgeSubsystem& Subsystem)
{
	Gestures.SetBody(AcResolveSessionDatDirectory(&Subsystem), ShownLook->Body.SetupId, !Shown.Held.IsEmpty());
	SetHidden(Shown, false);
}

void UAcCharacterSceneFigure::KeepAssets(const FAcCharacterSceneBody& Body)
{
	FAcCharacterSceneBodyAssets Assets;
	const auto Gather = [&Assets](const AActor* Actor)
	{
		if (!Actor)
		{
			return;
		}
		TInlineComponentArray<UMeshComponent*> Meshes(Actor);
		for (const UMeshComponent* Mesh : Meshes)
		{
			const USkeletalMeshComponent* Rig = Cast<USkeletalMeshComponent>(Mesh);
			const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Mesh);
			UObject* Asset = Rig ? static_cast<UObject*>(Rig->GetSkeletalMeshAsset()) : Static ? Static->GetStaticMesh() : nullptr;
			if (Asset)
			{
				Assets.Assets.AddUnique(Asset);
			}
		}
	};
	Gather(Body.Actor);
	for (const AActor* Held : Body.Held)
	{
		Gather(Held);
	}
	if (Assets.Assets.IsEmpty())
	{
		return;
	}
	Kept.RemoveAll([&Assets](const FAcCharacterSceneBodyAssets& Other) { return Other.Assets == Assets.Assets; });
	Kept.Add(MoveTemp(Assets));
	if (Kept.Num() > MostBodiesKept)
	{
		Kept.RemoveAt(0);
	}
}

void UAcCharacterSceneFigure::Destroy(FAcCharacterSceneBody& Body)
{
	for (AActor* Held : Body.Held)
	{
		if (Held)
		{
			Held->Destroy();
		}
	}
	if (Body.Actor)
	{
		Body.Actor->Destroy();
	}
	Body = FAcCharacterSceneBody();
}

void UAcCharacterSceneFigure::Update(
	UWorld& World, UAcBridgeSubsystem& Subsystem, const FTransform& Place, const FVector& Eye, double SpotTurn,
	bool bMayMove, bool bTakeNow)
{
	// The character presentation lets go of every rig when the world resets: such a body is dressed anew, also while the
	// next one waits for its place.
	if (HasLostMesh(Shown.Actor))
	{
		Destroy(Shown);
		bRestoring = ShownLook.IsSet();
	}
	if (bRestoring && Dress(World, Subsystem, Place, *ShownLook, Shown))
	{
		bRestoring = false;
		Reveal(Subsystem);
	}
	RefreshBodies(Subsystem);
	if (bChanging && Look)
	{
		// Dressed again while it waits to be taken: a world reset takes its mesh too.
		bNextWhole = Dress(World, Subsystem, Place, *Look, Next);
	}
	if (!bChanging && !bRestoring)
	{
		if (FAcCharacterSceneReadyBody* Waiting = Ready.FindByPredicate(
			[](const FAcCharacterSceneReadyBody& Other) { return !Other.bWhole; }))
		{
			Waiting->bWhole = Dress(World, Subsystem, Place, Waiting->Look, Waiting->Body);
		}
	}
	const auto Take = [this, &Subsystem, SpotTurn]
	{
		const double TurnBefore = FindStandTurn(SpotTurn);
		TakeNext(Subsystem);
		if (bStanceTaken)
		{
			bStanceTaken = false;
			TurnLeft = static_cast<float>(TurnBefore - FindStanceTurn(ShownStance, SpotTurn));
		}
	};
	if (bTakeNow)
	{
		Take();
	}
	FMath::CriticallyDampedSmoothing(TurnLeft, TurnLeftRate, 0.0f, 0.0f, World.GetDeltaSeconds(), StanceTurnSeconds);
	if (Shown.Actor)
	{
		const FTransform Turned(FRotator(0.0, Place.Rotator().Yaw + YawDegrees, 0.0), Place.GetLocation());
		const auto Stand = [this, &Turned]
		{
			// Every frame: an item's effects and replacement come when they are loaded.
			Present(Shown);
			Shown.Actor->SetActorTransform(FTransform(Turned.GetRotation(), Turned.GetLocation(), FVector(ShownLook->Scale)));
		};
		Stand();
		LookTowards(Shown, Eye, World.GetDeltaSeconds());
		UAcCharacterPresentationDomain* Presentation = Subsystem.GetDomain<UAcCharacterPresentationDomain>();
		if (USkeletalMeshComponent* Rig = FindRig(Shown.Actor); Rig && Presentation)
		{
			const bool bEases = ChangesStance();
			Gestures.SetStance(bEases ? 0u : ShownStance.Style, bEases ? Stance.Style : 0u);
			Gestures.Update(*Presentation, *Rig, bMayMove && !bChanging);
			if (bTakeNow && bEases && Gestures.IsAtEase())
			{
				// At once: seen waiting, it would be faded over to.
				Take();
				Stand();
			}
		}
		if (USkeletalMeshComponent* Rig = bNewBody ? FindRig(Shown.Actor) : nullptr)
		{
			// Its first frame in view is already in the pose it took over.
			Rig->TickAnimation(0.0f, false);
			Rig->RefreshBoneTransforms();
			bNewBody = false;
		}
		GroundShadows(Shown);
		if (Shown.bEmittersPending)
		{
			AttachEffects(Subsystem, Shown, ShownLook->Body.SetupId);
		}
	}
}

void UAcCharacterSceneFigure::RefreshBodies(UAcBridgeSubsystem& Subsystem)
{
	UAcCharacterPresentationDomain* Presentation = Subsystem.GetDomain<UAcCharacterPresentationDomain>();
	if (!Presentation)
	{
		return;
	}
	if (const uint32 Revision = Presentation->GetPreviewBodyRevision(); Revision != BodyRevision)
	{
		BodyRevision = Revision;
		bShownStale = Shown.Actor != nullptr;
		Next.bDressed = false;
		for (FAcCharacterSceneReadyBody& Other : Ready)
		{
			Other.Body.bDressed = Other.bWhole = false;
		}
	}
	if (bShownStale && Shown.Actor && ShownLook && !ShownLook->bUnknown && !bRestoring)
	{
		// It stands as it was until its other body is there.
		const FAcNativeObjectAppearance& Skin = ShownLook->Body;
		bShownStale = !Presentation->ApplyPreviewComposition(Shown.Actor, Skin.SetupId, Skin.PartSwaps, Skin.TextureOverrides,
			Skin.PaletteShifts, Skin.Palettes, Skin.PartTextureChanges, Skin.WeenieClassId, /*bCharacter=*/true);
	}
}

bool UAcCharacterSceneFigure::RedressShown(UAcBridgeSubsystem& Subsystem)
{
	const FAcNativeObjectAppearance& Body = Look->Body;
	UAcCharacterPresentationDomain* Presentation = Subsystem.GetDomain<UAcCharacterPresentationDomain>();
	const bool bRedressed = Presentation && Shown.Actor && !Shown.bUnknown && !Look->bUnknown && !bRestoring &&
		ShownLook->Body.SetupId == Body.SetupId &&
		Presentation->ApplyPreviewComposition(Shown.Actor, Body.SetupId, Body.PartSwaps, Body.TextureOverrides,
			Body.PaletteShifts, Body.Palettes, Body.PartTextureChanges, Body.WeenieClassId, /*bCharacter=*/true);
	if (!bRedressed)
	{
		return false;
	}
	for (AActor* Held : Shown.Held)
	{
		if (Held)
		{
			Held->Destroy();
		}
	}
	Shown.Held = MoveTemp(Next.Held);
	Shown.HeldDressed = MoveTemp(Next.HeldDressed);
	Next.Held.Reset();
	Next.HeldDressed.Reset();
	for (int32 Index = 0; Index < Shown.Held.Num(); ++Index)
	{
		Attach(Look->Held[Index], *Shown.Held[Index], Shown);
	}
	return true;
}

void UAcCharacterSceneFigure::TakePose(const FAcCharacterSceneBody& From, FAcCharacterSceneBody& To)
{
	const USkeletalMeshComponent* Old = FindRig(From.Actor);
	USkeletalMeshComponent* New = FindRig(To.Actor);
	UAnimSingleNodeInstance* OldClip = Old ? Old->GetSingleNodeInstance() : nullptr;
	UAnimSingleNodeInstance* NewClip = New ? New->GetSingleNodeInstance() : nullptr;
	if (!OldClip || !NewClip || OldClip->GetLength() <= 0.0f)
	{
		return;
	}
	// The share of the clip, not its time: another body's idle may be another length.
	New->SetPosition(OldClip->GetCurrentTime() / OldClip->GetLength() * NewClip->GetLength(), false);
	To.HeadYaw = From.HeadYaw;
}

void UAcCharacterSceneFigure::LookTowards(FAcCharacterSceneBody& Body, const FVector& Eye, float DeltaSeconds) const
{
	USkeletalMeshComponent* Rig = FindRig(Body.Actor);
	UAcRetainedPartAnimInstance* Instance = Rig ? Cast<UAcRetainedPartAnimInstance>(Rig->GetAnimInstance()) : nullptr;
	if (!Instance || CountRigBones(*Rig) <= HeadPart + 1)
	{
		return;
	}
	const auto Part = [Rig](int32 Index)
	{
		return Rig->GetSocketTransform(Rig->GetBoneName(Index + 1), RTS_Component).GetTranslation();
	};
	const FVector Head = Part(HeadPart);
	if (Body.HeadBones.IsEmpty())
	{
		for (int32 Index = 0; Index < HeadPart; ++Index)
		{
			if (Part(Index).Z >= Head.Z)
			{
				return;
			}
		}
		Body.HeadBones.Add(HeadPart + 1);
		for (int32 Index = HeadPart + 1; Index + 1 < CountRigBones(*Rig); ++Index)
		{
			if (Part(Index).Z >= Head.Z - 1.0)
			{
				Body.HeadBones.Add(Index + 1);
			}
		}
	}
	// In the body's own space, where it faces -Y.
	const FVector ToEye = Rig->GetComponentTransform().InverseTransformPosition(Eye) - Head;
	const float Across = static_cast<float>(FRotator::NormalizeAxis(ToEye.Rotation().Yaw + 90.0));
	const float Wanted = FMath::Abs(Across) > LostSightDegrees ? 0.0f
		: FMath::Clamp(Across * HeadTurnShare, -LargestHeadTurn, LargestHeadTurn);
	// Never quite still: two slow swings that do not repeat together.
	const double Now = FPlatformTime::Seconds();
	const float Drift = static_cast<float>(2.6 * FMath::Sin(Now * 0.41) + 1.4 * FMath::Sin(Now * 0.97));
	Body.HeadYaw = FMath::FInterpTo(Body.HeadYaw, Wanted + Drift, DeltaSeconds, 2.5f);
	Instance->SetHeadTurn(Body.HeadBones, Body.HeadYaw);
}

bool UAcCharacterSceneFigure::FindSoles(const UAcBridgeSubsystem& Subsystem, TArray<FVector>& OutSoles) const
{
	OutSoles.Reset();
	if (Shown.bUnknown)
	{
		// About where a cloak's hem meets the ground.
		constexpr double Hem = 30.0;
		OutSoles = {FVector(Hem, 0.0, 0.0), FVector(-Hem, 0.0, 0.0), FVector(0.0, Hem, 0.0), FVector(0.0, -Hem, 0.0)};
		return true;
	}
	const UAcRuntimeSkeletalCacheDomain* Rigs = Subsystem.GetDomain<UAcRuntimeSkeletalCacheDomain>();
	const UAcCharacterPresentationDomain* Presentation = Subsystem.GetDomain<UAcCharacterPresentationDomain>();
	const USkeletalMeshComponent* Rig = FindRig(Shown.Actor);
	const USkeletalMesh* Mesh = Rig ? Rig->GetSkeletalMeshAsset() : nullptr;
	const FAcRuntimeSkeletalBoundsBasis* Basis = Mesh && Rigs ? Rigs->FindBoundsBasis(*Mesh) : nullptr;
	Basis = Basis || !Mesh || !Presentation ? Basis : Presentation->FindRestoredBoundsBasis(*Mesh);
	if (!Basis || Basis->BoneBoxes.Num() != Rig->GetNumBones())
	{
		return false;
	}
	const FTransform Place(Shown.Actor->GetActorQuat(), Shown.Actor->GetActorLocation());
	for (const FAcRuntimeSkeletalBoundsBasis::FSole& Sole : Basis->Soles)
	{
		if (!Rig->IsBoneHidden(Sole.Bone))
		{
			OutSoles.Add(Place.InverseTransformPosition(Rig->GetBoneTransform(Sole.Bone).TransformPosition(FVector(Sole.Point))));
		}
	}
	return true;
}

void UAcCharacterSceneFigure::StandOnPaving(const UAcBridgeSubsystem& Subsystem, const UAcWorldStreamer& Streamer, uint32 Landblock,
	const FVector& Ground, float DeltaSeconds)
{
	const bool bElsewhere = !Ground.Equals(PavingGround);
	PavingGround = Ground;
	if (bElsewhere)
	{
		PavingRise = PavingRiseRate = 0.0;
	}
	if (!Shown.Actor)
	{
		SolesOf.Reset();
		return;
	}
	// A foot raised in a gesture is not what it stands on.
	const bool bNewFeet = SolesOf.Get() != Shown.Actor;
	if (bNewFeet || !Gestures.IsPlaying())
	{
		SolesOf = FindSoles(Subsystem, Soles) ? Shown.Actor.Get() : nullptr;
	}
	const FTransform Feet(Shown.Actor->GetActorQuat(), Ground);
	TArray<FVector> Points;
	Points.Reserve(Soles.Num());
	for (const FVector& Sole : Soles)
	{
		Points.Add(Feet.TransformPosition(Sole));
	}
	bool bAnyStone = false;
	double Wanted = AcCharacterSceneSpots::FindRiseUnder(Points, [&Streamer, &bAnyStone, Landblock](const FVector& Point, double& OutTop)
	{
		double Rise = 0.0;
		double Terrain = 0.0;
		const bool bPaved = Streamer.FindRoadPavingRise(Landblock, Point, Rise, Terrain, SoleReachCm);
		OutTop = Terrain + Rise;
		bAnyStone |= bPaved;
		return bPaved;
	});
	// Feet that never rest (an Olthoi's) would have it bob: while it faces one way it stands as high as they needed yet.
	const double Yaw = Feet.Rotator().Yaw;
	const bool bSameFeet = !bElsewhere && !bNewFeet && !Gestures.IsBetweenStances();
	if (bAnyStone && bSameFeet && FMath::Abs(FMath::FindDeltaAngleDegrees(Yaw, PavingYaw)) < 0.5)
	{
		Wanted = FMath::Max(Wanted, PavingRiseWanted);
	}
	else
	{
		PavingYaw = Yaw;
	}
	PavingRiseWanted = Wanted;
	if (bElsewhere || bNewFeet)
	{
		PavingRise = Wanted;
		PavingRiseRate = 0.0;
	}
	// Turned, it steps from stone to stone.
	FMath::CriticallyDampedSmoothing(PavingRise, PavingRiseRate, Wanted, 0.0, DeltaSeconds, PavingRiseSeconds);
	Shown.Actor->SetActorLocation(Ground + FVector(0.0, 0.0, PavingRise));
}

void UAcCharacterSceneFigure::GroundShadows(FAcCharacterSceneBody& Body)
{
	const USkeletalMeshComponent* Rig = FindRig(Body.Actor);
	if (!ShadowMaterial)
	{
		ShadowMaterial = LoadObject<UMaterialInterface>(nullptr, ContactShadowPath);
	}
	if ((!Rig && !Body.bUnknown) || !ShadowMaterial)
	{
		return;
	}
	// The body's, then a tighter and darker one under each foot.
	constexpr float Radius[] = {70.0f, 27.0f, 27.0f};
	constexpr float Strength[] = {0.6f, 0.85f, 0.85f};
	if (Body.Shadows.IsEmpty())
	{
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Radius); ++Index)
		{
			UDecalComponent* Shadow = NewObject<UDecalComponent>(Body.Actor);
			UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(ShadowMaterial, Shadow);
			Material->SetScalarParameterValue(ContactShadowStrength, Strength[Index]);
			Shadow->SetDecalMaterial(Material);
			Shadow->DecalSize = FVector(30.0, Radius[Index], Radius[Index]);
			Shadow->SetupAttachment(Body.Actor->GetRootComponent());
			Shadow->RegisterComponent();
			Body.Shadows.Add(Shadow);
		}
	}
	const int32 Bones = Rig ? CountRigBones(*Rig) : 0;
	TArray<FVector, TInlineAllocator<64>> Parts;
	TArray<FVector, TInlineAllocator<64>> AtRest;
	for (int32 Bone = 1; Bone < Bones; ++Bone)
	{
		Parts.Add(Rig->GetSocketTransform(Rig->GetBoneName(Bone), RTS_Component).GetTranslation());
		// Every part hangs on the root itself, so its own place is its place in the figure.
		AtRest.Add(Rig->GetSkeletalMeshAsset()->GetRefSkeleton().GetRefBonePose()[Bone].GetTranslation());
	}
	// A cloak's are all under its middle.
	const FAcCharacterSceneFeet Feet = Rig ? AcCharacterSceneSpots::FindFeet(Parts, AtRest) : FAcCharacterSceneFeet();
	const FVector Places[] = {Feet.Middle, Feet.Left, Feet.Right};
	for (int32 Index = 0; Index < Body.Shadows.Num(); ++Index)
	{
		Body.Shadows[Index]->SetRelativeLocationAndRotation(FVector(Places[Index].X, Places[Index].Y, 0.0),
			FRotator(-90.0, 0.0, 0.0));
	}
}

bool UAcCharacterSceneFigure::Dress(UWorld& World, UAcBridgeSubsystem& Subsystem, const FTransform& Place,
	const FAcComposedLook& Of, FAcCharacterSceneBody& Body)
{
	if (Of.bUnknown)
	{
		return DressUnknown(World, Place, Body);
	}
	UAcObjectMirror* Mirror = Subsystem.GetDomain<UAcObjectMirror>();
	UAcCharacterPresentationDomain* Presentation = Subsystem.GetDomain<UAcCharacterPresentationDomain>();
	if (!Mirror || !Presentation)
	{
		return false;
	}
	if (HasLostMesh(Body.Actor))
	{
		Destroy(Body);
	}
	const FAcNativeObjectAppearance& Skin = Of.Body;
	if (!Body.Actor)
	{
		// Null while its model still loads: asked again next frame.
		Body.Actor = Mirror->SpawnPreWorldPreviewActor(Skin.SetupId, Place);
		if (!Body.Actor)
		{
			return false;
		}
		Body.Actor->SetActorEnableCollision(false);
		Body.Actor->SetActorHiddenInGame(true);
		if (USkeletalMeshComponent* Rig = FindRig(Body.Actor))
		{
			// A mirrored body is bound with its clip stopped, to follow the game's own clock; this one has none.
			Rig->SetPlayRate(IdlePlayRate);
		}
		Body.Held.SetNum(Of.Held.Num());
		Body.HeldDressed.SetNumZeroed(Of.Held.Num());
	}
	Body.Actor->SetActorTransform(FTransform(Place.GetRotation(), Place.GetLocation(), FVector(Of.Scale)));
	Body.bDressed = Body.bDressed || Presentation->ApplyPreviewComposition(Body.Actor, Skin.SetupId, Skin.PartSwaps,
		Skin.TextureOverrides, Skin.PaletteShifts, Skin.Palettes, Skin.PartTextureChanges, Skin.WeenieClassId, /*bCharacter=*/true);
	bool bWhole = Body.bDressed;
	for (int32 Index = 0; Index < Of.Held.Num(); ++Index)
	{
		const FAcComposedHeldItem& Item = Of.Held[Index];
		const FAcNativeObjectAppearance& Dress = Item.Appearance;
		TObjectPtr<AActor>& Held = Body.Held[Index];
		if (!Held)
		{
			Held = Mirror->SpawnPreWorldPreviewActor(Dress.SetupId, Place, Item.PlacementId);
			if (!Held)
			{
				bWhole = false;
				continue;
			}
			Held->SetActorEnableCollision(false);
			Held->SetActorHiddenInGame(true);
			Attach(Item, *Held, Body);
			if (UAcEffectsDomain* Effects = Subsystem.GetDomain<UAcEffectsDomain>())
			{
				if (UAcStaticParticleComponent* Program = Effects->AttachStaticParticleProgram(Held, Dress.SetupId, 0u, true))
				{
					UAcStaticWeaponElementComponent::Attach(*Program, Dress.SetupId);
				}
			}
		}
		if (!Body.HeldDressed[Index])
		{
			Body.HeldDressed[Index] = Presentation->ApplyPreviewComposition(Held, Dress.SetupId, Dress.PartSwaps,
				Dress.TextureOverrides, Dress.PaletteShifts, Dress.Palettes, Dress.PartTextureChanges, Dress.WeenieClassId,
				false, Item.PlacementId);
		}
		if (const AStaticMeshActor* Static = Cast<AStaticMeshActor>(Held))
		{
			UAcItemReplacementComponent::Attach(*Static->GetStaticMeshComponent(), Dress.SetupId,
				UAcObjectMirror::WieldPlacementVariant(Item.PlacementId, true).Get(0), false, true, true, Dress.WeenieClassId);
		}
		bWhole = bWhole && Body.HeldDressed[Index];
	}
	Present(Body);
	return bWhole && IsDrawable(Body);
}

bool UAcCharacterSceneFigure::DressUnknown(UWorld& World, const FTransform& Place, FAcCharacterSceneBody& Body) const
{
	if (!Body.Actor)
	{
		Body.Actor = AcCharacterSceneCloak::Spawn(World, Place);
		if (!Body.Actor)
		{
			return false;
		}
		Body.bUnknown = Body.bDressed = true;
		Body.bEmittersPending = false;
	}
	Body.Actor->SetActorTransform(FTransform(Place.GetRotation(), Place.GetLocation()));
	Present(Body);
	return IsDrawable(Body);
}

bool UAcCharacterSceneFigure::IsDrawable(FAcCharacterSceneBody& Body)
{
	if (!Body.bDrawable)
	{
		const double Now = FPlatformTime::Seconds();
		Body.DrawableSeconds = Body.DrawableSeconds > 0.0 ? Body.DrawableSeconds : Now;
		Body.bDrawable = !IsCompiling(Body) || Now - Body.DrawableSeconds > LongestBodyCompileSeconds;
		if (Body.bDrawable)
		{
			UE_LOG(LogAcBridge, Verbose, TEXT("Character scene: a figure's pipelines took %.0f ms after it was dressed"),
				(Now - Body.DrawableSeconds) * 1000.0);
		}
	}
	return Body.bDrawable;
}

void UAcCharacterSceneFigure::Attach(const FAcComposedHeldItem& Item, AActor& Held, const FAcCharacterSceneBody& Body)
{
	USceneComponent* Root = Held.GetRootComponent();
	USkeletalMeshComponent* Rig = FindRig(Body.Actor);
	const FName Bone(*FString::Printf(TEXT("Part%02d"), Item.ParentPart));
	if (Root && Rig && Rig->DoesSocketExist(Bone))
	{
		Root->SetMobility(EComponentMobility::Movable);
		Held.AttachToComponent(Rig, FAttachmentTransformRules::KeepRelativeTransform, Bone);
		Held.SetActorRelativeTransform(
			FTransform(Item.PartRelative.GetRotation(), Item.PartRelative.GetLocation(), FVector(Item.Scale)));
	}
}

void UAcCharacterSceneFigure::AttachEffects(UAcBridgeSubsystem& Subsystem, FAcCharacterSceneBody& Body, uint32 SetupId)
{
	UAcEffectsDomain* Effects = Subsystem.GetDomain<UAcEffectsDomain>();
	const double Now = FPlatformTime::Seconds();
	if (!Effects || Now < Body.NextEmitterSeconds)
	{
		return;
	}
	TArray<TWeakObjectPtr<UAcParticleComponent>> Attached;
	Effects->AttachParticleEmitters(Body.Actor, SetupId, &Attached, &Body.bEmittersPending);
	if (Body.bEmittersPending)
	{
		// All or none: a partial set would be attached again beside itself.
		for (const TWeakObjectPtr<UAcParticleComponent>& Weak : Attached)
		{
			if (UAcParticleComponent* Emitter = Weak.Get())
			{
				Emitter->DestroyComponent();
			}
		}
		Body.NextEmitterSeconds = Now + EmitterRetrySeconds;
	}
}
