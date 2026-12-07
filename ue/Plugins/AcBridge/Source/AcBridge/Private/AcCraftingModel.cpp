#include "AcCraftingModel.h"

void UAcCraftingModel::ReplaceSession(uint32 InBridgeEpoch, uint32 InPlayerEpoch,
	uint32 InPlayerIid, uint32 InSessionGeneration, uint32 InToolIid,
	bool bInOpen, bool bInStagingOnly)
{
	const bool bHistoryIdentityChanged = bValid &&
		(BridgeEpoch != InBridgeEpoch || PlayerEpoch != InPlayerEpoch ||
		 PlayerIid != InPlayerIid);
	const bool bChanged = !bValid || BridgeEpoch != InBridgeEpoch ||
		PlayerEpoch != InPlayerEpoch || PlayerIid != InPlayerIid ||
		SessionGeneration != static_cast<int64>(InSessionGeneration) ||
		ToolIid != static_cast<int64>(InToolIid) || bSessionOpen != bInOpen ||
		bStagingOnly != bInStagingOnly;
	bValid = true;
	BridgeEpoch = InBridgeEpoch;
	PlayerEpoch = InPlayerEpoch;
	PlayerIid = InPlayerIid;
	SessionGeneration = static_cast<int64>(InSessionGeneration);
	ToolIid = static_cast<int64>(InToolIid);
	bSessionOpen = bInOpen;
	bStagingOnly = bInStagingOnly;
	if (bHistoryIdentityChanged) ResultHistory.Reset();
	if (bChanged) OnCraftingChanged.Broadcast();
}

void UAcCraftingModel::ReplaceStaging(const TArray<int64>& InStagedIids,
	const FString& InStatus)
{
	if (StagedIids == InStagedIids && StatusMessage == InStatus) return;
	StagedIids = InStagedIids;
	StatusMessage = InStatus;
	OnCraftingChanged.Broadcast();
}

void UAcCraftingModel::SetPresentedOpen(bool bOpen)
{
	if (bSessionOpen == bOpen) return;
	bSessionOpen = bOpen;
	OnCraftingChanged.Broadcast();
}

void UAcCraftingModel::AppendResultHistory(const FString& Summary)
{
	if (Summary.IsEmpty()) return;
	ResultHistory.Add(Summary);
	const int32 Overflow = ResultHistory.Num() - MaxResultHistoryEntries;
	if (Overflow > 0)
	{
		ResultHistory.RemoveAt(0, Overflow, EAllowShrinking::No);
	}
	OnCraftingChanged.Broadcast();
}

void UAcCraftingModel::ReplaceLatestResultHistory(const FString& Summary)
{
	if (Summary.IsEmpty()) return;
	if (ResultHistory.IsEmpty()) return;
	if (ResultHistory.Last() == Summary) return;
	ResultHistory.Last() = Summary;
	OnCraftingChanged.Broadcast();
}

void UAcCraftingModel::SetUnavailable()
{
	const bool bChanged = bValid || bSessionOpen || ToolIid != 0 ||
		SessionGeneration != 0 || !StagedIids.IsEmpty() || !StatusMessage.IsEmpty() ||
		!ResultHistory.IsEmpty();
	bValid = false;
	bSessionOpen = false;
	bStagingOnly = true;
	BridgeEpoch = 0;
	PlayerEpoch = 0;
	PlayerIid = 0;
	ToolIid = 0;
	SessionGeneration = 0;
	StagedIids.Reset();
	StatusMessage.Reset();
	ResultHistory.Reset();
	if (bChanged) OnCraftingChanged.Broadcast();
}
