#pragma once

#include "AcBookSessionState.h"
#include "AcBridgeReaderTypes.h"
#include "AcCore/AcShadowState.h"
#include "Containers/Map.h"
#include "UObject/NameTypes.h"

struct FAcFrameContextV2;

enum class EAcShadowChannel : uint8
{
	Objects,
	Inventory,
	Character,
	Social,
	Magic,
	Vendor,
	Trade,
	Titles,
	Housing,
	Books,
	Contracts,
	Fellowship,
	Allegiance,
	Count,
};

struct FAcShadowGroup
{
	uint32 Opcode = 0;
	uint32 Event = 0;
	uint32 ObjectId = 0;
	FName Field;
	int32 RowIndex = INDEX_NONE;

	bool operator==(const FAcShadowGroup& Other) const
	{
		return Opcode == Other.Opcode && Event == Other.Event && ObjectId == Other.ObjectId &&
			Field == Other.Field && RowIndex == Other.RowIndex;
	}

	friend uint32 GetTypeHash(const FAcShadowGroup& Group)
	{
		const uint32 MessageHash = HashCombineFast(Group.Opcode, Group.Event);
		const uint32 FieldHash = HashCombineFast(Group.ObjectId, GetTypeHash(Group.Field));
		return HashCombineFast(HashCombineFast(MessageHash, FieldHash), GetTypeHash(Group.RowIndex));
	}
};

struct FAcShadowChannelStats
{
	uint64 Samples = 0;
	uint64 Checks = 0;
	uint64 Divergences = 0;
};

DECLARE_LOG_CATEGORY_EXTERN(LogAcMessageShadow, Log, All);

class FAcMessageShadowComparison final
{
public:
	void Reset();
	void Compare(const AcCore::FShadowState& State, const FAcFrameContextV2& Context, double Now);
	void LogSummary() const;

private:
	friend struct FAcMessageShadowTestAccess;

	void StartSample(double Now);
	void FinishSample();
	void CompareObjects(const AcCore::FShadowState& State, const AcBridgeFrame& Frame);
	void CompareInventory(const AcCore::FShadowState& State, const FAcInventorySnapshotState& Snapshot);
	void CompareCharacter(const AcCore::FShadowState& State, const FAcCharacterSnapshotState& Snapshot);
	void CompareFriends(const AcCore::FShadowState& State, const FAcFriendsSnapshotState& Snapshot);
	void CompareMagic(const AcCore::FShadowState& State, const FAcMagicSnapshotState& Snapshot);
	void CompareVendor(const AcCore::FVendorInfo& Vendor, const FAcVendorSnapshotState& Snapshot);
	void CompareTrade(const AcCore::FShadowTrade& Trade, uint32 PlayerId, const FAcTradeSessionState& Snapshot);
	void CompareTitles(const AcCore::FShadowState& State, const AcCore::FCharacterTitleTable& Wire,
		const FAcTitleSnapshotState& Snapshot);
	void CompareHousing(const AcCore::FShadowHousing& Wire);
	void CompareHousePayments(AcCore::FInboundMessageType Source, uint32 Property, bool bPurchase,
		const std::vector<AcCore::FHousePayment>& Wire, const TArray<FAcHousingPaymentState>& Retail);
	void CompareBook(const AcCore::FShadowState& State, const FAcBookSessionState& Retail);
	void CompareContracts(const AcCore::FShadowState& State, const FAcJournalSnapshotState& Retail);
	void CompareFellowship(const AcCore::FShadowFellowship& Wire, const FAcSocialSnapshotState& Retail);
	void CompareAllegiance(const AcCore::FAllegianceProfile& Wire, const FAcAllegianceSnapshotState& Retail);
	void Check(EAcShadowChannel Channel, AcCore::FInboundMessageType Source, uint32 Id,
		const TCHAR* Field, uint64 Wire, uint64 Retail, int32 RowIndex = INDEX_NONE);

	struct FPendingDifference
	{
		double FirstSeen = 0.0;
		uint64 LastSample = 0;
		bool bReported = false;
	};

	uint32 PlayerId = 0;
	uint32 BridgeEpoch = 0;
	uint64 LastFrame = 0;
	uint64 Sample = 0;
	double SampleTime = 0.0;

	uint32 InventorySequence = 0;
	uint32 CharacterSequence = 0;
	uint32 FriendsSequence = 0;
	uint32 MagicSequence = 0;
	uint32 VendorSequence = 0;
	uint32 TradeSequence = 0;
	uint32 TitleSequence = 0;
	uint32 HousingSequence = 0;
	uint32 HousingProfileSequence = 0;
	uint32 HousingAccessSequence = 0;
	uint32 BookSequence = 0;
	uint32 JournalSequence = 0;
	uint32 FellowshipSequence = 0;
	uint32 AllegianceSequence = 0;
	FAcInventorySnapshotState Inventory{};
	FAcCharacterSnapshotState Character{};
	FAcFriendsSnapshotState Friends{};
	FAcMagicSnapshotState Magic{};
	FAcVendorSnapshotState Vendor{};
	FAcTradeSessionState Trade{};
	FAcTitleSnapshotState Titles{};
	FAcHousingSnapshotState Housing{};
	FAcHousingProfileState HousingProfile{};
	FAcHousingAccessState HousingAccess{};
	FAcBookSessionState BookSnapshot{};
	FAcJournalSnapshotState Journal{};
	FAcSocialSnapshotState Fellowship{};
	FAcAllegianceSnapshotState Allegiance{};
	FAcShadowChannelStats ChannelStats[static_cast<uint8>(EAcShadowChannel::Count)]{};
	TMap<FAcShadowGroup, FPendingDifference> Pending;
	TMap<FAcShadowGroup, uint64> Divergences;
};
