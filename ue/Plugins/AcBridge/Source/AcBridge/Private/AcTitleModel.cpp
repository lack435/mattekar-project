#include "AcTitleModel.h"
#include "AcTitleDomain.h"

FString UAcTitleModel::GetCurrentTitleName() const
{
	if (const FAcTitleValue* Found = Titles.FindByPredicate(
		[this](const FAcTitleValue& Value) { return Value.Id == CurrentTitleId; }))
	{
		return Found->Name;
	}
	return FString();
}

bool UAcTitleModel::CanSelectTitle(int32 TitleId, FString& OutReason) const
{
	if (!OwnerDomain.IsValid())
	{
		OutReason = TEXT("Title service is unavailable.");
		return false;
	}
	return OwnerDomain->CanSelectTitle(TitleId, OutReason);
}

bool UAcTitleModel::SelectTitle(int32 TitleId)
{
	return OwnerDomain.IsValid() && OwnerDomain->SelectTitle(TitleId);
}

void UAcTitleModel::ReplaceSnapshot(
	uint32 InBridgeEpoch, uint32 InPlayerEpoch, uint32 InPlayerIid,
	uint64 InGeneration, uint32 InCurrentTitleId,
	TArray<FAcTitleValue>&& InTitles, bool bInCatalogValid)
{
	bValid = true;
	bComplete = true;
	bCatalogValid = bInCatalogValid;
	BridgeEpoch = InBridgeEpoch;
	PlayerEpoch = InPlayerEpoch;
	PlayerIid = InPlayerIid;
	Generation = InGeneration <= static_cast<uint64>(MAX_int64)
		? static_cast<int64>(InGeneration) : MAX_int64;
	CurrentTitleId = static_cast<int32>(InCurrentTitleId);
	Titles = MoveTemp(InTitles);
	OnTitlesChanged.Broadcast();
}

void UAcTitleModel::SetUnavailable(bool bInCatalogValid)
{
	const bool bChanged = bValid || bComplete || Generation != 0 || Titles.Num() != 0 ||
		bCatalogValid != bInCatalogValid;
	bValid = false;
	bComplete = false;
	bCatalogValid = bInCatalogValid;
	BridgeEpoch = 0;
	PlayerEpoch = 0;
	PlayerIid = 0;
	Generation = 0;
	CurrentTitleId = 0;
	Titles.Reset();
	if (bChanged) { OnTitlesChanged.Broadcast(); }
}

void UAcTitleModel::SetOperation(
	EAcTitleOperationStatus InStatus, const FString& InMessage)
{
	if (OperationStatus == InStatus && OperationMessage == InMessage) { return; }
	OperationStatus = InStatus;
	OperationMessage = InMessage;
	OnTitlesChanged.Broadcast();
}
