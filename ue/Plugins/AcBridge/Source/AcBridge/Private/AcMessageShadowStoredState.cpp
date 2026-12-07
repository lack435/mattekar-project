#include "AcMessageShadowComparison.h"

#include "AcBookCodePage.h"
#include "Containers/Set.h"
#include "Containers/StringConv.h"

#include <algorithm>
#include <cstring>

void FAcMessageShadowComparison::CompareHousePayments(AcCore::FInboundMessageType Source, uint32 Property, bool bPurchase,
	const std::vector<AcCore::FHousePayment>& Wire, const TArray<FAcHousingPaymentState>& Retail)
{
	constexpr EAcShadowChannel Channel = EAcShadowChannel::Housing;
	Check(Channel, Source, Property, bPurchase ? TEXT("purchase-count") : TEXT("rent-count"), Wire.size(), Retail.Num());
	for (int32 Index = 0; Index < Retail.Num() && static_cast<size_t>(Index) < Wire.size(); ++Index)
	{
		const AcCore::FHousePayment& Payment = Wire[Index];
		const FAcHousingPaymentState& Row = Retail[Index];
		Check(Channel, Source, Property, bPurchase ? TEXT("purchase-class") : TEXT("rent-class"),
			Payment.WeenieClassId, Row.Wcid, Index);
		Check(Channel, Source, Property, bPurchase ? TEXT("purchase-required") : TEXT("rent-required"),
			static_cast<uint32>(Payment.Required), Row.Required, Index);
		Check(Channel, Source, Property, bPurchase ? TEXT("purchase-paid") : TEXT("rent-paid"),
			static_cast<uint32>(Payment.Paid), Row.Paid, Index);
	}
}

void FAcMessageShadowComparison::CompareHousing(const AcCore::FShadowHousing& Wire)
{
	constexpr EAcShadowChannel Channel = EAcShadowChannel::Housing;
	const bool bCompareData = Wire.OwnershipSource.Opcode && Housing.bValid && Housing.bComplete &&
		Housing.PlayerIid == PlayerId && Housing.BridgeEpoch == BridgeEpoch;
	const bool bCompareProfile = Wire.Profile && HousingProfile.bValid && HousingProfile.bComplete &&
		HousingProfile.bActive && HousingProfile.PlayerIid == PlayerId && HousingProfile.BridgeEpoch == BridgeEpoch;
	const bool bCompareAccess = Wire.Access && HousingAccess.bValid && HousingAccess.bComplete &&
		HousingAccess.PlayerIid == PlayerId && HousingAccess.BridgeEpoch == BridgeEpoch &&
		Wire.Access->WireHeader == 0x10000002u;
	if (!bCompareData && !bCompareProfile && !bCompareAccess)
	{
		return;
	}
	++ChannelStats[static_cast<uint8>(Channel)].Samples;
	if (bCompareData)
	{
		const AcCore::FInboundMessageType Source = Wire.OwnershipSource;
		Check(Channel, Source, PlayerId, TEXT("house-owned"), Wire.Data.has_value(), Housing.bHasHouse);
		if (Wire.Data && Housing.bHasHouse)
		{
			const AcCore::FHouseData& Data = *Wire.Data;
			// HouseData identifies the owned property by its position. It has no marker ID.
			const uint32 PropertyCell = Data.Position.CellId;
			Check(Channel, Source, PropertyCell, TEXT("house-type"), Data.HouseType, Housing.HouseType);
			Check(Channel, Source, PropertyCell, TEXT("purchase-time"), static_cast<uint32>(Data.PurchaseTime), Housing.PurchaseTime);
			Check(Channel, Source, PropertyCell, TEXT("maintenance-free"), static_cast<uint32>(Data.MaintenanceFree), Housing.MaintenanceFree);
			Check(Channel, Source, PropertyCell, TEXT("house-cell"), PropertyCell, Housing.CellId);
			CompareHousePayments(Source, PropertyCell, true, Data.Purchase, Housing.Purchase);
			// The bridge captures the HouseData notice. Standalone rent deltas have no bridge sample.
			if (!Wire.bRentTimeUpdated)
			{
				Check(Channel, Source, PropertyCell, TEXT("rent-time"), static_cast<uint32>(Data.RentTime), Housing.MaintenanceTime);
			}
			if (!Wire.bRentPaymentUpdated)
			{
				CompareHousePayments(Source, PropertyCell, false, Data.Rent, Housing.Maintenance);
			}
		}
	}
	if (bCompareProfile)
	{
		const AcCore::FHouseProfile& Profile = *Wire.Profile;
		const AcCore::FInboundMessageType Source =
			AcCore::FInboundMessageType::FromEvent(static_cast<uint32>(AcCore::EHousingEventType::HouseProfile));
		const uint32 Id = Profile.MarkerId;
		Check(Channel, Source, Id, TEXT("marker-id"), Id, HousingProfile.MarkerIid);
		if (Id == HousingProfile.MarkerIid)
		{
			Check(Channel, Source, Id, TEXT("property-id"), Profile.PropertyId, HousingProfile.HouseId);
			Check(Channel, Source, Id, TEXT("owner-id"), Profile.OwnerId, HousingProfile.OwnerIid);
			Check(Channel, Source, Id, TEXT("profile-type"), Profile.HouseType, HousingProfile.HouseType);
			Check(Channel, Source, Id, TEXT("profile-flags"), Profile.Bitmask, HousingProfile.Bitmask);
			CompareHousePayments(Source, Id, true, Profile.Purchase, HousingProfile.Purchase);
			CompareHousePayments(Source, Id, false, Profile.Rent, HousingProfile.Maintenance);
		}
	}
	if (bCompareAccess)
	{
		const AcCore::FHouseAccessRestrictions& Access = *Wire.Access;
		const AcCore::FInboundMessageType Source = AcCore::FInboundMessageType::FromEvent(
			static_cast<uint32>(AcCore::EHousingEventType::UpdateHouseAccessRestrictions));
		Check(Channel, Source, PlayerId, TEXT("access-version"), Access.WireHeader, HousingAccess.HarVersion);
		Check(Channel, Source, PlayerId, TEXT("public-access"), (Access.Bitmask & 1u) != 0u, HousingAccess.bOpenHouse);
		Check(Channel, Source, PlayerId, TEXT("allegiance-access"), (Access.Bitmask & 2u) != 0u, HousingAccess.bAllegianceGuest);
		Check(Channel, Source, PlayerId, TEXT("allegiance-storage"), (Access.Bitmask & 4u) != 0u, HousingAccess.bAllegianceStorage);
		Check(Channel, Source, PlayerId, TEXT("access-monarch"), Access.MonarchId, HousingAccess.MonarchIid);
		Check(Channel, Source, PlayerId, TEXT("guest-count"), Access.Guests.size(), HousingAccess.Guests.Num());
		Check(Channel, Source, PlayerId, TEXT("roommate-count"), Access.RoommateIds.size(), HousingAccess.RoommateCount);
		for (const FAcHousingGuestState& Guest : HousingAccess.Guests)
		{
			const auto Row = std::find_if(Access.Guests.begin(), Access.Guests.end(),
				[&Guest](const AcCore::FHouseGuest& Entry) { return Entry.ObjectId == Guest.Iid; });
			Check(Channel, Source, Guest.Iid, TEXT("guest-present"), Row != Access.Guests.end(), 1);
			if (Row != Access.Guests.end())
			{
				Check(Channel, Source, Guest.Iid, TEXT("guest-storage"), Row->StoragePermission != 0, Guest.bStorage);
				if (Row->Name.size() < AC_HOUSING_GUEST_NAME_MAX)
				{
					Check(Channel, Source, Guest.Iid, TEXT("guest-name"), 1, Guest.Name == UTF8_TO_TCHAR(Row->Name.c_str()));
				}
			}
		}
	}
}

void FAcMessageShadowComparison::CompareBook(const AcCore::FShadowState& State, const FAcBookSessionState& Retail)
{
	constexpr EAcShadowChannel Channel = EAcShadowChannel::Books;
	const AcCore::FShadowBook& Wire = *State.GetBook();
	const uint32 Id = Wire.BookId;
	const AcCore::FInboundMessageType Source =
		AcCore::FInboundMessageType::FromEvent(static_cast<uint32>(AcCore::EBookEventType::Contents));
	++ChannelStats[static_cast<uint8>(Channel)].Samples;
	Check(Channel, Source, Id, TEXT("book-id"), Id, Retail.BookIid);
	if (Id != Retail.BookIid)
	{
		return;
	}
	const AcCore::FBookContents& Contents = Wire.Contents;
	Check(Channel, Source, Id, TEXT("max-pages"), static_cast<uint32>(Contents.PageLimit), Retail.MaxPages);
	Check(Channel, Source, Id, TEXT("max-characters"), static_cast<uint32>(Contents.CharactersPerPage), Retail.MaxCharsPerPage);
	Check(Channel, Source, Id, TEXT("book-scribe"), Contents.ScribeId, Retail.ScribeId);
	Check(Channel, Source, Id, TEXT("page-count"), Contents.Pages.size(), Retail.SourcePageCount);
	if (Contents.ScribeId && Contents.Inscription.size() < AC_BOOK_TITLE_MAX)
	{
		Check(Channel, Source, Id, TEXT("book-inscription"), 1, Retail.Title ==
			AcBookCodePage::Decode(Contents.Inscription.data(), static_cast<int32>(Contents.Inscription.size())));
	}
	if (Contents.ScribeName.size() < AC_BOOK_AUTHOR_MAX)
	{
		Check(Channel, Source, Id, TEXT("book-scribe-name"), 1, Retail.ScribeName ==
			AcBookCodePage::Decode(Contents.ScribeName.data(), static_cast<int32>(Contents.ScribeName.size())));
	}
	// Selection is retail UI state. Use it to sample the page currently exposed to the player.
	const int32 Index = Retail.CurrentPage;
	if (!Retail.Pages.IsValidIndex(Index) || static_cast<size_t>(Index) >= Contents.Pages.size())
	{
		return;
	}
	const AcCore::FBookPage& Page = Contents.Pages[Index];
	const FAcBookPageState& Row = Retail.Pages[Index];
	const AcCore::FInboundMessageType PageSource = Wire.RefreshedPageIndices.count(Index) != 0
		? AcCore::FInboundMessageType::FromEvent(static_cast<uint32>(AcCore::EBookEventType::PageDataResponse))
		: Source;
	Check(Channel, PageSource, Id, TEXT("page-author-id"), Page.AuthorId, Row.AuthorId, Index);
	Check(Channel, PageSource, Id, TEXT("page-loaded"), Page.TextIncluded != 0, Row.bTextIncluded, Index);
	if (!Row.bAuthorTruncated)
	{
		Check(Channel, PageSource, Id, TEXT("page-author-name"), 1, Row.Author ==
			AcBookCodePage::Decode(Page.AuthorName.data(), static_cast<int32>(Page.AuthorName.size())), Index);
	}
	if (Page.TextIncluded && Row.bTextIncluded && !Row.bTextTruncated)
	{
		Check(Channel, PageSource, Id, TEXT("page-text"), 1, Row.Text ==
			AcBookCodePage::Decode(Page.Text.data(), static_cast<int32>(Page.Text.size())), Index);
	}
}

static uint64 ShadowDoubleBits(double Value)
{
	uint64 Bits = 0;
	static_assert(sizeof(Value) == sizeof(Bits));
	std::memcpy(&Bits, &Value, sizeof(Bits));
	return Bits;
}

void FAcMessageShadowComparison::CompareContracts(const AcCore::FShadowState& State, const FAcJournalSnapshotState& Retail)
{
	constexpr EAcShadowChannel Channel = EAcShadowChannel::Contracts;
	const AcCore::FContractTrackerState& Wire = State.GetContracts();
	const auto& Trackers = Wire.GetTrackers();
	if (!State.HasContractObservation())
	{
		return;
	}
	++ChannelStats[static_cast<uint8>(Channel)].Samples;
	if (Wire.HasTable())
	{
		Check(Channel, AcCore::FInboundMessageType::FromEvent(AcCore::ContractTrackerTableEventType),
			Retail.PlayerIid, TEXT("contract-count"), Trackers.size(), Retail.SourceCount);
	}
	TSet<uint32> PublishedIds;
	PublishedIds.Reserve(Retail.Contracts.Num());
	for (const FAcJournalContractState& Row : Retail.Contracts)
	{
		PublishedIds.Add(Row.ContractId);
		const auto Tracker = Trackers.find(Row.ContractId);
		const AcCore::FInboundMessageType Source = State.GetContractSource(Row.ContractId);
		if (Source.Opcode)
		{
			Check(Channel, Source, Row.ContractId, TEXT("contract-present"), Tracker != Trackers.end(), 1);
		}
		if (Tracker != Trackers.end())
		{
			const AcCore::FContractTracker& Entry = Tracker->second;
			Check(Channel, Source, Row.ContractId, TEXT("contract-stage"), Entry.Stage, Row.Stage);
			Check(Channel, Source, Row.ContractId, TEXT("contract-done-time"),
				ShadowDoubleBits(Entry.TimeWhenDone), ShadowDoubleBits(Row.TimeWhenDone));
			Check(Channel, Source, Row.ContractId, TEXT("contract-repeat-time"),
				ShadowDoubleBits(Entry.TimeWhenRepeats), ShadowDoubleBits(Row.TimeWhenRepeats));
		}
	}
	if (!Retail.bOverflow)
	{
		for (const auto& Tracker : Trackers)
		{
			const uint32 Id = Tracker.first;
			if (!PublishedIds.Contains(Id))
			{
				Check(Channel, State.GetContractSource(Id), Id, TEXT("contract-present"), 1, 0);
			}
		}
	}
}

void FAcMessageShadowComparison::CompareFellowship(const AcCore::FShadowFellowship& Wire, const FAcSocialSnapshotState& Retail)
{
	constexpr EAcShadowChannel Channel = EAcShadowChannel::Fellowship;
	++ChannelStats[static_cast<uint8>(Channel)].Samples;
	const AcCore::FInboundMessageType Source = Wire.RosterSource;
	const uint32 Player = Retail.PlayerIid;
	Check(Channel, Source, Player, TEXT("fellowship-present"), Wire.Profile.has_value(), Retail.bFellowshipPresent);
	if (!Wire.Profile || !Retail.bFellowshipPresent)
	{
		return;
	}
	const AcCore::FFellowshipFullUpdate& Profile = *Wire.Profile;
	Check(Channel, Source, Player, TEXT("fellowship-leader"), Profile.LeaderId, Retail.LeaderIid);
	Check(Channel, Source, Player, TEXT("fellowship-name"), 1, Retail.FellowshipName == UTF8_TO_TCHAR(Profile.Name.c_str()));
	Check(Channel, Source, Player, TEXT("share-xp"), Profile.ShareExperience != 0, (Retail.FellowshipFlags & AC_FELLOWSHIP_SHARE_XP) != 0);
	Check(Channel, Source, Player, TEXT("even-xp"), Profile.EvenExperienceSplit != 0, (Retail.FellowshipFlags & AC_FELLOWSHIP_EVEN_XP_SPLIT) != 0);
	Check(Channel, Source, Player, TEXT("fellowship-open"), Profile.Open != 0, (Retail.FellowshipFlags & AC_FELLOWSHIP_OPEN) != 0);
	Check(Channel, Source, Player, TEXT("fellowship-locked"), Profile.Locked != 0, (Retail.FellowshipFlags & AC_FELLOWSHIP_LOCKED) != 0);
	Check(Channel, Source, Player, TEXT("fellowship-count"), Profile.Members.size(), Retail.Members.Num());
	for (const FAcFellowshipMemberState& Row : Retail.Members)
	{
		const uint32 Id = Row.ObjectId;
		const auto Member = std::find_if(Profile.Members.begin(), Profile.Members.end(),
			[Id](const AcCore::FFellowshipMember& Entry) { return Entry.CharacterId == Id; });
		Check(Channel, Source, Id, TEXT("fellow-present"), Member != Profile.Members.end(), 1);
		if (Member == Profile.Members.end())
		{
			continue;
		}
		const auto Updated = Wire.MemberSources.find(Id);
		const AcCore::FInboundMessageType MemberSource = Updated == Wire.MemberSources.end()
			? AcCore::FInboundMessageType::FromEvent(AcCore::FellowshipFullUpdateEventType) : Updated->second;
		Check(Channel, MemberSource, Id, TEXT("fellow-name"), 1, Row.Name == UTF8_TO_TCHAR(Member->Name.c_str()));
		Check(Channel, MemberSource, Id, TEXT("fellow-level"), Member->Level, Row.Level);
		Check(Channel, MemberSource, Id, TEXT("fellow-cached-xp"), Member->CachedExperience, Row.CachedCp);
		Check(Channel, MemberSource, Id, TEXT("fellow-luminance"), Member->CachedLuminance, Row.CachedLuminance);
		Check(Channel, MemberSource, Id, TEXT("fellow-loot"), static_cast<uint32>(Member->ShareLoot), Row.ShareLootFlags);
		Check(Channel, MemberSource, Id, TEXT("fellow-max-health"), Member->MaximumHealth, Row.MaxHealth);
		Check(Channel, MemberSource, Id, TEXT("fellow-max-stamina"), Member->MaximumStamina, Row.MaxStamina);
		Check(Channel, MemberSource, Id, TEXT("fellow-max-mana"), Member->MaximumMana, Row.MaxMana);
		Check(Channel, MemberSource, Id, TEXT("fellow-health"), Member->CurrentHealth, Row.CurrentHealth);
		Check(Channel, MemberSource, Id, TEXT("fellow-stamina"), Member->CurrentStamina, Row.CurrentStamina);
		Check(Channel, MemberSource, Id, TEXT("fellow-mana"), Member->CurrentMana, Row.CurrentMana);
	}
}

void FAcMessageShadowComparison::CompareAllegiance(const AcCore::FAllegianceProfile& Wire,
	const FAcAllegianceSnapshotState& Retail)
{
	constexpr EAcShadowChannel Channel = EAcShadowChannel::Allegiance;
	const AcCore::FInboundMessageType Source = AcCore::FInboundMessageType::FromEvent(AcCore::AllegianceUpdateEventType);
	++ChannelStats[static_cast<uint8>(Channel)].Samples;
	const uint32 Player = Retail.PlayerIid;
	Check(Channel, Source, Player, TEXT("allegiance-present"), !Wire.Nodes.empty(), Retail.bPresent);
	if (Wire.Nodes.empty() || !Retail.bPresent)
	{
		return;
	}
	Check(Channel, Source, Player, TEXT("allegiance-members"), Wire.TotalMembers, Retail.TotalMembers);
	Check(Channel, Source, Player, TEXT("allegiance-followers"), Wire.TotalVassals, Retail.TotalFollowers);
	if (Wire.Version >= 8)
	{
		Check(Channel, Source, Player, TEXT("allegiance-name"), 1, Retail.AllegianceName == UTF8_TO_TCHAR(Wire.Name.c_str()));
	}
	Check(Channel, Source, Player, TEXT("allegiance-monarch"), Wire.Nodes.front().CharacterId, Retail.MonarchIid);
	const auto Self = std::find_if(Wire.Nodes.begin(), Wire.Nodes.end(),
		[Player](const AcCore::FAllegianceNode& Node) { return Node.CharacterId == Player; });
	Check(Channel, Source, Player, TEXT("allegiance-self-present"), Self != Wire.Nodes.end(), 1);
	if (Self == Wire.Nodes.end())
	{
		return;
	}
	Check(Channel, Source, Player, TEXT("allegiance-patron"), Self->ParentId, Retail.PatronIid);
	Check(Channel, Source, Player, TEXT("allegiance-rank"), Self->Rank, Retail.Rank);
	const auto Vassals = std::count_if(Wire.Nodes.begin(), Wire.Nodes.end(),
		[Player](const AcCore::FAllegianceNode& Node) { return Node.ParentId == Player; });
	Check(Channel, Source, Player, TEXT("allegiance-vassal-count"), Vassals, Retail.Vassals.Num());
	for (const FAcAllegianceMemberState& Row : Retail.Vassals)
	{
		const bool bPresent = std::any_of(Wire.Nodes.begin(), Wire.Nodes.end(),
			[Player, &Row](const AcCore::FAllegianceNode& Node)
			{
				return Node.ParentId == Player && Node.CharacterId == Row.ObjectId;
			});
		Check(Channel, Source, Row.ObjectId, TEXT("allegiance-vassal-present"), bPresent, 1);
	}
}
