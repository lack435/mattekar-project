#pragma once

// Per-tick state threaded through UAcWorldStreamer::TickDomain and its extracted per-system phases
// (Terrain / Scene / Scenery / EnvCell). This is a pure implementation detail of AcWorldStreamer.cpp:
// the header lives beside the source so the phase methods declared on UAcWorldStreamer can take the
// state by reference without leaking these types into the public API. The public header only
// forward-declares FAcWorldStreamerTickState.

#include "AcWorldStreamer.h"          // UAcWorldStreamer::PROF_COUNT, UAcWorldStreamer::FAcStreamProf
#include "AcAssetLibrary.h"           // UAcAssetLibrary::ProfLoadSeconds / ProfLoadCount (profiler deltas)
#include "AcWorldStreamerHelpers.h"   // AcWorldStreamerPrivate::ShouldYieldIncrementalBuild
#include "HAL/PlatformTime.h"

struct FAcCoherentPresentationFrameV1;

// Cooperative per-tick spawn budget. Travel shares one slice across every layer; a portal hold keeps
// a per-layer slice so it drains the destination window before releasing the client. Rotated across
// PROF_* systems so a budget-truncated tick resumes where it stopped.
class FStreamSpawnBudget
{
public:
	FStreamSpawnBudget(double InSeconds, bool bInPortal, int32 InFirstSystem, double Now)
		: Seconds(InSeconds), bPortal(bInPortal), FirstSystem(InFirstSystem),
		SharedDeadline(InSeconds > 0.0 ? Now + InSeconds : 0.0)
	{
	}

	double GetDeadline(double Now) const
	{
		return bPortal && Seconds > 0.0 ? Now + Seconds : SharedDeadline;
	}

	bool CanAdvance(int32 System, double Deadline, int32 SystemAdvanced, double Now) const
	{
		if (Seconds <= 0.0) { return true; }
		if (!bPortal && System < FirstSystem) { return false; }
		return !AcWorldStreamerPrivate::ShouldYieldIncrementalBuild(
			Deadline, Now, bPortal ? SystemAdvanced : TotalAdvanced);
	}

	void RecordAdvance(int32 System)
	{
		++TotalAdvanced;
		NextSystem = (System + 1) % UAcWorldStreamer::PROF_COUNT;
	}

	// Rotate after the last attempted layer. If the tail had no work, wrap to terrain rather
	// than starving the skipped prefix. Pending async requests do not claim completion.
	int32 GetNextSystem() const { return TotalAdvanced > 0 ? NextSystem : 0; }

private:
	double Seconds = 0.0;
	bool bPortal = false;
	int32 FirstSystem = 0;
	double SharedDeadline = 0.0;
	int32 TotalAdvanced = 0;
	int32 NextSystem = 0;
};

// Everything TickDomain computes once per tick and threads through the per-system phase methods: the
// cold-stream profiler harness (stage timings + per-system spawn costs), the presentation-derived
// inputs the phases read, the cooperative spawn budget, and the desired-window accumulators each phase
// fills for the keep-alive / portal-completion epilogue.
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
	UAcWorldStreamer::FAcStreamProf TickProf[UAcWorldStreamer::PROF_COUNT]{};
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
		UAcWorldStreamer::FAcStreamProf& P = TickProf[Sys];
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
