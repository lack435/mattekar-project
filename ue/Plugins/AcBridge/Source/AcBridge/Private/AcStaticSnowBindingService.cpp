#include "AcStaticSnowBindingService.h"

#include "AcWorldStreamer.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"

bool UAcStaticSnowBindingService::SetHistory(uint32 LandblockWord, uint32 PlacementId,
	float History, uint8 Mode)
{
	if (PlacementId == 0) { return false; }
	FAcStaticSnowBinding* Binding = Bindings.Find(UAcWorldStreamer::StaticSnowKey(LandblockWord, PlacementId));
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
		const auto Write = [Binding, ClampedHistory, ClampedMode](UInstancedStaticMeshComponent& Mesh)
		{
			Mesh.SetCustomDataValue(Binding->InstanceIndex, 0, ClampedHistory, false);
			Mesh.SetCustomDataValue(Binding->InstanceIndex, 1, static_cast<float>(ClampedMode), true);
		};
		Write(*Hism);
		if (const TArray<TWeakObjectPtr<UInstancedStaticMeshComponent>>* Parts = InstancedFollowers.Find(Hism))
		{
			for (const TWeakObjectPtr<UInstancedStaticMeshComponent>& Part : *Parts)
			{
				if (UInstancedStaticMeshComponent* Mesh = Part.Get()) { Write(*Mesh); }
			}
		}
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

bool UAcStaticSnowBindingService::GetPlacementChanges(uint64& InOutRevision,
	bool& bOutFullSnapshot, TArray<FAcStaticSnowPlacementSample>& OutUpserts,
	TArray<uint64>& OutRemovedKeys)
{
	if (InOutRevision == Revision) { return false; }
	bOutFullSnapshot = InOutRevision != DeltaBaseRevision;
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
		Sample.WinterRestingFloor = Binding.WinterRestingFloor;
		Sample.ShoreSite = Binding.ShoreSite;
	};
	if (bOutFullSnapshot)
	{
		OutUpserts.Reserve(Bindings.Num());
		for (const TPair<uint64, FAcStaticSnowBinding>& Pair : Bindings)
		{
			if (Pair.Value.Component.IsValid()) { AddSample(Pair.Key, Pair.Value); }
		}
	}
	else
	{
		TArray<uint64> SortedChangedKeys = ChangedKeys.Array();
		SortedChangedKeys.Sort();
		OutUpserts.Reserve(SortedChangedKeys.Num());
		for (const uint64 Key : SortedChangedKeys)
		{
			const FAcStaticSnowBinding* Binding = Bindings.Find(Key);
			if (Binding && Binding->Component.IsValid()) { AddSample(Key, *Binding); }
			else { OutRemovedKeys.Add(Key); }
		}
		TArray<uint64> RemovedKeyArray = RemovedKeys.Array();
		OutRemovedKeys.Append(RemovedKeyArray);
	}
	OutUpserts.Sort([](const FAcStaticSnowPlacementSample& A,
		const FAcStaticSnowPlacementSample& B) { return A.Key < B.Key; });
	OutRemovedKeys.Sort();
	InOutRevision = Revision;
	DeltaBaseRevision = Revision;
	ChangedKeys.Reset();
	RemovedKeys.Reset();
	return true;
}

bool UAcStaticSnowBindingService::GetBiomeOriginalMotionBindings(uint64& InOutRevision,
	TArray<FBiomeOriginalMotionBindingV1>& OutBindings) const
{
	if (InOutRevision == Revision) { return false; }
	OutBindings.Reset();
	TSet<uint64> SeenGroups;
	for (const TPair<uint64, FAcStaticSnowBinding>& Pair : Bindings)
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
	InOutRevision = Revision;
	return true;
}

bool UAcStaticSnowBindingService::SetBiomeOriginalMotion(
	const FBiomeOriginalMotionBindingV1& Binding, float Strength, float Archetype)
{
	if (!Binding.IsValid() || !FMath::IsFinite(Strength) || !FMath::IsFinite(Archetype))
	{
		return false;
	}
	for (const TPair<uint64, FAcStaticSnowBinding>& Pair : Bindings)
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

void UAcStaticSnowBindingService::Add(uint32 LandblockWord, uint32 PlacementId,
	FAcStaticSnowBinding&& Binding)
{
	if (PlacementId == 0) { return; }
	const uint64 Key = UAcWorldStreamer::StaticSnowKey(LandblockWord, PlacementId);
	Store(Key, MoveTemp(Binding));
	PublishChange();
}

void UAcStaticSnowBindingService::Store(uint64 Key, FAcStaticSnowBinding&& Binding)
{
	if (Binding.InstanceIndex == INDEX_NONE)
	{
		KeyByComponent.Add(Binding.Component, Key);
	}
	Bindings.Add(Key, MoveTemp(Binding));
	ChangedKeys.Add(Key);
	RemovedKeys.Remove(Key);
}

void UAcStaticSnowBindingService::Commit(
	TMap<uint64, FAcStaticSnowBinding>& InBindings)
{
	if (InBindings.IsEmpty()) { return; }
	for (TPair<uint64, FAcStaticSnowBinding>& Pair : InBindings)
	{
		Store(Pair.Key, MoveTemp(Pair.Value));
	}
	InBindings.Reset();
	PublishChange();
}

void UAcStaticSnowBindingService::PublishChange()
{
	++Revision;
	if (Revision == 0) { Revision = 1; }
}

uint64 UAcStaticSnowBindingService::AllocateStreamGeneration()
{
	checkf(NextStreamGeneration != 0,
		TEXT("static snow stream generation exhausted"));
	return NextStreamGeneration++;
}

void UAcStaticSnowBindingService::Remove(const TSet<uint32>& LandblockWords,
	EAcStaticSnowSpatialKindV1 SpatialKind)
{
	if (LandblockWords.IsEmpty()) { return; }
	int32 Removed = 0;
	for (auto It = Bindings.CreateIterator(); It; ++It)
	{
		if (LandblockWords.Contains(static_cast<uint32>(It.Key() >> 32)) &&
			It.Value().SpatialKind == SpatialKind)
		{
			ChangedKeys.Remove(It.Key());
			RemovedKeys.Add(It.Key());
			// The component may have been bound again under another placement since.
			if (KeyByComponent.FindRef(It.Value().Component) == It.Key())
			{
				KeyByComponent.Remove(It.Value().Component);
			}
			It.RemoveCurrent();
			++Removed;
		}
	}
	if (Removed > 0)
	{
		PublishChange();
	}
}

void UAcStaticSnowBindingService::RefreshMaterialInstances()
{
	for (TPair<uint64, FAcStaticSnowBinding>& Pair : Bindings)
	{
		FAcStaticSnowBinding& Binding = Pair.Value;
		UMeshComponent* Component = Binding.Component.Get();
		// An instanced placement's snow rides its per-instance data, not its materials.
		if (!Component || (Cast<UInstancedStaticMeshComponent>(Component) && Binding.InstanceIndex != INDEX_NONE)) { continue; }
		Binding.MaterialInstances.Reset();
		auto Collect = [&Binding](const UMeshComponent& Mesh)
		{
			for (int32 Slot = 0; Slot < Mesh.GetNumMaterials(); ++Slot)
			{
				if (UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Mesh.GetMaterial(Slot)))
				{
					Binding.MaterialInstances.Add(MID);
				}
			}
		};
		Collect(*Component);
		// The parts drawn in its place wear the placement's snow too (JoinPlacementSnow).
		for (const TWeakObjectPtr<UMeshComponent>& Follower : Binding.Followers)
		{
			if (const UMeshComponent* Mesh = Follower.Get()) { Collect(*Mesh); }
		}
	}
}

void UAcStaticSnowBindingService::SetWinterRestingFloor(const UMeshComponent& Source, float Floor)
{
	const float Clamped = FMath::Clamp(Floor, 0.0f, 1.0f);
	bool bChanged = false;
	// An instanced component carries one binding per instance: every one rests under the floor.
	for (TPair<uint64, FAcStaticSnowBinding>& Pair : Bindings)
	{
		if (Pair.Value.Component.Get() != &Source || Pair.Value.WinterRestingFloor == Clamped) { continue; }
		Pair.Value.WinterRestingFloor = Clamped;
		ChangedKeys.Add(Pair.Key);
		bChanged = true;
	}
	if (bChanged) { PublishChange(); }
}

FAcStaticSnowBinding* UAcStaticSnowBindingService::FindBindingForComponent(const UMeshComponent& Source)
{
	const uint64* Key = KeyByComponent.Find(const_cast<UMeshComponent*>(&Source));
	FAcStaticSnowBinding* Binding = Key ? Bindings.Find(*Key) : nullptr;
	return Binding && Binding->Component.Get() == &Source ? Binding : nullptr;
}

bool UAcStaticSnowBindingService::AddInstancedFollower(const UInstancedStaticMeshComponent& Source,
	UInstancedStaticMeshComponent& Part)
{
	const int32 Stride = Source.NumCustomDataFloats;
	const int32 Count = Source.GetInstanceCount();
	if (Stride < 2 || Part.GetInstanceCount() != Count || Source.PerInstanceSMCustomData.Num() < Count * Stride)
	{
		return false;
	}
	for (auto It = InstancedFollowers.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid()) { It.RemoveCurrent(); }
	}
	TArray<TWeakObjectPtr<UInstancedStaticMeshComponent>>& Parts = InstancedFollowers.FindOrAdd(
		const_cast<UInstancedStaticMeshComponent*>(&Source));
	Parts.RemoveAll([](const TWeakObjectPtr<UInstancedStaticMeshComponent>& Old) { return !Old.IsValid(); });
	Parts.AddUnique(&Part);
	Part.SetNumCustomDataFloats(2);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Part.SetCustomData(Index, MakeArrayView(&Source.PerInstanceSMCustomData[Index * Stride], 2), Index == Count - 1);
	}
	return true;
}

void UAcStaticSnowBindingService::CollectMaterialInstances(
	TSet<UMaterialInstanceDynamic*>& OutMaterialInstances) const
{
	for (const TPair<uint64, FAcStaticSnowBinding>& Pair : Bindings)
	{
		for (const TWeakObjectPtr<UMaterialInstanceDynamic>& MID : Pair.Value.MaterialInstances)
		{
			if (UMaterialInstanceDynamic* Valid = MID.Get()) { OutMaterialInstances.Add(Valid); }
		}
	}
}

void UAcStaticSnowBindingService::ForgetDelta()
{
	ChangedKeys.Reset();
	RemovedKeys.Reset();
	DeltaBaseRevision = MAX_uint64;
}

void UAcStaticSnowBindingService::Reset()
{
	Bindings.Empty();
	KeyByComponent.Empty();
	InstancedFollowers.Empty();
	PublishChange();
	ForgetDelta();
}

void UAcStaticSnowBindingService::ResetSession()
{
	Bindings.Reset();
	KeyByComponent.Reset();
	InstancedFollowers.Reset();
	PublishChange();
	ForgetDelta();
}
