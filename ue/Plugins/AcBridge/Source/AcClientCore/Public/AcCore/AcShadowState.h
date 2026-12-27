#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcEnchantmentRegistry.h"
#include "AcCore/AcInboundMessages.h"

#include <algorithm>
#include <functional>
#include <list>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace AcCore
{
	struct FShadowObject
	{
		FCreateObject Description;
		FInboundMessageType Source;
		FInboundMessageType PositionSource;
		FInboundMessageType MotionSource;
		uint8_t HouseRestrictionTimestamp = 0;
		// The description can still receive updates while its landblock is unloaded.
		std::optional<double> VisibilityExpiry;
		/** New whenever Description's setup or appearance is written, and never given out twice in this process. */
		uint64_t LookRevision = 0;
	};

	struct FObjectVisibilityChanges
	{
		std::vector<uint32_t> Departed;
		std::vector<uint32_t> Returned;
		std::vector<uint32_t> Expired;
	};

	struct FShadowItem
	{
		uint32_t ParentId = 0;
		uint32_t WieldLocation = 0;
		std::optional<uint32_t> StackSize;
		std::optional<uint32_t> InventoryOrdinal;
		std::optional<bool> IsPackSlot;
		FInboundMessageType Source;
		FInboundMessageType StackSource;
		bool bWielded = false;
	};

	struct FShadowTrade
	{
		uint32_t PartnerId = 0;
		uint32_t InitiatorId = 0;
		uint32_t Generation = 0;
		double Stamp = 0.0;
		bool bAccepted = false;
		bool bPartnerAccepted = false;
		std::map<uint32_t, uint32_t> SelfItems;
		std::map<uint32_t, uint32_t> PartnerItems;
		FInboundMessageType Source;
	};

	struct FShadowFriend
	{
		std::string Name;
		FInboundMessageType Source;
	};

	struct FShadowBook
	{
		uint32_t BookId = 0;
		FBookContents Contents;
		std::set<size_t> RefreshedPageIndices;
		uint64_t Revision = 0;
		uint32_t OpenGeneration = 0;
	};

	struct FShadowHousing
	{
		FInboundMessageType OwnershipSource;
		std::optional<FHouseData> Data;
		std::optional<FHouseProfile> Profile;
		std::optional<FHouseAccessRestrictions> Access;
		std::optional<FAvailableHouses> Available;
		bool bRentTimeUpdated = false;
		bool bRentPaymentUpdated = false;
	};

	struct FShadowFellowship
	{
		FInboundMessageType RosterSource;
		std::optional<FFellowshipFullUpdate> Profile;
		std::map<uint32_t, FInboundMessageType> MemberSources;
		// Full-update members precede any later additions in Profile->Members.
		size_t InitialMemberCount = 0;

		/** Membership as the roster holds it: a full update fills Profile->Members, member updates and departures
		 *  change it. (MemberSources records only member updates since the full one, #5799.) */
		bool HasMember(uint32_t Id) const
		{
			return Profile && std::any_of(Profile->Members.begin(), Profile->Members.end(),
				[Id](const FFellowshipMember& Member) { return Member.CharacterId == Id; });
		}
	};

	// A question the server asked (ConfirmationRequest) and has not yet closed (ConfirmationDone).
	struct FShadowConfirmation
	{
		uint32_t Context = 0;
		std::string Prompt;
	};

	enum class EInboundDisposition : uint8_t { None, Dispatched, Deferred, Obsolete };

	struct FInboundDispatchObservation
	{
		EInboundDisposition Disposition = EInboundDisposition::None;
		// Local diagnostics can count this without publishing the object's ID.
		uint32_t EvictedObjectId = 0;
		uint32_t ExpiredSpellId = 0;
	};

	class FShadowState final
	{
	public:
		using FMessageObserver = std::function<void(const FInboundMessage&)>;

		// The observer sees each dispatch after reduction, including deferred messages.
		// It may read this state, but must not reenter Consume or Reset.
		AC_CORE_API EInboundDecode Consume(const uint8_t* Bytes, size_t Size, FInboundMessage& OutMessage,
			double ReceivedAt = 0.0, const FMessageObserver& Observe = {},
			FInboundDispatchObservation* DispatchObservation = nullptr);
		AC_CORE_API void Reset();
		// The installed DAT's property types (DecodePlayerDescription), set before the player's description arrives.
		// They outlast Reset.
		void SetPropertyTypes(FUiPropertyTypes Types) { PropertyTypes = std::move(Types); }
		// Hide objects from unloaded landblocks, then forget them after retail's reentry grace. In an enclosed
		// player cell (EnclosedVisibleCells: its stab list), an interior object outside that cell and its
		// stab list departs too, as retail releases every other dungeon cell (#8244).
		AC_CORE_API FObjectVisibilityChanges UpdateObjectVisibility(uint32_t PlayerCell, uint32_t OpenContainer, double Now,
			const std::vector<uint16_t>* EnclosedVisibleCells = nullptr);

		uint32_t GetPlayerId() const { return PlayerId; }
		const std::map<uint32_t, FShadowObject>& GetObjects() const { return Objects; }
		const std::map<uint32_t, FShadowItem>& GetItems() const { return Items; }
		AC_CORE_API bool IsItemOwned(uint32_t Id) const;
		const std::optional<FPlayerDescriptionQualities>& GetQualities() const { return Qualities; }
		// The last PlayerDescription did not say what the player holds (FPlayerDescription::bOwnedItemsUnread).
		bool AreOwnedItemsUnread() const { return bOwnedItemsUnread; }
		// The player module as the last PlayerDescription gave it (its options and gameplay options archive).
		const std::optional<FPlayerDescriptionOptions>& GetPlayerOptions() const { return PlayerOptions; }
		// The world's name as the login's WorldInfo gave it; empty until one arrives. It outlasts Reset.
		const std::string& GetWorldName() const { return WorldName; }
		bool IsRadarBlankedByEnvironment() const { return bRadarBlankedByEnvironment; }
		// The open question of a confirmation type (re/wire/confirmation-events.md), the server's own words; none once
		// it is answered or closed.
		AC_CORE_API const FShadowConfirmation* FindConfirmation(uint32_t Type) const;
		const FEnchantmentRegistry& GetEnchantmentRegistry() const { return EnchantmentRegistry; }
		AC_CORE_API const FPlayerDescriptionProperties* FindObjectQualityDeltas(uint32_t Id) const;
		const std::map<uint32_t, FPlayerDescriptionEnchantment>& GetEnchantments() const { return Enchantments; }
		bool IsCooldownOrVitae(uint32_t Id) const { return CooldownAndVitaeIds.count(Id) != 0; }
		const std::optional<FVendorInfo>& GetVendor() const { return Vendor; }
		AC_CORE_API bool CloseVendor(uint32_t VendorId);
		// The charge of a purchase sent and not yet answered, 0 for none. The vendor profile that answers it still
		// counts the currency it spent (retail's trade_num - m_last_sale), so that profile takes the charge (#8972).
		void SetPendingVendorCharge(uint32_t Charge) { PendingVendorCharge = Charge; }
		// Writes one of the player's integer qualities from the client's own side, as retail keeps a value it set
		// (ClientCombatSystem::SetCombatMode) until the server's quality changes it. False before the player's
		// description arrives.
		AC_CORE_API bool SetLocalPlayerInteger(uint32_t Key, int32_t Value);
		// Sets local trade acceptance on send, matching retail ClientTradeSystem::AcceptTrade/DeclineTrade:
		// GDLE notifies only the partner and does not echo AcceptTrade/DeclineTrade back to the sender.
		AC_CORE_API bool SetLocalTradeAccepted(bool bAccepted);
		const FShadowTrade& GetTrade() const { return Trade; }
		const std::optional<std::map<uint32_t, FShadowFriend>>& GetFriends() const { return Friends; }
		const std::optional<FCharacterTitleTable>& GetTitles() const { return Titles; }
		FInboundMessageType GetTitleCountSource() const { return TitleCountSource; }
		FInboundMessageType GetDisplayTitleSource() const { return DisplayTitleSource; }
		AC_CORE_API FInboundMessageType GetTitleSource(uint32_t Id) const;
		const FContractTrackerState& GetContracts() const { return Contracts; }
		bool HasContractObservation() const { return Contracts.HasTable() || !ContractChanges.empty(); }
		FInboundMessageType GetContractSource(uint32_t Id) const
		{
			const auto Found = ContractChanges.find(Id);
			return Found == ContractChanges.end() ? ContractTableSource : Found->second;
		}
		const FShadowHousing& GetHousing() const { return Housing; }
		const FShadowFellowship& GetFellowship() const { return Fellowship; }
		const std::optional<FAllegianceProfile>& GetAllegiance() const { return Allegiance; }
		const std::optional<FShadowBook>& GetBook() const { return Book; }
		AC_CORE_API std::optional<std::string_view> GetBookTitle() const;
		AC_CORE_API FInboundMessageType GetQualitySource(EPrivateQualityType Type, uint32_t Key) const;
		AC_CORE_API FInboundMessageType GetSpellSource(uint32_t Id) const;
		AC_CORE_API FInboundMessageType GetEffectSource(uint32_t Id) const;
		AC_CORE_API FInboundMessageType GetFriendSource(uint32_t Id) const;

	private:
		struct FPhysicsTarget
		{
			uint32_t ObjectId = 0;
			uint16_t Instance = 0;
			uint32_t ChildId = 0;
			// A message without an instance stamp (PlayScript) waits for the object alone (#5818).
			bool bAnyInstance = false;
		};
		enum class EPhysicsReadiness { Ready, WaitingForObject, WaitingForChild, Obsolete };
		struct FDeferredPhysicsEvent
		{
			FPhysicsTarget Target;
			uint32_t QueueObjectId = 0;
			FInboundMessage Message;
		};

		static std::optional<FPhysicsTarget> FindPhysicsTarget(const FInboundMessage& Message);
		static bool IsLaterPhysicsStamp(uint16_t Candidate, uint16_t Previous);
		EPhysicsReadiness GetPhysicsReadiness(const FPhysicsTarget& Target) const;
		void Dispatch(FInboundMessage& Message, double ReceivedAt, const FMessageObserver& Observe,
			FInboundDispatchObservation& Observation);
		void ReplayDeferredPhysics(uint32_t ObjectId, double ReceivedAt, const FMessageObserver& Observe);
		void Apply(FInboundMessage& Message, double ReceivedAt, FInboundDispatchObservation* OutObservation = nullptr);
		void ForgetObject(std::map<uint32_t, FShadowObject>::iterator Object, FInboundMessageType Source);
		void SetPlayer(uint32_t Id);
		void SetPlayerDescription(FPlayerDescription& Description, FInboundMessageType Source, double ReceivedAt);
		void ApplyPosition(uint32_t Id, const FPositionPack& Position, FInboundMessageType Source);
		void ApplyParent(const FParentEvent& Parent, FInboundMessageType Source);
		void ApplyHiddenToChildren(uint32_t ParentId, uint32_t OldState, uint32_t NewState);
		void LeaveParent(FPhysicsDesc& Physics) const;
		void ApplyPickup(const FPickupEvent& Pickup, FInboundMessageType Source);
		void ApplyMovement(uint32_t Id, uint16_t Instance, FMovementUpdate& Update, FInboundMessageType Source);
		void ApplyQuality(const FPrivateQualityUpdate& Update, FInboundMessageType Source);
		void ApplyQualityDelta(const FQualityDelta& Delta, FInboundMessageType Source);
		/** Records a stack's new count and scales the object's burden with it. */
		void SetItemStackSize(uint32_t Id, uint32_t Size, FInboundMessageType Source);
		void SetIntegerQuality(FPlayerDescriptionProperties& Properties, uint32_t Id, uint32_t Key,
			int32_t Value, FInboundMessageType Source);
		bool AcceptQualityStamp(uint32_t Id, uint32_t StampKey, uint8_t Timestamp);
		void ApplyInventory(FInventoryEvent& Event, FInboundMessageType Source);
		void ApplyMagic(const FMagicCombatEvent& Event, FInboundMessageType Source, double ReceivedAt,
			FInboundDispatchObservation* OutObservation);
		void ApplyFriends(const FFriendsUpdate& Update, FInboundMessageType Source);
		void ApplyTitleUpdate(const FAddOrSetCharacterTitle& Update, FInboundMessageType Source);
		void ApplyBook(FBookEvent& Event);
		void ApplyHousing(FHousingEvent& Event, FInboundMessageType Source);
		void ApplySocial(FSocialEvent& Event, FInboundMessageType Source);
		void Place(uint32_t Id, uint32_t Parent, bool bWielded, uint32_t Location, FInboundMessageType Source,
			bool bCompactSiblings = true);
		void PlaceInInventory(uint32_t Id, uint32_t Parent, uint32_t ContainerProperties,
			std::optional<uint32_t> Ordinal, FInboundMessageType Source);

		uint32_t PlayerId = 0;
		std::map<uint32_t, FShadowObject> Objects;
		struct FExpiredObjectInstance
		{
			uint16_t Instance = 0;
			double ForgetAt = 0.0;
		};
		std::map<uint32_t, FExpiredObjectInstance> RecentlyExpiredObjects;
		std::list<FDeferredPhysicsEvent> DeferredPhysics;
		std::map<uint32_t, FShadowItem> Items;
		std::optional<FPlayerDescriptionQualities> Qualities;
		std::optional<FPlayerDescriptionOptions> PlayerOptions;
		std::string WorldName;
		FUiPropertyTypes PropertyTypes;
		bool bOwnedItemsUnread = false;
		bool bRadarBlankedByEnvironment = false;
		std::map<uint32_t, FShadowConfirmation> Confirmations;
		FEnchantmentRegistry EnchantmentRegistry;
		std::map<uint32_t, FPlayerDescriptionEnchantment> Enchantments;
		std::set<uint32_t> CooldownAndVitaeIds;
		std::optional<FVendorInfo> Vendor;
		uint32_t PendingVendorCharge = 0;
		FShadowTrade Trade;
		std::optional<std::map<uint32_t, FShadowFriend>> Friends;
		std::map<uint32_t, FInboundMessageType> RemovedFriends;
		std::optional<FCharacterTitleTable> Titles;
		FInboundMessageType TitleTableSource{};
		FInboundMessageType TitleCountSource{};
		FInboundMessageType DisplayTitleSource{};
		std::map<uint32_t, FInboundMessageType> AddedTitleSources;
		FContractTrackerState Contracts;
		FInboundMessageType ContractTableSource{};
		std::map<uint32_t, FInboundMessageType> ContractChanges;
		std::optional<FShadowBook> Book;
		FShadowHousing Housing;
		FShadowFellowship Fellowship;
		std::optional<FAllegianceProfile> Allegiance;
		std::map<std::pair<EPrivateQualityType, uint32_t>, std::pair<uint8_t, FInboundMessageType>> QualityChanges;
		std::map<uint32_t, FPlayerDescriptionProperties> ObjectQualityDeltas;
		std::map<uint32_t, std::map<uint32_t, uint8_t>> QualityTimestamps;
		std::map<uint32_t, FInboundMessageType> SpellChanges;
		std::map<uint32_t, FInboundMessageType> EffectChanges;
	};
}
