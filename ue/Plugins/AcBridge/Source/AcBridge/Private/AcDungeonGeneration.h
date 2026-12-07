#pragma once

#include "AcDungeonFeatures.h"
#include "AcWorldStreamerTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Dom/JsonObject.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#include "Misc/SecureHash.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

struct FProcMeshSection;
struct FProcMeshTangent;

/**
 * The family-agnostic worker side of run-time dungeon generation (ADR 0055, #4449): a landblock's
 * snapshot, the generated block a family returns, and what every family's generator shares -- keys
 * over native inputs, a session cache of fitted results, and a deterministic parallel fit.
 * UAcDungeonGenerationService runs it; docs/dungeon-generation.md describes the whole service.
 */
namespace AcDungeonGeneration
{
	template <typename ValueType>
	class TSessionCache;
	/** Shape features by native-input key (AcDungeonFeatures::Key), shared by every block of a session. */
	using FFeatureCache = TSessionCache<AcDungeonFeatures::FShapeFeatures>;

	/** One landblock's EnvCells with their portal sidecar, in the export's file order. A generated room never leaves its block. */
	struct FBlockSnapshot
	{
		uint32 Word = 0;
		TArray<TPair<uint32, FAcEnvCell>> Cells;
		/** The session's feature cache (the service sets it); without one Features extracts afresh each time. */
		TSharedPtr<FFeatureCache, ESPMode::ThreadSafe> FeatureCache;
		/** The cell with this full id, or null. */
		const FAcEnvCell* Find(uint32 FullCellId) const;
		/** Build the lookup after filling Cells. */
		void Index();
		/** Thread-safe: the features of Cell's shape, extracted on first use per shape and session. */
		TSharedPtr<const AcDungeonFeatures::FShapeFeatures, ESPMode::ThreadSafe> Features(const FAcEnvCell& Cell) const;

	private:
		TMap<uint32, int32> Positions;
	};

	/**
	 * One block's generated dressing: owner records bound to cells, and the generated geometry of their
	 * pieces. docs/dungeon-generation.md "Records" lists the record fields the service reads.
	 */
	struct FGeneratedBlock
	{
		struct FCell
		{
			uint32 FullCellId = 0;
			/** Into Records: the cell's owner record. */
			int32 Record = INDEX_NONE;
			/** Into Records: further records dressed beside the cell's own (the Olthoi gallery routes). */
			TArray<int32> Extras;
			/** The family's pass that claimed the cell; diagnostic only (the parity command reports it). */
			uint8 Pass = 0;
		};
		TArray<FCell> Cells;
		/**
		 * The owner records. A room repeated across blocks shares its record objects (the session cache), and
		 * the generated cache adds each object once, so every copy shares one set of built meshes.
		 */
		TArray<TSharedPtr<FJsonObject>> Records;
		/** Each generated piece's level bytes (EncodeLevels' layout), uncompressed, by piece object. */
		TMap<const FJsonObject*, TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe>> Levels;
		/** Or its levels as built sections, one per level, kept as generated (no normals rederived). */
		TMap<const FJsonObject*, TSharedPtr<const TArray<FProcMeshSection>, ESPMode::ThreadSafe>> Sections;
	};

	/** The most detail levels a generated piece carries. */
	inline constexpr int32 MaxLevels = 4;

	/**
	 * dungeon_lod_budget's reference projection (105 deg, 16:9): the screen size a sphere of Radius (cm)
	 * takes at Distance (cm), and the distance at which it takes ScreenSize. A generated mesh keeps its
	 * donor's swap distances, so its thresholds come from these with its own radius (docs/dungeon-lods.md).
	 */
	double ScreenSizeAt(double Radius, double Distance);
	double DistanceAt(double Radius, double ScreenSize);

	/**
	 * Decode a piece's levels, one to MaxLevels: per level <II vertex and index counts, nine float32 per
	 * vertex (position, UV, colour) and uint32 indices; normals and tangents are derived. False on
	 * malformed bytes.
	 */
	bool DecodeLevels(const TArray<uint8>& Raw, TArray<FProcMeshSection>& OutLevels);

	/**
	 * UKismetProceduralMeshLibrary::CalculateTangentsForMesh's per-vertex normals and tangents, without its
	 * cost: it scans every vertex for each triangle corner to find coincident ones, which took a 190k-triangle
	 * room 30 s (#4447). This finds them through a grid. Normals smooth over every triangle with a corner at
	 * the vertex's position (FVector::Equals); tangents average the vertex's own triangles.
	 */
	void CalculateBasis(const TArray<FVector>& Positions, const TArray<int32>& Triangles, const TArray<FVector2D>& Coordinates,
		TArray<FVector>& OutNormals, TArray<FProcMeshTangent>& OutTangents);

	/** A key over a family's native inputs: the bytes it serialises, hashed as they come. Session-local, never persisted. */
	class FKeyWriter final
	{
	public:
		void Bytes(const void* Data, int32 Size);
		void Word(uint32 Value);
		void Wide(uint64 Value);
		/** Negative zero hashes as zero. */
		void Number(double Value);
		void Vector(const FVector& Value);
		FSHAHash Finish();

	private:
		FSHA1 Hash;
	};

	/** Fitted results by key, shared by every block of a session so a repeated room fits once. Thread-safe. */
	template <typename ValueType>
	class TSessionCache final
	{
	public:
		using FValue = TSharedPtr<const ValueType, ESPMode::ThreadSafe>;

		FValue Find(const FSHAHash& Key) const
		{
			FScopeLock Guard(&Lock);
			const FValue* Found = Values.Find(Key);
			return Found ? *Found : nullptr;
		}

		/** Keep Value unless another worker stored the key first; returns the stored value. */
		FValue Add(const FSHAHash& Key, FValue Value)
		{
			FScopeLock Guard(&Lock);
			if (const FValue* Found = Values.Find(Key)) { return *Found; }
			return Values.Add(Key, MoveTemp(Value));
		}

	private:
		mutable FCriticalSection Lock;
		TMap<FSHAHash, FValue> Values;
	};

	/** A generator's fan-out: one task per job (their costs vary by orders of magnitude), below the game's own work. */
	void ForEachJob(int32 Num, TFunctionRef<void(int32 Job)> Body);

	/**
	 * The stored result of each job's key, in job order. Every distinct key Find lacks is fitted once, in
	 * parallel (Fitter gets the first job with that key), then stored through Add in first-appearance order,
	 * so the output never depends on which worker finishes first. bOutFitted[Job] is true for the jobs that fitted.
	 */
	template <typename ResultType, typename FindType, typename AddType, typename FitterType>
	TArray<ResultType> FitDistinct(TConstArrayView<FSHAHash> Keys, FindType&& Find, AddType&& Add, FitterType&& Fitter,
		TArray<bool>* bOutFitted = nullptr)
	{
		TArray<ResultType> Fits;
		Fits.SetNum(Keys.Num());
		TMap<FSHAHash, int32> First;
		TArray<int32> Jobs;
		for (int32 Job = 0; Job < Keys.Num(); ++Job)
		{
			if (First.Contains(Keys[Job])) { continue; }
			First.Add(Keys[Job], Job);
			Fits[Job] = Find(Keys[Job]);
			if (!Fits[Job]) { Jobs.Add(Job); }
		}
		ForEachJob(Jobs.Num(), [&](int32 Index) { Fits[Jobs[Index]] = Fitter(Jobs[Index]); });
		if (bOutFitted) { bOutFitted->Init(false, Keys.Num()); }
		for (const int32 Job : Jobs)
		{
			Fits[Job] = Add(Keys[Job], MoveTemp(Fits[Job]));
			if (bOutFitted) { (*bOutFitted)[Job] = true; }
		}
		for (int32 Job = 0; Job < Keys.Num(); ++Job)
		{
			if (!Fits[Job]) { Fits[Job] = Fits[First[Keys[Job]]]; }
		}
		return Fits;
	}

	/** FitDistinct over a session cache. */
	template <typename ValueType, typename FitterType>
	TArray<typename TSessionCache<ValueType>::FValue> FitDistinct(TSessionCache<ValueType>& Session, TConstArrayView<FSHAHash> Keys,
		FitterType&& Fitter, TArray<bool>* bOutFitted = nullptr)
	{
		using FValue = typename TSessionCache<ValueType>::FValue;
		return FitDistinct<FValue>(Keys,
			[&Session](const FSHAHash& Key) { return Session.Find(Key); },
			[&Session](const FSHAHash& Key, FValue Value) { return Session.Add(Key, MoveTemp(Value)); },
			Forward<FitterType>(Fitter), bOutFitted);
	}
}
