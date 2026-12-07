#include "AcOriginalViewScenery.h"

#include "AcBridgeLog.h"
#include "AcFrameContext.h"
#include "AcRuntimeContentArchive.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcSetupPartTable.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryReader.h"
#include "Util/AcFrameMath.h"
#include "Util/AcManifest.h"
#include "Util/AcParticleDegradeMath.h"
#include "Util/AcParticleFacingMath.h"
#include "ac_bridge_protocol.h"

bool AcOriginalView::DecodeDegradePolicy(TArray<uint8>& Bytes, FAcParticleDrawPolicy& OutPolicy)
{
	constexpr int32 HeaderBytes = 16;
	constexpr int32 LevelBytes = 20;
	if (Bytes.Num() < HeaderBytes)
	{
		return false;
	}
	FMemoryReader Reader(Bytes, true);
	float X = 0;
	float Y = 0;
	float Z = 0;
	int32 LevelCount = 0;
	Reader << X << Y << Z << LevelCount;
	if (LevelCount <= 0 || (Bytes.Num() - HeaderBytes) % LevelBytes != 0 ||
		LevelCount != (Bytes.Num() - HeaderBytes) / LevelBytes ||
		!FMath::IsFinite(X) || !FMath::IsFinite(Y) || !FMath::IsFinite(Z))
	{
		return false;
	}
	OutPolicy.AcSortCenter = FVector(X, Y, Z);
	OutPolicy.DegradeLevels.Reserve(LevelCount);
	for (int32 Index = 0; Index < LevelCount; ++Index)
	{
		FAcParticleDegradeLevel& Level = OutPolicy.DegradeLevels.AddDefaulted_GetRef();
		Reader << Level.GfxId << Level.FacingMode << Level.MinDistance << Level.IdealDistance << Level.MaxDistance;
		if ((Level.GfxId != 0 && Level.GfxId >> 24 != 1u) ||
			!FMath::IsFinite(Level.MinDistance) || !FMath::IsFinite(Level.IdealDistance) ||
			!FMath::IsFinite(Level.MaxDistance))
		{
			return false;
		}
	}
	return !Reader.IsError();
}

AcOriginalView::FScenery::~FScenery()
{
	if (Cache.IsValid())
	{
		Cache->Deinitialize();
	}
}

void AcOriginalView::FScenery::Load()
{
	// A developer bake's scenery.accontent overrides the installed source. A player install reads the installed
	// scenery archive first and the shared corpora after it, so its records win over theirs (#5680). The degrade
	// tables and Setup parts come from the first archive alone.
	const FString DeveloperPath = FPaths::ProjectSavedDir() / TEXT("OriginalViewProof/scenery.accontent");
	TArray<FString> Paths;
	if (FPaths::FileExists(DeveloperPath))
	{
		Paths.Add(DeveloperPath);
	}
	else
	{
		Paths = {
			AcUtil::AcLooseArtifactPath(TEXT("runtime-original-view-scenery.accontent")),
			AcUtil::AcLooseArtifactPath(TEXT("runtime-bound-mesh-corpus.accontent")),
			AcUtil::AcLooseArtifactPath(TEXT("runtime-particle-meshes.accontent")),
		};
	}
	for (const FString& Path : Paths)
	{
		if (Path.IsEmpty() || !FPaths::FileExists(Path))
		{
			UE_LOG(LogAcRuntimeContent, Warning, TEXT("Original View scenery archive unavailable: %s is not in the installed content."),
				*FPaths::GetCleanFilename(Path));
			return;
		}
	}
	FString Error;
	const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive =
		FAcRuntimeContentArchive::Load(Paths[0], Error);
	if (!Archive)
	{
		UE_LOG(LogAcRuntimeContent, Warning, TEXT("Original View scenery archive rejected: %s"), *Error);
		return;
	}

	TArray<TPair<uint32, uint32>> Records;
	TArray<uint8> Payload;
	Archive->EnumerateRecords(EAcRuntimeContentKind::OriginalViewDegrade, Records);
	for (const TPair<uint32, uint32>& Record : Records)
	{
		FAcParticleDrawPolicy Policy{};
		if (Record.Key >> 24 != 1u || Record.Value != 0 ||
			!Archive->Read(EAcRuntimeContentKind::OriginalViewDegrade, Record.Key, 0, Payload, Error) ||
			!DecodeDegradePolicy(Payload, Policy))
		{
			UE_LOG(LogAcRuntimeContent, Warning, TEXT("Original View degrade table 0x%08X rejected: %s"),
				Record.Key, *Error);
			return;
		}
		Policies.Add(Record.Key, MoveTemp(Policy));
	}

	Records.Reset();
	Archive->EnumerateRecords(EAcRuntimeContentKind::SetupParts, Records);
	for (const TPair<uint32, uint32>& Record : Records)
	{
		FAcRuntimeRigidRigData Setup{};
		if (Record.Key >> 24 != 2u || Record.Value != 0 ||
			!Archive->Read(EAcRuntimeContentKind::SetupParts, Record.Key, 0, Payload, Error) ||
			!FAcRuntimeRigidAnimation::DecodeRig(Payload, Setup, Error) || Setup.SetupId != Record.Key)
		{
			UE_LOG(LogAcRuntimeContent, Warning, TEXT("Original View scenery Setup 0x%08X rejected: %s"),
				Record.Key, *Error);
			return;
		}
		Setups.Add(Record.Key, MoveTemp(Setup));
	}

	Cache.Reset(NewObject<UAcRuntimeContentCacheDomain>());
	Cache->InitializeStandalone();
	if (!Cache->ConfigureLayeredArchive(Paths, 128ull * 1024ull * 1024ull, Error, /*bInUseFullPrecisionMeshUVs=*/true))
	{
		UE_LOG(LogAcRuntimeContent, Warning, TEXT("Original View scenery archive rejected: %s"), *Error);
		Cache->Deinitialize();
		Cache.Reset();
	}
}

void AcOriginalView::FScenery::Prepare(const FAcFrameContextV2& Context)
{
	if (!bTriedArchive)
	{
		bTriedArchive = true;
		Load();
	}
	if (!Cache.IsValid())
	{
		return;
	}
	Cache->TickDomain(Context, 0.0f);

	Settings = OrdinaryDegradeSettings(Context.Frame->particles.render_policy);
}

FAcParticleViewSettings AcOriginalView::OrdinaryDegradeSettings(const AcParticleRenderPolicy& Source)
{
	if ((Source.flags & AC_PARTICLE_RENDER_POLICY_VALID) && FMath::IsFinite(Source.distance_offset_m) &&
		FMath::IsFinite(Source.effective_bias) && FMath::IsFinite(Source.shared_distance_squared_m2) &&
		Source.shared_distance_squared_m2 >= 0)
	{
		// Undo the particle threshold's interpolation to recover the ordinary
		// threshold driven by the same adaptive setting. Manual bias can differ.
		const float ParticleNear = FMath::Sqrt(Source.shared_distance_squared_m2);
		const float NearFromMiddle = ParticleNear - 16.0f;
		const float OrdinaryNear = 25.0f + NearFromMiddle * (NearFromMiddle < 0.0f ? 17.0f / 8.0f : 25.0f / 9.0f);
		return {true, (Source.flags & AC_PARTICLE_RENDER_FORCE_HIGHEST) != 0,
			Source.fixed_level, Source.distance_offset_m, Source.effective_bias, FMath::Square(OrdinaryNear)};
	}
	return {};
}

TOptional<FVector> AcOriginalView::FindFarSceneryCellViewerOffset(
	const FVector& AbsolutePlacement, const FVector& AbsoluteViewer)
{
	constexpr double LandcellSize = AcUtil::AcLandblockMeters * AcUtil::AcToUe / 8.0;
	constexpr double SharedLandcellDistance = 50.0 * AcUtil::AcToUe;
	const FVector2D CellCenter(
		(FMath::FloorToDouble(AbsolutePlacement.X / LandcellSize) + 0.5) * LandcellSize,
		-(FMath::FloorToDouble(-AbsolutePlacement.Y / LandcellSize) + 0.5) * LandcellSize);
	const FVector Offset(AbsoluteViewer.X - CellCenter.X, AbsoluteViewer.Y - CellCenter.Y, 0.0);
	if (Offset.SizeSquared2D() > FMath::Square(SharedLandcellDistance))
	{
		return Offset;
	}
	return {};
}

bool AcOriginalView::FScenery::Resolve(uint32 Model, const FTransform& Placement, const FVector& Viewer,
	const FIntVector& WorldOrigin, bool bBuilding, FSceneryDraws& OutDraws) const
{
	OutDraws.Reset();
	if (!Cache.IsValid())
	{
		return false;
	}
	const FVector Origin = Placement.GetLocation();
	if (bBuilding)
	{
		if (!Policies.Contains(Model))
		{
			return false;
		}
		AddDraw(Model, Placement, Origin, Viewer, true, nullptr, OutDraws);
		return true;
	}
	const FAcRuntimeRigidRigData* Setup = Setups.Find(Model);
	if (!Setup)
	{
		return false;
	}
	// Distant generated placements share the landcell's planar distance and heading.
	const TOptional<FVector> CellViewerOffset = FindFarSceneryCellViewerOffset(
		Origin + FVector(WorldOrigin), Viewer + FVector(WorldOrigin));
	const FVector* SharedCellViewerOffset = CellViewerOffset.IsSet() ? &CellViewerOffset.GetValue() : nullptr;
	for (const FAcRuntimeRigidPart& Part : Setup->Parts)
	{
		if (Part.GfxId != 0)
		{
			AddDraw(Part.GfxId, AcSetupPartTable::PartTransform(Part) * Placement, Origin, Viewer, false,
				SharedCellViewerOffset, OutDraws);
		}
	}
	return true;
}

UAcRuntimeContentCacheDomain& AcOriginalView::FScenery::MeshCache() const
{
	return *Cache.Get();
}

UTexture2D* AcOriginalView::FScenery::FindObjectTexture(uint32 Source, uint32& OutPending) const
{
	// Mirrors the optional texture variants in the scenery exporter.
	constexpr uint32 Bc1Variant = 0x20000000u;
	constexpr uint32 IndexedVariant = 0x60000000u;
	if (!Cache.IsValid())
	{
		return nullptr;
	}
	const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive = Cache->GetArchive();
	if (!Archive)
	{
		return nullptr;
	}
	const uint32 Variant = Archive->Contains(EAcRuntimeContentKind::Texture2D, Source, IndexedVariant)
		? IndexedVariant : Bc1Variant;
	if (!Archive->Contains(EAcRuntimeContentKind::Texture2D, Source, Variant))
	{
		return nullptr;
	}
	if (UTexture2D* Texture = Cache->FindRuntimeTexture(Source, Variant))
	{
		return Texture;
	}
	if (Cache->RequestRuntimeTexture(Source, Variant, false) && Cache->IsRequestPending(Source, Variant))
	{
		++OutPending;
	}
	return nullptr;
}

void AcOriginalView::FScenery::AddDraw(uint32 Model, const FTransform& Placement, const FVector& Origin,
	const FVector& Viewer, bool bUsePartCenter, const FVector* SharedCellViewerOffset,
	FSceneryDraws& OutDraws) const
{
	const FAcParticleDrawPolicy* Policy = Policies.Find(Model);
	if (!Policy)
	{
		OutDraws.Add({Model, Placement});
		return;
	}
	FVector ToViewer = FVector::ZeroVector;
	if (SharedCellViewerOffset)
	{
		ToViewer = *SharedCellViewerOffset;
	}
	else
	{
		const FVector Center = bUsePartCenter
			? Placement.TransformPosition(FVector(Policy->AcSortCenter.X, -Policy->AcSortCenter.Y, Policy->AcSortCenter.Z) * 100.0)
			: AcUtil::ParticleViewerCenter(Placement, Policy->AcSortCenter, Origin, Viewer, Settings);
		ToViewer = Viewer - Center;
	}
	const int32 Index = AcUtil::ParticleDegradeLevel(*Policy, static_cast<float>(ToViewer.Size() * 0.01),
		static_cast<float>(Placement.GetScale3D().Z), Settings);
	const FAcParticleDegradeLevel& Level = Policy->DegradeLevels[Index];
	if (Level.GfxId != 0)
	{
		FTransform Facing = Placement;
		if (Level.FacingMode >= 2 && Level.FacingMode <= 5)
		{
			Facing.SetRotation(AcUtil::ParticleFacingRotation(
				static_cast<EAcParticleFacingMode>(Level.FacingMode), Placement.GetRotation(), ToViewer));
		}
		OutDraws.Add({Level.GfxId, Facing});
	}
}
