#include "AcBridgeToolset.h"
#include "AcBridgeToolsetInternal.h"

#include "AcBridgeSubsystem.h"
#include "AcBiomeDressingDomain.h"
#include "AcBiomeProfileAsset.h"
#include "AcFrameContext.h"
#include "AcWorldStreamer.h"

#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

using AcBridgeToolsetPrivate::RaiseError;
using AcBridgeToolsetPrivate::GetActiveWorld;
using AcBridgeToolsetPrivate::GetMirrorSubsystem;

namespace
{
	TWeakObjectPtr<UAcBiomeDressingDomain> BiomeP1BDomain;
	TSet<uint32> BiomeP1BResidentLandblocks;
	FString BiomeP1BSlice;
	uint64 BiomeP1BLoadedGeneration = 0;
	bool bBiomeP1BStreamedIn = false;
}

#if WITH_DEV_AUTOMATION_TESTS
/** ControlBiomeP1B status: the test slice's residents, committed counts, response/spatial
 *  registrations and, for one requested landblock, its HISM component details. */
static FString AcToolsetBiomeP1BStatus(const UWorld& World,
	const UAcBiomeDressingDomain& Domain, const FString& Landblock, bool bCurrentTestDomain)
{
	TArray<uint32> Blocks = bCurrentTestDomain && bBiomeP1BStreamedIn
		? BiomeP1BResidentLandblocks.Array() : TArray<uint32>();
	Blocks.Sort();
	TArray<FString> Readiness;
	for (uint32 Block : Blocks)
	{
		const FAcBiomeMesoCullReadiness State = Domain.GetMesoCullReadiness(Block);
		Readiness.Add(FString::Printf(TEXT("0x%04X:%u/%llu"), Block,
			static_cast<uint8>(State.Status),
			static_cast<unsigned long long>(State.CullGeneration)));
	}
	const uint64 ReportedGeneration = Domain.GetArtifactGeneration();
	const int32 ReportedCommitted = Domain.GetCommittedLandblockCount();
	const int32 ReportedComponents = Domain.GetCommittedComponentCount();
	const int32 ReportedInstances = Domain.GetCommittedInstanceCount();
	const AActor* Pending = Domain.GetPendingActorForTesting();
	const FAcBiomeSurfaceResponseStatusV1 Response = Domain.GetSurfaceResponseStatus();
	const FAcEnvironmentSpatialServiceStatusV1 Spatial =
		Domain.GetEnvironmentSpatialServiceStatus();
	TArray<FString> ComponentDetails;
	if (!Landblock.IsEmpty())
	{
		const uint32 RequestedBlock =
			static_cast<uint32>(FCString::Strtoui64(*Landblock, nullptr, 0));
		if (const AActor* RequestedActor =
			Domain.GetCommittedActorForTesting(RequestedBlock))
		{
			TInlineComponentArray<UInstancedStaticMeshComponent*> Components(
				RequestedActor);
			for (const UInstancedStaticMeshComponent* Component : Components)
			{
				FTransform FirstLocal;
				const bool bHaveFirst = Component->GetInstanceTransform(0, FirstLocal, false);
				const FVector First = bHaveFirst
					? FirstLocal.GetTranslation() : FVector::ZeroVector;
				FString Species = TEXT("unknown");
				for (const FName Tag : Component->ComponentTags)
				{
					const FString TextTag = Tag.ToString();
					if (TextTag.StartsWith(TEXT("species=")))
					{
						Species = TextTag.RightChop(8);
						break;
					}
				}
				ComponentDetails.Add(FString::Printf(
					TEXT("%s:%d:%s:visible=%s:first=(%.0f,%.0f,%.0f):bounds=(%.0f,%.0f,%.0f)/(%.0f,%.0f,%.0f):material=%s"),
					*Species, Component->GetInstanceCount(),
					Component->GetStaticMesh() ? *Component->GetStaticMesh()->GetPathName() : TEXT("none"),
					Component->IsVisible() ? TEXT("yes") : TEXT("no"),
					First.X, First.Y, First.Z,
					Component->Bounds.Origin.X, Component->Bounds.Origin.Y,
					Component->Bounds.Origin.Z, Component->Bounds.BoxExtent.X,
					Component->Bounds.BoxExtent.Y, Component->Bounds.BoxExtent.Z,
					Component->GetMaterial(0) ? *Component->GetMaterial(0)->GetPathName() : TEXT("none")));
			}
		}
	}
	return FString::Printf(
		TEXT("slice=%s generation=%llu origin=(%d,%d,%d) resident=%d committed=%d components=%d instances=%d pending=%s response=%u/%u spatial=%u/%u rejects=%llu/%llu/%llu history=%u/%u deformation=%d@%llu reduced=%s contact=%s readiness=[%s] detail=[%s]"),
		bCurrentTestDomain ? *BiomeP1BSlice : TEXT("production"),
		static_cast<unsigned long long>(ReportedGeneration),
		World.OriginLocation.X, World.OriginLocation.Y, World.OriginLocation.Z,
		Blocks.Num(), ReportedCommitted, ReportedComponents, ReportedInstances,
		Pending ? (Pending->IsHidden() ? TEXT("hidden") : TEXT("VISIBLE-BUG")) : TEXT("none"),
		Response.RegisteredGroupCount, Response.RegisteredPlacementCount,
		Spatial.RegisteredGroupCount, Spatial.RegisteredPlacementCount,
		static_cast<unsigned long long>(Spatial.RegistrationCapRejectCount),
		static_cast<unsigned long long>(Spatial.GenerationRejectCount),
		static_cast<unsigned long long>(Spatial.IdentityConflictRejectCount),
		Response.MicroHistoryCount, Response.MesoHistoryCount,
		Domain.GetDeformationStampCount(),
		static_cast<unsigned long long>(Domain.GetDeformationFieldEpoch()),
		Domain.IsDeformationReducedMotion() ? TEXT("yes") : TEXT("no"),
		Domain.HasContactDemand() ? TEXT("yes") : TEXT("no"),
		*FString::Join(Readiness, TEXT(",")),
		*FString::Join(ComponentDetails, TEXT(";")));
}
#endif

FString UAcBridgeToolset::ControlBiomeP1B(
	const FString& Action, const FString& Slice, const FString& Landblock)
{
#if !WITH_DEV_AUTOMATION_TESTS
	return TEXT("FAIL: biome P1B control requires a development editor build");
#else
	UWorld* World = GetActiveWorld();
	UAcBridgeSubsystem* Subsystem = GetMirrorSubsystem();
	UAcBiomeDressingDomain* Domain =
		Subsystem ? Subsystem->GetDomain<UAcBiomeDressingDomain>() : nullptr;
	if (World == nullptr || Domain == nullptr)
	{
		RaiseError(TEXT("biome domain not available in the active editor/PIE world."));
		return TEXT("FAIL: biome domain unavailable");
	}

	const FString NormalizedAction = Action.ToLower();
	const bool bCurrentTestDomain = BiomeP1BDomain.Get() == Domain &&
		Domain->IsTestArtifactInjectedForTesting() &&
		BiomeP1BLoadedGeneration != 0 &&
		Domain->GetArtifactGeneration() == BiomeP1BLoadedGeneration;
	if (NormalizedAction == TEXT("status"))
	{
		return AcToolsetBiomeP1BStatus(*World, *Domain, Landblock, bCurrentTestDomain);
	}
	if (NormalizedAction == TEXT("stream_out"))
	{
		if (!bCurrentTestDomain)
		{
			return TEXT("FAIL: no biome test slice is loaded in this world");
		}
		Domain->SetResidentLandblocksForTesting({});
		Domain->OnBridgeLost();
		bBiomeP1BStreamedIn = false;
		return TEXT("ok: biome test residents hidden and released");
	}
	if (NormalizedAction == TEXT("clear"))
	{
		if (!bCurrentTestDomain)
		{
			return TEXT("FAIL: no biome test slice is loaded in this world");
		}
		Domain->ClearPreparedArtifactForTesting();
		BiomeP1BResidentLandblocks.Reset();
		BiomeP1BSlice.Reset();
		BiomeP1BDomain.Reset();
		BiomeP1BLoadedGeneration = 0;
		bBiomeP1BStreamedIn = false;
		return TEXT("ok: biome test artifact, bounds, residents, and budget cleared");
	}
	if (NormalizedAction == TEXT("stream_in"))
	{
		if (!bCurrentTestDomain || BiomeP1BResidentLandblocks.IsEmpty())
		{
			return TEXT("FAIL: no biome test slice is loaded in this world");
		}
		Domain->SetResidentLandblocksForTesting(BiomeP1BResidentLandblocks);
		bBiomeP1BStreamedIn = true;
		return TEXT("ok: biome test residents requested");
	}
	if (NormalizedAction == TEXT("rebase"))
	{
		if (!bCurrentTestDomain)
		{
			return TEXT("FAIL: no biome test slice is loaded in this world");
		}
		const FIntVector Before = World->OriginLocation;
		const FIntVector Requested = Before + FIntVector(120000, -70000, 0);
		const bool bChanged = World->SetNewWorldOrigin(Requested);
		return FString::Printf(TEXT("rebase changed=%s before=(%d,%d,%d) after=(%d,%d,%d)"),
			bChanged ? TEXT("true") : TEXT("false"), Before.X, Before.Y, Before.Z,
			World->OriginLocation.X, World->OriginLocation.Y, World->OriginLocation.Z);
	}
	if (NormalizedAction != TEXT("load"))
	{
		return TEXT("FAIL: action must be load, status, stream_out, stream_in, rebase, or clear");
	}
	if (!bCurrentTestDomain && Domain->GetArtifactGeneration() != 0)
	{
		return TEXT("FAIL: biome domain already owns a non-test artifact");
	}

	const FString NormalizedSlice = Slice.ToLower();
	FString Directory;
	if (NormalizedSlice == TEXT("contract"))
	{
		Directory = FPaths::Combine(FPaths::ProjectDir(), TEXT(".."), TEXT("tests"),
			TEXT("biome"), TEXT("p0"), TEXT("contracts_v1"));
	}
	else if (NormalizedSlice == TEXT("shoreline"))
	{
		Directory = FPaths::Combine(FPaths::ProjectDir(), TEXT(".."), TEXT("out"),
			TEXT("biome-dry-shore-production"));
	}
	else if (NormalizedSlice == TEXT("scenery"))
	{
		Directory = FPaths::Combine(FPaths::ProjectDir(), TEXT(".."), TEXT("out"),
			TEXT("biome-scenery-acbx-production"));
	}
	else if (NormalizedSlice == TEXT("remastered"))
	{
		Directory = FPaths::Combine(FPaths::ProjectDir(), TEXT(".."), TEXT("out"),
			TEXT("remastered-terrain-r2b"), TEXT("biome-production"));
	}
	else
	{
		return TEXT("FAIL: slice must be contract, shoreline, scenery, or remastered");
	}

	TArray<uint8> AcbxBytes;
	TArray<uint8> AcbdBytes;
	TArray<uint8> AcboBytes;
	FString Error;
	if (!FFileHelper::LoadFileToArray(AcbxBytes,
			*FPaths::Combine(Directory, TEXT("biome_exclusions.acbx"))) ||
		!FFileHelper::LoadFileToArray(AcbdBytes,
			*FPaths::Combine(Directory, TEXT("biome_dressing.acbd"))) ||
		!FFileHelper::LoadFileToArray(AcboBytes,
			*FPaths::Combine(Directory, TEXT("dynamic_bounds.acbo"))))
	{
		return FString::Printf(TEXT("FAIL: incomplete biome test artifact triplet in %s"), *Directory);
	}
	TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> Prepared =
		FAcBiomePreparedArtifacts::Parse(AcbxBytes, AcbdBytes, Error);
	if (!Prepared)
	{
		return FString::Printf(TEXT("FAIL: paired ACBX/ACBD rejected: %s"), *Error);
	}
	TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe> Bounds =
		FAcBiomeDynamicBoundsArtifact::Parse(AcboBytes, Error);
	if (!Bounds)
	{
		return FString::Printf(TEXT("FAIL: ACBO rejected: %s"), *Error);
	}

	TArray<uint32> AvailableBlocks;
	Prepared->GetDressing()->GetLandblocks(AvailableBlocks);
	TSet<uint32> RequestedBlocks;
	if (Landblock.IsEmpty() || Landblock.Equals(TEXT("all"), ESearchCase::IgnoreCase))
	{
		RequestedBlocks.Append(AvailableBlocks);
	}
	else
	{
		const uint32 RequestedBlock = static_cast<uint32>(FCString::Strtoui64(*Landblock, nullptr, 0));
		if (!Prepared->GetDressing()->FindBlock(RequestedBlock))
		{
			return FString::Printf(TEXT("FAIL: landblock %s is absent from %s"),
				*Landblock, *NormalizedSlice);
		}
		RequestedBlocks.Add(RequestedBlock);
	}

	TSet<FString> SpeciesKeys;
	for (uint32 Block : AvailableBlocks)
	{
		if (const FAcBiomeDressingBlock* DressingBlock =
			Prepared->GetDressing()->FindBlock(Block))
		{
			for (const FAcBiomeDressingPlacement& Placement : DressingBlock->Placements)
			{
				SpeciesKeys.Add(Placement.SpeciesKey);
			}
		}
	}
	TArray<FString> OrderedSpecies = SpeciesKeys.Array();
	OrderedSpecies.Sort();
	TArray<FAcBiomeSpeciesBinding> Bindings;
	UStaticMesh* FallbackMesh = LoadObject<UStaticMesh>(
		nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UAcBiomeProfileAsset* RemasteredProfile = NormalizedSlice == TEXT("remastered")
		? LoadObject<UAcBiomeProfileAsset>(nullptr,
			TEXT("/Game/Mattekar/Rendition/Biome/P2/DA_TemperateRemastered.DA_TemperateRemastered"))
		: nullptr;
	if (!FallbackMesh || (NormalizedSlice == TEXT("remastered") && !RemasteredProfile))
	{
		return TEXT("FAIL: biome proxy assets are unavailable");
	}
	for (const FString& SpeciesKey : OrderedSpecies)
	{
		FAcBiomeSpeciesBinding& Binding = Bindings.AddDefaulted_GetRef();
		Binding.SpeciesKey = SpeciesKey;
		const bool bMicro = RemasteredProfile &&
			RemasteredProfile->MicroSpeciesKeys.Contains(SpeciesKey);
		const bool bMeso = RemasteredProfile &&
			RemasteredProfile->MesoSpeciesKeys.Contains(SpeciesKey);
		const FAcBiomeAuthoredSpeciesAssetBinding* AuthoredBinding = RemasteredProfile
			? RemasteredProfile->AuthoredSpeciesBindings.FindByPredicate(
				[&SpeciesKey](const FAcBiomeAuthoredSpeciesAssetBinding& Candidate)
				{
					return Candidate.SpeciesKey == SpeciesKey;
				})
			: nullptr;
		Binding.Mesh = AuthoredBinding ? AuthoredBinding->Mesh.LoadSynchronous() :
			(bMicro ? RemasteredProfile->MicroMesh.LoadSynchronous() :
				(bMeso ? RemasteredProfile->MesoMesh.LoadSynchronous() : FallbackMesh));
		Binding.Material = AuthoredBinding ? AuthoredBinding->Material.LoadSynchronous() :
			(bMicro ? RemasteredProfile->MicroMaterial.LoadSynchronous() :
				(bMeso ? RemasteredProfile->MesoMaterial.LoadSynchronous() : nullptr));
		if (!Binding.Mesh)
		{
			return FString::Printf(TEXT("FAIL: proxy mesh missing for %s"), *SpeciesKey);
		}
		Binding.MeshCandidateIdentity = FString::Printf(TEXT("p1b-live:%s:mesh"), *SpeciesKey);
		Binding.MaterialCandidateIdentity = FString::Printf(TEXT("p1b-live:%s:material"), *SpeciesKey);
		Binding.LodPolicy = RemasteredProfile
			? RemasteredProfile->LodPolicy : TEXT("p1b-live-basic-shape");
		Binding.bCastShadow = RemasteredProfile && RemasteredProfile->bCastShadow;
	}
	const int32 ArtifactPlacementCount = Prepared->GetDressing()->GetPlacementCount();

	uint64 NextGeneration = Domain->GetArtifactGeneration() + 1;
	if (NextGeneration == 0)
	{
		NextGeneration = 1;
	}
	if (!Domain->CommitPreparedArtifactForTesting(
		MoveTemp(Prepared), MoveTemp(Bounds), Bindings, NextGeneration, Error))
	{
		return FString::Printf(TEXT("FAIL: biome test commit rejected: %s"), *Error);
	}
	Domain->SetBuildInstancesPerTickForTesting(NormalizedSlice == TEXT("contract") ? 1 : 4096);
	if (NormalizedSlice == TEXT("remastered"))
	{
		Domain->SetMesoProfileEnabledForTesting(true);
		Domain->SetRemasteredOnlyAdmittedForTesting(true);
	}
	Domain->SetResidentLandblocksForTesting(RequestedBlocks);
	if (NormalizedSlice == TEXT("remastered"))
	{
		FAcFrameContextV2 TestContext;
		TestContext.World = World;
		TestContext.bInWorld = true;
		for (int32 Tick = 0; Tick < 8 &&
			Domain->GetCommittedLandblockCount() < RequestedBlocks.Num(); ++Tick)
		{
			Domain->TickDomain(TestContext, 1.0f / 60.0f);
		}
	}
	BiomeP1BDomain = Domain;
	BiomeP1BResidentLandblocks = MoveTemp(RequestedBlocks);
	BiomeP1BSlice = NormalizedSlice;
	BiomeP1BLoadedGeneration = NextGeneration;
	bBiomeP1BStreamedIn = true;
	return FString::Printf(TEXT("ok: loaded %s generation=%llu blocks=%d species=%d placements=%d"),
		*BiomeP1BSlice, static_cast<unsigned long long>(NextGeneration),
		BiomeP1BResidentLandblocks.Num(), Bindings.Num(),
		ArtifactPlacementCount);
#endif
}
