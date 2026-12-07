#pragma once

#include "Containers/Set.h"
#include "Math/Vector.h"
#include "ac_bridge_protocol.h"

/** Particle cell admission from the selected backend.
 * A failed capture retains the last good set only inside the same world/session. */
struct FAcParticleCells
{
	void Reset();
	bool Consume(const AcParticleCellFrame& Frame, uint32 ParticleEpoch,
		uint32 InBridgeEpoch, uint64 InWorldEpoch);
	void ConsumeRealized(const TSet<uint32>& ExteriorBlocks, const TSet<uint32>& InteriorCells,
		uint32 InBridgeEpoch, uint64 InWorldEpoch);
	bool IsEligible(uint32 CellId) const;
	int32 NumEligible() const { return Eligible.Num() + RealizedExteriorBlocks.Num() * 64; }
	/** Advances only when the eligible set actually changes; a repeated identical snapshot
	 * (the common per-frame case) leaves the previous set and revision in place. */
	uint32 GetRevision() const { return Revision; }
	uint32 GetLastFlags() const { return LastFlags; }
	/** Retail adjust_to_outside: use the static parent origin, never the hook origin. */
	static uint32 OutdoorParentCell(uint32 LandblockWord, const FVector& LocalAcPosition);

private:
	void SetSource(uint32 ParticleEpoch, uint32 InBridgeEpoch, uint64 InWorldEpoch, bool bInRealized);
	TSet<uint32> Eligible;
	TSet<uint32> Incoming;
	TSet<uint32> RealizedExteriorBlocks;
	bool bRealized = false;
	uint32 Revision = 0;
	uint32 Epoch = 0;
	uint32 BridgeEpoch = 0;
	uint64 WorldEpoch = 0;
	uint32 LastFlags = 0;
};
