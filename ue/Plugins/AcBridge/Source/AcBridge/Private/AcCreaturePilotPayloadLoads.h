#pragma once

#include "AcCreaturePilotBoneMap.h"
#include "AcCreaturePilotFit.h"
#include "AcCreaturePilotFitSettings.h"
#include "AcCreaturePilotGrip.h"
#include "AcCreaturePilotMarkingsCache.h"
#include "AcCreaturePilotMaterial.h"
#include "AcCreaturePilotSeams.h"
#include "AcRuntimeSkeletalMesh.h"
#include "Containers/Map.h"
#include "Tasks/Task.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"

class USkeletalMesh;

/** How much of a payload a load holds (ADR 0057): Far, its coarsest level and its maps from their largest mip no edge of
 *  which passes AcCreaturePilotPayload::FarMapEdge, what a creature small on screen draws; Near, all of it. */
enum class EAcCreaturePayloadTier : uint8
{
	Far,
	Near,
};

/**
 * One payload directory, loaded: what the fit reads and the drawn runtime mesh with its material and maps.
 * Registration rows that name the same directory share one load, so a payload's 4K maps exist once
 * however many templates draw it (#4390).
 */
struct FAcCreaturePilotAuthored
{
	FString Directory;
	/** A Far load's Split holds the coarsest level alone, as Render, with the payload's whole LOD rule. */
	EAcCreaturePayloadTier Tier = EAcCreaturePayloadTier::Near;
	/** The authored skeleton the fit poses, and what it reads from the authored surface (ADR 0057): the authored vertices
	 *  are not kept. */
	TArray<FAcRuntimeSkeletalBone> Bones;
	FAcCreaturePilotSurface Surface;
	FAcCreaturePilotGrips Grips;
	FAcCreaturePilotFitSettings Fit;
	TOptional<FAcCreaturePilotBoneMap> BoneMap;
	/** The drawn body: the authored mesh cut at its retail joints (#4491); SkeletalMesh, its covered bodies and the
	 *  markings' correspondence are built from it. */
	FAcCreaturePilotSplit Split;
	/** Split's Render per-bone vertex boxes, built once for every pilot of this load. */
	FAcRuntimeSkeletalBoundsBasis BoundsBasis;
	/** Not a GC reference: each set component drawing this load holds the mesh in its own UPROPERTY. */
	TWeakObjectPtr<USkeletalMesh> SkeletalMesh;
	/** The markings its pilots build from Split's Render, freed with the load (#4799). */
	TSharedRef<FAcCreaturePilotMarkingsCache> Markings = MakeShared<FAcCreaturePilotMarkingsCache>();
};

/**
 * A payload directory as read from disk, before its engine objects exist: everything FAcCreaturePilotAuthored holds
 * but the mesh, plus the maps and material settings the mesh is built with. Reading is file IO, parsing and the seam
 * split only, so it runs on any thread (#4776).
 */
struct FAcCreaturePilotPayloadRead
{
	FAcCreaturePilotAuthored Authored;
	FAcCreaturePilotMaterialMaps Maps;
	/** The drawn mesh's levels, once Prepare has filled them; Build takes them. */
	TSharedPtr<FAcRuntimeSkeletalPrepared> Mesh;
	float Translucency = 0.0f;
	float FurSwayCm = 0.0f;
	float MarkingGlow = 0.0f;
	float GlowPulsePeriod = 0.0f;
	float GlowPulseDepth = 0.0f;
	float SurfaceSpecular = 0.0f;
	float GlowWaveSpeed = 0.0f;
	float MagmaFlow = 0.0f;
	float CrystalOptical = 0.0f;
	float WaterOptical = 0.0f;
	float WetStrength = 0.0f;
	float WetFlowSpeed = 0.0f;
	float WetDarkening = 0.0f;
	bool bEmissiveTintCloth = false;
	bool bFx = false;
	/** The meshes came from mesh.bin (ADR 0057), not mesh.json and a seam split. */
	bool bBakedMesh = false;
};

struct FAcCreaturePilotBakedMesh;
struct FAcVideoMemoryReading;

namespace AcCreaturePilotPayload
{
	/** The largest edge a Far load's maps keep (ADR 0057 Far maps). */
	constexpr int32 FarMapEdge = 512;
	/** The share of the video memory budget the Near budget lets the game's use reach (ADR 0057 phase 3): the rest is
	 *  headroom for a teleport's transient (#4679). */
	constexpr double NearVideoMemoryShare = 0.85;
	/** What Directory's Near load costs, in bytes: its baked maps (.dds, every mip) and mesh.bin as stored, which is what
	 *  Near uploads. A payload with neither baked (the editor before a bake) is taken at the measured 45 MB (#4776). */
	int64 EstimateNearBytes(const FString& Directory);
	/**
	 * The bytes Near payloads may hold together (ADR 0057 phase 3): the Character Detail tier's TierBytes, capped so the
	 * game's video memory use, less the Near payloads already held, plus the Near budget stays under NearVideoMemoryShare
	 * of the budget Windows gives it. TierBytes alone without a reading; never below 0.
	 */
	int64 NearBudgetBytes(int64 TierBytes, const FAcVideoMemoryReading& Live, int64 ResidentNearBytes);
	/** Any thread: reads and validates Directory's payload, its meshes from mesh.bin when this build reads it, else from
	 *  mesh.json. False with OutError when any part is missing or malformed. Far reads only the coarsest level and the
	 *  maps' smaller mips. */
	bool Read(const FString& Directory, FAcCreaturePilotPayloadRead& OutRead, FString& OutError,
		EAcCreaturePayloadTier Tier = EAcCreaturePayloadTier::Near);
	/** Any thread: the meshes from the authored sources (mesh.json, lod<N>/mesh.json, lods.json, bones.json), parsed and
	 *  cut at their seams: what the mesh bake writes to mesh.bin. */
	bool ReadMeshSource(const FString& Directory, FAcCreaturePilotBakedMesh& Out, FString& OutError);
	/** Any thread: does the part of Build whose cost grows with the payload (the maps' texture data and the mesh's render
	 *  buffers), so Build only makes the engine objects (#9362). Once per read. False with OutError on failure. */
	bool Prepare(FAcCreaturePilotPayloadRead& Read, FString& OutError);
	/** Game thread: the material, its textures and the runtime skeletal mesh over Read, preparing it first if Prepare has
	 *  not run. Null with OutError on failure. */
	USkeletalMesh* Build(FAcCreaturePilotPayloadRead& Read, FString& OutError);
}

/**
 * Loads each payload directory once per tier and hands the same load to every caller that names it while any of them
 * still holds it; once none does, its mesh and maps are freed and a later caller loads it again (#4776). A directory
 * that failed is refused again without another attempt. It also holds each payload's residency (ADR 0057): Far until a
 * creature drawing it is prominent enough for its finer levels and the Near budget has room for it, and Near until none
 * has been for NearHoldSeconds or more prominent payloads fill the budget. Reads run on workers, MaxReads at a time.
 */
class FAcCreaturePilotPayloadLoads final
{
public:
	/** How long a payload stays Near after the last creature that wanted it Near. */
	static constexpr double NearHoldSeconds = 10.0;
	/** How much more prominent a payload must be to take a Near grant from one that holds it, so two payloads near the
	 *  budget's edge do not trade places (each trade is a load). */
	static constexpr double GrantKeepFactor = 1.25;
	/** Game thread: Directory's Near load, finished now (waiting on its read when Request started one). */
	TSharedPtr<const FAcCreaturePilotAuthored> Find(const FString& Directory, FString& OutError);
	/**
	 * Game thread: Directory's load of Tier when it is ready. Otherwise starts reading it on a worker (once; queued when
	 * MaxReads are running or others wait, for Update to start) and returns null with bOutPending; a later call builds it,
	 * at most one build a frame, and returns it. Null without bOutPending when it failed, with OutError.
	 */
	TSharedPtr<const FAcCreaturePilotAuthored> Request(const FString& Directory, EAcCreaturePayloadTier Tier, bool& bOutPending,
		FString& OutError);
	/** As above, Near. */
	TSharedPtr<const FAcCreaturePilotAuthored> Request(const FString& Directory, bool& bOutPending, FString& OutError)
	{
		return Request(Directory, EAcCreaturePayloadTier::Near, bOutPending, OutError);
	}
	/** Game thread: a creature drawing Directory's payload wants its finer levels (ADR 0057), at Prominence (its screen
	 *  size; the largest noted in a frame counts). */
	void NoteNearWanted(const FString& Directory, double NowSeconds, double Prominence);
	/** Game thread: Directory's payload goes and stays Near until UntilSeconds whatever the budget, for a review capture
	 *  that shows it closer than play does (#10272). Its bytes still count against the others'. */
	void HoldNear(const FString& Directory, double UntilSeconds);
	/**
	 * Game thread, once a frame (ADR 0057 phase 3). Grants Near to the payloads wanted Near within NearHoldSeconds, most
	 * prominent first, while their EstimateNearBytes fit NearBudgetBytes together (one that holds a grant ranks
	 * GrantKeepFactor more prominent). A Near load still held counts against the budget until it goes, so a payload not
	 * yet loaded Near waits for room a demoted one leaves. Then starts queued reads into free slots, Far before Near, the
	 * most prominent Near first.
	 */
	void Update(double NowSeconds, int64 NearBudgetBytes);
	/** The tier Directory's payload should be held at: Near while Update grants it, else Far. */
	EAcCreaturePayloadTier WantedTier(const FString& Directory) const;
	/** Game thread: the estimated Near bytes of the payloads loaded Near now. */
	int64 ResidentNearBytes();
	/**
	 * Game thread: forgets reads no caller has requested for IdleSeconds before NowSeconds, finished or not, so a
	 * creature that left before its payload was built leaves nothing behind (a running read finishes and is freed).
	 */
	void DropUnrequestedReads(double NowSeconds, double IdleSeconds);
	/** Loads Directory afresh, sharing it with nothing. */
	static TSharedPtr<const FAcCreaturePilotAuthored> Load(const FString& Directory, FString& OutError);
private:
	friend class FAcCreaturePilotPayloadRequestTest;
	struct FReadResult
	{
		TSharedPtr<FAcCreaturePilotPayloadRead> Read;
		FString Error;
		double Milliseconds = 0.0;
	};
	struct FPendingRead
	{
		/** Not valid while the read waits for a slot. */
		UE::Tasks::TTask<FReadResult> Task;
		FString Directory;
		EAcCreaturePayloadTier Tier = EAcCreaturePayloadTier::Near;
		/** FPlatformTime::Seconds of the last Request for the directory. */
		double LastRequestSeconds = 0.0;
		/** Request order, so queued Far reads start first come, first served. */
		uint64 Order = 0;
	};
	/** A payload's latest wish to be Near. */
	struct FNearWish
	{
		double Seconds = 0.0;
		double Prominence = 0.0;
		uint64 Frame = 0;
		/** HoldNear's end. */
		double HeldUntilSeconds = 0.0;
	};
	static FReadResult ReadDirectory(const FString& Directory, EAcCreaturePayloadTier Tier);
	/** Reads started and not finished. */
	int32 RunningReads() const;
	void StartRead(FPendingRead& Pending);
	/** Directory's EstimateNearBytes, worked out once. */
	int64 NearBytes(const FString& Directory);
	/** The payloads loaded Near now, with their NearBytes. */
	TMap<FString,int64> ResidentNear();
	/** The key of a directory's load of Tier in Loaded, Failed and Reading. */
	static FString LoadKey(const FString& Directory, EAcCreaturePayloadTier Tier);
	TSharedPtr<const FAcCreaturePilotAuthored> FindLoaded(const FString& Key) const;
	/** Builds a finished read and records the outcome (Loaded or Failed). */
	TSharedPtr<const FAcCreaturePilotAuthored> Finish(const FString& Key, FReadResult&& Result, FString& OutError);
	TMap<FString,TWeakPtr<const FAcCreaturePilotAuthored>> Loaded;
	/** Loads that failed, with the error. */
	TMap<FString,FString> Failed;
	/** Reads queued, running on a worker or finished and not yet built, by load. */
	TMap<FString,FPendingRead> Reading;
	/** When a creature last wanted each directory's payload Near, and how prominent it was. */
	TMap<FString,FNearWish> NearWishes;
	/** The directories Update grants Near. */
	TSet<FString> NearGranted;
	TMap<FString,int64> NearCosts;
	/** The frame of the last build Request ran, so a burst of sightings builds one payload a frame. */
	uint64 LastBuildFrame = 0;
	uint64 NextReadOrder = 0;
	/** Most reads on workers at once (ADR 0057): a read's peak memory adds to every other's. */
	int32 MaxReads = 2;
};
