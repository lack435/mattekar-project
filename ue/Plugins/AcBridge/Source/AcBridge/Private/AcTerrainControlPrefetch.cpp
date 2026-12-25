#include "AcTerrainControlPrefetch.h"

#include "AcBakedTerrainReader.h"
#include "AcTerrainControlPadding.h"
#include "AcWorldStreamerHelpers.h"
#include "Util/AcFrameMath.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

void FAcTerrainControlPrefetch::Request(uint32 LandblockWord, int32 Padding, bool bKeepPaddedIdx)
{
	if (Tasks.Contains(LandblockWord))
	{
		return;
	}
	Tasks.Add(LandblockWord, UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, LandblockWord, Padding, bKeepPaddedIdx]()
	{
		return Build(Reader, LandblockWord, Padding, bKeepPaddedIdx);
	}, UE::Tasks::ETaskPriority::BackgroundNormal));
}

FAcTerrainControlPlanes FAcTerrainControlPrefetch::Take(uint32 LandblockWord, int32 Padding, bool bKeepPaddedIdx)
{
	UE::Tasks::TTask<FAcTerrainControlPlanes> Task;
	if (Tasks.RemoveAndCopyValue(LandblockWord, Task))
	{
		// Waiting runs a task no worker has started here, so this never takes longer than Build itself.
		return MoveTemp(Task.GetResult());
	}
	return Build(Reader, LandblockWord, Padding, bKeepPaddedIdx);
}

bool FAcTerrainControlPrefetch::IsReady(uint32 LandblockWord) const
{
	const UE::Tasks::TTask<FAcTerrainControlPlanes>* const Task = Tasks.Find(LandblockWord);
	return Task && Task->IsCompleted();
}

void FAcTerrainControlPrefetch::Prune(TFunctionRef<bool(uint32 LandblockWord)> Keep)
{
	for (auto It = Tasks.CreateIterator(); It; ++It)
	{
		// A running task reads through the reader, so it stays known until it ends (Reset waits for it).
		if (!Keep(It.Key()) && It.Value().IsCompleted())
		{
			It.RemoveCurrent();
		}
	}
}

void FAcTerrainControlPrefetch::Reset()
{
	for (TPair<uint32, UE::Tasks::TTask<FAcTerrainControlPlanes>>& Entry : Tasks)
	{
		Entry.Value.Wait();
	}
	Tasks.Empty();
}

void FAcTerrainControlPrefetch::CollectApproachingBlocks(uint32 CenterWord, const FVector& LocalMeters,
	double MarginMeters, int32 Radius, TSet<uint32>& Out)
{
	const auto NearEdge = [MarginMeters](double Local)
	{
		return Local < MarginMeters ? -1 : (Local > AcUtil::AcLandblockMeters - MarginMeters ? 1 : 0);
	};
	const int32 StepX = NearEdge(LocalMeters.X), StepY = NearEdge(LocalMeters.Y);
	const int32 CenterX = (CenterWord >> 8) & 0xFF, CenterY = CenterWord & 0xFF;
	const auto Add = [&Out, CenterX, CenterY](int32 Dx, int32 Dy)
	{
		const int32 X = CenterX + Dx, Y = CenterY + Dy;
		if (X >= 0 && X <= 0xFF && Y >= 0 && Y <= 0xFF)
		{
			Out.Add(static_cast<uint32>((X << 8) | Y));
		}
	};
	for (int32 Along = -Radius; Along <= Radius; ++Along)
	{
		if (StepX != 0) { Add(StepX * (Radius + 1), Along); }
		if (StepY != 0) { Add(Along, StepY * (Radius + 1)); }
	}
	if (StepX != 0 && StepY != 0) { Add(StepX * (Radius + 1), StepY * (Radius + 1)); }
}

FAcTerrainControlPlanes FAcTerrainControlPrefetch::Build(FAcBakedTerrainReader& Reader, uint32 LandblockWord,
	int32 Padding, bool bKeepPaddedIdx)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(AcTerrainControlPlanes);
	const int32 LbX = (LandblockWord >> 8) & 0xFF, LbY = LandblockWord & 0xFF;
	FAcTerrainControlPlanes Out;
	// Fast path: a uniform (v3 kind-0) block whose 8 neighbors are all uniform with identical
	// bytes needs no gutter -- a 1x1 clamped texture IS the constant map. (46% of Dereth is
	// uniform ocean/inland, and almost all of it sits next to identical uniform blocks.)
	const FAcBakedTerrainReader::FAcControlV3Entry* Center = Reader.FindControlRecord(LandblockWord);
	bool bUniformIsland = Center && Center->Kind == 0;
	for (int32 Dy = -1; Dy <= 1 && bUniformIsland; ++Dy)
	{
		for (int32 Dx = -1; Dx <= 1 && bUniformIsland; ++Dx)
		{
			const int32 Nx = LbX + Dx, Ny = LbY + Dy;
			if ((Dx == 0 && Dy == 0) || Nx < 0 || Nx > 255 || Ny < 0 || Ny > 255)
			{
				continue; // world border: clamp is fine
			}
			const FAcBakedTerrainReader::FAcControlV3Entry* N = Reader.FindControlRecord((static_cast<uint32>(Nx) << 8) | static_cast<uint32>(Ny));
			bUniformIsland = !N || (N->Kind == 0 && FMemory::Memcmp(N->Uniform, Center->Uniform, 4) == 0);
		}
	}
	if (bUniformIsland)
	{
		Out.Idx.Append(Center->Uniform, 2);
		Out.Wt.Append(Center->Uniform + 2, 2);
		Out.Resolution = 1;
		Out.TextureSize = 1;
		BuildControlIdxRgbaPlane(Out.Idx, Out.Wt, 1, 2, Out.IdxRgba); // plaza channels too (#8579)
		Out.WtRgba.SetNumUninitialized(4);
		PackUniformControlWeightRgba(Center->Uniform, Out.WtRgba.GetData());
		Out.bHasRoad = AcWorldStreamerPrivate::ControlPlaneHasRoad(Out.Wt, 2);
		Out.bShowsObsidian = AcWorldStreamerPrivate::ShowsObsidianGround(LandblockWord, Out.Idx);
		return Out;
	}
	if (!Reader.ReadControlPlanes(LandblockWord, Out.Idx, Out.Wt))
	{
		return FAcTerrainControlPlanes();
	}
	const int32 N = Reader.GetControlResolution(), Bpt = Reader.GetControlBytesPerTexel(), M = N + 2 * Padding;
	Out.Resolution = N;
	Out.TextureSize = M;
	Out.bPadded = true;
	Out.bHasRoad = AcWorldStreamerPrivate::ControlPlaneHasRoad(Out.Wt, Bpt);
	TArray<uint8> PaddedIdx, PaddedWt;
	PaddedIdx.SetNumUninitialized(static_cast<int64>(M) * M * Bpt);
	PaddedWt.SetNumUninitialized(static_cast<int64>(M) * M * Bpt);
	CopyTerrainControlSection(PaddedIdx, Out.Idx, N, Bpt, Padding, 0, 0, true);
	CopyTerrainControlSection(PaddedWt, Out.Wt, N, Bpt, Padding, 0, 0, true);
	// Neighbor gutters. For each of the 8 neighbors, copy the strip of its plane that
	// abuts this block; a missing/unreadable neighbor falls back to this block's own edge.
	TArray<uint8> NeighborIdx, NeighborWt;
	for (int32 Dy = -1; Dy <= 1; ++Dy)
	{
		for (int32 Dx = -1; Dx <= 1; ++Dx)
		{
			if (Dx == 0 && Dy == 0) { continue; }
			const int32 Nx = LbX + Dx, Ny = LbY + Dy;
			const bool bHaveNeighbor = Nx >= 0 && Nx <= 255 && Ny >= 0 && Ny <= 255 &&
				Reader.ReadControlPlanes((static_cast<uint32>(Nx) << 8) | static_cast<uint32>(Ny), NeighborIdx, NeighborWt);
			CopyTerrainControlSection(PaddedIdx, bHaveNeighbor ? NeighborIdx : Out.Idx, N, Bpt, Padding, Dx, Dy, bHaveNeighbor);
			CopyTerrainControlSection(PaddedWt, bHaveNeighbor ? NeighborWt : Out.Wt, N, Bpt, Padding, Dx, Dy, bHaveNeighbor);
		}
	}
	Out.bShowsObsidian = AcWorldStreamerPrivate::ShowsObsidianGround(LandblockWord, PaddedIdx);
	BuildControlIdxRgbaPlane(PaddedIdx, PaddedWt, M, Bpt, Out.IdxRgba);
	BuildControlWeightRgbaPlane(PaddedIdx, PaddedWt, M, Bpt, Out.WtRgba);
	if (bKeepPaddedIdx)
	{
		Out.PaddedIdx = MoveTemp(PaddedIdx);
	}
	return Out;
}
