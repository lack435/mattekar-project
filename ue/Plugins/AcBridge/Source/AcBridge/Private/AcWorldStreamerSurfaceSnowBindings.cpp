// ============================================================================
// Bounded static-snow bindings: per-placement snow history/mode, the revisioned
// upsert/removal delta stream, biome original-motion bindings, and the material
// wrappers that carry per-instance snow state on resident static meshes.
// ============================================================================

#include "AcWorldStreamer.h"
#include "AcBridgeSubsystem.h"
#include "Util/AcFrameMath.h"

#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"

#include "AcBridgeLog.h"

bool UAcWorldStreamer::SetStaticSurfaceSnowHistory(uint32 LandblockWord, uint32 PlacementId,
	float History, uint8 Mode)
{
	if (PlacementId == 0) { return false; }
	FAcStaticSnowBinding* Binding = StaticSnowBindings.Find(StaticSnowKey(LandblockWord, PlacementId));
	if (!Binding || !Binding->Component.IsValid()) { return false; }
	const uint8 ClampedMode = static_cast<uint8>(FMath::Clamp<int32>(Mode, 0, 2));
	const float ClampedHistory = FMath::Clamp(History, 0.0f, 1.0f);
	if (Binding->Mode == ClampedMode && FMath::IsNearlyEqual(Binding->History, ClampedHistory, 1.0f / 255.0f))
	{
		return true;
	}
	if (UInstancedStaticMeshComponent* Hism =
		Cast<UInstancedStaticMeshComponent>(Binding->Component.Get());
		Hism && Binding->InstanceIndex >= 0)
	{
		Hism->SetCustomDataValue(Binding->InstanceIndex, 0, ClampedHistory, false);
		Hism->SetCustomDataValue(Binding->InstanceIndex, 1, static_cast<float>(ClampedMode), true);
	}
	else
	{
		bool bWrote = false;
		for (const TWeakObjectPtr<UMaterialInstanceDynamic>& WeakMID : Binding->MaterialInstances)
		{
			if (UMaterialInstanceDynamic* MID = WeakMID.Get())
			{
				MID->SetScalarParameterValue(TEXT("SurfaceSnowHistory"), ClampedHistory);
				MID->SetScalarParameterValue(TEXT("SurfaceSnowHistoryMode"), static_cast<float>(ClampedMode));
				bWrote = true;
			}
		}
		if (!bWrote) { return false; }
	}
	Binding->History = ClampedHistory;
	Binding->Mode = ClampedMode;
	return true;
}

bool UAcWorldStreamer::GetStaticSurfaceSnowPlacementChanges(uint64& InOutRevision,
	bool& bOutFullSnapshot, TArray<FAcStaticSnowPlacementSample>& OutUpserts,
	TArray<uint64>& OutRemovedKeys)
{
	if (InOutRevision == StaticSnowBindingsRevision) { return false; }
	bOutFullSnapshot = InOutRevision != StaticSnowDeltaBaseRevision;
	OutUpserts.Reset();
	OutRemovedKeys.Reset();
	auto AddSample = [&OutUpserts](uint64 Key, const FAcStaticSnowBinding& Binding)
	{
		FAcStaticSnowPlacementSample& Sample = OutUpserts.AddDefaulted_GetRef();
		Sample.Key = Key;
		Sample.StableGroupKey = Binding.StableGroupKey;
		Sample.StreamGeneration = Binding.StreamGeneration;
		Sample.LandblockWord = static_cast<uint32>(Key >> 32);
		Sample.PlacementId = static_cast<uint32>(Key);
		Sample.GroupPlacementCount = Binding.GroupPlacementCount;
		Sample.SpatialKind = Binding.SpatialKind;
		Sample.AcLocalOrigin = Binding.AcLocalOrigin;
		Sample.OrientationRetention = Binding.OrientationRetention;
		Sample.ResponseRetention = Binding.ResponseRetention;
	};
	if (bOutFullSnapshot)
	{
		OutUpserts.Reserve(StaticSnowBindings.Num());
		for (const TPair<uint64, FAcStaticSnowBinding>& Pair : StaticSnowBindings)
		{
			if (Pair.Value.Component.IsValid()) { AddSample(Pair.Key, Pair.Value); }
		}
	}
	else
	{
		TArray<uint64> ChangedKeys = StaticSnowChangedKeys.Array();
		ChangedKeys.Sort();
		OutUpserts.Reserve(ChangedKeys.Num());
		for (const uint64 Key : ChangedKeys)
		{
			const FAcStaticSnowBinding* Binding = StaticSnowBindings.Find(Key);
			if (Binding && Binding->Component.IsValid()) { AddSample(Key, *Binding); }
			else { OutRemovedKeys.Add(Key); }
		}
		TArray<uint64> RemovedKeys = StaticSnowRemovedKeys.Array();
		OutRemovedKeys.Append(RemovedKeys);
	}
	OutUpserts.Sort([](const FAcStaticSnowPlacementSample& A,
		const FAcStaticSnowPlacementSample& B) { return A.Key < B.Key; });
	OutRemovedKeys.Sort();
	InOutRevision = StaticSnowBindingsRevision;
	StaticSnowDeltaBaseRevision = StaticSnowBindingsRevision;
	StaticSnowChangedKeys.Reset();
	StaticSnowRemovedKeys.Reset();
	return true;
}

bool UAcWorldStreamer::GetBiomeOriginalMotionBindings(uint64& InOutRevision,
	TArray<FBiomeOriginalMotionBindingV1>& OutBindings) const
{
	if (InOutRevision == StaticSnowBindingsRevision) { return false; }
	OutBindings.Reset();
	TSet<uint64> SeenGroups;
	for (const TPair<uint64, FAcStaticSnowBinding>& Pair : StaticSnowBindings)
	{
		const FAcStaticSnowBinding& Source = Pair.Value;
		UMeshComponent* Component = Source.Component.Get();
		UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Component);
		if (!Component || !Static || !Static->GetStaticMesh() || Source.StableGroupKey == 0 ||
			Source.StreamGeneration == 0 || SeenGroups.Contains(Source.StableGroupKey))
		{
			continue;
		}
		const FBoxSphereBounds Bounds = Component->Bounds;
		if (Bounds.Origin.ContainsNaN() || Bounds.BoxExtent.ContainsNaN() ||
			!FMath::IsFinite(Bounds.SphereRadius) || Bounds.SphereRadius <= 0.0f)
		{
			continue;
		}
		SeenGroups.Add(Source.StableGroupKey);
		FBiomeOriginalMotionBindingV1& Binding = OutBindings.AddDefaulted_GetRef();
		Binding.StableGroupKey = Source.StableGroupKey;
		Binding.StreamGeneration = Source.StreamGeneration;
		Binding.LandblockWord = static_cast<uint32>(Pair.Key >> 32);
		Binding.OriginalComponentIdentity = Component->GetUniqueID();
		Binding.Component = Component;
		Binding.Mesh = Static->GetStaticMesh();
		Binding.Bounds = Bounds;
	}
	OutBindings.Sort([](const FBiomeOriginalMotionBindingV1& A,
		const FBiomeOriginalMotionBindingV1& B)
	{
		if (A.LandblockWord != B.LandblockWord) { return A.LandblockWord < B.LandblockWord; }
		return A.StableGroupKey < B.StableGroupKey;
	});
	InOutRevision = StaticSnowBindingsRevision;
	return true;
}

bool UAcWorldStreamer::SetBiomeOriginalMotion(
	const FBiomeOriginalMotionBindingV1& Binding, float Strength, float Archetype)
{
	if (!Binding.IsValid() || !FMath::IsFinite(Strength) || !FMath::IsFinite(Archetype))
	{
		return false;
	}
	for (const TPair<uint64, FAcStaticSnowBinding>& Pair : StaticSnowBindings)
	{
		const FAcStaticSnowBinding& Current = Pair.Value;
		UMeshComponent* Component = Current.Component.Get();
		if (Current.StableGroupKey != Binding.StableGroupKey ||
			Current.StreamGeneration != Binding.StreamGeneration ||
			Component != Binding.Component.Get() || !Component ||
			Component->GetUniqueID() != Binding.OriginalComponentIdentity)
		{
			continue;
		}
		for (const TWeakObjectPtr<UMaterialInstanceDynamic>& WeakMID : Current.MaterialInstances)
		{
			if (UMaterialInstanceDynamic* MID = WeakMID.Get())
			{
				MID->SetScalarParameterValue(TEXT("BiomeMotionStrength"),
					FMath::Clamp(Strength, 0.0f, 1.0f));
				MID->SetScalarParameterValue(TEXT("BiomeMotionArchetype"),
					FMath::Clamp(Archetype, 0.0f, 1.0f));
			}
		}
		return true;
	}
	return false;
}

void UAcWorldStreamer::PopulateStaticSnowPlacement(FAcStaticSnowBinding& Binding,
	uint32 LandblockWord, const FTransform& WorldTransform) const
{
	FVector AbsoluteCm = WorldTransform.GetLocation();
	if (const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr)
	{
		AbsoluteCm += FVector(World->OriginLocation);
	}
	const float WorldAcX = AbsoluteCm.X / AcUtil::AcToUe;
	const float WorldAcY = -AbsoluteCm.Y / AcUtil::AcToUe;
	const float BlockX = static_cast<float>((LandblockWord >> 8) & 0xff);
	const float BlockY = static_cast<float>(LandblockWord & 0xff);
	Binding.AcLocalOrigin = FVector(
		FMath::Clamp(WorldAcX - BlockX * AcUtil::AcLandblockMeters,
			0.0f, AcUtil::AcLandblockMeters - KINDA_SMALL_NUMBER),
		FMath::Clamp(WorldAcY - BlockY * AcUtil::AcLandblockMeters,
			0.0f, AcUtil::AcLandblockMeters - KINDA_SMALL_NUMBER),
		0.0f);
	Binding.OrientationRetention = FMath::Clamp(
		WorldTransform.GetUnitAxis(EAxis::Z).Z, 0.0f, 1.0f);
}

void UAcWorldStreamer::AddStaticSnowBinding(uint32 LandblockWord, uint32 PlacementId,
	FAcStaticSnowBinding&& Binding)
{
	if (PlacementId == 0) { return; }
	const uint64 Key = StaticSnowKey(LandblockWord, PlacementId);
	StaticSnowBindings.Add(Key, MoveTemp(Binding));
	StaticSnowChangedKeys.Add(Key);
	StaticSnowRemovedKeys.Remove(Key);
	PublishStaticSnowBindingsChange();
}

void UAcWorldStreamer::CommitStaticSnowBindings(
	TMap<uint64, FAcStaticSnowBinding>& Bindings)
{
	if (Bindings.IsEmpty()) { return; }
	for (TPair<uint64, FAcStaticSnowBinding>& Pair : Bindings)
	{
		StaticSnowBindings.Add(Pair.Key, MoveTemp(Pair.Value));
		StaticSnowChangedKeys.Add(Pair.Key);
		StaticSnowRemovedKeys.Remove(Pair.Key);
	}
	Bindings.Reset();
	PublishStaticSnowBindingsChange();
}

void UAcWorldStreamer::PublishStaticSnowBindingsChange()
{
	++StaticSnowBindingsRevision;
	if (StaticSnowBindingsRevision == 0) { StaticSnowBindingsRevision = 1; }
}

uint64 UAcWorldStreamer::AllocateStaticSnowStreamGeneration()
{
	checkf(NextStaticSnowStreamGeneration != 0,
		TEXT("static snow stream generation exhausted"));
	return NextStaticSnowStreamGeneration++;
}

void UAcWorldStreamer::BindStaticSurfaceSnow(UMeshComponent* Mesh, uint32 LandblockWord,
	uint32 PlacementId)
{
	if (!Mesh) { return; }
	FAcStaticSnowBinding Binding;
	Binding.Component = Mesh;
	Binding.Mode = PlacementId != 0 ? 1 : 0;
	Binding.StableGroupKey = StaticSnowKey(LandblockWord, PlacementId);
	Binding.StreamGeneration = AllocateStaticSnowStreamGeneration();
	Binding.GroupPlacementCount = PlacementId != 0 ? 1 : 0;
	Binding.SpatialKind = EAcStaticSnowSpatialKindV1::StaticComponent;
	PopulateStaticSnowPlacement(Binding, LandblockWord, Mesh->GetComponentTransform());
	AddStaticSnowMaterials(*Mesh, Binding);
	if (PlacementId != 0 && Binding.MaterialInstances.Num() > 0)
	{
		AddStaticSnowBinding(LandblockWord, PlacementId, MoveTemp(Binding));
	}
}

void UAcWorldStreamer::AddStaticSnowMaterials(UMeshComponent& Mesh, FAcStaticSnowBinding& Binding)
{
	for (int32 Slot = 0; Slot < Mesh.GetNumMaterials(); ++Slot)
	{
		// Never flatten a transient dissolve override into this per-placement binding: see
		// ResolveStableSurfaceSource. Its parent is a dissolve master, so the flattening below would
		// leave the mesh wearing a frozen fade with no albedo under it.
		UMaterialInterface* Current = ResolveStableSurfaceSource(Mesh.GetMaterial(Slot));
		if (!Current) { continue; }
		// ApplySurfaceWeatherMaterials normally leaves a cached runtime MID in this slot. UE does
		// not permit a MID to parent another MID. Flatten the per-placement instance onto the
		// wrapper's legal material/MIC parent, then copy every runtime override so source textures,
		// palette/override state, coverage, and response parameters survive intact.
		UMaterialInterface* ValidParent = Current;
		UMaterialInstanceDynamic* WeatherMID = Cast<UMaterialInstanceDynamic>(Current);
		if (WeatherMID && WeatherMID->Parent) { ValidParent = WeatherMID->Parent; }
		if (Cast<UMaterialInstanceDynamic>(ValidParent))
		{
			UE_LOG(LogAcWorldStream, Error,
				TEXT("AC surface snow: refusing nested MID parent on slot %d of %s"),
				Slot, *GetNameSafe(&Mesh));
			continue;
		}
		UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(ValidParent, this);
		if (!MID) { continue; }
		if (WeatherMID) { MID->CopyParameterOverrides(WeatherMID); }
		// A part joining a live binding takes the placement's current history.
		MID->SetScalarParameterValue(TEXT("SurfaceSnowHistory"), Binding.History);
		MID->SetScalarParameterValue(TEXT("SurfaceSnowHistoryMode"), static_cast<float>(Binding.Mode));
		Mesh.SetMaterial(Slot, MID);
		Binding.MaterialInstances.Add(MID);
		UMaterialInterface* OriginalSource = Current;
		if (const TWeakObjectPtr<UMaterialInterface>* Original =
			SurfaceWeatherSourceByWrapper.Find(Current); Original && Original->IsValid())
		{
			OriginalSource = Original->Get();
		}
		SurfaceWeatherSourceByWrapper.Add(MID, OriginalSource);
		SurfaceWeatherSourceRoots.AddUnique(OriginalSource);
		// The per-placement wrapper keeps the shared wrapper's key (but stays out of the shared
		// cache), so shader tier changes and the coverage debug override reach it (issue #2701).
		if (const FAcWeatherMaterialKey* Key = SurfaceWeatherKeyByWrapper.Find(Current))
		{
			const FAcWeatherMaterialKey SharedKey = *Key; // Add may reallocate the map Key points into
			SurfaceWeatherKeyByWrapper.Add(MID, SharedKey);
		}
	}
}

void UAcWorldStreamer::RemoveStaticSnowBindings(uint32 LandblockWord,
	EAcStaticSnowSpatialKindV1 SpatialKind)
{
	TSet<uint32> Words;
	Words.Add(LandblockWord);
	RemoveStaticSnowBindings(Words, SpatialKind);
}

void UAcWorldStreamer::RemoveStaticSnowBindings(const TSet<uint32>& LandblockWords,
	EAcStaticSnowSpatialKindV1 SpatialKind)
{
	if (LandblockWords.IsEmpty()) { return; }
	int32 Removed = 0;
	for (auto It = StaticSnowBindings.CreateIterator(); It; ++It)
	{
		if (LandblockWords.Contains(static_cast<uint32>(It.Key() >> 32)) &&
			It.Value().SpatialKind == SpatialKind)
		{
			StaticSnowChangedKeys.Remove(It.Key());
			StaticSnowRemovedKeys.Add(It.Key());
			It.RemoveCurrent();
			++Removed;
		}
	}
	if (Removed > 0)
	{
		PublishStaticSnowBindingsChange();
	}
}
