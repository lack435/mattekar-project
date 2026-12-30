#include "AcMeshRepPrecompute.h"

#include "AcBridgeLog.h"
#include "AcRuntimeContentArchive.h"
#include "AcRuntimeContentCacheMeshRep.h"
#include "AcRuntimeStaticMesh.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerTerrainMeshRep.h"
#include "MattekarMeshRepresentation.h"
#include "Util/AcManifest.h"

#include "Async/ParallelFor.h"
#include "DistanceFieldAtlas.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "MeshCardBuild.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace AcMeshRepPrecompute
{
	namespace
	{
		// Builds are fanned out in slices so the game thread's serial part (terrain geometry from
		// the shared cut-file handle, archive index walks) interleaves with progress output and
		// the per-slice geometry stays a bounded allocation.
		constexpr int32 SliceItems = 512;

		struct FItemOutcome
		{
			uint64 GeometryHash = 0;
			bool bHit = false;
			bool bGenerated = false;
			bool bFailed = false;
			double Seconds = 0.0;
		};

		// One (SourceId, Variant) record of a corpus, or one terrain landblock.
		struct FWorkItem
		{
			uint32 SourceId = 0;
			uint32 Variant = 0;
		};

		void Accumulate(FAcMeshRepPrecomputeClassStats& Stats, const FItemOutcome& Outcome)
		{
			++Stats.Items;
			if (Outcome.bFailed)
			{
				++Stats.Failed;
			}
			else if (Outcome.bGenerated)
			{
				++Stats.Generated;
			}
			else if (Outcome.bHit)
			{
				++Stats.Hits;
			}
			Stats.BuildSeconds += Outcome.Seconds;
			Stats.MaxBuildSeconds = FMath::Max(Stats.MaxBuildSeconds, Outcome.Seconds);
		}

		// Sums the on-disk size of the files this slice produced or found, once per distinct hash
		// (identical geometry across records shares a file, and a shared file is counted once),
		// and records each file's name as visited so the run can prune everything else.
		void AccumulateBytes(FAcMeshRepPrecomputeClassStats& Stats, TSet<uint64>& SeenHashes,
			TSet<FString>& VisitedNames, TConstArrayView<FItemOutcome> Outcomes)
		{
			IFileManager& FileManager = IFileManager::Get();
			for (const FItemOutcome& Outcome : Outcomes)
			{
				if (Outcome.GeometryHash == 0 || Outcome.bFailed)
				{
					continue;
				}
				bool bAlreadySeen = false;
				SeenHashes.Add(Outcome.GeometryHash, &bAlreadySeen);
				if (bAlreadySeen)
				{
					continue;
				}
				const FString FilePath =
					MattekarMeshRepresentation::GetMeshRepresentationDiskCacheFilePath(
						Outcome.GeometryHash);
				VisitedNames.Add(FPaths::GetCleanFilename(FilePath));
				const int64 Bytes = FileManager.FileSize(*FilePath);
				if (Bytes > 0)
				{
					Stats.Bytes += Bytes;
				}
			}
		}

		void LogProgress(EAcMeshRepPrecomputeClass Class, int32 Done, int32 Total,
			const FAcMeshRepPrecomputeClassStats& Stats)
		{
			UE_LOG(LogAcRuntimeContent, Display,
				TEXT("meshrep precompute %s: %d/%d (hits %d, generated %d, failed %d, %.1f MB)"),
				GetClassName(Class), Done, Total, Stats.Hits, Stats.Generated, Stats.Failed,
				Stats.Bytes / 1024.0 / 1024.0);
		}

		int32 ApplyLimit(int32 Count, const FAcMeshRepPrecomputeOptions& Options)
		{
			return Options.MaxItemsPerClass > 0 ? FMath::Min(Count, Options.MaxItemsPerClass) : Count;
		}

		// Walk one corpus: every (SourceId, Variant) StaticMesh record. A variant CAN carry its own
		// geometry (a particle's alternate Gfx is keyed as a variant of its root), so nothing is
		// skipped; a variant whose geometry matches a record already walked simply hashes to the
		// same file and counts as a hit.
		bool WalkCorpus(EAcMeshRepPrecomputeClass Class, const TCHAR* ArtifactName,
			const FAcMeshRepPrecomputeOptions& Options, FAcMeshRepPrecomputeClassStats& Stats,
			TSet<FString>& VisitedNames, FString& OutError)
		{
			const FString ArchivePath = Options.SourceDirectory.IsEmpty()
				? AcUtil::AcLooseArtifactPath(ArtifactName) : Options.SourceDirectory / ArtifactName;
			FString LoadError;
			TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive =
				ArchivePath.IsEmpty() ? nullptr : FAcRuntimeContentArchive::Load(ArchivePath, LoadError);
			if (!Archive.IsValid())
			{
				OutError = FString::Printf(TEXT("%s: %s"), GetClassName(Class),
					LoadError.IsEmpty() ? TEXT("artifact not resolved") : *LoadError);
				return false;
			}
			TArray<TPair<uint32, uint32>> Records;
			Archive->EnumerateRecords(EAcRuntimeContentKind::StaticMesh, Records);
			TArray<FWorkItem> Items;
			Items.Reserve(Records.Num());
			for (const TPair<uint32, uint32>& Record : Records)
			{
				FWorkItem& Item = Items.AddDefaulted_GetRef();
				Item.SourceId = Record.Key;
				Item.Variant = Record.Value;
			}
			const int32 Total = ApplyLimit(Items.Num(), Options);
			UE_LOG(LogAcRuntimeContent, Display,
				TEXT("meshrep precompute %s: %s -- %d static-mesh records, walking %d"),
				GetClassName(Class), *ArchivePath, Records.Num(), Total);

			TSet<uint64> SeenHashes;
			TArray<FItemOutcome> Outcomes;
			for (int32 SliceStart = 0; SliceStart < Total; SliceStart += SliceItems)
			{
				const int32 SliceCount = FMath::Min(SliceItems, Total - SliceStart);
				Outcomes.Reset();
				Outcomes.AddDefaulted(SliceCount);
				ParallelFor(SliceCount, [&](int32 SliceIndex)
				{
					const FWorkItem& Item = Items[SliceStart + SliceIndex];
					FItemOutcome& Outcome = Outcomes[SliceIndex];
					const double Start = FPlatformTime::Seconds();
					TArray<uint8> Payload;
					FString Error;
					FAcRuntimeStaticMeshData Mesh;
					if (!Archive->Read(EAcRuntimeContentKind::StaticMesh, Item.SourceId,
							Item.Variant, Payload, Error) ||
						!FAcRuntimeStaticMesh::Decode(Payload, Mesh, Error) ||
						Mesh.Vertices.Num() == 0 || Mesh.Indices.Num() < 3)
					{
						Outcome.bFailed = true;
						UE_LOG(LogAcRuntimeContent, Warning,
							TEXT("meshrep precompute %s 0x%08X/0x%08X: %s"), GetClassName(Class),
							Item.SourceId, Item.Variant,
							Error.IsEmpty() ? TEXT("empty geometry") : *Error);
						return;
					}
					TArray<FVector3f> Positions;
					Positions.Reserve(Mesh.Vertices.Num());
					for (const FAcRuntimeStaticMeshVertex& Vertex : Mesh.Vertices)
					{
						Positions.Add(Vertex.Position);
					}
					AcRuntimeContentCachePrivate::FMeshRepPayload Built;
					const uint64 Key = (static_cast<uint64>(Item.SourceId) << 32) | Item.Variant;
					// The envcell class ships the same solid-shell field the runtime builds. The
					// setup class ships the corpus default; a landblock building shell (marked by
					// the streamer at runtime) regenerates on first visit under its own hash.
					AcRuntimeContentCachePrivate::BuildMeshRepresentation(
						Key, Positions, Mesh.Indices,
						Class == EAcMeshRepPrecomputeClass::EnvCell
							? AcRuntimeContentCachePrivate::EnvCellSolidShell() : FAcMeshRepSolidShell(),
						Built);
					Outcome.GeometryHash = Built.GeometryHash;
					// Both representations are wanted (Run checks the cvars), so an item with
					// either missing, or whose store failed, is an incomplete shipped entry.
					const bool bComplete = Built.DistanceField.IsValid() && Built.Cards.IsValid();
					Outcome.bFailed = !bComplete || Built.bStoreFailed;
					Outcome.bHit = Built.bDistanceFieldFromDisk && Built.bCardsFromDisk;
					Outcome.bGenerated = !Outcome.bFailed && !Outcome.bHit;
					Outcome.Seconds = FPlatformTime::Seconds() - Start;
					if (Outcome.bFailed)
					{
						UE_LOG(LogAcRuntimeContent, Warning,
							TEXT("meshrep precompute %s 0x%08X/0x%08X: df=%d cards=%d store_failed=%d"),
							GetClassName(Class), Item.SourceId, Item.Variant,
							Built.DistanceField.IsValid() ? 1 : 0, Built.Cards.IsValid() ? 1 : 0,
							Built.bStoreFailed ? 1 : 0);
					}
				}, EParallelForFlags::Unbalanced);
				for (const FItemOutcome& Outcome : Outcomes)
				{
					Accumulate(Stats, Outcome);
				}
				AccumulateBytes(Stats, SeenHashes, VisitedNames, Outcomes);
				LogProgress(Class, SliceStart + SliceCount, Total, Stats);
			}
			return true;
		}

		bool WalkTerrain(const FAcMeshRepPrecomputeOptions& Options,
			FAcMeshRepPrecomputeClassStats& Stats, int32& OutBlocksInWorld,
			TSet<FString>& VisitedNames, FString& OutError)
		{
			// A streamer with no subsystem: only the terrain blobs are loaded, and the geometry
			// build is the one SpawnTerrainGenerated uses.
			TStrongObjectPtr<UAcWorldStreamer> Streamer(
				NewObject<UAcWorldStreamer>(GetTransientPackage()));
			if (!Streamer.IsValid() || !Streamer->InitializeTerrainGeometrySource())
			{
				OutError = TEXT("terrain: terrain_world.bin is absent, unreadable, or truncated (see the log)");
				return false;
			}
			// The cell shapes each block's field carves out (#4021), read as the runtime reads them.
			FString EnvCellError;
			const FString EnvCellPath = AcUtil::AcLooseArtifactPath(TEXT("runtime-envcell-shapes.accontent"));
			const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> EnvCellArchive =
				EnvCellPath.IsEmpty() ? nullptr : FAcRuntimeContentArchive::Load(EnvCellPath, EnvCellError);
			if (!EnvCellArchive.IsValid())
			{
				UE_LOG(LogAcRuntimeContent, Warning,
					TEXT("meshrep precompute terrain: no envcell shapes (%s); blocks with cells will not match the runtime"),
					EnvCellError.IsEmpty() ? TEXT("artifact not resolved") : *EnvCellError);
			}
			TArray<uint32> Words;
			Streamer->GetTerrainLandblockWords(Words);
			OutBlocksInWorld = Words.Num();
			const int32 Stride = FMath::Max(1, Options.TerrainStride);
			TArray<uint32> Selected;
			Selected.Reserve(Words.Num() / Stride + 1);
			for (int32 Index = 0; Index < Words.Num(); Index += Stride)
			{
				Selected.Add(Words[Index]);
			}
			if (!Options.TerrainBlocks.IsEmpty())
			{
				Selected = Options.TerrainBlocks;
			}
			const int32 Total = ApplyLimit(Selected.Num(), Options);
			const float ResolutionScale = AcTerrainMeshRep::GetTerrainDistanceFieldResolutionScale();
			UE_LOG(LogAcRuntimeContent, Display,
				TEXT("meshrep precompute terrain: %d landblocks in the world, stride %d, walking %d (DF resolution scale %.2f)"),
				Words.Num(), Stride, Total, ResolutionScale);

			struct FTerrainWork
			{
				uint32 Word = 0;
				TArray<FVector3f> Positions;
				TArray<uint32> Indices;
				TArray<AcTerrainMeshRep::FTerrainCarveCell> CarveCells;
			};
			TSet<uint64> SeenHashes;
			TArray<FTerrainWork> Slice;
			TArray<FItemOutcome> Outcomes;
			for (int32 SliceStart = 0; SliceStart < Total; SliceStart += SliceItems)
			{
				const int32 SliceCount = FMath::Min(SliceItems, Total - SliceStart);
				Slice.Reset();
				Slice.AddDefaulted(SliceCount);
				Outcomes.Reset();
				Outcomes.AddDefaulted(SliceCount);
				// Geometry on this thread: the cut-file handle is shared and seeked per block.
				for (int32 SliceIndex = 0; SliceIndex < SliceCount; ++SliceIndex)
				{
					FTerrainWork& Work = Slice[SliceIndex];
					Work.Word = Selected[SliceStart + SliceIndex];
					if (!Streamer->BuildTerrainRepresentationGeometry(
							Work.Word, Work.Positions, Work.Indices, Work.CarveCells))
					{
						Outcomes[SliceIndex].bFailed = true;
					}
				}
				ParallelFor(SliceCount, [&](int32 SliceIndex)
				{
					FItemOutcome& Outcome = Outcomes[SliceIndex];
					if (Outcome.bFailed)
					{
						return;
					}
					const FTerrainWork& Work = Slice[SliceIndex];
					const double Start = FPlatformTime::Seconds();
					TArray<MattekarMeshRepresentation::FCarveBox> CarveBoxes;
					AcTerrainMeshRep::ResolveCarveBoxes(EnvCellArchive.Get(), Work.CarveCells, CarveBoxes);
					AcTerrainMeshRep::FTerrainRepresentationBuild Built;
					AcTerrainMeshRep::BuildTerrainRepresentation(Work.Positions, Work.Indices, CarveBoxes,
						ResolutionScale, /*bWantDistanceField*/ true, /*bWantCards*/ true, Built);
					Outcome.GeometryHash = Built.GeometryHash;
					const bool bComplete = Built.DistanceField.IsValid() && Built.Cards.IsValid();
					Outcome.bFailed = !bComplete || Built.bStoreFailed;
					Outcome.bHit = Built.bDistanceFieldFromDisk && Built.bCardsFromDisk;
					Outcome.bGenerated = !Outcome.bFailed && !Outcome.bHit;
					Outcome.Seconds = FPlatformTime::Seconds() - Start;
					if (!Options.TerrainBlocks.IsEmpty())
					{
						UE_LOG(LogAcRuntimeContent, Display,
							TEXT("meshrep precompute terrain 0x%04X: distance field %.3f s, cards %.3f s, triangles %d, carve boxes %d, key %016llx"),
							Work.Word, Built.DistanceFieldSeconds, Built.CardSeconds, Work.Indices.Num() / 3,
							CarveBoxes.Num(), Built.GeometryHash);
					}
					if (Outcome.bFailed)
					{
						UE_LOG(LogAcRuntimeContent, Warning,
							TEXT("meshrep precompute terrain 0x%04X: df=%d cards=%d store_failed=%d"),
							Work.Word, Built.DistanceField.IsValid() ? 1 : 0,
							Built.Cards.IsValid() ? 1 : 0, Built.bStoreFailed ? 1 : 0);
					}
				}, Options.TerrainBlocks.IsEmpty() ? EParallelForFlags::Unbalanced : EParallelForFlags::ForceSingleThread);
				for (const FItemOutcome& Outcome : Outcomes)
				{
					Accumulate(Stats, Outcome);
				}
				AccumulateBytes(Stats, SeenHashes, VisitedNames, Outcomes);
				LogProgress(EAcMeshRepPrecomputeClass::Terrain, SliceStart + SliceCount, Total, Stats);
			}
			Streamer->ShutdownTerrainGeometrySource();
			return true;
		}

		// Content-hashed names mean a geometry or parameter change orphans the old entry (issue
		// #1671). Deletes every file IsPrunableOutputFile names: unvisited entries and crashed
		// store temporaries, which the staging tools would refuse. Anything else is left alone,
		// for staging to refuse loudly. False when a delete is refused: the directory would
		// still carry dead entries.
		bool PruneUnvisited(const FString& Directory, const TSet<FString>& VisitedNames,
			FAcMeshRepPrecomputeReport& Report, FString& OutError)
		{
			IFileManager& FileManager = IFileManager::Get();
			TArray<TPair<FString, int64>> Doomed;
			const bool bListed = FileManager.IterateDirectoryStat(*Directory,
				[&](const TCHAR* Path, const FFileStatData& Stat)
				{
					if (Stat.bIsDirectory)
					{
						return true;
					}
					if (IsPrunableOutputFile(FPaths::GetCleanFilename(Path), VisitedNames))
					{
						Doomed.Emplace(FString(Path), Stat.FileSize);
					}
					return true;
				});
			if (!bListed)
			{
				OutError = FString::Printf(TEXT("cannot list %s to prune unvisited entries"), *Directory);
				return false;
			}
			int32 Refused = 0;
			for (const TPair<FString, int64>& File : Doomed)
			{
				if (FileManager.Delete(*File.Key, /*RequireExists*/ false, /*EvenReadOnly*/ true,
						/*Quiet*/ true))
				{
					++Report.PrunedFiles;
					Report.PrunedBytes += File.Value;
				}
				else
				{
					++Refused;
				}
			}
			UE_LOG(LogAcRuntimeContent, Display,
				TEXT("meshrep precompute: pruned %d unvisited file(s) (%.1f MB); %d visited entries kept"),
				Report.PrunedFiles, Report.PrunedBytes / 1024.0 / 1024.0, VisitedNames.Num());
			if (Refused > 0)
			{
				OutError = FString::Printf(TEXT("could not delete %d unvisited file(s) in %s"),
					Refused, *Directory);
				return false;
			}
			return true;
		}

		// Routes both tiers at the output directory for the walk and puts back exactly what the
		// process had before, so an in-process caller keeps its own redirection.
		struct FScopedTierDirectories
		{
			FString PreviousLocal;
			FString PreviousShipped;

			explicit FScopedTierDirectories(const FString& OutputDirectory)
				: PreviousLocal(MattekarMeshRepresentation::GetMeshRepresentationDiskCacheDirectoryOverride())
				, PreviousShipped(MattekarMeshRepresentation::GetMeshRepresentationShippedCacheDirectoryOverride())
			{
				MattekarMeshRepresentation::SetMeshRepresentationDiskCacheDirectoryOverride(OutputDirectory);
				MattekarMeshRepresentation::SetMeshRepresentationShippedCacheDirectoryOverride(OutputDirectory);
			}

			~FScopedTierDirectories()
			{
				MattekarMeshRepresentation::SetMeshRepresentationDiskCacheDirectoryOverride(PreviousLocal);
				MattekarMeshRepresentation::SetMeshRepresentationShippedCacheDirectoryOverride(PreviousShipped);
			}
		};

		// The store path enforces ac.RuntimeMeshRepDiskCacheMaxMB; a shipped tier is authored
		// unbounded. Restored on scope exit so an in-process caller (tests) keeps its setting.
		struct FScopedUnboundedCache
		{
			IConsoleVariable* Variable = nullptr;
			int32 Previous = 0;

			FScopedUnboundedCache()
				: Variable(IConsoleManager::Get().FindConsoleVariable(TEXT("ac.RuntimeMeshRepDiskCacheMaxMB")))
			{
				if (Variable)
				{
					Previous = Variable->GetInt();
					Variable->Set(0, ECVF_SetByCode);
				}
			}

			~FScopedUnboundedCache()
			{
				if (Variable)
				{
					Variable->Set(Previous, ECVF_SetByCode);
				}
			}
		};
	}

	const TCHAR* GetShippedTierVersionFileName()
	{
		return TEXT("meshrep_tier_version.txt");
	}

	bool IsPrunableOutputFile(const FString& Name, const TSet<FString>& VisitedNames)
	{
		// The store's names are lowercase hex (MkRepresentationDiskCache.cpp CacheFileName, and
		// the temp suffix it writes through).
		const auto IsHexRun = [&Name](int32 Start, int32 Count)
		{
			for (int32 Index = Start; Index < Start + Count; ++Index)
			{
				const TCHAR Char = Name[Index];
				if (!((Char >= TEXT('0') && Char <= TEXT('9')) || (Char >= TEXT('a') && Char <= TEXT('f'))))
				{
					return false;
				}
			}
			return true;
		};
		constexpr int32 HashChars = 16;
		const FStringView EntrySuffix = TEXTVIEW(".mkrep");
		const int32 EntryChars = HashChars + EntrySuffix.Len();
		if (Name.Len() < EntryChars || !IsHexRun(0, HashChars) ||
			!FStringView(Name).Mid(HashChars, EntrySuffix.Len()).Equals(EntrySuffix, ESearchCase::CaseSensitive))
		{
			return false;
		}
		if (Name.Len() == EntryChars)
		{
			return !VisitedNames.Contains(Name);
		}
		// "<entry>.<8 hex>.<8 hex>.tmp"
		return Name.Len() == EntryChars + 22 && Name[EntryChars] == TEXT('.') &&
			IsHexRun(EntryChars + 1, 8) && Name[EntryChars + 9] == TEXT('.') &&
			IsHexRun(EntryChars + 10, 8) && Name.EndsWith(TEXT(".tmp"), ESearchCase::CaseSensitive);
	}

	bool IsShippableTier(const FAcMeshRepPrecomputeOptions& Options)
	{
		return Options.bSetup && Options.bEnvCell && Options.bParticle && !Options.bTerrain
			&& Options.MaxItemsPerClass == 0;
	}

	const TCHAR* GetClassName(EAcMeshRepPrecomputeClass Class)
	{
		switch (Class)
		{
		case EAcMeshRepPrecomputeClass::Terrain: return TEXT("terrain");
		case EAcMeshRepPrecomputeClass::Setup: return TEXT("setup");
		case EAcMeshRepPrecomputeClass::EnvCell: return TEXT("envcell");
		case EAcMeshRepPrecomputeClass::Particle: return TEXT("particle");
		default: return TEXT("unknown");
		}
	}

	int64 FAcMeshRepPrecomputeReport::TotalBytes() const
	{
		int64 Total = 0;
		for (const FAcMeshRepPrecomputeClassStats& Stats : Classes)
		{
			Total += Stats.Bytes;
		}
		return Total;
	}

	int32 FAcMeshRepPrecomputeReport::TotalFailed() const
	{
		int32 Total = 0;
		for (const FAcMeshRepPrecomputeClassStats& Stats : Classes)
		{
			Total += Stats.Failed;
		}
		return Total;
	}

	bool Run(const FAcMeshRepPrecomputeOptions& Options,
		FAcMeshRepPrecomputeReport& OutReport, FString& OutError)
	{
		OutReport = FAcMeshRepPrecomputeReport();
		OutError.Reset();
		if (Options.OutputDirectory.IsEmpty())
		{
			OutError = TEXT("an output directory is required");
			return false;
		}
		if (!MattekarMeshRepresentation::IsMeshRepresentationDiskCacheEnabled() ||
			!MattekarMeshRepresentation::IsRuntimeDistanceFieldGenerationEnabled() ||
			!MattekarMeshRepresentation::IsRuntimeLumenCardGenerationEnabled())
		{
			OutError = TEXT("ac.RuntimeMeshRepDiskCache, ac.RuntimeDistanceFields and ac.RuntimeLumenCards must all be on: the output would be partial");
			return false;
		}
		const FString OutputDirectory = FPaths::ConvertRelativePathToFull(Options.OutputDirectory);
		if (!IFileManager::Get().MakeDirectory(*OutputDirectory, /*Tree*/ true))
		{
			OutError = FString::Printf(TEXT("cannot create %s"), *OutputDirectory);
			return false;
		}
		// Whatever this run turns out to be, the previous run's marker no longer describes the
		// directory: remove it first so a failed, partial or projection run leaves nothing the
		// staging tools would accept.
		const FString MarkerPath = OutputDirectory / GetShippedTierVersionFileName();
		if (IFileManager::Get().FileExists(*MarkerPath) &&
			!IFileManager::Get().Delete(*MarkerPath, /*RequireExists*/ false, /*EvenReadOnly*/ true))
		{
			OutError = FString::Printf(TEXT("cannot remove the previous %s"), *MarkerPath);
			return false;
		}

		// The output directory IS the local tier for the walk, and doubles as the shipped tier
		// so a shipped copy installed on this machine cannot satisfy a lookup and leave the
		// output without that entry.
		const double StartSeconds = FPlatformTime::Seconds();
		bool bAnyClass = false;
		TArray<FString> Errors;
		TSet<FString> VisitedNames;
		{
			FScopedTierDirectories Directories(OutputDirectory);
			FScopedUnboundedCache Unbounded;
			auto Walk = [&](bool bWanted, EAcMeshRepPrecomputeClass Class, const TCHAR* ArtifactName)
			{
				if (!bWanted)
				{
					return;
				}
				FString Error;
				FAcMeshRepPrecomputeClassStats& Stats =
					OutReport.Classes[static_cast<int32>(Class)];
				const bool bOk = Class == EAcMeshRepPrecomputeClass::Terrain
					? WalkTerrain(Options, Stats, OutReport.TerrainBlocksInWorld, VisitedNames, Error)
					: WalkCorpus(Class, ArtifactName, Options, Stats, VisitedNames, Error);
				if (bOk)
				{
					bAnyClass = true;
				}
				else
				{
					Errors.Add(Error);
				}
			};
			Walk(Options.bSetup, EAcMeshRepPrecomputeClass::Setup,
				TEXT("runtime-bound-mesh-corpus.accontent"));
			Walk(Options.bEnvCell, EAcMeshRepPrecomputeClass::EnvCell,
				TEXT("runtime-envcell-shapes.accontent"));
			Walk(Options.bParticle, EAcMeshRepPrecomputeClass::Particle,
				TEXT("runtime-particle-meshes.accontent"));
			Walk(Options.bTerrain, EAcMeshRepPrecomputeClass::Terrain, nullptr);
		}
		OutReport.WallSeconds = FPlatformTime::Seconds() - StartSeconds;
		// Every selected class must have walked: a class whose source could not be opened would
		// leave a silently incomplete shipped tier, so it fails the run even when the others
		// completed (their files are still on disk and count as hits on the next run).
		if (Errors.Num() > 0 || !bAnyClass)
		{
			OutError = Errors.Num() > 0 ? FString::Join(Errors, TEXT("; ")) : TEXT("no class selected");
			return false;
		}
		// The version marker the staging tools check (see the header). Written last and only for
		// a shippable selection with no failed item, so a failed run, a partial run, a smoke run or
		// a size projection leaves no marker and cannot be staged.
		if (!IsShippableTier(Options) || OutReport.TotalFailed() != 0)
		{
			return true;
		}
		// Only a complete, passing walk knows every entry the corpora look up, so only it prunes.
		if (!PruneUnvisited(OutputDirectory, VisitedNames, OutReport, OutError))
		{
			return false;
		}
		const FString Marker = FString::Printf(TEXT("builder=%u\nfile=%u\ntier=props\n"),
			MattekarMeshRepresentation::GetMeshRepresentationBuilderVersion(),
			MattekarMeshRepresentation::GetMeshRepresentationFileVersion());
		if (!FFileHelper::SaveStringToFile(Marker, *MarkerPath,
			FFileHelper::EEncodingOptions::ForceAnsi))
		{
			OutError = FString::Printf(TEXT("cannot write %s"), *MarkerPath);
			return false;
		}
		return true;
	}
}
