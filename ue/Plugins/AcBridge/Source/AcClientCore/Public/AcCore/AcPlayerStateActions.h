#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcGameEnvelopes.h"
#include "AcCore/AcMagicCombatEvents.h"
#include "AcCore/AcPlayerDescription.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

namespace AcCore
{
	inline constexpr uint32_t PersistentAtDayOptionId = 5;
	inline constexpr uint32_t RunAsDefaultMovementOptionId = 10;
	inline constexpr uint32_t AdvancedCombatInterfaceOptionId = 12;
	inline constexpr uint32_t AcceptCorpseLootPermissionsOptionId = 16;
	inline constexpr uint32_t DragItemOnPlayerOpensTradeOptionId = 23;
	inline constexpr uint32_t UseCombatChargeOptionId = 25;
	inline constexpr uint32_t MainPackPreferredOptionId = 41;
	inline constexpr uint32_t ConfirmVolatileRareUseOptionId = 45;

	struct FPlayerOptionChange
	{
		uint32_t OptionId = 0;
		int32_t WireEnabled = 0;
	};

	struct FRemoveItemShortcut
	{
		int32_t Slot = 0;
	};

	struct FAddSpellFavorite
	{
		uint32_t SpellId = 0;
		uint32_t Position = 0;
		int32_t Bar = 0;
	};

	struct FRemoveSpellFavorite
	{
		uint32_t SpellId = 0;
		int32_t Bar = 0;
	};

	struct FSetDesiredComponent
	{
		uint32_t ComponentId = 0;
		int32_t Level = 0;
	};

	struct FSpellbookFilterChange
	{
		uint32_t Filters = 0;
	};

	using FPlayerStateAction = std::variant<std::monostate, FPlayerOptionChange, FPlayerDescriptionShortcut,
		FRemoveItemShortcut, FPlayerDescriptionOptions, FSpellbookChange, FAddSpellFavorite,
		FRemoveSpellFavorite, FSetDesiredComponent, FSpellbookFilterChange>;

	// Decode structurally valid wire data and ignore trailing bytes. Rules are applied at the
	// point of UI intent, separately from encoding and decoding.
	AC_CORE_API bool DecodePlayerStateAction(const uint8_t* Message, size_t Size, FGameActionEnvelope& OutEnvelope,
		FPlayerStateAction& OutAction);
	AC_CORE_API std::vector<uint8_t> EncodePlayerStateAction(uint32_t Sequence, const FPlayerStateAction& Action);

	AC_CORE_API bool DecodeGameplayOptionsArchive(const uint8_t* Data, size_t Size,
		FPlayerDescriptionGameplayOptions& OutOptions, size_t& OutConsumed);
	// The standalone encoder preserves wire ordering and widths from a successful decode.
	AC_CORE_API std::vector<uint8_t> EncodeGameplayOptionsArchive(const FPlayerDescriptionGameplayOptions& Options);

	AC_CORE_API uint64_t GetPlayerOptionBits(const FPlayerDescriptionOptions& Options);
	inline constexpr uint64_t DefaultPlayerOptionBits = 0x4380a30e545ull;
	AC_CORE_API uint64_t ApplyObservedPlayerOption(uint64_t Bits, const FPlayerOptionChange& Change);
	// Retail keeps non-immediate changes in its player module until it saves.
	AC_CORE_API uint64_t OverlayLocalPlayerOptionBits(uint64_t WireBits, uint64_t LocalBits);

	constexpr int32_t ItemShortcutSlotCount = 18;
	constexpr int32_t SpellFavoriteBarCount = 8;

	struct FShortcutItem
	{
		uint32_t ObjectId = 0;
		bool bResolved = false;
		bool bOwned = false;
		bool bOwnedForEligibility = false;
		uint32_t PublicFlags = 0;
		uint32_t ItemType = 0;
		uint32_t ContainerId = 0;
		uint32_t ActiveVendorId = 0;
		// Only set after a pickup-enabled drop's backpack request was accepted locally.
		bool bPickupRequested = false;
	};

	enum class EShortcutRefusal
	{
		None,
		MissingObject,
		IneligibleObject,
		NotCarrying,
		AlreadyShortcut,
		NoFreeSlot,
	};

	enum class EShortcutDropSource
	{
		Inventory,
		ToolbarAlias,
		OtherAlias,
	};

	struct FShortcutChange
	{
		EShortcutRefusal Refusal = EShortcutRefusal::None;
		std::vector<FPlayerStateAction> Actions;
	};

	// The session initializes this from PlayerDescription and sends the returned actions in order.
	// A failed send does not roll back the local UI edits.
	class FPlayerStateActions final
	{
	public:
		explicit AC_CORE_API FPlayerStateActions(FPlayerDescriptionOptions InitialOptions);

		const FPlayerDescriptionOptions& GetOptions() const { return Options; }

		AC_CORE_API std::vector<FPlayerStateAction> SetPlayerOption(uint32_t OptionId, bool bEnabled, double Now);
		// Character changes are live, but a player-module save keeps the previous bits until Apply.
		AC_CORE_API std::vector<FPlayerStateAction> PreviewPlayerOption(uint32_t OptionId, bool bEnabled, double Now);
		AC_CORE_API void CommitPlayerOptionPreview(double Now);
		AC_CORE_API std::vector<FPlayerStateAction> ResetPlayerOptionPreview(double Now);
		// #5954: the Chat options page's filters and opacities (CopyUiChatOptions) are live the same way. The first
		// preview keeps the page's values as they were; a save sends those until Commit, and Reset restores them. True
		// when the options changed.
		AC_CORE_API bool PreviewChatOptions(FPlayerDescriptionGameplayOptions GameplayOptions, double Now);
		AC_CORE_API void CommitChatOptionPreview(double Now);
		AC_CORE_API bool ResetChatOptionPreview();
		// A server notice reconciles an option without sending it back or scheduling a save.
		AC_CORE_API bool ObservePlayerOption(uint32_t OptionId, bool bEnabled);
		AC_CORE_API bool SetGameplayOptions(FPlayerDescriptionGameplayOptions GameplayOptions, double Now);
		AC_CORE_API std::optional<FPlayerStateAction> FlushOptions(bool bForce = false);
		AC_CORE_API std::optional<FPlayerStateAction> TickOptions(double Now);

		AC_CORE_API EShortcutRefusal CheckItemShortcutPickup(const FShortcutItem& Item) const;
		AC_CORE_API FShortcutChange CreateItemShortcut(const FShortcutItem& Item, int32_t Slot = -1);
		AC_CORE_API std::optional<FPlayerStateAction> RemoveItemShortcut(int32_t Slot);
		// A toolbar drag removes its source through RemoveItemShortcut before drop.
		AC_CORE_API FShortcutChange DropItemShortcut(const FShortcutItem& Item, int32_t Slot, EShortcutDropSource Source,
			int32_t DragSourceSlot = -1);

		AC_CORE_API std::vector<FPlayerStateAction> AddSpellFavorite(int32_t Bar, uint32_t SpellId, int32_t Position = -1,
			bool bForce = false);
		AC_CORE_API std::optional<FPlayerStateAction> RemoveSpellFavorite(int32_t Bar, uint32_t SpellId);
		// Mattekar's own (retail only inserts): SpellId takes ReplacedId's place and every other favorite keeps its own.
		// One already on the bar trades places with it, as a bar holds a spell once; else ReplacedId leaves the bar, only
		// after SpellId is on it, so an edit cut short loses neither. Nothing when ReplacedId is not on the bar.
		AC_CORE_API std::vector<FPlayerStateAction> ReplaceSpellFavorite(int32_t Bar, uint32_t SpellId, uint32_t ReplacedId);
		AC_CORE_API std::optional<FPlayerStateAction> SetSpellbookFilter(uint32_t FilterBit, bool bEnabled);
		AC_CORE_API std::optional<FPlayerStateAction> SetDesiredComponent(uint32_t ComponentId, int32_t Level);
		AC_CORE_API std::optional<FPlayerStateAction> RefreshDesiredComponent(uint32_t ComponentId);
		AC_CORE_API FPlayerStateAction ClearDesiredComponents();

	private:
		void MarkOptionsDirty(double Now);
		void ChangePlayerOption(uint32_t OptionId, bool bEnabled, double Now, std::vector<FPlayerStateAction>& Out);
		void AddItemShortcut(uint32_t ObjectId, int32_t Slot, std::vector<FPlayerStateAction>& Out);
		EShortcutRefusal ResolveShortcutSlot(const FShortcutItem& Item, int32_t& OutSlot, bool bAllowPickup) const;
		uint32_t FindShortcutObject(int32_t Slot) const;

		FPlayerDescriptionOptions Options;
		std::optional<double> FirstDirtyTime;
		uint64_t PreviewOptionMask = 0;
		uint64_t PreviousPreviewOptionBits = 0;
		std::optional<FPlayerDescriptionGameplayOptions> PreviousChatOptions;
	};

	// Confirmation uses the ID stored when the dialog opened. Inbound spellbook events own removal.
	AC_CORE_API std::optional<FPlayerStateAction> ConfirmSpellbookRemoval(uint32_t PendingSpellId, bool bAccepted);
}
