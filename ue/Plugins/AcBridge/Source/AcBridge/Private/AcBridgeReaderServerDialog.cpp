#include "AcBridgeReader.h"

#include "AcLobbyDomain.h"
#include "AcLobbyNativeServerDialog.h"
#include "AcNativeServerDialogSnapshot.h"
#include "HAL/PlatformMisc.h"

static void DecodeServerDialogs(uint32 Epoch, uint32 LatestSerial, TArrayView<const AcServerDialogEntry> Entries,
	bool bFromNativeSession, FAcServerDialogSnapshotState& Out)
{
	Out.BridgeEpoch = Epoch;
	Out.LatestSerial = LatestSerial;
	Out.bFromNativeSession = bFromNativeSession;
	Out.Entries.Reset();
	// Each slot names its serial (an open question keeps its slot while popups reuse the others).
	for (const AcServerDialogEntry& Entry : Entries)
	{
		if (Entry.serial == 0u || Entry.serial > LatestSerial ||
			Entry.text_length >= AC_SERVER_DIALOG_TEXT_MAX ||
			Entry.text[Entry.text_length] != '\0' ||
			(Entry.kind != AC_SERVER_DIALOG_KIND_NOTICE && Entry.kind != AC_SERVER_DIALOG_KIND_YES_NO &&
				Entry.kind != AC_SERVER_DIALOG_KIND_CLIENT_YES_NO))
		{
			continue;
		}
		FAcServerDialogEntry& Dialog = Out.Entries.AddDefaulted_GetRef();
		Dialog.Serial = Entry.serial;
		Dialog.Kind = Entry.kind;
		// v149: the client's own question is answered like the server's.
		Dialog.bOpen = Entry.kind != AC_SERVER_DIALOG_KIND_NOTICE &&
			(Entry.flags & AC_SERVER_DIALOG_ENTRY_OPEN) != 0u;
		Dialog.AnswerRefusals = Entry.answer_refusals;
		Dialog.Text = FString(UTF8_TO_TCHAR(Entry.text));
	}
	// Oldest first.
	Out.Entries.Sort([](const FAcServerDialogEntry& A, const FAcServerDialogEntry& B) { return A.Serial < B.Serial; });
}

bool FAcBridgeReader::ReadServerDialogs(uint32& InOutSeq, FAcServerDialogSnapshotState& Out) const
{
	if (NativeLobby)
	{
		FAcNativeServerDialogSnapshot Copy;
		if (!NativeEpoch || !AcLobbyNativeServerDialog::CopyServerDialogs(*NativeLobby, InOutSeq, Copy))
		{
			return false;
		}
		DecodeServerDialogs(NativeEpoch, Copy.latest_serial, Copy.entries, true, Out);
		return true;
	}
	if (Shared == nullptr || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	const AcServerDialogSnapshot& Snapshot = Shared->server_dialogs.snapshot;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq = Snapshot.seq;
		if (Seq == 0u || (Seq & 1u) != 0u)
		{
			continue;
		}
		if (Seq == InOutSeq)
		{
			return false;
		}
		FPlatformMisc::MemoryBarrier();
		const AcServerDialogSnapshot Copy = Snapshot;
		FPlatformMisc::MemoryBarrier();
		if (Snapshot.seq != Seq)
		{
			continue;
		}
		InOutSeq = Seq;
		if (Copy.schema != AC_SERVER_DIALOG_SCHEMA)
		{
			return false;
		}
		DecodeServerDialogs(Copy.bridge_epoch, Copy.latest_serial, Copy.entries, false, Out);
		return true;
	}
	return false;
}
