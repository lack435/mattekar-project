#include "AcCore/AcPlayerStateActions.h"

#include "AcCore/AcUiLayoutState.h"

#include <algorithm>
#include <array>
#include <utility>

namespace AcCore
{
	FPlayerStateActions::FPlayerStateActions(FPlayerDescriptionOptions InitialOptions)
		: Options(std::move(InitialOptions))
	{
		// Normalize the wire list to the shortcut manager's occupied slots.
		std::array<std::optional<FPlayerDescriptionShortcut>, ItemShortcutSlotCount> Slots{};
		for (const FPlayerDescriptionShortcut& Shortcut : Options.WireShortcuts)
		{
			if (Shortcut.Slot >= 0 && Shortcut.Slot < ItemShortcutSlotCount)
			{
				Slots[Shortcut.Slot] = Shortcut;
			}
		}
		Options.WireShortcuts.clear();
		for (const auto& Slot : Slots)
		{
			if (Slot)
			{
				Options.WireShortcuts.push_back(*Slot);
			}
		}
	}

	static constexpr std::array<uint8_t, 53> PlayerOptionBits = {
		1, 2, 3, 17, 16, 32, 6, 7, 8, 9, 10, 11, 12, 13, 15, 18,
		19, 20, 29, 21, 22, 23, 25, 26, 27, 28, 31, 30, 33, 37, 34, 35,
		36, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52,
		53, 54, 55, 56, 57,
	};

	uint64_t GetPlayerOptionBits(const FPlayerDescriptionOptions& Options)
	{
		const uint64_t Words = (uint64_t{Options.SecondaryOptions} << 32u) | Options.PrimaryOptions;
		uint64_t Result = 0;
		for (size_t Option = 0; Option < PlayerOptionBits.size(); ++Option)
		{
			Result |= ((Words >> PlayerOptionBits[Option]) & 1u) << Option;
		}
		return Result;
	}

	uint64_t ApplyObservedPlayerOption(uint64_t Bits, const FPlayerOptionChange& Change)
	{
		if (Change.OptionId >= PlayerOptionBits.size() || (Change.WireEnabled != 0 && Change.WireEnabled != 1))
		{
			return Bits;
		}
		const uint64_t Mask = uint64_t{1} << Change.OptionId;
		return Change.WireEnabled ? Bits | Mask : Bits & ~Mask;
	}

	static constexpr bool IsImmediatePlayerOption(uint32_t OptionId)
	{
		switch (OptionId)
		{
		case 0: case 1: case 2: case 15: case AcceptCorpseLootPermissionsOptionId: case 17: case 18:
		case 25: case 27: case 35: case 36: case 37: case 38: case 39:
		case 42: case 43: case 46: case 47: case 49: case 50: case 51: case 52:
			return true;
		default:
			return false;
		}
	}

	uint64_t OverlayLocalPlayerOptionBits(uint64_t WireBits, uint64_t LocalBits)
	{
		static constexpr uint64_t ImmediateBits = []
		{
			uint64_t Bits = 0;
			for (uint32_t Id = 0; Id < PlayerOptionBits.size(); ++Id)
			{
				Bits |= uint64_t{IsImmediatePlayerOption(Id)} << Id;
			}
			return Bits;
		}();
		return (WireBits & ImmediateBits) | (LocalBits & ~ImmediateBits);
	}

	static bool SetPackedPlayerOption(FPlayerDescriptionOptions& Options, uint32_t OptionId, bool bEnabled)
	{
		if (OptionId >= PlayerOptionBits.size())
		{
			return false;
		}
		const uint8_t Bit = PlayerOptionBits[OptionId];
		uint32_t& Word = Bit < 32 ? Options.PrimaryOptions : Options.SecondaryOptions;
		const uint32_t Mask = uint32_t{1} << (Bit % 32u);
		const uint32_t Previous = Word;
		Word = bEnabled ? Word | Mask : Word & ~Mask;
		return Word != Previous;
	}

	bool FPlayerStateActions::ObservePlayerOption(uint32_t OptionId, bool bEnabled)
	{
		return SetPackedPlayerOption(Options, OptionId, bEnabled);
	}

	void FPlayerStateActions::ChangePlayerOption(uint32_t OptionId, bool bEnabled, double Now,
		std::vector<FPlayerStateAction>& Out)
	{
		if (OptionId >= PlayerOptionBits.size())
		{
			return;
		}
		const uint8_t Bit = PlayerOptionBits[OptionId];
		uint32_t& Word = Bit < 32 ? Options.PrimaryOptions : Options.SecondaryOptions;
		const uint32_t Mask = uint32_t{1} << (Bit % 32u);
		if (((Word & Mask) != 0) == bEnabled)
		{
			return;
		}
		Word = bEnabled ? Word | Mask : Word & ~Mask;

		// Enabling either fellowship policy clears its peer before sending its own value.
		if (bEnabled && OptionId == 2u)
		{
			ChangePlayerOption(18u, false, Now, Out);
		}
		else if (bEnabled && OptionId == 18u)
		{
			ChangePlayerOption(2u, false, Now, Out);
		}
		if (IsImmediatePlayerOption(OptionId))
		{
			Out.emplace_back(FPlayerOptionChange{OptionId, (Word & Mask) ? 1 : 0});
		}
		else
		{
			MarkOptionsDirty(Now);
		}
	}

	std::vector<FPlayerStateAction> FPlayerStateActions::SetPlayerOption(uint32_t OptionId, bool bEnabled, double Now)
	{
		std::vector<FPlayerStateAction> Actions;
		const uint64_t Before = PreviewOptionMask ? GetPlayerOptionBits(Options) : 0;
		ChangePlayerOption(OptionId, bEnabled, Now, Actions);
		if (PreviewOptionMask && OptionId < PlayerOptionBits.size())
		{
			// An ordinary edit owns its option and every coupled bit the setter changed.
			const uint64_t After = GetPlayerOptionBits(Options);
			const uint64_t Owned = PreviewOptionMask & ((uint64_t{1} << OptionId) | (Before ^ After));
			if (Owned & (After ^ PreviousPreviewOptionBits))
			{
				MarkOptionsDirty(Now);
			}
			PreviewOptionMask &= ~Owned;
		}
		return Actions;
	}

	std::vector<FPlayerStateAction> FPlayerStateActions::PreviewPlayerOption(uint32_t OptionId, bool bEnabled, double Now)
	{
		const uint64_t Before = GetPlayerOptionBits(Options);
		std::vector<FPlayerStateAction> Actions;
		ChangePlayerOption(OptionId, bEnabled, Now, Actions);
		const uint64_t Changed = Before ^ GetPlayerOptionBits(Options);
		const uint64_t FirstChanges = Changed & ~PreviewOptionMask;
		PreviousPreviewOptionBits = (PreviousPreviewOptionBits & ~FirstChanges) | (Before & FirstChanges);
		PreviewOptionMask |= Changed;
		return Actions;
	}

	void FPlayerStateActions::CommitPlayerOptionPreview(double Now)
	{
		if (PreviewOptionMask & (GetPlayerOptionBits(Options) ^ PreviousPreviewOptionBits))
		{
			MarkOptionsDirty(Now);
		}
		PreviewOptionMask = 0;
	}

	std::vector<FPlayerStateAction> FPlayerStateActions::ResetPlayerOptionPreview(double Now)
	{
		std::vector<FPlayerStateAction> Actions;
		if (!PreviewOptionMask)
		{
			return Actions;
		}
		// Restore both halves of coupled options to the observed pre-preview values.
		const uint64_t Changed = PreviewOptionMask & (GetPlayerOptionBits(Options) ^ PreviousPreviewOptionBits);
		for (uint32_t Id = 0; Id < PlayerOptionBits.size(); ++Id)
		{
			const uint64_t Mask = uint64_t{1} << Id;
			if (!(Changed & Mask))
			{
				continue;
			}
			const bool bEnabled = (PreviousPreviewOptionBits & Mask) != 0;
			SetPackedPlayerOption(Options, Id, bEnabled);
			if (IsImmediatePlayerOption(Id))
			{
				Actions.emplace_back(FPlayerOptionChange{Id, bEnabled ? 1 : 0});
			}
			else
			{
				MarkOptionsDirty(Now);
			}
		}
		PreviewOptionMask = 0;
		return Actions;
	}

	bool FPlayerStateActions::PreviewChatOptions(FPlayerDescriptionGameplayOptions GameplayOptions, double Now)
	{
		const bool bFirst = !PreviousChatOptions;
		if (bFirst)
		{
			PreviousChatOptions = Options.GameplayOptions.value_or(FPlayerDescriptionGameplayOptions{});
		}
		if (SetGameplayOptions(std::move(GameplayOptions), Now))
		{
			return true;
		}
		if (bFirst)
		{
			PreviousChatOptions.reset();
		}
		return false;
	}

	void FPlayerStateActions::CommitChatOptionPreview(double Now)
	{
		if (!PreviousChatOptions)
		{
			return;
		}
		FPlayerDescriptionGameplayOptions Current = Options.GameplayOptions.value_or(FPlayerDescriptionGameplayOptions{});
		if (CopyUiChatOptions(Current, *PreviousChatOptions))
		{
			MarkOptionsDirty(Now);
		}
		PreviousChatOptions.reset();
	}

	bool FPlayerStateActions::ResetChatOptionPreview()
	{
		if (!PreviousChatOptions)
		{
			return false;
		}
		// Every save since the first preview already sent these values, so restoring them leaves nothing to save.
		FPlayerDescriptionGameplayOptions Restored = Options.GameplayOptions.value_or(FPlayerDescriptionGameplayOptions{});
		const bool bChanged = CopyUiChatOptions(Restored, *PreviousChatOptions);
		if (bChanged)
		{
			Options.GameplayOptions = std::move(Restored);
		}
		PreviousChatOptions.reset();
		return bChanged;
	}

	void FPlayerStateActions::MarkOptionsDirty(double Now)
	{
		if (!FirstDirtyTime)
		{
			FirstDirtyTime = Now;
		}
	}

	bool FPlayerStateActions::SetGameplayOptions(FPlayerDescriptionGameplayOptions GameplayOptions, double Now)
	{
		if (EncodeGameplayOptionsArchive(GameplayOptions).empty())
		{
			return false;
		}
		Options.GameplayOptions = std::move(GameplayOptions);
		MarkOptionsDirty(Now);
		return true;
	}

	std::optional<FPlayerStateAction> FPlayerStateActions::FlushOptions(bool bForce)
	{
		if (!FirstDirtyTime && !bForce)
		{
			return std::nullopt;
		}
		FirstDirtyTime.reset();
		FPlayerDescriptionOptions Saved = Options;
		for (uint32_t Id = 0; PreviewOptionMask && Id < PlayerOptionBits.size(); ++Id)
		{
			const uint64_t Mask = uint64_t{1} << Id;
			if (PreviewOptionMask & Mask)
			{
				SetPackedPlayerOption(Saved, Id, (PreviousPreviewOptionBits & Mask) != 0);
			}
		}
		if (PreviousChatOptions && Saved.GameplayOptions)
		{
			CopyUiChatOptions(*Saved.GameplayOptions, *PreviousChatOptions);
		}
		return FPlayerStateAction{std::move(Saved)};
	}

	std::optional<FPlayerStateAction> FPlayerStateActions::TickOptions(double Now)
	{
		constexpr double SaveDelaySeconds = 480.0;
		if (FirstDirtyTime && Now >= *FirstDirtyTime + SaveDelaySeconds)
		{
			return FlushOptions();
		}
		return std::nullopt;
	}

	static bool IsShortcutSlot(int32_t Slot)
	{
		return Slot >= 0 && Slot < ItemShortcutSlotCount;
	}

	template <typename ShortcutListType>
	static auto FindShortcutSlot(ShortcutListType& Shortcuts, int32_t Slot)
	{
		return std::lower_bound(Shortcuts.begin(), Shortcuts.end(), Slot,
			[](const FPlayerDescriptionShortcut& Shortcut, int32_t Index) { return Shortcut.Slot < Index; });
	}

	uint32_t FPlayerStateActions::FindShortcutObject(int32_t Slot) const
	{
		const auto Found = FindShortcutSlot(Options.WireShortcuts, Slot);
		return Found != Options.WireShortcuts.end() && Found->Slot == Slot ? Found->ObjectId : 0u;
	}

	std::optional<FPlayerStateAction> FPlayerStateActions::RemoveItemShortcut(int32_t Slot)
	{
		const uint32_t ObjectId = FindShortcutObject(Slot);
		if (!ObjectId)
		{
			return std::nullopt;
		}
		const auto Found = std::find_if(Options.WireShortcuts.begin(), Options.WireShortcuts.end(),
			[ObjectId](const FPlayerDescriptionShortcut& Shortcut) { return Shortcut.ObjectId == ObjectId; });
		const int32_t RemovedSlot = Found->Slot;
		Options.WireShortcuts.erase(Found);
		return FRemoveItemShortcut{RemovedSlot};
	}

	void FPlayerStateActions::AddItemShortcut(uint32_t ObjectId, int32_t Slot, std::vector<FPlayerStateAction>& Out)
	{
		const auto Found = FindShortcutSlot(Options.WireShortcuts, Slot);
		const FPlayerDescriptionShortcut Shortcut{Slot, ObjectId, 0u};
		if (Found != Options.WireShortcuts.end() && Found->Slot == Slot)
		{
			*Found = Shortcut;
		}
		else
		{
			Options.WireShortcuts.insert(Found, Shortcut);
		}
		Options.WireMask |= 0x001u;
		Out.emplace_back(Shortcut);
	}

	EShortcutRefusal FPlayerStateActions::CheckItemShortcutPickup(const FShortcutItem& Item) const
	{
		int32_t Slot = -1;
		return ResolveShortcutSlot(Item, Slot, true);
	}

	EShortcutRefusal FPlayerStateActions::ResolveShortcutSlot(const FShortcutItem& Item, int32_t& OutSlot,
		bool bAllowPickup) const
	{
		if (!Item.ObjectId || !Item.bResolved)
		{
			return EShortcutRefusal::MissingObject;
		}
		if ((((Item.PublicFlags & 0x4u) || (Item.ItemType & 0x10u)) && !Item.bOwnedForEligibility)
			|| (Item.ContainerId && Item.ContainerId == Item.ActiveVendorId))
		{
			return EShortcutRefusal::IneligibleObject;
		}
		if (!Item.bOwned && !Item.bPickupRequested && !bAllowPickup)
		{
			return EShortcutRefusal::NotCarrying;
		}
		if (IsShortcutSlot(OutSlot))
		{
			return EShortcutRefusal::None;
		}
		if (OutSlot == -1 && std::any_of(Options.WireShortcuts.begin(), Options.WireShortcuts.end(),
			[&Item](const FPlayerDescriptionShortcut& Shortcut) { return Shortcut.ObjectId == Item.ObjectId; }))
		{
			return EShortcutRefusal::AlreadyShortcut;
		}

		const bool bReplaceExisting = OutSlot != -1;
		OutSlot = 0;
		for (const FPlayerDescriptionShortcut& Shortcut : Options.WireShortcuts)
		{
			if (Shortcut.Slot != OutSlot || (!Shortcut.ObjectId && !Shortcut.SpellId) ||
				(bReplaceExisting && Shortcut.ObjectId == Item.ObjectId))
			{
				break;
			}
			++OutSlot;
		}
		return IsShortcutSlot(OutSlot) ? EShortcutRefusal::None : EShortcutRefusal::NoFreeSlot;
	}

	FShortcutChange FPlayerStateActions::CreateItemShortcut(const FShortcutItem& Item, int32_t Slot)
	{
		FShortcutChange Change{ResolveShortcutSlot(Item, Slot, false), {}};
		if (Change.Refusal != EShortcutRefusal::None)
		{
			return Change;
		}
		const auto Existing = std::find_if(Options.WireShortcuts.begin(), Options.WireShortcuts.end(),
			[&Item](const FPlayerDescriptionShortcut& Shortcut) { return Shortcut.ObjectId == Item.ObjectId; });
		if (Existing != Options.WireShortcuts.end())
		{
			Change.Actions.emplace_back(*RemoveItemShortcut(Existing->Slot));
		}
		AddItemShortcut(Item.ObjectId, Slot, Change.Actions);
		return Change;
	}

	FShortcutChange FPlayerStateActions::DropItemShortcut(const FShortcutItem& Item, int32_t Slot,
		EShortcutDropSource Source, int32_t DragSourceSlot)
	{
		FShortcutChange Change;
		if (!IsShortcutSlot(Slot) || !Item.ObjectId || Source == EShortcutDropSource::OtherAlias)
		{
			return Change;
		}

		const uint32_t Displaced = FindShortcutObject(Slot);
		if (auto Removal = RemoveItemShortcut(Slot))
		{
			Change.Actions.emplace_back(std::move(*Removal));
		}
		if (Source == EShortcutDropSource::ToolbarAlias)
		{
			AddItemShortcut(Item.ObjectId, Slot, Change.Actions);
			if (Displaced && Displaced != Item.ObjectId && IsShortcutSlot(DragSourceSlot) && !FindShortcutObject(DragSourceSlot))
			{
				AddItemShortcut(Displaced, DragSourceSlot, Change.Actions);
			}
			return Change;
		}

		FShortcutChange Created = CreateItemShortcut(Item, Slot);
		Change.Refusal = Created.Refusal;
		for (FPlayerStateAction& Action : Created.Actions)
		{
			Change.Actions.emplace_back(std::move(Action));
		}
		if (Displaced && Displaced != Item.ObjectId)
		{
			for (int32_t Offset = 1; Offset <= ItemShortcutSlotCount; ++Offset)
			{
				const int32_t Candidate = (Slot + Offset) % ItemShortcutSlotCount;
				if (!FindShortcutObject(Candidate))
				{
					AddItemShortcut(Displaced, Candidate, Change.Actions);
					break;
				}
			}
		}
		return Change;
	}

	static bool IsFavoriteBar(int32_t Bar)
	{
		return Bar >= 0 && Bar < SpellFavoriteBarCount;
	}

	std::vector<FPlayerStateAction> FPlayerStateActions::AddSpellFavorite(int32_t Bar, uint32_t SpellId,
		int32_t Position, bool bForce)
	{
		std::vector<FPlayerStateAction> Actions;
		if (!IsFavoriteBar(Bar) || !SpellId)
		{
			return Actions;
		}
		std::vector<uint32_t>& Favorites = Options.SpellFavorites[Bar];
		const auto Found = std::find(Favorites.begin(), Favorites.end(), SpellId);
		if (Found != Favorites.end())
		{
			if (!bForce)
			{
				return Actions;
			}
			if (Found - Favorites.begin() < Position)
			{
				--Position;
			}
			Favorites.erase(Found);
			Actions.emplace_back(FRemoveSpellFavorite{SpellId, Bar});
		}
		const uint32_t WirePosition = Position == -1
			? static_cast<uint32_t>(Favorites.size() + 1u) : static_cast<uint32_t>(Position);
		const size_t InsertPosition = std::min(Favorites.size(), static_cast<size_t>(WirePosition));
		Favorites.insert(Favorites.begin() + InsertPosition, SpellId);
		Actions.emplace_back(FAddSpellFavorite{SpellId, WirePosition, Bar});
		return Actions;
	}

	std::optional<FPlayerStateAction> FPlayerStateActions::RemoveSpellFavorite(int32_t Bar, uint32_t SpellId)
	{
		if (!IsFavoriteBar(Bar) || !SpellId)
		{
			return std::nullopt;
		}
		std::vector<uint32_t>& Favorites = Options.SpellFavorites[Bar];
		const auto Found = std::find(Favorites.begin(), Favorites.end(), SpellId);
		if (Found == Favorites.end())
		{
			return std::nullopt;
		}
		Favorites.erase(Found);
		return FRemoveSpellFavorite{SpellId, Bar};
	}

	std::vector<FPlayerStateAction> FPlayerStateActions::ReplaceSpellFavorite(int32_t Bar, uint32_t SpellId,
		uint32_t ReplacedId)
	{
		if (!IsFavoriteBar(Bar) || !SpellId || !ReplacedId || SpellId == ReplacedId)
		{
			return {};
		}
		const std::vector<uint32_t>& Favorites = Options.SpellFavorites[Bar];
		const auto FindPlace = [&Favorites](uint32_t Id)
		{
			const auto Found = std::find(Favorites.begin(), Favorites.end(), Id);
			return Found == Favorites.end() ? -1 : static_cast<int32_t>(Found - Favorites.begin());
		};
		// Move Id to the place Place, naming it as AddSpellFavorite wants it: before the spell there now is lifted.
		const auto Move = [this, Bar, &FindPlace](uint32_t Id, int32_t Place, std::vector<FPlayerStateAction>& Out)
		{
			const int32_t Now = FindPlace(Id);
			if (Now != Place)
			{
				const std::vector<FPlayerStateAction> Moved =
					AddSpellFavorite(Bar, Id, Now >= 0 && Now < Place ? Place + 1 : Place, true);
				Out.insert(Out.end(), Moved.begin(), Moved.end());
			}
		};
		const int32_t Place = FindPlace(ReplacedId);
		const int32_t From = FindPlace(SpellId);
		std::vector<FPlayerStateAction> Actions;
		if (Place < 0)
		{
			return Actions;
		}
		Move(SpellId, Place, Actions);
		if (From >= 0)
		{
			Move(ReplacedId, From, Actions);
		}
		else if (std::optional<FPlayerStateAction> Removed = RemoveSpellFavorite(Bar, ReplacedId))
		{
			Actions.emplace_back(std::move(*Removed));
		}
		return Actions;
	}

	std::optional<FPlayerStateAction> ConfirmSpellbookRemoval(uint32_t PendingSpellId, bool bAccepted)
	{
		if (!PendingSpellId || !bAccepted)
		{
			return std::nullopt;
		}
		return FSpellbookChange{PendingSpellId};
	}

	std::optional<FPlayerStateAction> FPlayerStateActions::SetSpellbookFilter(uint32_t FilterBit, bool bEnabled)
	{
		constexpr uint32_t FilterButtonBits = 0x2fffu;
		if (!FilterBit || (FilterBit & (FilterBit - 1u)) || !(FilterBit & FilterButtonBits))
		{
			return std::nullopt;
		}
		uint32_t& Filters = Options.SpellbookFilters;
		const uint32_t NewFilters = bEnabled ? Filters | FilterBit : Filters & ~FilterBit;
		if (NewFilters == Filters)
		{
			return std::nullopt;
		}
		Filters = NewFilters;
		return FSpellbookFilterChange{Filters};
	}

	static bool IsDesiredComponentLevel(int32_t Level)
	{
		return Level >= 0 && Level <= 5000;
	}

	std::optional<FPlayerStateAction> FPlayerStateActions::SetDesiredComponent(uint32_t ComponentId, int32_t Level)
	{
		if (!IsDesiredComponentLevel(Level))
		{
			return std::nullopt;
		}
		Options.WireMask |= 0x008u;
		if (!Options.DesiredComponents.WireBucketCount)
		{
			Options.DesiredComponents.WireBucketCount = 256;
		}
		if (Options.DesiredComponents.Entries.insert_or_assign(ComponentId, Level).second)
		{
			Options.DesiredComponents.InsertionOrder.push_back(ComponentId);
		}
		return FSetDesiredComponent{ComponentId, Level};
	}

	std::optional<FPlayerStateAction> FPlayerStateActions::RefreshDesiredComponent(uint32_t ComponentId)
	{
		const auto Found = Options.DesiredComponents.Entries.find(ComponentId);
		if (Found != Options.DesiredComponents.Entries.end() && !IsDesiredComponentLevel(Found->second))
		{
			return SetDesiredComponent(ComponentId, 0);
		}
		return std::nullopt;
	}

	FPlayerStateAction FPlayerStateActions::ClearDesiredComponents()
	{
		Options.WireMask &= ~0x008u;
		Options.DesiredComponents = {};
		return FSetDesiredComponent{0, -1};
	}
}
