// #4010 (v161): the bridge's answer to UE's inscription (FAcBridgeInputWriter::SubmitInscription).

#include "AcBridgeReader.h"
#include "AcBridgeReaderTypes.h"
#include "AcLobbyDomain.h"
#include "AcNativeInscription.h"
#include "AcNativeItemDetailProjection.h"
#include "AcNativeUiEvent.h"
#include "HAL/PlatformMisc.h"

bool FAcBridgeReader::ReadInscriptionAnswer(FAcInscriptionAnswer& Out) const
{
	if (NativeLobby)
	{
		FAcNativeInscriptionResult Result;
		if (!NativeLobby->CopyNativeInscriptionResult(Result))
		{
			return false;
		}
		Out = {Result.Sequence, Result.Result, Result.Refusal, Result.ItemId};
		return true;
	}
	if (!Shared || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	// The bridge writes answered_seq last: read it first, then the answer, then check it held.
	const volatile AcInscriptionTransport& Live = Shared->inscription;
	const uint32 Seq = Live.answered_seq;
	FPlatformMisc::MemoryBarrier();
	FAcInscriptionAnswer Answer;
	Answer.Seq = Seq;
	Answer.Result = Live.result;
	Answer.Refusal = Live.refusal;
	Answer.Iid = Live.answered_iid;
	FPlatformMisc::MemoryBarrier();
	if (Seq == 0u || Live.answered_seq != Seq)
	{
		return false;
	}
	Out = Answer;
	return true;
}

bool FAcBridgeReader::ReadItemDetails(uint32& InOutSequence, FAcItemDetailSnapshotState& Out) const
{
	if (!NativeLobby)
	{
		return ReadBridgeItemDetails(InOutSequence, Out);
	}
	TArray<FAcNativeAppraisalRef> Appraisals;
	if (!NativeEpoch || !HasCoreInventory() ||
		!NativeLobby->CopyNativeAppraisals(InOutSequence, Appraisals))
	{
		return false;
	}
	Out = {};
	Out.PlayerEpoch = CoreInventory->header.player_epoch;
	Out.Generation = InOutSequence;
	Out.Records.Reserve(Appraisals.Num());
	for (const FAcNativeAppraisalRef& Appraisal : Appraisals)
	{
		if (!Appraisal->IsCreature())
		{
			Out.Records.Add(AcProjectNativeItemDetail(*Appraisal, Out.PlayerEpoch, NativeLobby->GetNativeClientRules()));
		}
	}
	return true;
}
