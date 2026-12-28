#include "AcTerrainControlPrefetch.h"

#include "AcQuietVolcanicGround.h"

#include "AcBakedTerrainReader.h"
#include "AcTerrainControlPadding.h"
#include "AcWorldStreamerHelpers.h"
#include "Util/AcFrameMath.h"
#include "Misc/ScopeLock.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

struct FAcTerrainControlBuildScratch
{
	FAcControlReadScratch Read;
	TArray<uint8> PaddedIdx;
	TArray<uint8> PaddedWt;
	TArray<uint8> NeighborIdx;
	TArray<uint8> NeighborWt;
	FAcTerrainControlPaddingScratch Padding;

	SIZE_T GetAllocatedSize() const
	{
		return Read.GetAllocatedSize() + PaddedIdx.GetAllocatedSize() + PaddedWt.GetAllocatedSize() +
			NeighborIdx.GetAllocatedSize() + NeighborWt.GetAllocatedSize() + Padding.GetAllocatedSize();
	}
};

FAcTerrainControlPrefetch::FAcTerrainControlPrefetch(FAcBakedTerrainReader& InReader)
	: Reader(InReader)
{
}

FAcTerrainControlPrefetch::~FAcTerrainControlPrefetch()
{
	Reset();
}

TUniquePtr<FAcTerrainControlBuildScratch> FAcTerrainControlPrefetch::AcquireScratch()
{
	FScopeLock Lock(&ScratchLock);
	if (!FreeScratches.IsEmpty())
	{
		return FreeScratches.Pop(EAllowShrinking::No);
	}
	return MakeUnique<FAcTerrainControlBuildScratch>();
}

void FAcTerrainControlPrefetch::ReleaseScratch(TUniquePtr<FAcTerrainControlBuildScratch> Scratch)
{
	if (!Scratch || Scratch->GetAllocatedSize() > MaxScratchBytes)
	{
		return;
	}
	FScopeLock Lock(&ScratchLock);
	if (FreeScratches.Num() < MaxCachedScratches)
	{
		FreeScratches.Add(MoveTemp(Scratch));
	}
}

void FAcTerrainControlPrefetch::TrimScratch()
{
	FScopeLock Lock(&ScratchLock);
	FreeScratches.Empty();
}

SIZE_T FAcTerrainControlPrefetch::GetCachedScratchBytes() const
{
	FScopeLock Lock(&ScratchLock);
	SIZE_T Total = 0;
	for (const TUniquePtr<FAcTerrainControlBuildScratch>& Scratch : FreeScratches)
	{
		if (Scratch)
		{
			Total += Scratch->GetAllocatedSize();
		}
	}
	return Total;
}

void FAcTerrainControlPrefetch::Request(uint32 LandblockWord, int32 Padding, bool bKeepPaddedIdx, bool bHeld)
{
	if (const UE::Tasks::TTask<FAcTerrainControlPlanes>* const Task = Tasks.Find(LandblockWord))
	{
		if (!bHeld || !BackgroundWords.Contains(LandblockWord) || Task->IsCompleted())
		{
			return;
		}
		Superseded.Add(*Task);
	}
	if (bHeld)
	{
		BackgroundWords.Remove(LandblockWord);
	}
	else
	{
		BackgroundWords.Add(LandblockWord);
	}
	Tasks.Add(LandblockWord, UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, LandblockWord, Padding, bKeepPaddedIdx]()
	{
		TUniquePtr<FAcTerrainControlBuildScratch> Scratch = AcquireScratch();
		FAcTerrainControlPlanes Result = BuildWithScratch(Reader, LandblockWord, Padding, bKeepPaddedIdx, *Scratch);
		ReleaseScratch(MoveTemp(Scratch));
		return Result;
	}, bHeld ? UE::Tasks::ETaskPriority::Normal : UE::Tasks::ETaskPriority::BackgroundNormal));
}

FAcTerrainControlPlanes FAcTerrainControlPrefetch::Take(uint32 LandblockWord, int32 Padding, bool bKeepPaddedIdx)
{
	UE::Tasks::TTask<FAcTerrainControlPlanes> Task;
	if (Tasks.RemoveAndCopyValue(LandblockWord, Task))
	{
		BackgroundWords.Remove(LandblockWord);
		// Waiting runs a task no worker has started here, so this never takes longer than Build itself.
		FAcTerrainControlPlanes Result = MoveTemp(Task.GetResult());
		if (Tasks.IsEmpty())
		{
			TrimScratch();
		}
		return Result;
	}
	TUniquePtr<FAcTerrainControlBuildScratch> Scratch = AcquireScratch();
	FAcTerrainControlPlanes Result = BuildWithScratch(Reader, LandblockWord, Padding, bKeepPaddedIdx, *Scratch);
	ReleaseScratch(MoveTemp(Scratch));
	if (Tasks.IsEmpty())
	{
		TrimScratch();
	}
	return Result;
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
			BackgroundWords.Remove(It.Key());
			It.RemoveCurrent();
		}
	}
	if (Tasks.IsEmpty())
	{
		TrimScratch();
	}
}

void FAcTerrainControlPrefetch::DropSuperseded()
{
	Superseded.RemoveAllSwap([](const UE::Tasks::TTask<FAcTerrainControlPlanes>& Task) { return Task.IsCompleted(); });
}

void FAcTerrainControlPrefetch::Reset()
{
	for (TPair<uint32, UE::Tasks::TTask<FAcTerrainControlPlanes>>& Entry : Tasks)
	{
		Entry.Value.Wait();
	}
	for (UE::Tasks::TTask<FAcTerrainControlPlanes>& Task : Superseded)
	{
		Task.Wait();
	}
	Tasks.Empty();
	BackgroundWords.Empty();
	Superseded.Empty();
	TrimScratch();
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
	FAcTerrainControlBuildScratch Scratch;
	return BuildWithScratch(Reader, LandblockWord, Padding, bKeepPaddedIdx, Scratch);
}

FAcTerrainControlPlanes FAcTerrainControlPrefetch::BuildWithScratch(FAcBakedTerrainReader& Reader, uint32 LandblockWord,
	int32 Padding, bool bKeepPaddedIdx, FAcTerrainControlBuildScratch& Scratch)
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
		BuildControlIdxRgbaPlane(Out.Idx, Out.Wt, 1, 2, Out.IdxRgba, Scratch.Padding); // plaza channels too (#8579)
		Out.WtRgba.SetNumUninitialized(4);
		PackUniformControlWeightRgba(Center->Uniform, Out.WtRgba.GetData());
		Out.bHasRoad = AcWorldStreamerPrivate::ControlPlaneHasRoad(Out.Wt, 2);
		Out.bShowsObsidian = AcWorldStreamerPrivate::ShowsObsidianGround(LandblockWord, Out.Idx);
		Out.QuietCells = AcQuietVolcanicGround::HasVolcanicType(Out.Idx) || AcWorldStreamerPrivate::IsObsidianRimBlock(LandblockWord)
			? 0 : AcQuietVolcanicGround::AllCells;
		return Out;
	}
	if (!Reader.ReadControlPlanes(LandblockWord, Out.Idx, Out.Wt, Scratch.Read))
	{
		return FAcTerrainControlPlanes();
	}
	const int32 N = Reader.GetControlResolution(), Bpt = Reader.GetControlBytesPerTexel(), M = N + 2 * Padding;
	Out.Resolution = N;
	Out.TextureSize = M;
	Out.bPadded = true;
	Out.bHasRoad = AcWorldStreamerPrivate::ControlPlaneHasRoad(Out.Wt, Bpt);
	TArray<uint8>& PaddedIdx = Scratch.PaddedIdx;
	TArray<uint8>& PaddedWt = Scratch.PaddedWt;
	PaddedIdx.SetNumUninitialized(static_cast<int64>(M) * M * Bpt, EAllowShrinking::No);
	PaddedWt.SetNumUninitialized(static_cast<int64>(M) * M * Bpt, EAllowShrinking::No);
	CopyTerrainControlSection(PaddedIdx, Out.Idx, N, Bpt, Padding, 0, 0, true);
	CopyTerrainControlSection(PaddedWt, Out.Wt, N, Bpt, Padding, 0, 0, true);
	// Neighbor gutters. For each of the 8 neighbors, copy the strip of its plane that
	// abuts this block; a missing/unreadable neighbor falls back to this block's own edge.
	TArray<uint8>& NeighborIdx = Scratch.NeighborIdx;
	TArray<uint8>& NeighborWt = Scratch.NeighborWt;
	for (int32 Dy = -1; Dy <= 1; ++Dy)
	{
		for (int32 Dx = -1; Dx <= 1; ++Dx)
		{
			if (Dx == 0 && Dy == 0) { continue; }
			const int32 Nx = LbX + Dx, Ny = LbY + Dy;
			const bool bHaveNeighbor = Nx >= 0 && Nx <= 255 && Ny >= 0 && Ny <= 255 &&
				Reader.ReadControlPlanes((static_cast<uint32>(Nx) << 8) | static_cast<uint32>(Ny),
					NeighborIdx, NeighborWt, Scratch.Read);
			CopyTerrainControlSection(PaddedIdx, bHaveNeighbor ? NeighborIdx : Out.Idx, N, Bpt, Padding, Dx, Dy, bHaveNeighbor);
			CopyTerrainControlSection(PaddedWt, bHaveNeighbor ? NeighborWt : Out.Wt, N, Bpt, Padding, Dx, Dy, bHaveNeighbor);
		}
	}
	Out.bShowsObsidian = AcWorldStreamerPrivate::ShowsObsidianGround(LandblockWord, PaddedIdx);
	// The quiet variants carry no obsidian plains.
	Out.QuietCells = AcWorldStreamerPrivate::IsObsidianRimBlock(LandblockWord)
		? 0 : AcQuietVolcanicGround::FindCells(PaddedIdx, N, Padding, Bpt);
	BuildControlIdxRgbaPlane(PaddedIdx, PaddedWt, M, Bpt, Out.IdxRgba, Scratch.Padding);
	BuildControlWeightRgbaPlane(PaddedIdx, PaddedWt, M, Bpt, Out.WtRgba, Scratch.Padding);
	if (bKeepPaddedIdx)
	{
		Out.PaddedIdx.SetNumUninitialized(PaddedIdx.Num());
		FMemory::Memcpy(Out.PaddedIdx.GetData(), PaddedIdx.GetData(), PaddedIdx.Num());
	}
	return Out;
}
