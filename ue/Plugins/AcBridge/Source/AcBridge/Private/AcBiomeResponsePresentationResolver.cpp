#include "AcBiomeResponsePresentationResolver.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "AcAssetLibrary.h"
#include "AcBiomeDressingCustomData.h"
#include "AcBiomeMotionResolver.h"
#include "AcBiomeSurfaceResponse.h"
#include "AcEnvironmentInteractionDomain.h"
#include "AcObjectMirror.h"
#include "AcSpellGroundDomain.h"
#include "AcSurfaceResponseDomain.h"
#include "AcWorldStreamer.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SkinnedMeshComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "MattekarPlayerSettings.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Util/AcFrameMath.h"
#include "Util/AcManifest.h"

static constexpr int32 MaximumResponseHistoryInstancesPerTick = 256;
static constexpr int32 MaximumResponseHistoryGroupsPerTick = 32;
static TAutoConsoleVariable<int32> CVarRestingPress(TEXT("ac.biome.RestingPress"), 1,
	TEXT("Bend ground cover around objects resting outdoors (#2827): 1 on, 0 off (the grass eases back up)."));
static TAutoConsoleVariable<int32> CVarCharacterPress(TEXT("ac.biome.CharacterPress"), 1,
	TEXT("Part ground cover around the player and nearby creatures moving through it (#2833): 1 on, 0 off."));

void UAcBiomeResponsePresentationResolver::Initialize(
	UAcSurfaceResponseDomain* InSurfaceResponse,
	UAcEnvironmentInteractionDomain* InEnvironmentInteraction,
	UAcBiomeMotionResolver* InMotionResolver,
	UAcWorldStreamer* InStreamer,
	UAcAssetLibrary* InAssets,
	const UAcObjectMirror* InObjectMirror,
	const UAcSpellGroundDomain* InSpellGround)
{
	SurfaceResponse = InSurfaceResponse;
	EnvironmentInteraction = InEnvironmentInteraction;
	MotionResolver = InMotionResolver;
	Streamer = InStreamer;
	Assets = InAssets;
	ObjectMirror = InObjectMirror;
	SpellGround = InSpellGround;
}

void UAcBiomeResponsePresentationResolver::Shutdown()
{
	SurfaceResponse = nullptr;
	EnvironmentInteraction = nullptr;
	MotionResolver = nullptr;
	Streamer = nullptr;
	Assets = nullptr;
	ObjectMirror = nullptr;
	SpellGround = nullptr;
}

void UAcBiomeResponsePresentationResolver::BeginArtifact(
	const FAcBiomeArtifactGenerationV2& Generation)
{
	ResponseArtifactGeneration = Generation;
	SurfaceResponseRegistry.BeginArtifact(ResponseArtifactGeneration);
}

void UAcBiomeResponsePresentationResolver::AdvanceRuntimeGeneration(uint64 RuntimeGeneration)
{
	if (ResponseArtifactGeneration.IsValid() && RuntimeGeneration != 0)
	{
		ResponseArtifactGeneration.RuntimeGeneration = RuntimeGeneration;
		SurfaceResponseRegistry.AdvanceRuntimeGeneration(RuntimeGeneration);
	}
}

uint64 UAcBiomeResponsePresentationResolver::MakeResponseGroupKey(
	uint32 Landblock, const UAcBiomeDressingDomain::FGroupPlan& Group)
{
	if (!Group.Binding)
	{
		return 0;
	}
	uint64 Key = AcMakeBiomeResponseGroupKey(Landblock, Group.ZoneId, Group.Layer,
		Group.Binding->SpeciesKey, Group.ResponseClass);
	// A lawn clump group shares its source species' key fields with the plain tufts, so it is
	// keyed apart; otherwise the duplicate registration fails and drops the whole landblock.
	if (Group.ClumpVariant != INDEX_NONE)
	{
		Key ^= 0xC2B2AE3D27D4EB4Full * static_cast<uint64>(Group.ClumpVariant + 1);
	}
	// Alternate shapes have their own components and response handles. Shape
	// zero preserves the existing species key, including unvaried species.
	Key ^= 0x165667B19E3779F9ull * static_cast<uint64>(Group.ShapeIndex);
	if (Group.WindCell == INDEX_NONE)
	{
		return Key != 0 ? Key : 1;
	}
	// A group split into wind cells (issue #1604) is one response group per cell; whole groups
	// keep their established key.
	const uint64 Cell = Key ^ (0x9E3779B97F4A7C15ull * static_cast<uint64>(Group.WindCell + 1));
	return Cell != 0 ? Cell : 0xB10E000000000002ull;
}

void UAcBiomeResponsePresentationResolver::UpdateContactDemand(bool bActive, bool bReducedMotion)
{
	if (!EnvironmentInteraction) { ContactDemandLease = {}; return; }
	if (!bActive || bReducedMotion)
	{
		if (ContactDemandLease.IsValid())
		{
			if (!EnvironmentInteraction->ReleaseDemand(ContactDemandLease))
			{
				const FEnvironmentContactDemandLeaseV1 Current =
					EnvironmentInteraction->AcquireDemand(TEXT("BiomeDressing"), {});
				EnvironmentInteraction->ReleaseDemand(Current);
			}
			ContactDemandLease = {};
		}
		return;
	}
	FEnvironmentContactDemandV1 Demand;
	Demand.bPlayerBodySweep = true;
	Demand.bCreatureBodySweeps = true;
	Demand.CreatureRadiusCm = 2400.0f;
	Demand.CreatureCount = FAcBiomeDeformationFieldV1::MaxCreatureStampsPerFrame;
	if (ContactDemandLease.IsValid())
	{
		FEnvironmentContactDemandLeaseV1 Refreshed;
		if (EnvironmentInteraction->RefreshDemand(ContactDemandLease, Demand, Refreshed))
		{
			ContactDemandLease = Refreshed;
			return;
		}
	}
	ContactDemandLease = EnvironmentInteraction->AcquireDemand(TEXT("BiomeDressing"), Demand);
}

void UAcBiomeResponsePresentationResolver::RefreshOriginalMotionBindings(
	const FAcBiomeDressingArtifact* Artifact, EAcBiomeDressingQuality Quality)
{
	if (MotionResolver)
	{
		MotionResolver->RefreshOriginalMotionBindings(Streamer, Artifact, Quality);
	}
}

void UAcBiomeResponsePresentationResolver::ReleaseOriginalMotionBindings()
{
	if (MotionResolver) { MotionResolver->ReleaseOriginalMotionBindings(Streamer); }
}

void UAcBiomeResponsePresentationResolver::WriteBiomeMotionDrivers(UWorld* World)
{
	if (!MotionResolver)
	{
		return;
	}
	// Resting presses fill their slots nearest the main camera, which the wind fade measures from too.
	FVector ViewAbsoluteCm{FVector::ZeroVector};
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	if (Controller && Controller->PlayerCameraManager)
	{
		ViewAbsoluteCm = Controller->PlayerCameraManager->GetCameraLocation() + FVector(World->OriginLocation);
	}
	// The characters' parting presses replace the contact nudge (#2833): that nudge followed the stepped
	// contact sample, so grass at the edge of its radius flickered as a character grazed it.
	MotionResolver->WriteBiomeMotionDrivers(World, Assets ? Assets->BiomeMotionMPC : nullptr,
		DeformationField, RestingPress, ViewAbsoluteCm, CVarCharacterPress.GetValueOnGameThread() == 0,
		SurfaceResponse ? SurfaceResponse->GetWinterFootprints() : nullptr, SpellGround);
}

bool UAcBiomeResponsePresentationResolver::RegisterResponseGroups(
	uint32 Landblock, const UAcBiomeDressingDomain::FPendingBlock& Pending,
	UAcBiomeDressingDomain::FCommittedBlock& Block, FString& OutError)
{
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(AcBiome_RegisterResponseGroups);
	OutError.Reset();
	if (!ResponseArtifactGeneration.IsValid())
	{
		OutError = TEXT("biome response artifact identity is unavailable");
		return false;
	}
	Block.ResponseStreamGeneration = NextResponseStreamGeneration++;
	checkf(NextResponseStreamGeneration != 0,
		TEXT("biome response stream generation exhausted"));
	for (int32 Index = 0; Index < Pending.Groups.Num(); ++Index)
	{
		const UAcBiomeDressingDomain::FGroupPlan& Group = Pending.Groups[Index];
		UAcBiomeDressingDomain::FCommittedBlock::FResponseGroup Response;
		Response.Component = Pending.Components[Index];
		Response.StableGroupKey = MakeResponseGroupKey(Landblock, Group);
		Response.ResponseClass = Group.ResponseClass;
		if (Group.ResponseClass == EAcBiomeResponseClass::MicroAggregate)
		{
			// MicroAggregate history is one value per HISM group. Registering every dense
			// grass identity would consume the response/spatial placement budgets after a
			// single landblock without adding any response resolution.
			Response.PlacementKeys.Add(Group.Placements[0].PlacementKey);
		}
		else
		{
			for (const FAcBiomeDressingPlacement& Placement : Group.Placements)
			{
				Response.PlacementKeys.Add(Placement.PlacementKey);
			}
		}
		Response.PlacementKeys.Sort();
		const FAcBiomeDressingPlacement& Sample = Group.Placements[0];
		const double BlockCm = static_cast<double>(AcUtil::AcLandblockMeters * AcUtil::AcToUe);
		Response.SampleAbsoluteCm = FVector(
			static_cast<double>((Landblock >> 8) & 0xFFu) * BlockCm + Sample.LocalXcm,
			-(static_cast<double>(Landblock & 0xFFu) * BlockCm + Sample.LocalYcm),
			Sample.LocalZcm);

		FBiomeSurfaceResponseRegistrationV1 Registration;
		Registration.Artifact = ResponseArtifactGeneration;
		Registration.StableGroupKey = Response.StableGroupKey;
		Registration.LandblockWord = Landblock;
		Registration.StreamGeneration = Block.ResponseStreamGeneration;
		Registration.PresentationGeneration =
			SurfaceResponseRegistry.GetPresentationGeneration();
		Registration.EnvironmentStateGeneration =
			SurfaceResponseRegistry.GetEnvironmentStateGeneration();
		Registration.ResponseClass = Response.ResponseClass;
		Registration.CustomDataFloatCount = BiomeCustomDataFloats;
		Registration.PlacementKeys = Response.PlacementKeys;
		const uint64 CapRejectsBefore = SurfaceResponseRegistry.GetStatus().RegistrationCapRejectCount;
		if (!SurfaceResponseRegistry.Register(Registration, Response.SurfaceHandle, OutError))
		{
			if (SurfaceResponseRegistry.GetStatus().RegistrationCapRejectCount != CapRejectsBefore)
			{
				// A full table is pressure, not a broken block: the group draws with a neutral
				// response and RefreshResponseRegistrations registers it once capacity frees.
				OutError.Reset();
				Block.ResponseGroups.Add(MoveTemp(Response));
				continue;
			}
			for (auto& Added : Block.ResponseGroups)
			{
				SurfaceResponseRegistry.Unregister(Added.SurfaceHandle);
			}
			Block.ResponseGroups.Reset();
			return false;
		}
		Block.ResponseGroups.Add(MoveTemp(Response));
	}
	return true;
}

void UAcBiomeResponsePresentationResolver::RefreshResponseRegistrations(
	TMap<uint32, UAcBiomeDressingDomain::FCommittedBlock>& Blocks)
{
	DrainPendingSpatialUnregisters();
	const FAcEnvironmentPresentationState Environment = SurfaceResponse
		? SurfaceResponse->GetEnvironmentPresentationState() : FAcEnvironmentPresentationState{};
	const bool bSpatialAvailable = SurfaceResponse && Environment.bSpatialServicesValid;
	// Groups a full table deferred retry here every tick. The caps are checked before Register so
	// a long deferred list costs no failed registrations: a full group table skips them all, and
	// a group too large for the free placement slots skips only itself.
	using FRegistry = FAcBiomeSurfaceResponseRegistryV1;
	for (auto& Pair : Blocks)
	{
		UAcBiomeDressingDomain::FCommittedBlock& Block = Pair.Value;
		for (auto& Group : Block.ResponseGroups)
		{
			if (!Group.SurfaceHandle.IsValid())
			{
				const FAcBiomeSurfaceResponseStatusV1& Status = SurfaceResponseRegistry.GetStatus();
				if (Status.RegisteredGroupCount >= FRegistry::MaxRegisteredGroups ||
					static_cast<uint32>(Group.PlacementKeys.Num()) >
						FRegistry::MaxRegisteredPlacements - Status.RegisteredPlacementCount)
				{
					continue;
				}
				FBiomeSurfaceResponseRegistrationV1 Registration;
				Registration.Artifact = ResponseArtifactGeneration;
				Registration.StableGroupKey = Group.StableGroupKey;
				Registration.LandblockWord = Pair.Key;
				Registration.StreamGeneration = Block.ResponseStreamGeneration;
				// The table's own generations, as RegisterResponseGroups stamps them: the
				// environment's may be 0, which UpdateResponsePresentation begins as 1.
				Registration.PresentationGeneration = SurfaceResponseRegistry.GetPresentationGeneration();
				Registration.EnvironmentStateGeneration = SurfaceResponseRegistry.GetEnvironmentStateGeneration();
				Registration.ResponseClass = Group.ResponseClass;
				Registration.CustomDataFloatCount = BiomeCustomDataFloats;
				Registration.PlacementKeys = Group.PlacementKeys;
				FString Error;
				if (!SurfaceResponseRegistry.Register(
						Registration, Group.SurfaceHandle, Error))
				{
					continue;
				}
			}
			if (!bSpatialAvailable || Group.SpatialHandle.IsValid()) { continue; }
			FAcEnvironmentSpatialRegistrationV1 Spatial;
			Spatial.OwnerId = TEXT("BiomeDressing");
			Spatial.StableGroupKey = Group.StableGroupKey;
			Spatial.LandblockWord = Pair.Key;
			Spatial.PlacementCount = Group.PlacementKeys.Num();
			Spatial.StreamGeneration = Block.ResponseStreamGeneration;
			Spatial.PresentationGeneration = Environment.PresentationGeneration;
			Spatial.EnvironmentStateGeneration = Environment.EnvironmentStateGeneration;
			Spatial.Kind = EAcEnvironmentSpatialPlacementKindV1::HismGroup;
			Spatial.ResponseClass = Group.ResponseClass == EAcBiomeResponseClass::MesoPlacement
				? EAcEnvironmentSpatialResponseClassV1::PlacementHistory
				: (Group.ResponseClass == EAcBiomeResponseClass::MicroAggregate
					? EAcEnvironmentSpatialResponseClassV1::AggregateHistory
					: EAcEnvironmentSpatialResponseClassV1::WeatherOnly);
			SurfaceResponse->RegisterEnvironmentSpatialPlacement(Spatial, Group.SpatialHandle);
		}
	}
}

void UAcBiomeResponsePresentationResolver::DrainPendingSpatialUnregisters()
{
	if (!SurfaceResponse || PendingSpatialUnregisters.IsEmpty()) { return; }
	const FAcEnvironmentSpatialServiceStatusV1& Status =
		SurfaceResponse->GetEnvironmentSpatialServiceStatus();
	if (!Status.bAvailable)
	{
		// Availability changes clear the service's complete registration table.
		PendingSpatialUnregisters.Reset();
		return;
	}
	for (int32 Index = 0; Index < PendingSpatialUnregisters.Num();)
	{
		const FAcEnvironmentSpatialRegistrationHandleV1& Handle =
			PendingSpatialUnregisters[Index];
		if (Handle.EnvironmentStateGeneration != Status.EnvironmentStateGeneration ||
			Handle.PresentationGeneration != Status.PresentationGeneration)
		{
			// BeginFrame already invalidated all registrations from the old generation.
			PendingSpatialUnregisters.RemoveAt(Index, 1, EAllowShrinking::No);
			continue;
		}
		const uint64 BudgetRejectsBefore = Status.MutationBudgetRejectCount;
		if (SurfaceResponse->UnregisterEnvironmentSpatialPlacement(Handle))
		{
			PendingSpatialUnregisters.RemoveAt(Index, 1, EAllowShrinking::No);
			continue;
		}
		if (Status.MutationBudgetRejectCount != BudgetRejectsBefore)
		{
			// The handle remains live. Preserve it and resume next frame before registering.
			return;
		}
		// Any non-budget rejection means the exact handle is no longer live.
		PendingSpatialUnregisters.RemoveAt(Index, 1, EAllowShrinking::No);
	}
}

void UAcBiomeResponsePresentationResolver::AdvanceResponseHistory(
	TMap<uint32, UAcBiomeDressingDomain::FCommittedBlock>& Blocks, float Dt)
{
	if (!SurfaceResponse) { return; }
	const FAcEnvironmentPresentationState& Environment =
		SurfaceResponse->GetEnvironmentPresentationState();
	TArray<uint32> Landblocks;
	Blocks.GetKeys(Landblocks);
	Landblocks.Sort();
	if (Landblocks.IsEmpty()) { return; }
	int32 GroupBudget = MaximumResponseHistoryGroupsPerTick;
	int32 InstanceBudget = MaximumResponseHistoryInstancesPerTick;
	int32 Start = 0;
	const int32 Previous = Landblocks.Find(ResponseHistoryLandblockCursor);
	if (Previous != INDEX_NONE) { Start = (Previous + 1) % Landblocks.Num(); }
	for (int32 Offset = 0; Offset < Landblocks.Num() && InstanceBudget > 0; ++Offset)
	{
		const uint32 Landblock = Landblocks[(Start + Offset) % Landblocks.Num()];
		ResponseHistoryLandblockCursor = Landblock;
		UAcBiomeDressingDomain::FCommittedBlock& Block = Blocks.FindChecked(Landblock);
		for (auto& Group : Block.ResponseGroups)
		{
			UInstancedStaticMeshComponent* Component = Group.Component.Get();
			if (!Component || !Group.SurfaceHandle.IsValid()) { continue; }
			if (Group.CustomDataApplyIndex == INDEX_NONE && GroupBudget > 0)
			{
				--GroupBudget;
				FAcEnvironmentSpatialSampleV1 Sample;
				const bool bSampleValid = Environment.bSpatialServicesValid &&
					SurfaceResponse->QueryEnvironmentSpatialSample(
						TEXT("BiomeDressing"), Environment.EnvironmentStateGeneration,
						Group.SampleAbsoluteCm, Sample) && Sample.bValid;
				const float Target = bSampleValid
					? FMath::Clamp(Sample.TerrainSnowDepthM / 0.22f, 0.0f, 1.0f) : 0.0f;
				const int32 HistoryCount =
					Group.ResponseClass == EAcBiomeResponseClass::MicroAggregate
						? Component->GetInstanceCount() : Group.PlacementKeys.Num();
				Group.PendingHistories.SetNumZeroed(HistoryCount);
				Group.PendingHistoryModes.Init(bSampleValid ? 2 : 1,
					HistoryCount);
				if (Group.ResponseClass == EAcBiomeResponseClass::Rigid)
				{
					Group.PendingHistoryModes.Init(0, Group.PlacementKeys.Num());
				}
				else if (Group.ResponseClass == EAcBiomeResponseClass::MicroAggregate)
				{
					float History = 0.0f;
					if (bSampleValid && SurfaceResponseRegistry.AdvanceMicroHistory(
							Group.SurfaceHandle, Target, Dt, History))
					{
						for (float& Value : Group.PendingHistories) { Value = History; }
					}
				}
				else
				{
					for (int32 Index = 0; Index < Group.PlacementKeys.Num(); ++Index)
					{
						bool bFallback = false;
						float History = 0.0f;
						if (bSampleValid && SurfaceResponseRegistry.AdvanceMesoHistory(
								Group.SurfaceHandle, Group.PlacementKeys[Index], Target, Dt,
								History, bFallback))
						{
							Group.PendingHistories[Index] = History;
							if (bFallback) { Group.PendingHistoryModes[Index] = 1; }
						}
					}
				}
				if (Group.PendingHistories == Group.AppliedHistories &&
					Group.PendingHistoryModes == Group.AppliedHistoryModes)
				{
					// Converged: the instance data already holds exactly these values, so skip the
					// per-instance writes and the render-state dirty they end in (issue #1269).
					// Spend the instance budget the writes would have taken so the round-robin
					// visits the same number of groups per tick as before; the per-group history
					// resample above is the expensive part, and skipping the writes must not let
					// a converged window resample more groups each frame.
					InstanceBudget -= FMath::Min(InstanceBudget, Group.PendingHistories.Num());
					Group.PendingHistories.Reset();
					Group.PendingHistoryModes.Reset();
					if (GroupBudget <= 0 && InstanceBudget <= 0) { return; }
					continue;
				}
				Group.CustomDataApplyIndex = 0;
			}
			while (InstanceBudget > 0 && Group.CustomDataApplyIndex != INDEX_NONE &&
				Group.PendingHistories.IsValidIndex(Group.CustomDataApplyIndex) &&
				Group.CustomDataApplyIndex < Component->GetInstanceCount())
			{
				const int32 Index = Group.CustomDataApplyIndex++;
				Component->SetCustomDataValue(Index, SurfaceSnowHistoryCustomData,
					Group.PendingHistories[Index], false);
				Component->SetCustomDataValue(Index, SurfaceSnowHistoryModeCustomData,
					Group.PendingHistoryModes[Index], false);
				--InstanceBudget;
			}
			if (Group.CustomDataApplyIndex != INDEX_NONE &&
				Group.CustomDataApplyIndex >= Group.PendingHistories.Num())
			{
				Component->MarkRenderStateDirty();
				Group.CustomDataApplyIndex = INDEX_NONE;
				Group.AppliedHistories = MoveTemp(Group.PendingHistories);
				Group.AppliedHistoryModes = MoveTemp(Group.PendingHistoryModes);
				Group.PendingHistories.Reset();
				Group.PendingHistoryModes.Reset();
			}
			if (GroupBudget <= 0 && InstanceBudget <= 0) { return; }
		}
	}
}

void UAcBiomeResponsePresentationResolver::UpdateResponsePresentation(
	TMap<uint32, UAcBiomeDressingDomain::FCommittedBlock>& Blocks, UWorld* World, float Dt,
	const FAcBiomeDressingArtifact* Artifact, EAcBiomeDressingQuality Quality)
{
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(AcBiome_UpdateResponsePresentation);
	const FAcEnvironmentPresentationState Environment = SurfaceResponse
		? SurfaceResponse->GetEnvironmentPresentationState() : FAcEnvironmentPresentationState{};
	const uint64 EnvironmentGeneration = Environment.EnvironmentStateGeneration != 0
		? Environment.EnvironmentStateGeneration : 1;
	if (LastResponseEnvironmentGeneration != EnvironmentGeneration ||
		LastResponsePresentationGeneration != Environment.PresentationGeneration)
	{
		SurfaceResponseRegistry.BeginEnvironment(
			Environment.PresentationGeneration, EnvironmentGeneration);
		for (auto& Pair : Blocks)
		{
			for (auto& Group : Pair.Value.ResponseGroups)
			{
				Group.SurfaceHandle = {};
				Group.SpatialHandle = {};
				// A partially applied history batch belongs to the old spatial generation.
				// Drop it with the handles so the re-registered group must resample before
				// writing any more instance custom data.
				Group.CustomDataApplyIndex = INDEX_NONE;
				Group.PendingHistories.Reset();
				Group.PendingHistoryModes.Reset();
				Group.AppliedHistories.Reset();
				Group.AppliedHistoryModes.Reset();
			}
		}
		LastResponseEnvironmentGeneration = EnvironmentGeneration;
		LastResponsePresentationGeneration = Environment.PresentationGeneration;
	}
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(AcBiome_Registrations);
		RefreshResponseRegistrations(Blocks);
	}
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(AcBiome_MotionBindings);
		RefreshOriginalMotionBindings(Artifact, Quality);
	}
	bool bHaveMotionGroup = false;
	for (const auto& Pair : Blocks)
	{
		for (const auto& Group : Pair.Value.ResponseGroups)
		{
			bHaveMotionGroup |= Group.ResponseClass != EAcBiomeResponseClass::Rigid;
		}
	}
	bHaveMotionGroup |= (MotionResolver && MotionResolver->HasActiveOriginalMotionBindings());
	const bool bReducedMotion = UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion();
	UpdateContactDemand(bHaveMotionGroup && Artifact &&
		Quality != EAcBiomeDressingQuality::Off, bReducedMotion);
	const FAcEnvironmentContactFrame Contacts = EnvironmentInteraction
		? EnvironmentInteraction->GetContactFrame() : FAcEnvironmentContactFrame{};
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(AcBiome_Deformation);
		DeformationField.Update(Environment, Contacts, bReducedMotion, Dt);
	}
	// A static press, so it stays on under reduced environmental motion.
	static const TArray<FAcRestingFootprintV1> NoFootprints;
	const bool bRestingPress = ObjectMirror && CVarRestingPress.GetValueOnGameThread() != 0;
	// Characters part the grass as they move, so like the contact stamps they stop under reduced
	// motion; a character that leaves the contact frame eases out through the press.
	TArray<FAcBiomeRestingPressV1::FCharacterSegment> Characters;
	if (CVarCharacterPress.GetValueOnGameThread() != 0 && !bReducedMotion)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(AcBiome_CharacterPass);
		const FVector Origin{World ? World->OriginLocation : FIntVector::ZeroValue};
		CharacterPass.Update(Contacts.Movers, Dt,
			[this, &Origin](uint32 ObjectId, FVector& OutAbsoluteCm, FVector2f& OutHalfBodyCm)
			{
				const AActor* Actor = ObjectMirror ? ObjectMirror->FindMirroredActor(ObjectId) : nullptr;
				if (!Actor)
				{
					return false;
				}
				const FTransform& Transform = Actor->GetActorTransform();
				OutAbsoluteCm = Transform.GetLocation() + Origin;
				// The body's reach along and across its facing, from where its rig's bones lie this frame.
				if (const USkinnedMeshComponent* Rig = Actor->FindComponentByClass<USkinnedMeshComponent>();
					Rig && Rig->GetNumBones() > 0)
				{
					FVector2f Reach{FVector2f::ZeroVector};
					for (int32 Bone = 0; Bone < Rig->GetNumBones(); ++Bone)
					{
						const FVector Local = Transform.GetRotation().UnrotateVector(
							Rig->GetBoneMatrix(Bone).GetOrigin() - Transform.GetLocation());
						Reach.X = FMath::Max(Reach.X, static_cast<float>(FMath::Abs(Local.X)));
						Reach.Y = FMath::Max(Reach.Y, static_cast<float>(FMath::Abs(Local.Y)));
					}
					const float Limb = FAcBiomeCharacterPassV1::LimbCm * static_cast<float>(Transform.GetScale3D().GetMax());
					OutHalfBodyCm = Reach + FVector2f(Limb);
				}
				return true;
			},
			Characters);
	}
	else
	{
		CharacterPass.Reset();
	}
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(AcBiome_RestingPress);
		RestingPress.Update(bRestingPress ? ObjectMirror->GetRestingFootprints() : NoFootprints, Characters, Dt);
	}
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(AcBiome_History);
		AdvanceResponseHistory(Blocks, Dt);
	}
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(AcBiome_Drivers);
		WriteBiomeMotionDrivers(World);
	}
}

void UAcBiomeResponsePresentationResolver::UnregisterResponseGroups(
	UAcBiomeDressingDomain::FCommittedBlock& Block)
{
	for (auto& Group : Block.ResponseGroups)
	{
		if (Group.SpatialHandle.IsValid() && SurfaceResponse)
		{
			if (!SurfaceResponse->UnregisterEnvironmentSpatialPlacement(Group.SpatialHandle))
			{
				PendingSpatialUnregisters.Add(Group.SpatialHandle);
			}
		}
		if (Group.SurfaceHandle.IsValid())
		{
			SurfaceResponseRegistry.Unregister(Group.SurfaceHandle);
		}
		Group.SpatialHandle = {};
		Group.SurfaceHandle = {};
	}
	Block.ResponseGroups.Reset();
}

void UAcBiomeResponsePresentationResolver::ReleaseResponsePresentation(
	bool bResetHistory, UWorld* World)
{
	ReleaseOriginalMotionBindings();
	UpdateContactDemand(false, false);
	if (bResetHistory)
	{
		SurfaceResponseRegistry.ResetWorld();
		DeformationField.Reset();
		RestingPress.Reset();
		CharacterPass.Reset();
		ResponseArtifactGeneration = {};
		LastResponseEnvironmentGeneration = 0;
		LastResponsePresentationGeneration = 0;
	}
	else
	{
		SurfaceResponseRegistry.ReleaseRegistrations();
		DeformationField.Reset();
		RestingPress.Reset();
		CharacterPass.Reset();
	}
	WriteBiomeMotionDrivers(World);
}
