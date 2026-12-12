#include "AcCore/AcShadowState.h"
#include "AcShadowStateConstants.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <utility>

// FShadowState's titles, book, housing, fellowship and friends, and the sources that changed them.
namespace AcCore
{
	void FShadowState::ApplyTitleUpdate(const FAddOrSetCharacterTitle& Update, FInboundMessageType Source)
	{
		if (!Titles)
		{
			return;
		}
		std::vector<uint32_t>& Earned = Titles->TitleIds;
		if (std::find(Earned.begin(), Earned.end(), Update.TitleId) == Earned.end())
		{
			Earned.insert(Earned.begin(), Update.TitleId);
			TitleCountSource = Source;
			AddedTitleSources.emplace(Update.TitleId, Source);
		}
		if (Update.DisplayFlag != 0 && Titles->DisplayTitleId != Update.TitleId)
		{
			Titles->DisplayTitleId = Update.TitleId;
			DisplayTitleSource = Source;
		}
	}

	FInboundMessageType FShadowState::GetTitleSource(uint32_t Id) const
	{
		const auto Found = AddedTitleSources.find(Id);
		return Found == AddedTitleSources.end() ? TitleTableSource : Found->second;
	}

	void FShadowState::ApplyBook(FBookEvent& Event)
	{
		if (Event.BookId == 0)
		{
			return;
		}
		if (FBookContents* Contents = std::get_if<FBookContents>(&Event.Payload))
		{
			const uint64_t Revision = Book ? Book->Revision + 1u : 1u;
			const uint32_t OpenGeneration = Book ? Book->OpenGeneration + 1u : 1u;
			Book = FShadowBook{Event.BookId, std::move(*Contents), {}, Revision, OpenGeneration};
			return;
		}
		if (!Book || Book->BookId != Event.BookId)
		{
			return;
		}
		std::vector<FBookPage>& Pages = Book->Contents.Pages;
		if (Event.Envelope.EventType == static_cast<uint32_t>(EBookEventType::AddPageResponse))
		{
			const FBookPageMutation* Add = std::get_if<FBookPageMutation>(&Event.Payload);
			// Opening an empty writable book requests page zero. The successful
			// response supplies the index, and retail constructs the blank page.
			if (Add && Add->Result && Add->PageIndex == 0 && Pages.empty() &&
				Book->Contents.PageLimit > 0 && PlayerId && Event.Envelope.ObjectId == PlayerId)
			{
				FBookPage Page;
				Page.AuthorId = PlayerId;
				if (Qualities)
				{
					constexpr uint32_t NameQuality = 1;
					const auto& Strings = Qualities->Properties.Strings.Entries;
					if (const auto Name = Strings.find(NameQuality); Name != Strings.end())
					{
						Page.AuthorName = Name->second.Text;
					}
				}
				Pages.push_back(std::move(Page));
				++Book->Revision;
			}
			return;
		}
		FBookPageResponse* Response = std::get_if<FBookPageResponse>(&Event.Payload);
		if (!Response || Response->PageIndex < 0)
		{
			return;
		}
		const size_t Index = static_cast<size_t>(Response->PageIndex);
		Book->RefreshedPageIndices.insert(std::min(Index, Pages.size()));
		++Book->Revision;
		if (Index < Pages.size())
		{
			Pages[Index] = Response->Page;
		}
		else
		{
			// Retail removes the old record if present and appends past the end.
			Pages.push_back(Response->Page);
		}
	}

	std::optional<std::string_view> FShadowState::GetBookTitle() const
	{
		if (!Book)
		{
			return std::nullopt;
		}
		if (Book->Contents.ScribeId)
		{
			return Book->Contents.Inscription;
		}
		const auto Object = Objects.find(Book->BookId);
		if (Object != Objects.end())
		{
			return Object->second.Description.Weenie.Name.Text;
		}
		return std::nullopt;
	}

	void FShadowState::ApplyHousing(FHousingEvent& Event, FInboundMessageType Source)
	{
		if (FHouseData* Data = std::get_if<FHouseData>(&Event.Payload))
		{
			Housing.Data = std::move(*Data);
			Housing.OwnershipSource = Source;
			Housing.bRentTimeUpdated = false;
			Housing.bRentPaymentUpdated = false;
		}
		else if (std::holds_alternative<FHouseStatus>(Event.Payload))
		{
			Housing.Data.reset();
			Housing.Access.reset();
			Housing.OwnershipSource = Source;
		}
		else if (FHouseProfile* Profile = std::get_if<FHouseProfile>(&Event.Payload))
		{
			Housing.Profile = std::move(*Profile);
		}
		else if (FHouseAccessRestrictions* Access = std::get_if<FHouseAccessRestrictions>(&Event.Payload))
		{
			Housing.Access = std::move(*Access);
		}
		else if (const FHouseObjectRestrictions* Update = std::get_if<FHouseObjectRestrictions>(&Event.Payload))
		{
			const auto Found = Objects.find(Update->ObjectId);
			if (Update->ObjectId && Update->ObjectId != PlayerId && Found != Objects.end() &&
				IsCurrentQualityStamp(Update->Timestamp, Found->second.HouseRestrictionTimestamp))
			{
				Found->second.Description.Weenie.Restrictions = Update->Restrictions;
				Found->second.HouseRestrictionTimestamp = Update->Timestamp;
			}
		}
		else if (const FHouseRentTime* Time = std::get_if<FHouseRentTime>(&Event.Payload); Time && Housing.Data)
		{
			Housing.Data->RentTime = Time->RentTime;
			Housing.bRentTimeUpdated = true;
		}
		else if (FHouseRentPayment* Payment = std::get_if<FHouseRentPayment>(&Event.Payload); Payment && Housing.Data)
		{
			Housing.Data->Rent = std::move(Payment->Rent);
			Housing.bRentPaymentUpdated = true;
		}
		else if (FAvailableHouses* Available = std::get_if<FAvailableHouses>(&Event.Payload))
		{
			Housing.Available = std::move(*Available);
		}
	}

	static void RecalculateEvenExperienceSplit(FFellowshipFullUpdate& Profile)
	{
		if (Profile.ShareExperience == 0)
		{
			return;
		}

		const auto [Lowest, Highest] = std::minmax_element(Profile.Members.begin(), Profile.Members.end(),
			[](const FFellowshipMember& Left, const FFellowshipMember& Right) { return Left.Level < Right.Level; });
		if (Lowest == Profile.Members.end() || Lowest->Level >= 50u)
		{
			Profile.EvenExperienceSplit = 1;
			return;
		}

		const auto Leader = std::find_if(Profile.Members.begin(), Profile.Members.end(),
			[&Profile](const FFellowshipMember& Member) { return Member.CharacterId == Profile.LeaderId; });
		const uint32_t LeaderLevel = Leader == Profile.Members.end() ? std::numeric_limits<uint32_t>::max() : Leader->Level;
		const uint32_t HighestEvenLevel = LeaderLevel + 5u; // Retail uses 32-bit addition.
		Profile.EvenExperienceSplit = Highest->Level <= HighestEvenLevel && LeaderLevel <= Lowest->Level + 5u ? 1 : 0;
	}

	void FShadowState::ApplySocial(FSocialEvent& Event, FInboundMessageType Source)
	{
		if (FAllegianceUpdate* AllegianceUpdate = std::get_if<FAllegianceUpdate>(&Event.Payload))
		{
			Allegiance = std::move(AllegianceUpdate->Profile);
		}
		else if (FFellowshipFullUpdate* Full = std::get_if<FFellowshipFullUpdate>(&Event.Payload))
		{
			const size_t MemberCount = Full->Members.size();
			Fellowship = {Source, std::move(*Full), {}, MemberCount};
		}
		else if (Source.Event == FellowshipDisbandEventType)
		{
			Fellowship = {Source, std::nullopt, {}};
		}
		else if (Fellowship.Profile)
		{
			FFellowshipFullUpdate& Profile = *Fellowship.Profile;
			std::vector<FFellowshipMember>& Members = Profile.Members;
			if (FFellowshipMemberUpdate* Update = std::get_if<FFellowshipMemberUpdate>(&Event.Payload))
			{
				const uint32_t Id = Update->Member.CharacterId;
				const auto Member = std::find_if(Members.begin(), Members.end(),
					[Id](const FFellowshipMember& Row) { return Row.CharacterId == Id; });
				if (Member == Members.end())
				{
					Members.push_back(std::move(Update->Member));
					Fellowship.RosterSource = Source;
				}
				else
				{
					*Member = std::move(Update->Member);
				}
				Fellowship.MemberSources.insert_or_assign(Id, Source);
				RecalculateEvenExperienceSplit(Profile);
			}
			else if (Source.Event == FellowshipQuitEventType || Source.Event == FellowshipDismissEventType)
			{
				const uint32_t Id = std::get<FFellowshipCharacterNotice>(Event.Payload).CharacterId;
				if (Id == Event.Envelope.ObjectId)
				{
					Fellowship = {Source, std::nullopt, {}};
				}
				else
				{
					const auto MatchesId = [Id](const FFellowshipMember& Row) { return Row.CharacterId == Id; };
					const auto InitialEnd = Members.begin() + Fellowship.InitialMemberCount;
					Fellowship.InitialMemberCount -= std::count_if(Members.begin(), InitialEnd, MatchesId);
					const auto Removed = std::remove_if(Members.begin(), Members.end(), MatchesId);
					if (Removed != Members.end())
					{
						Members.erase(Removed, Members.end());
						RecalculateEvenExperienceSplit(Profile);
					}
					Fellowship.MemberSources.erase(Id);
					Fellowship.RosterSource = Source;
				}
			}
		}
	}

	void FShadowState::ApplyFriends(const FFriendsUpdate& Update, FInboundMessageType Source)
	{
		if (Update.UpdateType == 0)
		{
			Friends.emplace();
			RemovedFriends.clear();
			for (const FFriendData& Friend : Update.Friends)
			{
				Friends->insert_or_assign(Friend.CharacterId, FShadowFriend{Friend.Name, Source});
			}
			return;
		}
		if (!Friends || Update.Friends.empty())
		{
			return;
		}
		const FFriendData& Friend = Update.Friends.front();
		const uint32_t Id = Friend.CharacterId;
		switch (Update.UpdateType)
		{
		case 1:
			Friends->insert_or_assign(Id, FShadowFriend{Friend.Name, Source});
			RemovedFriends.erase(Id);
			break;
		case 2:
		case 3:
			if (const auto Found = Friends->find(Id);
				Found != Friends->end() && std::strcmp(Found->second.Name.c_str(), Friend.Name.c_str()) == 0)
			{
				Friends->erase(Found);
				RemovedFriends.insert_or_assign(Id, Source);
			}
			break;
		default:
			break;
		}
	}

	FInboundMessageType FShadowState::GetFriendSource(uint32_t Id) const
	{
		const auto Found = RemovedFriends.find(Id);
		return Found == RemovedFriends.end() ? FInboundMessageType::FromEvent(FriendsUpdateEventType) : Found->second;
	}

	FInboundMessageType FShadowState::GetQualitySource(EPrivateQualityType Type, uint32_t Key) const
	{
		const auto Found = QualityChanges.find({Type, Key});
		return Found == QualityChanges.end() ? FInboundMessageType::FromEvent(PlayerDescriptionEventType)
			: Found->second.second;
	}

	const FPlayerDescriptionProperties* FShadowState::FindObjectQualityDeltas(uint32_t Id) const
	{
		const auto Found = ObjectQualityDeltas.find(Id);
		return Found == ObjectQualityDeltas.end() ? nullptr : &Found->second;
	}

	FInboundMessageType FShadowState::GetSpellSource(uint32_t Id) const
	{
		const auto Found = SpellChanges.find(Id);
		return Found == SpellChanges.end() ? FInboundMessageType::FromEvent(PlayerDescriptionEventType) : Found->second;
	}

	FInboundMessageType FShadowState::GetEffectSource(uint32_t Id) const
	{
		const auto Found = EffectChanges.find(Id);
		return Found == EffectChanges.end() ? FInboundMessageType::FromEvent(PlayerDescriptionEventType) : Found->second;
	}
}
