#include "AcWorldStreamerWaterParticipants.h"

#include "AcWorldStreamer.h"

uint8 FAcTerrainWaterRenditionParticipant::GetFamilyMask() const
{
	return 1u << static_cast<uint8>(EMattekarRenditionFamily::Water);
}

void FAcTerrainWaterRenditionParticipant::GetResidentKeys(TArray<uint64>& OutKeys) const
{
	OutKeys.Reset();
	if (const UAcWorldStreamer* Streamer = Owner.Get())
	{
		TSet<uint32> Landblocks;
		Streamer->GetRealizedExteriorLandblocks(Landblocks);
		for (uint32 Landblock : Landblocks) { OutKeys.Add(Landblock); }
		OutKeys.Sort();
	}
}

bool FAcTerrainWaterRenditionParticipant::CaptureContinuity(TArray<uint8>& OutBytes) const
{
	OutBytes.Reset();
	const UAcWorldStreamer* Streamer = Owner.Get();
	if (!Streamer) { return false; }
	OutBytes.Append(reinterpret_cast<const uint8*>(&Streamer->WaterOwnershipRevision),
		sizeof(Streamer->WaterOwnershipRevision));
	return true;
}

void FAcTerrainWaterRenditionParticipant::Prepare(
	const FMattekarRenditionPrepareContext& Context,
	TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
	TFunction<void(FName)>)
{
	uint64 Identity = HashCombineFast(Context.TransactionToken, Context.CatalogEpoch);
	Identity = HashCombineFast(Identity, static_cast<uint64>(
		Context.ProposedEffective.Get(EMattekarRenditionFamily::Water)));
	Prepared.Add(Context.TransactionToken, Identity);
	TSharedRef<FMattekarRenditionPreparedHandle> Handle =
		MakeShared<FMattekarRenditionPreparedHandle>();
	Handle->PayloadIdentity = Identity;
	Handle->AccountedBytes = sizeof(FMattekarRenditionPreparedHandle);
	Ready(Handle);
}

bool FAcTerrainWaterRenditionParticipant::RebaseContinuity(
	const FMattekarRenditionPrepareContext& Context,
	const FMattekarRenditionPreparedHandle& Handle)
{
	const uint64* Identity = Prepared.Find(Context.TransactionToken);
	return Owner.IsValid() && Identity && *Identity == Handle.PayloadIdentity;
}

void FAcTerrainWaterRenditionParticipant::Commit(
	const FMattekarRenditionPrepareContext& Context,
	const FMattekarRenditionPreparedHandle&)
{
	Prepared.Remove(Context.TransactionToken);
}

void FAcTerrainWaterRenditionParticipant::Abort(
	const FMattekarRenditionPrepareContext& Context,
	TSharedPtr<const FMattekarRenditionPreparedHandle>,
	TFunction<void()> Acknowledge)
{
	Prepared.Remove(Context.TransactionToken);
	Acknowledge();
}
