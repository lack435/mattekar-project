#include "AcRuntimeContentCacheMeshRep.h"

#include "AcRuntimeContentCacheDomain.h"

#include "AcBridgeLog.h"
#include "AcRuntimeContentArchive.h"
#include "AcRuntimeStaticMesh.h"
#include "MattekarMeshRepresentation.h"

#include "Components/ComponentInterfaces.h"
#include "DistanceFieldAtlas.h"
#include "HAL/IConsoleManager.h"
#include "Engine/StaticMesh.h"
#include "HAL/PlatformTime.h"
#include "MeshCardBuild.h"
#include "ObjectCacheContext.h"
#include "StaticMeshResources.h"

namespace
{
	// Surface-building EnvCell shells are single-sided sheets of wall quads. Their as-if-two-sided
	// distance field is a thin unsigned band that Lumen's traces step across, so from inside a
	// shop Lumen's scene is the hillside and sky beyond the walls and the wall cards are never
	// sampled: the lamps' light does not bounce and an occupant's camera-facing side goes black
	// (Holtburg grocery cottage, 2026-09-15). The envcell shape cache builds its fields from
	// closed slabs of this thickness instead (BuildSolidShellArrays); 0 restores the thin band.
	// A changed value regenerates the envcell entries (the thickness is in the cache hash).
	static TAutoConsoleVariable<float> CVarEnvCellSolidShellCm(
		TEXT("ac.RuntimeEnvCellSolidShellCm"), 30.0f,
		TEXT("Thickness (cm) of the closed slab the EnvCell shape cache builds each shell\n")
		TEXT("triangle into for its distance field. 30 default; 0 = thin as-if-two-sided band."));

	// A landblock building's exterior shell is seen from both sides: from the street, and from
	// inside as the room's roof and gable (the runtime draws it from the back of a two-sided
	// material; the EnvCell shell has no ceiling of its own). Its thin as-if-two-sided field
	// let every upward ray leave the room through the roof. A thin centred slab keeps both
	// faces within the surface cache's 20 cm depth bias of the sheet the cards captured; the
	// cards are built from both windings so the underside has room-facing cards too. 0 = the
	// thin band. Changed values regenerate the marked shells (the thickness is in the hash).
	static TAutoConsoleVariable<float> CVarBuildingSolidShellCm(
		TEXT("ac.RuntimeBuildingSolidShellCm"), 24.0f,
		TEXT("Total thickness (cm) of the centred slab a landblock building shell's distance\n")
		TEXT("field is built from, cards from both windings. 24 default; 0 = thin band."));

	// Finished representations attached onto LIVE meshes per tick. Each one marks every component
	// using the mesh render-state dirty (a proxy recreate on the next end-of-frame update);
	// bounding it keeps a first-visit burst from spiking a single frame, the same way the terrain
	// drain bounds its attaches.
	constexpr int32 MaximumMeshRepAttachesPerTick = 8;
}

static FCriticalSection GDetachedMeshRepMutex;
static TArray<TFuture<void>> GDetachedMeshRepBuilds;

namespace AcRuntimeContentCachePrivate
{
	void DetachMeshRepresentationBuilds(TArray<TFuture<void>>&& Builds)
	{
		FScopeLock Lock(&GDetachedMeshRepMutex);
		GDetachedMeshRepBuilds.RemoveAll([](const TFuture<void>& Build) { return Build.IsReady(); });
		for (TFuture<void>& Build : Builds)
		{
			if (!Build.IsReady())
			{
				GDetachedMeshRepBuilds.Add(MoveTemp(Build));
			}
		}
		Builds.Reset();
	}

	void WaitForDetachedMeshRepresentationBuilds()
	{
		TArray<TFuture<void>> Builds;
		{
			FScopeLock Lock(&GDetachedMeshRepMutex);
			Builds = MoveTemp(GDetachedMeshRepBuilds);
		}
		Builds.RemoveAll([](const TFuture<void>& Build) { return Build.IsReady(); });
		if (Builds.IsEmpty())
		{
			return;
		}
		const double StartSeconds = FPlatformTime::Seconds();
		for (TFuture<void>& Build : Builds)
		{
			Build.Wait();
		}
		UE_LOG(LogAcRuntimeContent, Log,
			TEXT("waited %.2fs at shutdown for %d detached representation build(s)"),
			FPlatformTime::Seconds() - StartSeconds, Builds.Num());
	}

	FMeshRepPayload::FMeshRepPayload() = default;
	FMeshRepPayload::~FMeshRepPayload() = default;

	bool FMeshRepPayload::HasAnyRepresentation() const
	{
		return DistanceField.IsValid() || Cards.IsValid();
	}

	uint64 FMeshRepPayload::ResourceBytes() const
	{
		uint64 Bytes = 0;
		if (DistanceField.IsValid())
		{
			Bytes = AddCharge(Bytes, static_cast<uint64>(DistanceField->GetResourceSizeBytes()));
		}
		if (Cards.IsValid())
		{
			Bytes = AddCharge(Bytes, static_cast<uint64>(Cards->GetResourceSizeBytes()));
		}
		return Bytes;
	}

	FAcMeshRepSolidShell EnvCellSolidShell()
	{
		FAcMeshRepSolidShell Shell;
		Shell.Cm = FMath::Max(0.0f, CVarEnvCellSolidShellCm.GetValueOnAnyThread());
		return Shell;
	}

	// A budget override: the 0D4A stepped Sanctuary fortress keeps only its street cards (the
	// input winding). Its 29 shells' room-seen faces are real, but the fortress is far larger than
	// any other building, and with them its upper rooms ran 12% over the High atlas (#4095).
	static bool IsStreetSideOnlyBuildingShell(uint32 ModelId)
	{
		static constexpr uint32 StreetSideOnlyModels[] = {
			0x010034C6, 0x010034CA, 0x010034CD, 0x010034D0, 0x010034D3, 0x010034D6, 0x010034D9,
		};
		for (const uint32 Model : StreetSideOnlyModels)
		{
			if (Model == ModelId)
			{
				return true;
			}
		}
		return false;
	}

	FAcMeshRepSolidShell BuildingSolidShell(uint32 ModelId)
	{
		FAcMeshRepSolidShell Shell;
		Shell.Cm = FMath::Max(0.0f, CVarBuildingSolidShellCm.GetValueOnAnyThread());
		Shell.bCentred = true;
		Shell.bCardsBothSides = !IsStreetSideOnlyBuildingShell(ModelId);
		return Shell;
	}

	// The building's rooms as one triangle list in the shell's mesh space, each EnvCell shape's
	// input winding kept: it faces the room, as the EnvCell cards rely on. A shape the archive
	// cannot supply is left out (its room then reads as open space).
	static void ResolveShellRooms(const FAcMeshRepSolidShell& Shell,
		TArray<FVector3f>& OutPositions, TArray<uint32>& OutIndices)
	{
		OutPositions.Reset();
		OutIndices.Reset();
		if (!Shell.RoomArchive.IsValid())
		{
			return;
		}
		for (const FAcShellRoom& Room : Shell.Rooms)
		{
			TArray<uint8> Payload;
			FAcRuntimeStaticMeshData Mesh;
			FString Error;
			if (!Shell.RoomArchive->Read(EAcRuntimeContentKind::StaticMesh, Room.ShapeKey, 0, Payload, Error) ||
				!FAcRuntimeStaticMesh::Decode(Payload, Mesh, Error))
			{
				UE_LOG(LogAcRuntimeContent, Verbose, TEXT("shell room shape 0x%08X unavailable: %s"),
					Room.ShapeKey, *Error);
				continue;
			}
			const uint32 Base = static_cast<uint32>(OutPositions.Num());
			for (const FAcRuntimeStaticMeshVertex& Vertex : Mesh.Vertices)
			{
				OutPositions.Add(Room.CellToShell.TransformPosition(Vertex.Position));
			}
			for (const uint32 Index : Mesh.Indices)
			{
				OutIndices.Add(Base + Index);
			}
		}
	}

	void BuildMeshRepresentation(
		uint64 Key,
		TConstArrayView<FVector3f> Positions,
		TConstArrayView<uint32> Indices,
		const FAcMeshRepSolidShell& Shell,
		FMeshRepPayload& Out)
	{
		if (MattekarMeshRepresentation::AreRepresentationBuildsStoppedForExit())
		{
			return; // #7307: a build still queued at exit is not worth a disk read or an embree scene
		}
		MattekarMeshRepresentation::FRuntimeMeshGeometry Geometry;
		Geometry.Positions = Positions;
		Geometry.Indices = Indices;
		Geometry.SolidShellCm = FMath::Max(0.0f, Shell.Cm);
		Geometry.bSolidShellCentred = Shell.bCentred;
		// A shell seen from both sides (a building exterior) gets cards from both windings: the
		// street side and the roof underside (#4095). Card input, so it keys its own entries.
		Geometry.bCardsFromBothWindings = Geometry.SolidShellCm > 0.0f && Shell.bCardsBothSides;
		// Its rooms decide where the room-side cards are seen (#4095).
		TArray<FVector3f> RoomPositions;
		TArray<uint32> RoomIndices;
		Geometry.bCardWholeRoomSide = Geometry.bCardsFromBothWindings && Shell.bRoomsUnknown;
		if (Geometry.bCardsFromBothWindings && !Shell.bRoomsUnknown)
		{
			ResolveShellRooms(Shell, RoomPositions, RoomIndices);
			Geometry.RoomPositions = RoomPositions;
			Geometry.RoomIndices = RoomIndices;
		}
		// AC's DAT geometry is single-sided and interior-facing (EnvCell shells enclose the
		// viewer), so a signed distance field built from outside sees only backfaces and
		// degenerates to an empty field -- live-diagnosed as black mesh-DF visualization and "no
		// mesh cards" (yellow) Lumen scene hits throughout dungeon interiors. Build both
		// representations as if two-sided (the stock-UE answer for such content): the DF becomes
		// an unsigned thin band that traces from either side, and card generation switches to
		// the two-sided box projection whose cards capture both faces, which is how enclosed
		// interiors read under software Lumen.
		Geometry.bGenerateAsIfTwoSided = true;
		const int32 VertexCount = Positions.Num();
		const int32 TriCount = Indices.Num() / 3;

		const bool bWantDistanceField =
			MattekarMeshRepresentation::IsRuntimeDistanceFieldGenerationEnabled();
		const bool bWantCards = MattekarMeshRepresentation::IsRuntimeLumenCardGenerationEnabled();
		const bool bDiskCache = MattekarMeshRepresentation::IsMeshRepresentationDiskCacheEnabled();

		// ADR 0041 s4: persist-once disk cache. Try the disk tier before paying the embree build,
		// so generation is first-ever-visit only; whatever is still missing afterwards is
		// generated below and the union re-stored.
		uint64 GeometryHash = 0;
		if (bDiskCache && (bWantDistanceField || bWantCards))
		{
			GeometryHash = MattekarMeshRepresentation::ComputeMeshRepresentationHash(
				Geometry, /*DistanceFieldResolutionScale*/ 1.0f);
			Out.GeometryHash = GeometryHash;
			TUniquePtr<FDistanceFieldVolumeData> DiskDistanceField;
			TUniquePtr<FCardRepresentationData> DiskCards;
			if (bWantDistanceField)
			{
				DiskDistanceField = MakeUnique<FDistanceFieldVolumeData>();
			}
			if (bWantCards)
			{
				DiskCards = MakeUnique<FCardRepresentationData>();
			}
			const MattekarMeshRepresentation::FMeshRepDiskCacheLoad Loaded =
				MattekarMeshRepresentation::LoadMeshRepresentationFromDisk(
					GeometryHash, DiskDistanceField.Get(), DiskCards.Get());
			if (Loaded.bDistanceField)
			{
				Out.DistanceField = MoveTemp(DiskDistanceField);
				Out.bDistanceFieldFromDisk = true;
			}
			if (Loaded.bCards)
			{
				Out.Cards = MoveTemp(DiskCards);
				Out.bCardsFromDisk = true;
			}
			if (Out.bDistanceFieldFromDisk || Out.bCardsFromDisk)
			{
				// Per-mesh cache-hit trace: fires for every drawable streamed from the
				// disk cache, so hundreds per second during world warmup. Verbose.
				UE_LOG(LogAcRuntimeContent, Verbose,
					TEXT("runtime meshrep disk hit 0x%016llX: df=%d cards=%d (%d verts, %d tris)"),
					Key, Out.bDistanceFieldFromDisk ? 1 : 0, Out.bCardsFromDisk ? 1 : 0,
					VertexCount, TriCount);
			}
		}

		bool bGeneratedAnything = false;
		if (bWantDistanceField && !Out.bDistanceFieldFromDisk)
		{
			Out.DistanceField = MakeUnique<FDistanceFieldVolumeData>();
			const MattekarMeshRepresentation::FDistanceFieldResult DfResult =
				MattekarMeshRepresentation::GenerateStaticMeshDistanceField(
					Geometry, /*DistanceFieldResolutionScale*/ 1.0f, *Out.DistanceField);
			if (!DfResult.bGenerated)
			{
				Out.DistanceField.Reset();
			}
			bGeneratedAnything |= DfResult.bGenerated;
			// Success is a per-mesh trace (one per drawable built at runtime, a flood
			// during warmup) -> Verbose. Failure drops the Lumen distance field for this
			// mesh, so it stays default-visible as a Warning.
			if (DfResult.bGenerated)
			{
				UE_LOG(LogAcRuntimeContent, Verbose,
					TEXT("runtime distance field 0x%016llX: generated=1 %.3fs %.2fMB (%d verts, %d tris)"),
					Key, DfResult.BuildSeconds,
					DfResult.ResourceBytes / 1024.0 / 1024.0, VertexCount, TriCount);
			}
			else if (!MattekarMeshRepresentation::AreRepresentationBuildsStoppedForExit()) // an exiting engine stops builds part-way (#7307)
			{
				UE_LOG(LogAcRuntimeContent, Warning,
					TEXT("runtime distance field 0x%016llX failed to generate (%d verts, %d tris); Lumen distance field dropped"),
					Key, VertexCount, TriCount);
			}
		}

		if (bWantCards && !Out.bCardsFromDisk)
		{
			Out.Cards = MakeUnique<FCardRepresentationData>();
			// ACSM's corrected corner order already faces the ROOM. Keep it for EnvCell cards
			// and build one-sided so the engine's depth-layered clustering
			// (skipped by the as-if-two-sided "foliage" shortcut) then places cards inside the
			// room whose capture starts past the near wall and sees the far wall's inner face.
			// A shell seen from both sides (a building exterior) also traces the reversed
			// winding (bCardsFromBothWindings) so the street side and roof underside both have
			// cards.
			MattekarMeshRepresentation::FRuntimeMeshGeometry CardGeometry = Geometry;
			if (Geometry.SolidShellCm > 0.0f)
			{
				CardGeometry.bGenerateAsIfTwoSided = false;
			}
			const MattekarMeshRepresentation::FMeshCardResult CardResult =
				MattekarMeshRepresentation::GenerateStaticMeshCards(CardGeometry, *Out.Cards);
			if (!CardResult.bGenerated)
			{
				Out.Cards.Reset();
			}
			bGeneratedAnything |= CardResult.bGenerated;
			// Success -> Verbose (per-mesh flood during warmup); failure drops the Lumen
			// cards for this mesh, so it stays default-visible as a Warning.
			if (CardResult.bGenerated)
			{
				UE_LOG(LogAcRuntimeContent, Verbose,
					TEXT("runtime lumen cards 0x%016llX: generated=1 %.3fs %d cards (%d verts, %d tris)"),
					Key, CardResult.BuildSeconds, CardResult.NumCards,
					VertexCount, TriCount);
			}
			else if (!MattekarMeshRepresentation::AreRepresentationBuildsStoppedForExit())
			{
				UE_LOG(LogAcRuntimeContent, Warning,
					TEXT("runtime lumen cards 0x%016llX failed to generate (%d verts, %d tris); Lumen cards dropped"),
					Key, VertexCount, TriCount);
			}
			if (CardResult.bGenerated && UE_LOG_ACTIVE(LogAcRuntimeContent, Verbose))
			{
				// Diagnostic: which faces of the mesh the cards cover (Holtburg interior-shell study).
				const FMeshCardsBuildData& Built = Out.Cards->MeshCardsBuildData;
				UE_LOG(LogAcRuntimeContent, Verbose, TEXT("runtime lumen cards 0x%016llX: bounds min=(%.0f,%.0f,%.0f) max=(%.0f,%.0f,%.0f) twoSided=%d"),
					Key, Built.Bounds.Min.X, Built.Bounds.Min.Y, Built.Bounds.Min.Z,
					Built.Bounds.Max.X, Built.Bounds.Max.Y, Built.Bounds.Max.Z, Built.bMostlyTwoSided ? 1 : 0);
				for (int32 CardIndex = 0; CardIndex < Built.CardBuildData.Num(); ++CardIndex)
				{
					const FLumenCardBuildData& Card = Built.CardBuildData[CardIndex];
					UE_LOG(LogAcRuntimeContent, Verbose, TEXT("runtime lumen card 0x%016llX[%d]: dir=%d origin=(%.0f,%.0f,%.0f) extent=(%.0f,%.0f,%.0f) axisZ=(%.1f,%.1f,%.1f)"),
						Key, CardIndex, Card.AxisAlignedDirectionIndex,
						Card.OBB.Origin.X, Card.OBB.Origin.Y, Card.OBB.Origin.Z,
						Card.OBB.Extent.X, Card.OBB.Extent.Y, Card.OBB.Extent.Z,
						Card.OBB.AxisZ.X, Card.OBB.AxisZ.Y, Card.OBB.AxisZ.Z);
				}
			}
		}

		if (bDiskCache && bGeneratedAnything)
		{
			// Store the union (freshly generated + disk-loaded parts) so the file converges on
			// both representations across launches with different cvar states.
			Out.bStoreFailed = !MattekarMeshRepresentation::StoreMeshRepresentationToDisk(
				GeometryHash, Out.DistanceField.Get(), Out.Cards.Get());
		}
		if (Out.DistanceField.IsValid())
		{
			MattekarMeshRepresentation::CompactDistanceFieldInMemory(*Out.DistanceField); // after the store above
		}
	}

	bool AttachMeshRepresentation(UStaticMesh* Mesh, FMeshRepPayload& Payload)
	{
		if (Mesh == nullptr || Mesh->GetRenderData() == nullptr ||
			Mesh->GetRenderData()->LODResources.IsEmpty())
		{
			return false;
		}
		// Fill only EMPTY slots. A slot that already holds data may be referenced by a live
		// proxy (or by the Lumen scene through it), and nothing here synchronises with the
		// render thread, so it is never freed or swapped; a fast-built runtime mesh starts with
		// both null and receives exactly one build, so in practice both slots are empty.
		FStaticMeshLODResources& Lod = Mesh->GetRenderData()->LODResources[0];
		bool bAttached = false;
		if (Payload.DistanceField.IsValid() && Lod.DistanceFieldData == nullptr)
		{
			Lod.DistanceFieldData = Payload.DistanceField.Release();
			bAttached = true;
		}
		if (Payload.Cards.IsValid() && Lod.CardRepresentationData == nullptr)
		{
			Lod.CardRepresentationData = Payload.Cards.Release();
			bAttached = true;
		}
		return bAttached;
	}
}

void UAcRuntimeContentCacheDomain::DrainMeshRepresentations()
{
	using namespace AcRuntimeContentCachePrivate;
	check(IsInGameThread());
	// One reverse lookup (mesh -> components) shared by every attach this tick; built lazily on
	// the first attach that has a live mesh, so a tick with nothing to attach pays nothing.
	TOptional<FObjectCacheContextScope> ComponentLookup;
	int32 Attached = 0;
	while (Attached < MaximumMeshRepAttachesPerTick)
	{
		TUniquePtr<FMeshRepPayload> Payload = DequeueCompletedMeshRep();
		if (!Payload.IsValid())
		{
			break;
		}
		if (!Payload->HasAnyRepresentation())
		{
			continue; // cancelled mid-flight, or both generators off / failed
		}
		FAcRuntimeContentResidentMesh* Entry = Resident.Find(Payload->Key);
		if (Entry == nullptr)
		{
			if (PendingKeys.Contains(Payload->Key))
			{
				// The build beat the commit: hold it, DrainCompletions attaches it at commit.
				HoldMeshRep(MoveTemp(Payload));
			}
			else
			{
				++MeshRepDropped; // evicted, rejected, or cancelled; the disk cache keeps it
			}
			continue;
		}
		const bool bDistanceField = Payload->DistanceField.IsValid();
		const bool bCards = Payload->Cards.IsValid();
		const uint64 PayloadBytes = Payload->ResourceBytes();
		// Admit the payload against the hard resident budget BEFORE attaching, exactly as a
		// commit does: touch the entry so it is the newest, evict other unpinned entries as
		// needed, and drop the payload if the budget still cannot take it (pinned residents fill
		// it). MakeRoom can only reach this entry when it is the sole unpinned resident, so
		// re-find it afterwards.
		Entry->LastUse = ++UseSerial;
		if (!MakeRoom(PayloadBytes) || (Entry = Resident.Find(Payload->Key)) == nullptr)
		{
			++MeshRepDropped;
			UE_LOG(LogAcRuntimeContent, Verbose,
				TEXT("runtime meshrep 0x%016llX: dropped, %.2fMB does not fit the resident budget"),
				Payload->Key, PayloadBytes / 1024.0 / 1024.0);
			continue;
		}
		if (!AttachMeshRepresentation(Entry->Mesh, *Payload))
		{
			++MeshRepDropped;
			continue;
		}
		// The proxy that exists captured null representations at creation; a render-state
		// recreate on every component drawing this mesh makes the refreshed proxies register the
		// distance field and cards with the Lumen scene (the terrain drain's pattern, widened to
		// the many components one resident mesh can back).
		if (!ComponentLookup.IsSet())
		{
			ComponentLookup.Emplace();
		}
		for (IStaticMeshComponent* Component :
			ComponentLookup->GetContext().GetStaticMeshComponents(Entry->Mesh))
		{
			if (IPrimitiveComponent* Primitive =
					Component != nullptr ? Component->GetPrimitiveComponentInterface() : nullptr)
			{
				Primitive->MarkRenderStateDirty();
			}
		}
		// The late payload joins the entry's resident charge; at commit the mesh's own resource
		// size (FStaticMeshRenderData::GetResourceSizeEx) already covers a representation that
		// was attached there.
		Entry->ChargeBytes = AddCharge(Entry->ChargeBytes, PayloadBytes);
		ResidentBytes = AddCharge(ResidentBytes, PayloadBytes);
		MaximumResidentBytes = FMath::Max(MaximumResidentBytes, ResidentBytes);
		++MeshRepAttaches;
		++MeshRepLateAttaches;
		++Attached;
		UE_LOG(LogAcRuntimeContent, Verbose,
			TEXT("runtime meshrep 0x%016llX: attached late df=%d cards=%d %.3fs %.2fMB disk(df=%d cards=%d)"),
			Payload->Key, bDistanceField ? 1 : 0, bCards ? 1 : 0, Payload->BuildSeconds,
			PayloadBytes / 1024.0 / 1024.0, Payload->bDistanceFieldFromDisk ? 1 : 0,
			Payload->bCardsFromDisk ? 1 : 0);
	}
}
