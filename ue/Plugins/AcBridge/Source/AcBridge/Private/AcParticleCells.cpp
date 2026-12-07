#include "AcParticleCells.h"

static bool HaveEqualParticleCells(const TSet<uint32>& Left, const TSet<uint32>& Right)
{
	if (Left.Num() != Right.Num())
	{
		return false;
	}
	for (uint32 Id : Left)
	{
		if (!Right.Contains(Id))
		{
			return false;
		}
	}
	return true;
}

void FAcParticleCells::Reset()
{
	if (NumEligible() != 0)
	{
		Eligible.Reset();
		RealizedExteriorBlocks.Reset();
		++Revision;
	}
	Epoch = BridgeEpoch = LastFlags = 0;
	WorldEpoch = 0;
	bRealized = false;
}

void FAcParticleCells::SetSource(uint32 ParticleEpoch, uint32 InBridgeEpoch, uint64 InWorldEpoch, bool bInRealized)
{
	if (Epoch != ParticleEpoch || BridgeEpoch != InBridgeEpoch || WorldEpoch != InWorldEpoch ||
		bRealized != bInRealized)
	{
		Reset();
		Epoch = ParticleEpoch;
		BridgeEpoch = InBridgeEpoch;
		WorldEpoch = InWorldEpoch;
		bRealized = bInRealized;
	}
}

bool FAcParticleCells::Consume(const AcParticleCellFrame& Frame, uint32 ParticleEpoch,
	uint32 InBridgeEpoch, uint64 InWorldEpoch)
{
	SetSource(ParticleEpoch, InBridgeEpoch, InWorldEpoch, false);
	LastFlags = Frame.flags;
	if (!ParticleEpoch || Frame.epoch != ParticleEpoch ||
		Frame.flags != (AC_PARTICLE_CELLS_READY | AC_PARTICLE_CELLS_COMPLETE) ||
		Frame.count > AC_BRIDGE_MAX_PARTICLE_CELLS) { return false; }
	uint32 PreviousId = 0;
	for (uint32 Index = 0; Index < Frame.count; ++Index)
	{
		const AcParticleCellState& Cell = Frame.cells[Index];
		const uint32 Local = Cell.cell_id & 0xffffu;
		if (Cell.cell_id <= PreviousId || (Cell.flags & ~AC_PARTICLE_CELL_ELIGIBLE) ||
			!Local || (Local > 64 && Local < 0x100) || Local >= 0xfffe) { return false; }
		PreviousId = Cell.cell_id;
	}
	// Compare before replacing: a program that sleeps on an ineligible cell is woken by the
	// revision, so it must move only when membership moves, not on every identical frame.
	Incoming.Reset();
	for (uint32 Index = 0; Index < Frame.count; ++Index)
	{
		if (Frame.cells[Index].flags & AC_PARTICLE_CELL_ELIGIBLE) { Incoming.Add(Frame.cells[Index].cell_id); }
	}
	if (!HaveEqualParticleCells(Incoming, Eligible))
	{
		Swap(Eligible, Incoming);
		++Revision;
	}
	return true;
}

void FAcParticleCells::ConsumeRealized(const TSet<uint32>& ExteriorBlocks, const TSet<uint32>& InteriorCells,
	uint32 InBridgeEpoch, uint64 InWorldEpoch)
{
	SetSource(0, InBridgeEpoch, InWorldEpoch, true);
	LastFlags = AC_PARTICLE_CELLS_READY | AC_PARTICLE_CELLS_COMPLETE;
	if (!HaveEqualParticleCells(ExteriorBlocks, RealizedExteriorBlocks) ||
		!HaveEqualParticleCells(InteriorCells, Eligible))
	{
		RealizedExteriorBlocks = ExteriorBlocks;
		Eligible = InteriorCells;
		++Revision;
	}
}

bool FAcParticleCells::IsEligible(uint32 CellId) const
{
	const uint32 Local = CellId & 0xFFFFu;
	return CellId && (Eligible.Contains(CellId) ||
		(bRealized && Local >= 1u && Local <= 64u && RealizedExteriorBlocks.Contains(CellId >> 16)));
}

uint32 FAcParticleCells::OutdoorParentCell(uint32 LandblockWord, const FVector& LocalAcPosition)
{
	if (LandblockWord > 0xffffu || !FMath::IsFinite(LocalAcPosition.X) || !FMath::IsFinite(LocalAcPosition.Y)) { return 0; }
	// Retail snaps near-zero local coordinates before floor, including tiny negatives.
	const double X = FMath::Abs(LocalAcPosition.X) < 0.0002 ? 0 : LocalAcPosition.X;
	const double Y = FMath::Abs(LocalAcPosition.Y) < 0.0002 ? 0 : LocalAcPosition.Y;
	const double GridX = (LandblockWord >> 8) * 8.0 + FMath::FloorToDouble(X / 24.0);
	const double GridY = (LandblockWord & 255) * 8.0 + FMath::FloorToDouble(Y / 24.0);
	if (GridX < 0 || GridY < 0 || GridX >= 0x7f8 || GridY >= 0x7f8) { return 0; }
	const uint32 IX = static_cast<uint32>(GridX), IY = static_cast<uint32>(GridY);
	return ((IX >> 3) << 24) | ((IY >> 3) << 16) | ((IX & 7) * 8 + (IY & 7) + 1);
}
