#include "AcChatDomain.h"

#include "AcBridgeInputWriter.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcChat.h"
#include "AcChatRetailLayout.h"
#include "AcFrameContext.h"
#include "AcUiInventoryModel.h"

static_assert(AC_RETAIL_CHAT_WINDOW_COUNT == 1 + AcChatRetail::FloatingCount);

void UAcChatDomain::TickRetailHistory(const FAcFrameContextV2& Ctx, bool bHosted)
{
	const FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	const UAcUiInventoryModel* Inventory = Subsystem ? Subsystem->GetInventoryModel() : nullptr;
	uint32 BridgeEpoch = 0u;
	if (!Reader || Reader->IsNative() || !Reader->GetBridgeEpoch(BridgeEpoch) ||
		!Inventory || Inventory->GetPlayerIid() != Ctx.PlayerGuid)
	{
		return;
	}
	const uint32 Player = Inventory->GetPlayerIid();
	const uint32 Epoch = Inventory->GetPlayerEpoch();
	if (RetailHistoryPlayer != Player || RetailHistoryEpoch != Epoch || RetailHistoryBridgeEpoch != BridgeEpoch)
	{
		const bool bHadHistory = bReceivedRetailHistory;
		ResetRetailHistory();
		RetailHistoryPlayer = Player;
		RetailHistoryEpoch = Epoch;
		RetailHistoryBridgeEpoch = BridgeEpoch;
		if (bHadHistory)
		{
			MainChatWidget->RefreshRetailHistory(false);
		}
	}
	if (!bHosted || !Player || !Epoch || bReceivedRetailHistory)
	{
		return;
	}
	if (!RetailHistoryRequest)
	{
		FAcBridgeInputWriter* Writer = Subsystem->GetInputWriter();
		if (Writer && Writer->EnsureOpen())
		{
			Writer->RequestRetailChatHistory(RetailHistoryRequest);
		}
		return;
	}
	const TUniquePtr<AcRetailChatSnapshot> Snapshot = Reader->ReadRetailChatHistory(RetailHistoryRequest, Player, Epoch);
	if (!Snapshot)
	{
		return;
	}
	ApplyRetailHistory(*Snapshot);
	MainChatWidget->RefreshRetailHistory(true);
}

void UAcChatDomain::ApplyRetailHistory(const AcRetailChatSnapshot& Snapshot)
{
	RetailHistoryNextEvent = Snapshot.next_event_seq;
	bReceivedRetailHistory = true;
	for (uint32 Index = 0; Index < AC_RETAIL_CHAT_WINDOW_COUNT; ++Index)
	{
		const AcRetailChatWindowHistory& Window = Snapshot.windows[Index];
		if ((Snapshot.window_mask & (1u << Index)) == 0u || Window.count > AC_RETAIL_CHAT_MAX_GLYPHS)
		{
			continue;
		}
		TArray<FAcOriginalViewTextRun>& Runs = RetailHistory.Add(static_cast<int32>(Index) - 1);
		for (uint32 Character = 0; Character < Window.count; ++Character)
		{
			const AcRetailChatGlyph& Glyph = Window.glyphs[Character];
			const bool bTag = (Glyph.flags & AC_RETAIL_CHAT_REPLY_LINK) != 0;
			if (Runs.IsEmpty() || Runs.Last().Color != Glyph.argb || Runs.Last().bTag != bTag)
			{
				Runs.Add({FString(), Glyph.argb, bTag});
			}
			Runs.Last().Text.AppendChar(static_cast<TCHAR>(Glyph.code_unit));
		}
	}
}

void UAcChatDomain::ResetRetailHistory()
{
	ClearedTabSerials.Reset();
	ClearedRetailSerials.Reset();
	AllTabsClearedSerial = 0;
	RetailHistory.Reset();
	RetailHistoryPlayer = 0u;
	RetailHistoryEpoch = 0u;
	RetailHistoryBridgeEpoch = 0u;
	RetailHistoryRequest = 0u;
	RetailHistoryNextEvent = 0u;
	bReceivedRetailHistory = false;
}

const TArray<FAcOriginalViewTextRun>* UAcChatDomain::FindRetailHistory(int32 FloatingIndex) const
{
	return ClearedRetailSerials.Contains(FloatingIndex) ? nullptr : RetailHistory.Find(FloatingIndex);
}

bool UAcChatDomain::IsRetailLineAfterHistory(const FAcChatLogLine& Line) const
{
	return !Line.RetailEventSequence || !bReceivedRetailHistory ||
		(Line.RetailEventBridgeEpoch == RetailHistoryBridgeEpoch &&
			*Line.RetailEventSequence - RetailHistoryNextEvent < (uint32{1} << 31u));
}
