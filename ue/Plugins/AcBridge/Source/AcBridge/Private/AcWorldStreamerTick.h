#pragma once

// Per-tick state threaded through UAcWorldStreamer::TickDomain and its extracted per-system phases
// (Terrain / Scene / Scenery / EnvCell). This is a pure implementation detail of AcWorldStreamer.cpp:
// the header lives beside the source so the phase methods declared on UAcWorldStreamer can take the
// state by reference without leaking these types into the public API. The public header only
// forward-declares FAcWorldStreamerTickState.

#include "AcWorldStreamer.h"          // UAcWorldStreamer::PROF_COUNT
#include "AcWorldStreamerRecords.h"   // FAcStreamProf
#include "AcAssetLibrary.h"           // UAcAssetLibrary::ProfLoadSeconds / ProfLoadCount (profiler deltas)
#include "AcWorldStreamerHelpers.h"   // AcWorldStreamerPrivate::ShouldYieldIncrementalBuild
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"

struct FAcCoherentPresentationFrameV1;

/** What each layer did with its slice on the last portal tick, carried into the next one. */
struct FAcPortalLayerUse
{
	double SpentSeconds[UAcWorldStreamer::PROF_COUNT]{};
	/** Its slice ran out before its work did. */
	bool bWantsMore[UAcWorldStreamer::PROF_COUNT]{};
};

// Cooperative per-tick spawn budget. Travel shares one slice across every layer; a portal hold gives
// each layer its own slice, plus what the others leave of theirs (#9483), so it drains the destination
// window before releasing the client. Rotated across PROF_* systems so a budget-truncated travel tick
// resumes where it stopped.
class FStreamSpawnBudget
{
public:
	FStreamSpawnBudget(double InSeconds, bool bInPortal, int32 InFirstSystem, double Now)
		: Seconds(InSeconds), bPortal(bInPortal), FirstSystem(InFirstSystem),
		SharedDeadline(InSeconds > 0.0 ? Now + InSeconds : 0.0)
	{
	}

	/** Portal only: let a layer that ran out of time last tick use what the others leave of the tick's total. */
	void Share(const FAcPortalLayerUse& InLastUse)
	{
		LastUse = InLastUse;
		bShare = bPortal && Seconds > 0.0;
	}

	/** Start a layer's turn, in PROF_* order; its work stops at the returned time. */
	double BeginLayer(int32 System, double Now)
	{
		LayerStart = Now;
		LayerSeconds = GetLayerSeconds(System);
		return bPortal && Seconds > 0.0 ? Now + LayerSeconds : SharedDeadline;
	}

	void EndLayer(int32 System, double Now)
	{
		Use.SpentSeconds[System] = Now - LayerStart;
		Use.bWantsMore[System] |= Seconds > 0.0 && Use.SpentSeconds[System] >= LayerSeconds;
		SpentSeconds += Use.SpentSeconds[System];
	}

	const FAcPortalLayerUse& GetUse() const { return Use; }

	bool CanAdvance(int32 System, double Deadline, int32 SystemAdvanced, double Now)
	{
		if (bResting) { return false; }
		if (Seconds <= 0.0) { return true; }
		if (!bPortal && System < FirstSystem) { return false; }
		const bool bYield = AcWorldStreamerPrivate::ShouldYieldIncrementalBuild(
			Deadline, Now, bPortal ? SystemAdvanced : TotalAdvanced);
		Use.bWantsMore[System] |= bYield;
		return !bYield;
	}

	void RecordAdvance(int32 System)
	{
		++TotalAdvanced;
		NextSystem = (System + 1) % UAcWorldStreamer::PROF_COUNT;
	}

	/** Spawns nothing this tick; the next one starts over from terrain. */
	void Rest() { bResting = true; }
	/** This tick has no time to spare for work that can wait. */
	bool IsBusy() const { return bResting || TotalAdvanced > 0; }

	// Rotate after the last attempted layer. If the tail had no work, wrap to terrain rather
	// than starving the skipped prefix. Pending async requests do not claim completion.
	int32 GetNextSystem() const { return TotalAdvanced > 0 ? NextSystem : 0; }

private:
	/** Never less than the layer's own slice. What is left of the tick's total, less what the layers after this
	 *  one used last tick, is split between this layer and those of them that also ran out. */
	double GetLayerSeconds(int32 System) const
	{
		if (!bShare || !LastUse.bWantsMore[System]) { return Seconds; }
		double Left = Seconds * static_cast<double>(UAcWorldStreamer::PROF_COUNT) - SpentSeconds;
		int32 Sharers = 1;
		for (int32 Later = System + 1; Later < UAcWorldStreamer::PROF_COUNT; ++Later)
		{
			if (LastUse.bWantsMore[Later]) { ++Sharers; }
			else { Left -= LastUse.SpentSeconds[Later]; }
		}
		return FMath::Max(Seconds, Left / Sharers);
	}

	double Seconds = 0.0;
	double SpentSeconds = 0.0;
	double LayerStart = 0.0;
	double LayerSeconds = 0.0;
	FAcPortalLayerUse LastUse;
	FAcPortalLayerUse Use;
	bool bShare = false;
	bool bPortal = false;
	bool bResting = false;
	int32 FirstSystem = 0;
	double SharedDeadline = 0.0;
	int32 TotalAdvanced = 0;
	int32 NextSystem = 0;
};

/** The player stepped into a neighbouring block under the open sky, and everything the last window wanted is there.
 *  Never in a building: the room just entered, and its collision, must not wait a tick. */
inline bool IsStepBetweenSettledWindows(const FAcStreamSteadyKey& Last, const FAcStreamSteadyKey& Now)
{
	const int32 StepX = static_cast<int32>((Now.PlayerLandblock >> 8) & 0xFF) - static_cast<int32>((Last.PlayerLandblock >> 8) & 0xFF);
	const int32 StepY = static_cast<int32>(Now.PlayerLandblock & 0xFF) - static_cast<int32>(Last.PlayerLandblock & 0xFF);
	return Last.bValid && FMath::Max(FMath::Abs(StepX), FMath::Abs(StepY)) == 1 &&
		!Last.bIndoors && !Now.bIndoors && !Last.bInEnvCell && !Now.bInEnvCell &&
		!Now.bPortalBulk && !Now.bTeleportActive &&
		Last.SetupMeshGeneration == Now.SetupMeshGeneration && Last.GroundRadius == Now.GroundRadius;
}

// Everything TickDomain computes once per tick and threads through the per-system phase methods: the
// cold-stream profiler harness (stage timings + per-system spawn costs), the presentation-derived
// inputs the phases read, the cooperative spawn budget, and the desired-window accumulators each phase
// fills for the keep-alive / portal-completion epilogue.
/** Splits one piece of streaming work into named parts for the profiler line that times it as a whole. */
class FAcStreamSplit final
{
public:
	explicit FAcStreamSplit(bool bInEnabled) : bEnabled(bInEnabled), Start(bInEnabled ? FPlatformTime::Seconds() : 0.0), Last(Start) {}
	void Mark(const TCHAR* Part)
	{
		if (!bEnabled) { return; }
		const double Now = FPlatformTime::Seconds();
		Parts += FString::Printf(TEXT(" | %s %.2f"), Part, (Now - Last) * 1000.0);
		Last = Now;
	}
	double GetTotalMs() const { return (Last - Start) * 1000.0; }
	const FString& GetParts() const { return Parts; }

private:
	bool bEnabled = false;
	double Start = 0.0;
	double Last = 0.0;
	FString Parts;
};

struct FAcWorldStreamerTickState
{
	// --- Cold-stream profiler (ac.stream.Profile also enables the every-tick stage breakdown; ADR
	// 0012 "no measured stream time"). StageMs is keyed by EStage; TickProf by PROF_*. ---
	bool bProfile = false;
	bool bDomainProfile = false;
	double ProfileStart = 0.0;
	double StageStart = 0.0;
	enum EStage { Retirement, Setup, TerrainPrepare, TerrainSpawn, TerrainCleanup, ScenePrepare,
		SceneSpawn, SceneCleanup, SceneryPrepare, ScenerySpawn, SceneryCleanup, EnvPrepare, EnvSpawn,
		EnvCleanup, Finish, StageCount };
	double StageMs[StageCount]{};
	FAcStreamProf TickProf[UAcWorldStreamer::PROF_COUNT]{};
	UAcAssetLibrary* Assets = nullptr;

	// Snapshot (wall clock, LoadObject seconds, LoadObject count, realized N0) at a spawn loop's
	// start; ProfEnd folds the deltas (plus the realized actor/block count N1-N0) into TickProf[Sys].
	struct FProfSnap { double T0 = 0.0; double L0 = 0.0; int32 C0 = 0; int32 N0 = 0; };

	void EndStage(int32 Stage)
	{
		if (!bProfile) { return; }
		const double Now = FPlatformTime::Seconds();
		StageMs[Stage] = (Now - StageStart) * 1000.0;
		StageStart = Now;
	}
	FProfSnap ProfBegin(int32 N0) const
	{
		return bProfile ? FProfSnap{ FPlatformTime::Seconds(), Assets->ProfLoadSeconds, Assets->ProfLoadCount, N0 }
		                : FProfSnap{};
	}
	void ProfEnd(int32 Sys, const FProfSnap& S, int32 N1)
	{
		if (!bProfile) { return; }
		FAcStreamProf& P = TickProf[Sys];
		P.SpawnSeconds += FPlatformTime::Seconds() - S.T0;
		P.LoadSeconds  += Assets->ProfLoadSeconds - S.L0;
		P.Loads        += Assets->ProfLoadCount - S.C0;
		P.Spawns       += N1 - S.N0;
	}

	// --- Presentation-derived inputs, fixed for this tick. Presentation points at the coherent frame
	// the streamer reads (SeenLandblocks, player pose); the flags mirror this tick's world context. ---
	const FAcCoherentPresentationFrameV1* Presentation = nullptr;
	bool bIndoors = false;
	bool bInEnvCell = false;
	bool bHavePlayerLandblock = false;
	uint32 PlayerLandblock = 0;
	uint32 PlayerCellId = 0;
	bool bPortalBulk = false;
	/** The portal hold has not yet completed its near release set: scenery and EnvCells advance only
	 *  the entries that release requires. */
	bool bPrioritizePortalRelease = false;
	FStreamSpawnBudget* SpawnBudget = nullptr;

	// --- Desired windows each phase fills; the keep-alive / portal-completion epilogue reads them. ---
	TSet<uint32> DesiredTerrain;
	TSet<uint32> DesiredScene;
	TSet<uint32> DesiredScenery;
	TArray<uint32> OrderedDesiredScenery;
	TSet<uint32> PortalRequiredScenery;
	TSet<uint32> DesiredEnvCells;
	TSet<uint32> PortalRequiredEnvCells;
};
