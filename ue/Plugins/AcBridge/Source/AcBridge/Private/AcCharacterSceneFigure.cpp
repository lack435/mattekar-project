#include "AcCharacterSceneFigure.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterPresentationDomain.h"
#include "AcCharacterSceneLights.h"
#include "AcEffectsDomain.h"
#include "AcGarmentSeams.h"
#include "AcItemReplacementComponent.h"
#include "AcNativeDatDirectory.h"
#include "AcObjectMirror.h"
#include "AcParticlePresentation.h"
#include "AcRetainedPartAnimInstance.h"
#include "AcStaticParticles.h"
#include "AcStaticWeaponElementComponent.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/DecalComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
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
/** How far a figure turns to look past the shield it holds up. */
static constexpr double GuardedTurn = 66.0;
/** About as long as it takes up another stance. */
static constexpr float StanceTurnSeconds = 0.2f;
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
	UAcCharacterSceneLights::Receive(*Body.Actor, bCustomDepth);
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
	const auto ApplyBody = [bNeeded](const FAcCharacterSceneBody& Body)
	{
		if (Body.Actor)
		{
			UAcCharacterSceneLights::SetCustomDepth(*Body.Actor, bNeeded);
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

static double FindStanceTurn(const FAcCharacterSceneStance& Stance, double SpotTurn)
{
	return Stance.bGuarded ? GuardedTurn : Stance.bMirrored ? -SpotTurn : SpotTurn;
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
	if (!bChanging || !bNextWhole)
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
	Gestures.SetStance(ShownStance.Style);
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
	const double TurnBefore = FindStandTurn(SpotTurn);
	if (bTakeNow)
	{
		TakeNext(Subsystem);
	}
	if (bStanceTaken)
	{
		bStanceTaken = false;
		TurnLeft = static_cast<float>(TurnBefore - FindStanceTurn(ShownStance, SpotTurn));
	}
	FMath::CriticallyDampedSmoothing(TurnLeft, TurnLeftRate, 0.0f, 0.0f, World.GetDeltaSeconds(), StanceTurnSeconds);
	if (Shown.Actor)
	{
		const FTransform Turned(FRotator(0.0, Place.Rotator().Yaw + YawDegrees, 0.0), Place.GetLocation());
		// Every frame: an item's effects and replacement come when they are loaded.
		Present(Shown);
		Shown.Actor->SetActorTransform(FTransform(Turned.GetRotation(), Turned.GetLocation(), FVector(ShownLook->Scale)));
		LookTowards(Shown, Eye, World.GetDeltaSeconds());
		UAcCharacterPresentationDomain* Presentation = Subsystem.GetDomain<UAcCharacterPresentationDomain>();
		if (USkeletalMeshComponent* Rig = FindRig(Shown.Actor); Rig && Presentation)
		{
			Gestures.Update(*Presentation, *Rig, bMayMove && !bChanging);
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
	if (bShownStale && Shown.Actor && ShownLook && !bRestoring)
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
	const bool bRedressed = Presentation && Shown.Actor && !bRestoring && ShownLook->Body.SetupId == Body.SetupId &&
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

void UAcCharacterSceneFigure::GroundShadows(FAcCharacterSceneBody& Body)
{
	USkeletalMeshComponent* Rig = FindRig(Body.Actor);
	if (!ShadowMaterial)
	{
		ShadowMaterial = LoadObject<UMaterialInterface>(nullptr, ContactShadowPath);
	}
	if (!Rig || !ShadowMaterial)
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
			Shadow->SetupAttachment(Rig);
			Shadow->RegisterComponent();
			Body.Shadows.Add(Shadow);
		}
	}
	FVector Middle[] = {FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector};
	int32 Count[] = {0, 0, 0};
	for (int32 Bone = 1; Bone < CountRigBones(*Rig); ++Bone)
	{
		const FVector Part = Rig->GetSocketTransform(Rig->GetBoneName(Bone), RTS_Component).GetTranslation();
		// Ankles and toes, by side.
		if (Part.Z < 20.0)
		{
			const int32 Side = Part.X < 0.0 ? 1 : 2;
			Middle[Side] += Part;
			++Count[Side];
			Middle[0] += Part;
			++Count[0];
		}
	}
	for (int32 Index = 0; Index < Body.Shadows.Num(); ++Index)
	{
		const FVector Place = Count[Index] ? Middle[Index] / Count[Index] : FVector::ZeroVector;
		Body.Shadows[Index]->SetRelativeLocationAndRotation(FVector(Place.X, Place.Y, 0.0), FRotator(-90.0, 0.0, 0.0));
	}
}

bool UAcCharacterSceneFigure::Dress(UWorld& World, UAcBridgeSubsystem& Subsystem, const FTransform& Place,
	const FAcComposedLook& Of, FAcCharacterSceneBody& Body)
{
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
	if (bWhole && !Body.bDrawable)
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
	return bWhole && Body.bDrawable;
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
