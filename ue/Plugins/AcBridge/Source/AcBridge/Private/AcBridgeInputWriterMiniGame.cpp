// #3225 (v147): the chess board request; the session is read by FAcBridgeReader::ReadMiniGameSession.

#include "AcBridgeInputWriter.h"
#include "HAL/PlatformMisc.h"

bool FAcBridgeInputWriter::SubmitMiniGameRequest(uint32 BridgeEpoch, uint32 GameGeneration,
	const FAcMiniGameRequest& Request, uint32& OutPublishSeq)
{
	OutPublishSeq = 0u;
	if (!Shared || Request.Operation == AC_MINIGAME_OP_NONE || !TryLockInput())
	{
		return false;
	}
	AcMiniGameRequest& Mailbox = Shared->minigame.request;
	const bool bReady = Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		Mailbox.schema == AC_MINIGAME_SCHEMA && Mailbox.publish_seq == Mailbox.accepted_seq;
	if (!bReady)
	{
		UnlockInput();
		return false;
	}
	Mailbox.bridge_epoch = BridgeEpoch;
	Mailbox.game_generation = GameGeneration;
	Mailbox.operation = Request.Operation;
	Mailbox.from_x = Request.FromX;
	Mailbox.from_y = Request.FromY;
	Mailbox.to_x = Request.ToX;
	Mailbox.to_y = Request.ToY;
	Mailbox.stalemate = Request.Stalemate;
	FPlatformMisc::MemoryBarrier();
	Mailbox.publish_seq = AcBridge_CraftingSeqNext(Mailbox.publish_seq);
	OutPublishSeq = Mailbox.publish_seq;
	UnlockInput();
	return true;
}
