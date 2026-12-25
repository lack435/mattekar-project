#pragma once

// File-local helpers extracted from AcAssetLibrary.cpp so the domain, its rendition
// participants (AcAssetLibraryRenditionParticipants.*), and the automation tests
// (AcAssetLibraryTests.cpp) share one definition across translation units. Everything lives
// in namespace AcAssetLibraryPrivate; the module uses unity builds, so callers qualify these
// explicitly instead of a file-scope using-directive. Templates and the constant are defined
// here; non-template bodies live in AcAssetLibraryUtilities.cpp.

#include "AcAssetLibrary.h"                 // EAcSetupMeshPlanSource, FAcEmitterSpec
#include "MattekarRenditionSubsystem.h"     // FMattekarRenditionProviderRecord, EMattekarRenditionContextualMeshKind
#include "MattekarRepresentationPlanning.h" // EMattekarRepresentationFallbackReason, FMattekarExactArchiveArtifactV1
#include "Async/Future.h"
#include "Engine/StreamableManager.h"

class FJsonObject;
class UTexture2DArray;
struct FTexturePlatformData;
enum class EAcRuntimeContentRequestFailure : uint8;

namespace AcAssetLibraryPrivate
{
	/** DAT-derived Classic packages (world art, skeletal rigs, particle meshes) are runtime-only in
	 *  every session kind and nothing reads an imported one any more, so the only cookless policy
	 *  left to ask is whether a COOKED catalog candidate may serve: authored Restored / Remastered
	 *  candidates may, a Classic one may not. */
	inline bool AllowsCookedWorldArtCatalogCandidate(
		bool, EMattekarRenditionChoiceV1 EffectiveRendition)
	{
		return EffectiveRendition != EMattekarRenditionChoiceV1::Classic;
	}

	EMattekarRepresentationFallbackReason RuntimeContentFallbackReason(
		EAcRuntimeContentRequestFailure Failure,
		EMattekarRepresentationFallbackReason DefaultReason);

	inline bool HasRuntimeSourceUnsupportedReason(
		EMattekarRepresentationFallbackReason PlanReason,
		EMattekarRepresentationFallbackReason FailureReason)
	{
		return PlanReason == EMattekarRepresentationFallbackReason::RuntimeSourceUnsupported ||
			FailureReason == EMattekarRepresentationFallbackReason::RuntimeSourceUnsupported;
	}

	/** ACTA terrain array header. Version 1 (Classic): 24-byte header, mip 0 in BGRA8, the runtime
	 *  builds the mips. Version 2 (Restored, issue #1682): 32-byte header adding the mip count and a
	 *  reserved zero word, BC1 (format 2) with the whole mip chain stored level by level, every slice
	 *  of a level contiguous. PixelBytes counts every stored byte after the header. */
	struct FRuntimeTerrainArrayHeader
	{
		uint32 Width = 0;
		uint32 Height = 0;
		uint32 Slices = 0;
		uint64 PixelBytes = 0;
		uint16 Version = 0;
		uint16 HeaderBytes = 0;
		uint32 Format = 0;
		uint32 MipCount = 0;
	};

	/** The terrain array a committed World Art effective rendition uses (issue #1682): the highest
	 *  tier at or below it that has an array. Only Classic and Restored have terrain arrays
	 *  (Remastered World Art adds authored ground surfaces over one), so Remastered and Restored
	 *  use the Restored array when it is available, and everything else uses Classic. */
	inline EMattekarRenditionChoiceV1 SelectTerrainArrayRendition(
		EMattekarRenditionChoiceV1 WorldArtEffective, bool bRestoredArrayAvailable)
	{
		return bRestoredArrayAvailable && WorldArtEffective != EMattekarRenditionChoiceV1::Classic
			? EMattekarRenditionChoiceV1::Restored
			: EMattekarRenditionChoiceV1::Classic;
	}

	/** Bytes one BC1 mip level of every slice occupies (4x4 blocks of 8 bytes). */
	inline uint64 RuntimeTerrainArrayBc1MipBytes(uint32 Width, uint32 Height, uint32 Slices)
	{
		return static_cast<uint64>((Width + 3) / 4) * ((Height + 3) / 4) * 8u * Slices;
	}

	inline bool ParseRuntimeTerrainArrayHeader(
		TConstArrayView<uint8> Bytes, FRuntimeTerrainArrayHeader& Out)
	{
		Out = {};
		if (Bytes.Num() < 24 || FMemory::Memcmp(Bytes.GetData(), "ACTA", 4) != 0)
		{
			return false;
		}
		auto ReadU16 = [&Bytes](int32 Offset)
		{
			uint16 Value = 0; FMemory::Memcpy(&Value, Bytes.GetData() + Offset, sizeof(Value)); return Value;
		};
		auto ReadU32 = [&Bytes](int32 Offset)
		{
			uint32 Value = 0; FMemory::Memcpy(&Value, Bytes.GetData() + Offset, sizeof(Value)); return Value;
		};
		Out.Version = ReadU16(4);
		Out.HeaderBytes = ReadU16(6);
		Out.Width = ReadU32(8);
		Out.Height = ReadU32(12);
		Out.Slices = ReadU32(16);
		Out.Format = ReadU32(20);
		if (Out.Width == 0 || Out.Height == 0 || Out.Width > 4096 || Out.Height > 4096 ||
			Out.Slices != 0x21 || Bytes.Num() < Out.HeaderBytes)
		{
			return false;
		}
		const uint64 StoredBytes = static_cast<uint64>(Bytes.Num() - Out.HeaderBytes);
		if (Out.Version == 1)
		{
			Out.MipCount = 1;
			Out.PixelBytes = static_cast<uint64>(Out.Width) * Out.Height * Out.Slices * 4u;
			return Out.HeaderBytes == 24 && Out.Format == 1 && Out.PixelBytes == StoredBytes;
		}
		if (Out.Version != 2 || Out.HeaderBytes != 32 || Bytes.Num() < 32 || Out.Format != 2 ||
			Out.Width % 4 != 0 || Out.Height % 4 != 0 || ReadU32(28) != 0)
		{
			return false;
		}
		Out.MipCount = ReadU32(24);
		uint32 ExpectedMips = 1;
		for (uint32 MipWidth = Out.Width, MipHeight = Out.Height; MipWidth > 1 || MipHeight > 1;
			MipWidth = FMath::Max(1u, MipWidth / 2), MipHeight = FMath::Max(1u, MipHeight / 2))
		{
			Out.PixelBytes += RuntimeTerrainArrayBc1MipBytes(MipWidth, MipHeight, Out.Slices);
			++ExpectedMips;
		}
		Out.PixelBytes += RuntimeTerrainArrayBc1MipBytes(1, 1, Out.Slices);
		return Out.MipCount == ExpectedMips && Out.PixelBytes == StoredBytes;
	}

	/** Build the transient Texture2DArray an ACTA v2 (BC1, stored mips) payload describes. The
	 *  payload must already have passed ParseRuntimeTerrainArrayHeader. Game thread only. */
	UTexture2DArray* CreateBc1RuntimeTerrainArray(
		TConstArrayView<uint8> Bytes, const FRuntimeTerrainArrayHeader& Header, FName Name);
	/** Write that payload's stored mips into PlatformData (its first mip present, the rest added), without the upload
	 *  that takes them: what CreateBc1RuntimeTerrainArray uploads. */
	void FillBc1RuntimeTerrainArrayMips(
		FTexturePlatformData& PlatformData, TConstArrayView<uint8> Bytes, const FRuntimeTerrainArrayHeader& Header);

	// Async asset resolution (ADR 0014 P2, "gate on resident"): kick a background load on first sight
	// and return null while it is in flight, so the game thread never blocks on disk/DDC. Three states:
	// RESIDENT (cached non-null -> returned), ABSENT (cached null -- no manifest path, or the load
	// failed), PENDING (a request is in flight -> returns null and sets *bOutPending). Callers gate
	// spawning on a resident asset and let their existing per-tick retry re-attempt pending items; this
	// keeps "spawned == resident" so the ADR 0012 portal gate stays correct with no change. Loads run
	// OFF the game thread, so they are NOT counted by the ac.stream.Profile LoadObject timer (which
	// measures game-thread loads) -- a converted resolve simply shows ~0 load ms there. Game-thread
	// only (the StreamableManager is the caller's). Path == null / empty -> absent. Lifecycle: the handle
	// is dropped into the cache the moment its load completes; if the requesting item despawns before any
	// tick polls it, the Pending entry lingers (holding one asset resident) until the same key is
	// requested again, which then observes completion and reclaims it -- bounded by the finite dat catalog
	// (<= one handle per setup/gfx id) and self-healing, not an unbounded leak. The Cache, Pending, and
	// StreamableManager are all caller-owned, so one routine serves the library's anim caches and the
	// setup-mesh service's caches off their separate managers.
	template <class T, class KeyT>
	T* ResolveAsync(FStreamableManager& StreamableManager,
		TMap<KeyT, TObjectPtr<T>>& Cache, TMap<KeyT, TSharedPtr<FStreamableHandle>>& Pending,
		const KeyT& Key, const FString* Path, bool* bOutPending = nullptr)
	{
		if (bOutPending) { *bOutPending = false; }
		if (const TObjectPtr<T>* Cached = Cache.Find(Key)) { return *Cached; } // resident or absent
		if (Path == nullptr || Path->IsEmpty()) { Cache.Add(Key, nullptr); return nullptr; } // absent
		if (const TSharedPtr<FStreamableHandle>* Handle = Pending.Find(Key))
		{
			if (!Handle->IsValid()) // request never produced a handle -> give up gracefully (absent)
			{
				Cache.Add(Key, nullptr);
				Pending.Remove(Key);
				return nullptr;
			}
			if ((*Handle)->HasLoadCompleted())
			{
				T* Obj = Cast<T>((*Handle)->GetLoadedAsset());
				Cache.Add(Key, Obj); // resident (or null if the load failed -> absent henceforth)
				Pending.Remove(Key);
				return Obj;
			}
			if (bOutPending) { *bOutPending = true; }
			return nullptr; // still loading
		}
		// First sight: kick the async load and report pending.
		Pending.Add(Key, StreamableManager.RequestAsyncLoad(FSoftObjectPath(*Path)));
		if (bOutPending) { *bOutPending = true; }
		return nullptr;
	}

	template <typename KeyType>
	uint64 CountFailedCandidateIdentities(const TMap<KeyType, TSet<FString>>& Failures)
	{
		uint64 Count = 0;
		for (const TPair<KeyType, TSet<FString>>& Entry : Failures)
		{
			Count += Entry.Value.Num();
		}
		return Count;
	}

	template <typename KeyType>
	bool EvictFailedCandidateIdentity(
		TMap<KeyType, TSet<FString>>& Failures, const KeyType& ProtectedKey)
	{
		auto EvictOne = [&Failures, &ProtectedKey](bool bAllowProtectedKey)
		{
			for (auto Entry = Failures.CreateIterator(); Entry; ++Entry)
			{
				if (!bAllowProtectedKey && Entry.Key() == ProtectedKey)
				{
					continue;
				}
				bool bSetEmpty = false;
				{
					auto Candidate = Entry.Value().CreateIterator();
					if (!Candidate)
					{
						continue;
					}
					Candidate.RemoveCurrent();
					bSetEmpty = Entry.Value().IsEmpty();
				}
				if (bSetEmpty)
				{
					Entry.RemoveCurrent();
				}
				return true;
			}
			return false;
		};
		return EvictOne(false) || EvictOne(true);
	}

	bool EvictFailedRuntimeRoute(
		TMap<FString, TSet<FString>>& Failures,
		TMap<FString, EMattekarRepresentationFallbackReason>& Reasons,
		const FString& ProtectedKey);

	FString SetupMeshSemanticKey(uint32 SetupDid, TOptional<uint32> PlacementVariant);

	uint64 SetupMeshResidentKey(uint32 SetupDid, TOptional<uint32> PlacementVariant);

	bool DecodeSetupMeshResidentKey(
		uint64 ResidentKey,
		uint32& OutSetupDid,
		TOptional<uint32>& OutPlacementVariant);

	uint64 ContextualMeshResidentKey(
		EMattekarRenditionContextualMeshKind Kind,
		uint32 Source);

	bool DecodeContextualMeshResidentKey(
		uint64 ResidentKey,
		EMattekarRenditionContextualMeshKind& OutKind,
		uint32& OutSource);

	bool IsContextualBundleComplete(
		TConstArrayView<FSoftObjectPath> Paths,
		TConstArrayView<FString> ExpectedClasses,
		TConstArrayView<bool> Required);

	bool ParseSetupMeshSemanticKey(
		const FString& SemanticKey,
		uint32& OutSetupDid,
		TOptional<uint32>& OutPlacementVariant);

	bool IsCurrentSetupMeshPlan(
		const FString& CandidateIdentity,
		uint64 CatalogEpoch,
		const FString& PlannedIdentity,
		uint64 PlannedEpoch);

	bool ShouldRetrySetupMesh(
		bool bMeshLoaded,
		int32 AttemptIndex,
		EAcSetupMeshPlanSource Source);

	bool IsCurrentSetupMeshPrepareCompletion(
		uint64 OperationKey,
		uint64 LatestOperationKey,
		bool bTransitionActive,
		uint64 ActiveOperationKey);

	FAcEmitterSpec ParseEmitterSpec(const TSharedPtr<FJsonObject>& E);

	struct FParticleMeshFact
	{
		uint32 GfxId = 0;
		FString AuthorizationPath;
		FAcParticleDrawPolicy DrawPolicy;
		bool bAlphaBlend = false;
		TOptional<float> Translucency;
	};

	bool ParseParticleMeshFact(
		const FString& GfxKey,
		const TSharedPtr<FJsonObject>& Object,
		FParticleMeshFact& Out);

	bool DecodeAcAssetHexDigest(const FString& Hex, TArray<uint8>& Out);

	bool BuildSetupMeshCorpusArtifact(FMattekarExactArchiveArtifactV1& OutArtifact);

}

/** The Classic terrain array being read again after it was let go, its mips built (AcAssetLibraryTerrain.cpp). */
struct FAcClassicTerrainArrayLoad
{
	struct FPayload
	{
		TUniquePtr<FTexturePlatformData> Data;
		FString Error;
	};
	FString Path;
	TFuture<FPayload> Result;
};

/** One off-game-thread read and validation of the Restored terrain archive (issue #1682), owned by
 *  UAcAssetLibrary: the worker fills Result, the game thread builds the array from it. */
struct FAcRestoredTerrainArrayLoad
{
	struct FPayload
	{
		TArray<uint8> Bytes;
		AcAssetLibraryPrivate::FRuntimeTerrainArrayHeader Header;
		FString Error;
		double ReadSeconds = 0.0;
	};
	FString Path;
	TFuture<FPayload> Result;
};
