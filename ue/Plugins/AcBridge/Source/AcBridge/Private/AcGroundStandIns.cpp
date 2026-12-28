#include "AcGroundStandIns.h"

#include "AcBridgeLog.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"

/** How often a stand-in takes over what changed on its block. */
static constexpr double SyncSeconds = 0.5;

bool FAcGroundStandIns::IsHole(const UStaticMeshComponent& Surface)
{
	return Surface.IsRegistered() && Surface.IsVisible() && !Surface.GetSceneProxy() && Surface.IsPSOPrecaching();
}

void FAcGroundStandIns::CopyLooks(const UStaticMeshComponent& Surface, UStaticMeshComponent& Copy)
{
	const UMaterialInstanceDynamic* Own = Cast<UMaterialInstanceDynamic>(Surface.GetMaterial(0));
	UMaterialInstanceDynamic* Worn = Cast<UMaterialInstanceDynamic>(Copy.GetMaterial(0));
	if (Own && Worn)
	{
		Worn->CopyInterpParameters(const_cast<UMaterialInstanceDynamic*>(Own));
	}
	const TArray<float>& Data = Surface.GetCustomPrimitiveData().Data;
	for (int32 Index = 0; Index < Data.Num(); ++Index)
	{
		Copy.SetCustomPrimitiveDataFloat(Index, Data[Index]);
	}
}

UStaticMeshComponent* FAcGroundStandIns::Place(UStaticMeshComponent& Surface, UMaterialInterface& Plain)
{
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	AActor* Actor = Surface.GetWorld()->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
	if (!Actor)
	{
		return nullptr;
	}
	UStaticMeshComponent* Copy = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Copy);
	Copy->SetMobility(EComponentMobility::Static);
	Copy->SetWorldTransform(Surface.GetComponentTransform());
	Copy->SetStaticMesh(Surface.GetStaticMesh());
	Copy->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Copy->SetCanEverAffectNavigation(false);
	Copy->BoundsScale = Surface.BoundsScale;
	Copy->WorldPositionOffsetDisableDistance = Surface.WorldPositionOffsetDisableDistance;
	Copy->ShadowCacheInvalidationBehavior = Surface.ShadowCacheInvalidationBehavior;
	Copy->CastShadow = Surface.CastShadow;
	Copy->bCastShadowAsTwoSided = Surface.bCastShadowAsTwoSided;
	Copy->bCastContactShadow = Surface.bCastContactShadow;
	// Its Lumen cards would be captured for seconds of use, by the other of the two slow pipelines.
	Copy->bAffectDynamicIndirectLighting = false;
	Copy->bAffectDistanceFieldLighting = false;
	UMaterialInstanceDynamic* Worn = UMaterialInstanceDynamic::Create(&Plain, Copy);
	for (int32 Slot = 0; Slot < FMath::Max(Surface.GetNumMaterials(), 1); ++Slot)
	{
		Copy->SetMaterial(Slot, Worn);
	}
	CopyLooks(Surface, *Copy);
	Copy->RegisterComponent();
	return Copy;
}

bool FAcGroundStandIns::IsMostlyVolcanic(TConstArrayView<uint8> Types)
{
	int32 Volcanic = 0;
	for (const uint8 Type : Types)
	{
		Volcanic += Type == 6 || Type == 25 || Type == 26 ? 1 : 0;
	}
	return Volcanic > 0 && 2 * Volcanic >= Types.Num();
}

FAcGroundStandIns::EKind FAcGroundStandIns::Choose(bool bVolcanic, bool bPlainReady, bool bDistantReady)
{
	// On a volcano the plain ground is brown and purple where the block's own is dark, so the distant one is closer.
	if (bPlainReady && !(bVolcanic && bDistantReady))
	{
		return EKind::Plain;
	}
	return bDistantReady ? EKind::Distant : EKind::None;
}

FAcGroundStandIns::EKind FAcGroundStandIns::Find(uint32 Landblock) const
{
	const FStandIn* StandIn = StandIns.Find(Landblock);
	return StandIn ? StandIn->Kind : EKind::None;
}

void FAcGroundStandIns::Update(const TMap<uint32, TWeakObjectPtr<AActor>>& Terrain, const FSources& Sources,
	bool bWorldHidden, double NowSeconds)
{
	check(IsInGameThread());
	for (auto It = StandIns.CreateIterator(); It; ++It)
	{
		FStandIn& StandIn = It.Value();
		const UStaticMeshComponent* Surface = StandIn.Surface.Get();
		UStaticMeshComponent* Copy = StandIn.Copy.Get();
		if (!Surface || !IsHole(*Surface) || (StandIn.Kind == EKind::Plain && !Copy))
		{
			if (StandIn.SeenSeconds > 0.0)
			{
				++(StandIn.Kind == EKind::Plain ? SeenPlain : SeenDistant);
				LongestSeenSeconds = FMath::Max(LongestSeenSeconds, NowSeconds - StandIn.SeenSeconds);
			}
			Clear(StandIn);
			It.RemoveCurrent();
			continue;
		}
		if (bWorldHidden)
		{
			StandIn.SeenSeconds = 0.0;
		}
		else if (StandIn.SeenSeconds <= 0.0)
		{
			StandIn.SeenSeconds = NowSeconds;
		}
		if (Copy && NowSeconds - StandIn.SyncedSeconds > SyncSeconds)
		{
			StandIn.SyncedSeconds = NowSeconds;
			CopyLooks(*Surface, *Copy);
		}
	}
	bCoversHoles = true;
	TSet<uint32> Missing;
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Block : Terrain)
	{
		const AActor* Actor = Block.Value.Get();
		UStaticMeshComponent* Surface = Actor ? Cast<UStaticMeshComponent>(Actor->GetRootComponent()) : nullptr;
		if (!Surface || !IsHole(*Surface))
		{
			continue;
		}
		FStandIn* Standing = StandIns.Find(Block.Key);
		// What the player sees changes once, to the block's own ground. Behind portal space the better one may still come.
		if (Standing && !bWorldHidden)
		{
			continue;
		}
		Missing.Add(Block.Key);
		if (!bWorldHidden && !MissingBefore.Contains(Block.Key))
		{
			bCoversHoles = false;
			continue;
		}
		const EKind Kind = Choose(Sources.IsVolcanic(Block.Key), Sources.Plain != nullptr, Sources.bDistantReady);
		if (Kind == EKind::None)
		{
			bCoversHoles &= Standing != nullptr;
			continue;
		}
		if (Standing && Standing->Kind == Kind)
		{
			continue;
		}
		UStaticMeshComponent* Copy = Kind == EKind::Plain ? Place(*Surface, *Sources.Plain) : nullptr;
		if (Kind == EKind::Plain && !Copy)
		{
			bCoversHoles &= Standing != nullptr;
			continue;
		}
		if (Standing)
		{
			Clear(*Standing);
		}
		StandIns.Add(Block.Key, {Surface, Copy, Kind, bWorldHidden ? 0.0 : NowSeconds, NowSeconds});
		DistantRevision += Kind == EKind::Distant ? 1 : 0;
	}
	MissingBefore = MoveTemp(Missing);
	if (StandIns.IsEmpty() && SeenPlain + SeenDistant > 0)
	{
		UE_LOG(LogAcWorldStream, Log,
			TEXT("[ground-standin] while their own ground compiled, %d blocks showed the plain ground and %d the distant one, for up to %.1f s"),
			SeenPlain, SeenDistant, LongestSeenSeconds);
		SeenPlain = 0;
		SeenDistant = 0;
		LongestSeenSeconds = 0.0;
	}
}

void FAcGroundStandIns::Clear(const FStandIn& StandIn)
{
	if (UStaticMeshComponent* Copy = StandIn.Copy.Get(); Copy && Copy->GetOwner())
	{
		Copy->GetOwner()->Destroy();
	}
	DistantRevision += StandIn.Kind == EKind::Distant ? 1 : 0;
}

void FAcGroundStandIns::Reset()
{
	for (const TPair<uint32, FStandIn>& Pair : StandIns)
	{
		Clear(Pair.Value);
	}
	StandIns.Reset();
	MissingBefore.Reset();
	bCoversHoles = true;
	SeenPlain = 0;
	SeenDistant = 0;
	LongestSeenSeconds = 0.0;
}
