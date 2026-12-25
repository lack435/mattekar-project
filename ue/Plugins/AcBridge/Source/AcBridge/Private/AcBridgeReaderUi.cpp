// FAcBridgeReader panel readers (part 1/3): action bar, item shortcuts, player
// options, social, titles, and link status. Split from the former single
// AcBridgeReaderUi.cpp (siblings: AcBridgeReaderHousing.cpp, AcBridgeReaderInventory.cpp).

#include "AcBridgeReader.h"
#include "AcBridgeLog.h"
#include "AcBridgeReaderHelpers.h"
#include "AcBridgeReaderScratch.h"
#include "AcGamepad.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativePlayerState.h"
#include "AcNativePlayerState.h"
#include "AcNativeSpellbook.h"
#include "AcCore/AcPlayerStateActions.h"
#include "AcCore/AcSpellRules.h"
#include "AcPlayerOptionCatalog.h"

#include "HAL/PlatformMisc.h"

/** #3990: say once per change why the action bar is not whole, so a player's log names it. Null is a whole bar. */
static void AcNoteActionBarRead(const TCHAR* Reason)
{
	static const TCHAR* LastReason = nullptr;
	if (Reason == LastReason)
	{
		return;
	}
	if (Reason != nullptr)
	{
		UE_LOG(LogAcUi, Display, TEXT("Action bar: %s"), Reason);
	}
	else
	{
		UE_LOG(LogAcUi, Display, TEXT("Action bar: whole again"));
	}
	LastReason = Reason;
}

static FAcActionBarSpellState AcMakeNativeActionBarSpell(const FAcNativeKnownSpell& Entry)
{
	const AcCore::FSpellBase& Definition = Entry.Definition;
	FAcActionBarSpellState Spell;
	Spell.SpellId = Entry.Id;
	Spell.Flags = Definition.Name.empty() ? 0u : AC_ACTION_SPELL_METADATA_VALID;
	Spell.IconId = Definition.Icon;
	Spell.IconPowerLevel = AcCore::GetSpellScarabLevel(Definition);
	Spell.School = Definition.School;
	Spell.Category = Definition.Category;
	Spell.Bitfield = Definition.Flags;
	Spell.TargetType = Definition.NonComponentTargetType;
	Spell.BaseMana = Definition.BaseMana;
	Spell.Power = Definition.Power;
	Spell.DisplayOrder = Definition.DisplayOrder;
	Spell.Name = ANSI_TO_TCHAR(Definition.Name.c_str());
	Spell.Description = ANSI_TO_TCHAR(Definition.Description.c_str());
	return Spell;
}

static bool AcIsZeroed(const void* Data, SIZE_T Size)
{
	const uint8* Bytes = static_cast<const uint8*>(Data);
	for (SIZE_T Index = 0; Index < Size; ++Index)
	{
		if (Bytes[Index] != 0u)
		{
			return false;
		}
	}
	return true;
}

/** Whether one published spell is well formed: an id, known flags, metadata with a name and a 0x06 icon, sane cooldown. */
static bool AcIsValidActionBarSpell(const AcActionBarSpell& Spell)
{
	constexpr uint32 KnownSpellFlags = AC_ACTION_SPELL_METADATA_VALID |
		AC_ACTION_SPELL_COOLDOWN_ACTIVE | AC_ACTION_SPELL_NAME_TRUNCATED |
		AC_ACTION_SPELL_DESCRIPTION_TRUNCATED;
	const bool bMetadataValid = (Spell.flags & AC_ACTION_SPELL_METADATA_VALID) != 0u;
	const bool bCooldownActive = (Spell.flags & AC_ACTION_SPELL_COOLDOWN_ACTIVE) != 0u;
	return !(Spell.spell_id == 0u || (Spell.flags & ~KnownSpellFlags) != 0u ||
		Spell.icon_power_level > 10u ||
		(bMetadataValid && (Spell.name[0] == '\0' || (Spell.icon_id >> 24) != 0x06u)) ||
		!FMath::IsFinite(Spell.recovery_interval) || Spell.recovery_interval < 0.0f ||
		!FMath::IsFinite(Spell.cooldown_duration) ||
		!FMath::IsFinite(Spell.cooldown_remaining) ||
		Spell.cooldown_duration < 0.0f || Spell.cooldown_remaining < 0.0f ||
		(bCooldownActive && (Spell.cooldown_duration <= 0.0f ||
			Spell.cooldown_remaining <= 0.0f ||
			Spell.cooldown_remaining > Spell.cooldown_duration)) ||
		(!bCooldownActive &&
			(Spell.cooldown_duration != 0.0f || Spell.cooldown_remaining != 0.0f)));
}

static void AcCopyActionBarSpell(const AcActionBarSpell& Spell, FAcActionBarSpellState& Copy)
{
	Copy.SpellId = Spell.spell_id;
	Copy.IconId = Spell.icon_id;
	Copy.IconPowerLevel = Spell.icon_power_level;
	Copy.Flags = Spell.flags;
	Copy.School = Spell.school;
	Copy.Category = Spell.category;
	Copy.Bitfield = Spell.bitfield;
	Copy.TargetType = Spell.target_type;
	Copy.BaseMana = Spell.base_mana;
	Copy.Power = Spell.power;
	Copy.DisplayOrder = Spell.display_order;
	Copy.RecoveryInterval = Spell.recovery_interval;
	Copy.CooldownDuration = Spell.cooldown_duration;
	Copy.CooldownRemaining = Spell.cooldown_remaining;
	Copy.Name = AcCopyInlineName(Spell.name, AC_ACTION_BAR_SPELL_NAME_MAX);
	Copy.Description = AcCopyInlineName(Spell.description, AC_ACTION_BAR_SPELL_DESC_MAX);
}

void FAcBridgeReader::SetNativeSpellTab(uint32 Tab)
{
	check(NativeLobby && Tab < AC_ACTION_BAR_TAB_COUNT);
	NativeSpellTab = Tab;
	bNativeSpellBarChanged = true;
}

bool FAcBridgeReader::SetNativeSelectedSpell(uint32 SpellId)
{
	if (!NativeLobby || !NativeSpellTabs.IsValidIndex(NativeSpellTab))
	{
		return false;
	}
	FAcActionBarTabState& Tab = NativeSpellTabs[NativeSpellTab];
	if (!Tab.Spells.ContainsByPredicate([SpellId](const FAcActionBarSpellState& Spell) { return Spell.SpellId == SpellId; }))
	{
		return false;
	}
	Tab.SelectedSpellId = SpellId;
	NativeEndowmentSelectedTabs &= ~(1u << NativeSpellTab);
	bNativeSpellBarChanged = true;
	return true;
}

bool FAcBridgeReader::SelectNativeSpellEndowment(uint32 Tab, uint32 ItemId)
{
	if (!NativeLobby || !NativeSpellEndowment.bPresent || NativeSpellEndowment.ItemIid != ItemId ||
		!NativeSpellTabs.IsValidIndex(Tab))
	{
		return false;
	}
	NativeSpellTabs[Tab].SelectedSpellId = 0;
	NativeEndowmentSelectedTabs |= 1u << Tab;
	bNativeSpellBarChanged = true;
	return true;
}

void FAcBridgeReader::UpdateNativeSpellEndowment(const FAcNativeSpellFavorites& Favorites) const
{
	const uint32 ActiveTabMask = 1u << NativeSpellTab;
	const uint32 ItemId = Favorites.EndowmentItemId;
	if (Favorites.bReady)
	{
		if (!ItemId)
		{
			NativeEndowmentSelectedTabs &= ~ActiveTabMask;
		}
		else if (!NativeSpellTabs[NativeSpellTab].SelectedSpellId)
		{
			NativeEndowmentSelectedTabs |= ActiveTabMask;
		}
	}
	const uint32 SelectedTabs = ItemId ? NativeEndowmentSelectedTabs : 0u;
	if (NativeSpellEndowment.bValid == Favorites.bReady && NativeSpellEndowment.ItemIid == ItemId &&
		NativeSpellEndowment.Spell.SpellId == Favorites.Endowment.Id && NativeSpellEndowment.SelectedTabs == SelectedTabs)
	{
		return;
	}
	NativeSpellEndowment = {};
	NativeSpellEndowment.bValid = Favorites.bReady;
	NativeSpellEndowment.BridgeEpoch = NativeEpoch;
	if (ItemId)
	{
		NativeSpellEndowment.bPresent = true;
		NativeSpellEndowment.ItemIid = ItemId;
		NativeSpellEndowment.SelectedTabs = SelectedTabs;
		NativeSpellEndowment.Spell = AcMakeNativeActionBarSpell(Favorites.Endowment);
	}
	++NativeEndowmentSequence;
}

bool FAcBridgeReader::ReadActionBarChannel(uint32& InOutLastSeq, FAcActionBarState& Out) const
{
	if (NativeLobby)
	{
		FAcActionBarState State;
		AcCombatBar Combat{};
		FAcNativeSpellFavorites Favorites;
		if (bNativeSpellTabsAlways != AcGamepad::IsEnabled())
		{
			bNativeSpellTabsAlways = AcGamepad::IsEnabled();
			bNativeSpellBarChanged = true;
		}
		uint32 Revision = bNativeSpellBarChanged ? 0u : InOutLastSeq;
		if (!NativeLobby->ReadNativeCombatBar(Revision, State.CombatMode, Combat, Favorites))
		{
			return false;
		}
		InOutLastSeq = Revision;
		bNativeSpellBarChanged = false;
		if (Favorites.bReady || (bNativeSpellTabsAlways && Favorites.bKnown))
		{
			NativeSpellTabs.SetNum(AC_ACTION_BAR_TAB_COUNT);
			for (int32 Index = 0; Index < AC_ACTION_BAR_TAB_COUNT; ++Index)
			{
				FAcActionBarTabState& Tab = NativeSpellTabs[Index];
				Tab.Spells.Reset();
				for (const FAcNativeKnownSpell& Entry : Favorites.Bars[Index])
				{
					Tab.Spells.Add(AcMakeNativeActionBarSpell(Entry));
				}
				if (!Tab.Spells.ContainsByPredicate([&Tab](const FAcActionBarSpellState& Spell)
					{ return Spell.SpellId == Tab.SelectedSpellId; }))
				{
					Tab.SelectedSpellId = 0;
				}
				Tab.SourceCount = Tab.Spells.Num();
				State.SourceSpellCount += Tab.SourceCount;
			}
			State.bSpellsValid = true;
			State.ActiveTab = NativeSpellTab;
			State.Tabs = NativeSpellTabs;
		}
		UpdateNativeSpellEndowment(Favorites);
		switch (State.CombatMode)
		{
		case 1: State.Presentation = AC_ACTION_BAR_PRESENTATION_NONE; break;
		case 2: State.Presentation = AC_ACTION_BAR_PRESENTATION_MELEE; break;
		case 4: State.Presentation = AC_ACTION_BAR_PRESENTATION_MISSILE; break;
		case 8: State.Presentation = AC_ACTION_BAR_PRESENTATION_SPELL; break;
		default: break;
		}
		State.bValid = State.CombatMode != 0;
		State.bCombatValid = Combat.power_bar_mode == AC_POWER_BAR_COMBAT ||
			Combat.power_bar_mode == AC_POWER_BAR_ADVANCED_COMBAT || Combat.power_bar_mode == AC_POWER_BAR_JUMP;
		if (State.bCombatValid)
		{
			State.Combat = {Combat.flags, Combat.attack_height, Combat.power_bar_mode,
				Combat.desired_power, Combat.charge_power, Combat.requested_power, Combat.queued_power};
		}
		Out = MoveTemp(State);
		return true;
	}
	if (Shared == nullptr)
	{
		return false;
	}
	const AcActionBar& SharedBar = Shared->action_bar;
	const uint32 S0 = SharedBar.seq;
	if ((S0 & 1u) != 0u || S0 == InOutLastSeq)
	{
		return false;
	}
	FPlatformMisc::MemoryBarrier();
	// Copy the entire fixed POD before inspecting ANY range-driving field. A writer may start
	// a new publish immediately after S0; validating live tab counts and then indexing the live
	// spell array would allow a mixed old/new range to escape the 256-entry allocation before
	// the final seq check. The local copy turns the seqlock into a memory-safety boundary.
	AcActionBar* Snapshot = GetScratch().GetActionBar();
	FMemory::Memcpy(Snapshot, &SharedBar, sizeof(AcActionBar));
	FPlatformMisc::MemoryBarrier();
	if (SharedBar.seq != S0 || Snapshot->seq != S0)
	{
		return false;
	}
	const AcActionBar& Bar = *Snapshot;
	auto FailClosed = [&](const TCHAR* Reason) -> bool
	{
		AcNoteActionBarRead(Reason);
		Out = FAcActionBarState();
		InOutLastSeq = S0;
		return true; // consume this consistent malformed publish as INVALID, never retain stale UI
	};
	constexpr uint32 KnownBarFlags = AC_ACTION_BAR_VALID | AC_ACTION_BAR_TRUNCATED |
		AC_ACTION_BAR_SPELLS_VALID | AC_ACTION_BAR_COMBAT_VALID;
	constexpr uint32 KnownCombatFlags = AC_COMBAT_BAR_BUILDING |
		AC_COMBAT_BAR_ATTACK_IN_PROGRESS | AC_COMBAT_BAR_SERVER_PENDING |
		AC_COMBAT_BAR_REQUEST_HELD | AC_COMBAT_BAR_REPEATING |
		AC_COMBAT_BAR_AUTOMATIC | AC_COMBAT_BAR_QUEUED |
		AC_COMBAT_BAR_AUTO_REPEAT_OPTION | AC_COMBAT_BAR_USE_CHARGE_OPTION;
	if ((Bar.flags & ~KnownBarFlags) != 0u)
	{
		return FailClosed(TEXT("unknown flags"));
	}
	if ((Bar.flags & AC_ACTION_BAR_VALID) == 0u)
	{
		return FailClosed(TEXT("the bridge publishes no bar (out of world, or see the acbridge log)"));
	}

	FAcActionBarState Tmp;
	Tmp.bValid = true;
	Tmp.bTruncated = (Bar.flags & AC_ACTION_BAR_TRUNCATED) != 0u;
	Tmp.bSpellsValid = (Bar.flags & AC_ACTION_BAR_SPELLS_VALID) != 0u;
	Tmp.bCombatValid = (Bar.flags & AC_ACTION_BAR_COMBAT_VALID) != 0u;
	Tmp.CombatMode = Bar.combat_mode;
	Tmp.Presentation = Bar.presentation;
	Tmp.ActiveTab = Bar.active_tab;
	Tmp.SourceSpellCount = Bar.source_spell_count;

	uint32 ExpectedPresentation = AC_ACTION_BAR_PRESENTATION_NONE;
	switch (Bar.combat_mode)
	{
	case 1u: ExpectedPresentation = AC_ACTION_BAR_PRESENTATION_NONE; break;
	case 2u: ExpectedPresentation = AC_ACTION_BAR_PRESENTATION_MELEE; break;
	case 4u: ExpectedPresentation = AC_ACTION_BAR_PRESENTATION_MISSILE; break;
	case 8u: ExpectedPresentation = AC_ACTION_BAR_PRESENTATION_SPELL; break;
	default: return FailClosed(TEXT("unknown combat mode"));
	}
	const bool bCombatPresentation =
		Bar.presentation == AC_ACTION_BAR_PRESENTATION_MELEE ||
		Bar.presentation == AC_ACTION_BAR_PRESENTATION_MISSILE;
	const bool bJumpPowerBar = Bar.combat.power_bar_mode == AC_POWER_BAR_JUMP;
	if (Bar.presentation != ExpectedPresentation)
	{
		return FailClosed(TEXT("presentation disagrees with the combat mode"));
	}
	// #3990: each part reads on its own, so either may be missing; a combat part is only ever where one belongs.
	if (Tmp.bCombatValid && !bCombatPresentation && !bJumpPowerBar)
	{
		return FailClosed(TEXT("combat bar outside melee, missile or a jump"));
	}
	if (Tmp.bCombatValid)
	{
		const AcCombatBar& Combat = Bar.combat;
		if ((Combat.flags & ~KnownCombatFlags) != 0u || Combat._reserved != 0u ||
			!AcBridge_IsValidCombatAttackHeight(
				Combat.attack_height, Combat.power_bar_mode) ||
			Combat.power_bar_mode > AC_POWER_BAR_JUMP ||
			!FMath::IsFinite(Combat.desired_power) ||
			!FMath::IsFinite(Combat.charge_power) ||
			!FMath::IsFinite(Combat.requested_power) ||
			!FMath::IsFinite(Combat.queued_power) ||
			Combat.desired_power < 0.0f || Combat.desired_power > 1.0f ||
			Combat.charge_power < 0.0f || Combat.charge_power > 1.0f ||
			Combat.requested_power < 0.0f || Combat.requested_power > 1.0f ||
			Combat.queued_power < 0.0f || Combat.queued_power > 1.0f)
		{
			return FailClosed(TEXT("combat bar out of range"));
		}
		Tmp.Combat.Flags = Combat.flags;
		Tmp.Combat.AttackHeight = Combat.attack_height;
		Tmp.Combat.PowerBarMode = Combat.power_bar_mode;
		Tmp.Combat.DesiredPower = Combat.desired_power;
		Tmp.Combat.ChargePower = Combat.charge_power;
		Tmp.Combat.RequestedPower = Combat.requested_power;
		Tmp.Combat.QueuedPower = Combat.queued_power;
	}
	else if (Bar.combat.flags != 0u || Bar.combat.attack_height != 0u ||
		Bar.combat.power_bar_mode != 0u || Bar.combat._reserved != 0u ||
		Bar.combat.desired_power != 0.0f || Bar.combat.charge_power != 0.0f ||
		Bar.combat.requested_power != 0.0f || Bar.combat.queued_power != 0.0f)
	{
		return FailClosed(TEXT("combat payload without COMBAT_VALID"));
	}
	if (!Tmp.bSpellsValid)
	{
		// #3990: the spell part did not read in the client; its fields are zero, and the bar keeps its other parts.
		if (Tmp.bTruncated || Bar.active_tab != 0u || Bar.tab_count != 0u || Bar.spell_count != 0u ||
			Bar.source_spell_count != 0u || !AcIsZeroed(Bar.tabs, sizeof(Bar.tabs)) ||
			!AcIsZeroed(Bar.spells, sizeof(Bar.spells)))
		{
			return FailClosed(TEXT("spell payload without SPELLS_VALID"));
		}
		AcNoteActionBarRead(bCombatPresentation && !Tmp.bCombatValid
			? TEXT("published without its spell or combat parts (see the acbridge log)")
			: TEXT("published without its spell part (see the acbridge log)"));
		Out = MoveTemp(Tmp);
		InOutLastSeq = S0;
		return true;
	}
	if (Bar.tab_count != AC_ACTION_BAR_TAB_COUNT ||
		Bar.active_tab >= AC_ACTION_BAR_TAB_COUNT ||
		Bar.spell_count > AC_ACTION_BAR_MAX_SPELLS ||
		Bar.source_spell_count > static_cast<uint32>(MAX_int32) ||
		Bar.source_spell_count < Bar.spell_count ||
		Tmp.bTruncated != (Bar.source_spell_count > Bar.spell_count))
	{
		return FailClosed(TEXT("spell header out of range"));
	}

	Tmp.Tabs.SetNum(AC_ACTION_BAR_TAB_COUNT);
	uint32 ExpectedFirst = 0;
	uint64 SourceTotal = 0;
	for (uint32 TabIndex = 0; TabIndex < AC_ACTION_BAR_TAB_COUNT; ++TabIndex)
	{
		const AcActionBarTab& Tab = Bar.tabs[TabIndex];
		if (Tab.first_spell != ExpectedFirst || Tab.copied_count > Tab.source_count ||
			Tab.source_count > static_cast<uint32>(MAX_int32) ||
			Tab.first_spell > Bar.spell_count ||
			Tab.copied_count > Bar.spell_count - Tab.first_spell)
		{
			return FailClosed(TEXT("spell tab range out of order"));
		}
		SourceTotal += static_cast<uint64>(Tab.source_count);
		if (SourceTotal > static_cast<uint64>(MAX_int32))
		{
			return FailClosed(TEXT("spell tab counts overflow"));
		}
		FAcActionBarTabState& OutTab = Tmp.Tabs[static_cast<int32>(TabIndex)];
		OutTab.SourceCount = Tab.source_count;
		OutTab.SelectedSpellId = Tab.selected_spell_id;
		OutTab.Spells.Reserve(static_cast<int32>(Tab.copied_count));
		bool bSelectedCopied = Tab.selected_spell_id == 0u;
		for (uint32 SpellIndex = 0; SpellIndex < Tab.copied_count; ++SpellIndex)
		{
			const AcActionBarSpell& Spell = Bar.spells[Tab.first_spell + SpellIndex];
			if (!AcIsValidActionBarSpell(Spell))
			{
				return FailClosed(TEXT("malformed spell"));
			}
			bSelectedCopied |= Spell.spell_id == Tab.selected_spell_id;
			AcCopyActionBarSpell(Spell, OutTab.Spells.AddDefaulted_GetRef());
		}
		if (Tab.copied_count == Tab.source_count && !bSelectedCopied)
		{
			return FailClosed(TEXT("selected spell not on its tab"));
		}
		ExpectedFirst += Tab.copied_count;
	}
	if (ExpectedFirst != Bar.spell_count || SourceTotal != Bar.source_spell_count)
	{
		return FailClosed(TEXT("spell tabs disagree with the header"));
	}
	AcNoteActionBarRead(bCombatPresentation && !Tmp.bCombatValid
		? TEXT("published without its combat part (see the acbridge log)") : nullptr);
	Out = MoveTemp(Tmp);
	InOutLastSeq = S0;
	return true;
}

bool FAcBridgeReader::ReadSpellEndowment(uint32& InOutLastSeq, FAcSpellEndowmentState& Out) const
{
	if (NativeLobby)
	{
		if (NativeEndowmentSequence == InOutLastSeq)
		{
			return false;
		}
		InOutLastSeq = NativeEndowmentSequence;
		Out = NativeSpellEndowment;
		return true;
	}
	if (Shared == nullptr || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	const AcSpellEndowmentState& Source = Shared->spell_endowment.state;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Source.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u)
		{
			continue;
		}
		if (Seq0 == InOutLastSeq)
		{
			return false;
		}
		FPlatformMisc::MemoryBarrier();
		AcSpellEndowmentState Copy;
		FMemory::Memcpy(&Copy, &Source, sizeof(Copy));
		FPlatformMisc::MemoryBarrier();
		if (Source.seq != Seq0)
		{
			continue;
		}
		InOutLastSeq = Seq0;
		FAcSpellEndowmentState Tmp;
		Tmp.BridgeEpoch = Copy.bridge_epoch;
		constexpr uint32 KnownFlags = AC_SPELL_ENDOWMENT_VALID | AC_SPELL_ENDOWMENT_PRESENT;
		Tmp.bValid = Copy.schema == AC_SPELL_ENDOWMENT_SCHEMA && (Copy.flags & ~KnownFlags) == 0u &&
			(Copy.flags & AC_SPELL_ENDOWMENT_VALID) != 0u;
		// A present endowment names its caster and a well-formed spell; anything else reads as none.
		if (Tmp.bValid && (Copy.flags & AC_SPELL_ENDOWMENT_PRESENT) != 0u && Copy.item_iid != 0u &&
			(Copy.selected_tabs >> AC_ACTION_BAR_TAB_COUNT) == 0u && AcIsValidActionBarSpell(Copy.spell))
		{
			Tmp.bPresent = true;
			Tmp.ItemIid = Copy.item_iid;
			Tmp.SelectedTabs = Copy.selected_tabs;
			AcCopyActionBarSpell(Copy.spell, Tmp.Spell);
		}
		Out = MoveTemp(Tmp);
		return true;
	}
	return false;
}

bool FAcBridgeReader::ReadBridgeItemCooldowns(uint32& InOutLastSeq, FAcItemCooldownsState& Out) const
{
	if (Shared == nullptr)
	{
		return false;
	}
	const AcItemCooldowns& Source = Shared->item_cooldowns;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Source.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u || Seq0 == InOutLastSeq)
		{
			return false;
		}
		FPlatformMisc::MemoryBarrier();
		AcItemCooldowns Copy;
		FMemory::Memcpy(&Copy, &Source, sizeof(Copy));
		FPlatformMisc::MemoryBarrier();
		if (Source.seq != Seq0)
		{
			continue;
		}
		if (Copy.count > AC_ITEM_COOLDOWN_MAX ||
			(Copy.flags & ~(AC_ITEM_COOLDOWNS_VALID | AC_ITEM_COOLDOWNS_TRUNCATED)) != 0u)
		{
			return false;
		}
		FAcItemCooldownsState Tmp;
		Tmp.bValid = (Copy.flags & AC_ITEM_COOLDOWNS_VALID) != 0u && Copy.player_iid != 0u;
		Tmp.PlayerIid = Copy.player_iid;
		Tmp.Cooldowns.Reserve(static_cast<int32>(Copy.count));
		for (uint32 Index = 0u; Index < Copy.count; ++Index)
		{
			const AcItemCooldown& Entry = Copy.cooldowns[Index];
			// The bridge publishes only running groups; anything else is a torn or foreign record.
			if (Entry.cooldown_id == 0u || Entry.cooldown_id >= 0x8000u ||
				!FMath::IsFinite(Entry.duration) || !FMath::IsFinite(Entry.remaining) ||
				Entry.duration <= 0.0f || Entry.remaining <= 0.0f || Entry.remaining > Entry.duration)
			{
				return false;
			}
			FAcItemCooldownEntry& Item = Tmp.Cooldowns.AddDefaulted_GetRef();
			Item.CooldownId = Entry.cooldown_id;
			Item.Duration = Entry.duration;
			Item.Remaining = Entry.remaining;
		}
		Out = MoveTemp(Tmp);
		InOutLastSeq = Seq0;
		return true;
	}
	return false;
}

bool FAcBridgeReader::ReadItemShortcuts(
	uint32& InOutLastSeq, FAcItemShortcutState& Out) const
{
	if (NativeLobby)
	{
		FAcNativePlayerState Native;
		if (!NativeEpoch || !AcLobbyNativePlayerState::CopyPlayerState(*NativeLobby, InOutLastSeq, Native))
		{
			return false;
		}
		Out = {};
		Out.bValid = Out.bComplete = true;
		Out.BridgeEpoch = Out.PlayerEpoch = NativeEpoch;
		Out.PlayerIid = Native.PlayerId;
		Out.Generation = InOutLastSeq;
		Out.Slots.SetNum(AC_ITEM_SHORTCUT_SLOT_COUNT);
		for (int32 Index = 0; Index < Out.Slots.Num(); ++Index)
		{
			Out.Slots[Index].Index = Index;
		}
		for (const AcCore::FPlayerDescriptionShortcut& Entry : Native.Shortcuts)
		{
			if (Out.Slots.IsValidIndex(Entry.Slot) && (Entry.ObjectId || Entry.SpellId))
			{
				FAcItemShortcutSlotState& Slot = Out.Slots[Entry.Slot];
				Slot.Kind = Entry.SpellId ? AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL : AC_ITEM_SHORTCUT_ITEM;
				Slot.ObjectIid = Entry.ObjectId;
				Slot.SpellId = Entry.SpellId;
				Slot.Flags = AC_ITEM_SHORTCUT_FLAG_OCCUPIED;
				++Out.OccupiedCount;
			}
		}
		return true;
	}
	if (Shared == nullptr)
	{
		return false;
	}
	const AcItemShortcutSnapshot& Source =
		Shared->item_shortcut_extension.snapshot;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Source.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u || Seq0 == InOutLastSeq)
		{
			return false;
		}
		FPlatformMisc::MemoryBarrier();
		AcItemShortcutSnapshot Copy;
		FMemory::Memcpy(&Copy, &Source, sizeof(Copy));
		FPlatformMisc::MemoryBarrier();
		if (Source.seq != Seq0)
		{
			continue;
		}
		if (Copy.schema != AC_ITEM_SHORTCUT_SCHEMA ||
			Copy.byte_size != sizeof(AcItemShortcutSnapshot) ||
			Copy.slot_count > AC_ITEM_SHORTCUT_SLOT_COUNT ||
			(Copy.flags & ~(AC_ITEM_SHORTCUT_SNAPSHOT_VALID |
				AC_ITEM_SHORTCUT_SNAPSHOT_COMPLETE)) != 0u ||
			Copy._reserved[0] != 0u || Copy._reserved[1] != 0u ||
			Copy._reserved[2] != 0u)
		{
			return false;
		}

		FAcItemShortcutState Tmp;
		Tmp.bValid =
			(Copy.flags & AC_ITEM_SHORTCUT_SNAPSHOT_VALID) != 0u;
		Tmp.bComplete =
			(Copy.flags & AC_ITEM_SHORTCUT_SNAPSHOT_COMPLETE) != 0u;
		Tmp.Flags = Copy.flags;
		Tmp.BridgeEpoch = Copy.bridge_epoch;
		Tmp.PlayerEpoch = Copy.player_epoch;
		Tmp.PlayerIid = Copy.player_iid;
		Tmp.Generation =
			(static_cast<uint64>(Copy.generation_hi) << 32) |
			Copy.generation_lo;
		Tmp.ObservedFrame =
			(static_cast<uint64>(Copy.observed_frame_hi) << 32) |
			Copy.observed_frame_lo;
		Tmp.OccupiedCount = Copy.occupied_count;
		Tmp.Slots.Reserve(Copy.slot_count);
		uint32 Occupied = 0u;
		for (uint32 Index = 0u; Index < Copy.slot_count; ++Index)
		{
			const AcItemShortcutSlot& Slot = Copy.slots[Index];
			if (Slot.index != Index ||
				Slot.kind > AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL ||
				(Slot.flags & ~(AC_ITEM_SHORTCUT_FLAG_OCCUPIED |
					AC_ITEM_SHORTCUT_FLAG_CLIENT_GHOSTED |
					AC_ITEM_SHORTCUT_FLAG_AVAILABLE |
					AC_ITEM_SHORTCUT_FLAG_COOLDOWN_ACTIVE)) != 0u ||
				!FMath::IsFinite(Slot.cooldown_duration) ||
				!FMath::IsFinite(Slot.cooldown_remaining) ||
				Slot.cooldown_duration < 0.0f ||
				Slot.cooldown_remaining < 0.0f ||
				Slot.cooldown_remaining > Slot.cooldown_duration)
			{
				return false;
			}
			const bool bOccupied =
				(Slot.flags & AC_ITEM_SHORTCUT_FLAG_OCCUPIED) != 0u;
			const bool bAvailable =
				(Slot.flags & AC_ITEM_SHORTCUT_FLAG_AVAILABLE) != 0u;
			const bool bGhosted =
				(Slot.flags & AC_ITEM_SHORTCUT_FLAG_CLIENT_GHOSTED) != 0u;
			const bool bCooldown =
				(Slot.flags & AC_ITEM_SHORTCUT_FLAG_COOLDOWN_ACTIVE) != 0u;
			const bool bKindValid =
				(Slot.kind == AC_ITEM_SHORTCUT_EMPTY &&
				 !bOccupied && Slot.object_iid == 0u && Slot.spell_id == 0u &&
				 Slot.cooldown_id == 0u && Slot.cooldown_duration == 0.0f &&
				 Slot.cooldown_remaining == 0.0f) ||
				// v132 (#2585): every slot, slot 0 (retail's key 1) included, is an ordinary
				// shortcut; the bridge no longer publishes the INVENTORY kind.
				(Slot.kind == AC_ITEM_SHORTCUT_ITEM &&
				 bOccupied && Slot.object_iid != 0u &&
				 Slot.spell_id == 0u && !(bAvailable && bGhosted) &&
				 (!bCooldown || (Slot.cooldown_id != 0u &&
				  Slot.cooldown_duration > 0.0f &&
				  Slot.cooldown_remaining > 0.0f))) ||
				(Slot.kind == AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL &&
				 bOccupied && !bAvailable && !bGhosted &&
				 !bCooldown && Slot.spell_id != 0u &&
				 Slot.cooldown_id == 0u &&
				 Slot.cooldown_duration == 0.0f &&
				 Slot.cooldown_remaining == 0.0f);
			if (!bKindValid)
			{
				return false;
			}
			FAcItemShortcutSlotState& Item =
				Tmp.Slots.AddDefaulted_GetRef();
			Item.Index = Slot.index;
			Item.Kind = Slot.kind;
			Item.ObjectIid = Slot.object_iid;
			Item.SpellId = Slot.spell_id;
			Item.Flags = Slot.flags;
			Item.CooldownId = Slot.cooldown_id;
			Item.CooldownDuration = Slot.cooldown_duration;
			Item.CooldownRemaining = Slot.cooldown_remaining;
			if (bOccupied)
			{
				++Occupied;
			}
		}
		if (Occupied != Copy.occupied_count ||
			(Tmp.bValid && (!Tmp.bComplete ||
				Copy.slot_count != AC_ITEM_SHORTCUT_SLOT_COUNT ||
				Copy.player_iid == 0u || Copy.bridge_epoch == 0u ||
				Copy.player_epoch == 0u || Tmp.Generation == 0u)))
		{
			return false;
		}
		Out = MoveTemp(Tmp);
		InOutLastSeq = Seq0;
		return true;
	}
	return false;
}

bool FAcBridgeReader::ReadPlayerOptions(
	uint32& InOutLastSeq, FAcPlayerOptionState& Out,
	bool* OutRejected) const
{
	if (OutRejected != nullptr)
	{
		*OutRejected = false;
	}
	if (NativeLobby)
	{
		FAcNativePlayerState Native;
		if (!NativeEpoch || !AcLobbyNativePlayerState::CopyPlayerState(*NativeLobby, InOutLastSeq, Native))
		{
			return false;
		}
		Out = {};
		Out.bValid = Out.bComplete = true;
		Out.BridgeEpoch = Out.PlayerEpoch = NativeEpoch;
		Out.PlayerIid = Native.PlayerId;
		Out.Generation = Native.OptionRevision;
		Out.ValueBits = Native.OptionBits;
		// Defaults are indexed by PlayerOption ID. See re/wire/native-player-state-routing.md.
		Out.DefaultBits = AcCore::DefaultPlayerOptionBits;
		for (const FAcPlayerOptionDefinition& Option : AcPlayerOptionCatalog::Entries())
		{
			Out.SupportedBits |= uint64{1} << Option.NativeOptionId;
		}
		return true;
	}
	if (Shared == nullptr)
	{
		return false;
	}
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		if (OutRejected != nullptr) { *OutRejected = true; }
		return false;
	}
	const AcPlayerOptionSnapshot& Source =
		Shared->player_option_extension.snapshot;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Source.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u || Seq0 == InOutLastSeq)
		{
			return false;
		}
		FPlatformMisc::MemoryBarrier();
		const AcPlayerOptionSnapshot Copy = Source;
		FPlatformMisc::MemoryBarrier();
		if (Source.seq != Seq0)
		{
			continue;
		}
		if (Copy.schema != AC_PLAYER_OPTION_SCHEMA ||
			Copy.byte_size != sizeof(AcPlayerOptionSnapshot) ||
			(Copy.flags & ~(AC_PLAYER_OPTION_SNAPSHOT_VALID |
				AC_PLAYER_OPTION_SNAPSHOT_COMPLETE)) != 0u ||
			Copy.supported_lo != AC_PLAYER_OPTION_SUPPORTED_LO ||
			Copy.supported_hi != AC_PLAYER_OPTION_SUPPORTED_HI ||
			(Copy.values_hi & 0xFFE00000u) != 0u ||
			(Copy.defaults_hi & 0xFFE00000u) != 0u ||
			Copy._reserved[0] != 0u || Copy._reserved[1] != 0u ||
			Copy._reserved[2] != 0u)
		{
			if (OutRejected != nullptr) { *OutRejected = true; }
			return false;
		}

		FAcPlayerOptionState Tmp;
		Tmp.bValid =
			(Copy.flags & AC_PLAYER_OPTION_SNAPSHOT_VALID) != 0u;
		Tmp.bComplete =
			(Copy.flags & AC_PLAYER_OPTION_SNAPSHOT_COMPLETE) != 0u;
		Tmp.Flags = Copy.flags;
		Tmp.BridgeEpoch = Copy.bridge_epoch;
		Tmp.PlayerEpoch = Copy.player_epoch;
		Tmp.PlayerIid = Copy.player_iid;
		Tmp.Generation =
			(static_cast<uint64>(Copy.generation_hi) << 32) |
			Copy.generation_lo;
		Tmp.SupportedBits =
			(static_cast<uint64>(Copy.supported_hi) << 32) |
			Copy.supported_lo;
		Tmp.ValueBits =
			(static_cast<uint64>(Copy.values_hi) << 32) |
			Copy.values_lo;
		Tmp.DefaultBits =
			(static_cast<uint64>(Copy.defaults_hi) << 32) |
			Copy.defaults_lo;
		Tmp.ObservedFrame =
			(static_cast<uint64>(Copy.observed_frame_hi) << 32) |
			Copy.observed_frame_lo;
		if (Tmp.bValid && (!Tmp.bComplete || Tmp.BridgeEpoch == 0u ||
			Tmp.PlayerEpoch == 0u || Tmp.PlayerIid == 0u ||
			Tmp.Generation == 0u))
		{
			if (OutRejected != nullptr) { *OutRejected = true; }
			return false;
		}
		Out = Tmp;
		InOutLastSeq = Seq0;
		return true;
	}
	return false;
}

bool FAcBridgeReader::ReadBridgeSocial(
	uint32& InOutLastSeq, FAcSocialSnapshotState& Out,
	bool* OutRejected) const
{
	if (OutRejected != nullptr)
	{
		*OutRejected = false;
	}
	if (Shared == nullptr)
	{
		return false;
	}
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		if (OutRejected != nullptr) { *OutRejected = true; }
		return false;
	}
	const AcSocialSnapshot& Source = Shared->social_extension.snapshot;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Source.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u || Seq0 == InOutLastSeq)
		{
			return false;
		}
		FPlatformMisc::MemoryBarrier();
		const AcSocialSnapshot Copy = Source;
		FPlatformMisc::MemoryBarrier();
		if (Source.seq != Seq0)
		{
			continue;
		}
		constexpr uint32 KnownFlags =
			AC_SOCIAL_SNAPSHOT_VALID |
			AC_SOCIAL_SNAPSHOT_COMPLETE |
			AC_SOCIAL_FELLOWSHIP_PRESENT |
			AC_SOCIAL_FELLOWSHIP_INVITE_PENDING;
		constexpr uint32 KnownFellowshipFlags =
			AC_FELLOWSHIP_SHARE_XP |
			AC_FELLOWSHIP_EVEN_XP_SPLIT |
			AC_FELLOWSHIP_OPEN |
			AC_FELLOWSHIP_LOCKED;
		auto HasTerminator = [](const char* Value, uint32 Capacity)
		{
			for (uint32 Index = 0u; Index < Capacity; ++Index)
			{
				if (Value[Index] == '\0') return true;
			}
			return false;
		};
		if (Copy.schema != AC_SOCIAL_SCHEMA ||
			Copy.byte_size != sizeof(AcSocialSnapshot) ||
			(Copy.flags & ~KnownFlags) != 0u ||
			(Copy.fellowship_flags & ~KnownFellowshipFlags) != 0u ||
			Copy.member_count > AC_FELLOWSHIP_MAX_MEMBERS ||
			Copy._reserved != 0u ||
			!HasTerminator(Copy.fellowship_name, AC_SOCIAL_NAME_MAX) ||
			!HasTerminator(Copy.pending_inviter_name, AC_SOCIAL_NAME_MAX))
		{
			if (OutRejected != nullptr) { *OutRejected = true; }
			return false;
		}

		FAcSocialSnapshotState Tmp;
		Tmp.bValid = (Copy.flags & AC_SOCIAL_SNAPSHOT_VALID) != 0u;
		Tmp.bComplete =
			(Copy.flags & AC_SOCIAL_SNAPSHOT_COMPLETE) != 0u;
		Tmp.bFellowshipPresent =
			(Copy.flags & AC_SOCIAL_FELLOWSHIP_PRESENT) != 0u;
		Tmp.bInvitePending =
			(Copy.flags & AC_SOCIAL_FELLOWSHIP_INVITE_PENDING) != 0u;
		Tmp.Flags = Copy.flags;
		Tmp.BridgeEpoch = Copy.bridge_epoch;
		Tmp.PlayerEpoch = Copy.player_epoch;
		Tmp.PlayerIid = Copy.player_iid;
		Tmp.Generation =
			(static_cast<uint64>(Copy.generation_hi) << 32) |
			Copy.generation_lo;
		Tmp.ObservedFrame =
			(static_cast<uint64>(Copy.observed_frame_hi) << 32) |
			Copy.observed_frame_lo;
		Tmp.FellowshipFlags = Copy.fellowship_flags;
		Tmp.LeaderIid = Copy.leader_iid;
		Tmp.PendingInviteContext = Copy.pending_invite_context;
		Tmp.FellowshipName = UTF8_TO_TCHAR(Copy.fellowship_name);
		Tmp.PendingInviterName = UTF8_TO_TCHAR(Copy.pending_inviter_name);
		if (Tmp.bValid && (!Tmp.bComplete || Tmp.BridgeEpoch == 0u ||
			Tmp.PlayerEpoch == 0u || Tmp.PlayerIid == 0u ||
			Tmp.Generation == 0u))
		{
			if (OutRejected != nullptr) { *OutRejected = true; }
			return false;
		}
		if (Tmp.bFellowshipPresent != (Copy.member_count != 0u) ||
			(Tmp.bFellowshipPresent && Copy.leader_iid == 0u) ||
			(!Tmp.bFellowshipPresent &&
				(Copy.leader_iid != 0u || Copy.fellowship_flags != 0u ||
				 Copy.fellowship_name[0] != '\0')) ||
			(Tmp.bInvitePending != (Copy.pending_invite_context != 0u)))
		{
			if (OutRejected != nullptr) { *OutRejected = true; }
			return false;
		}

		TSet<uint32> Seen;
		Tmp.Members.Reserve(static_cast<int32>(Copy.member_count));
		for (uint32 Index = 0u; Index < Copy.member_count; ++Index)
		{
			const AcFellowshipMember& Member = Copy.members[Index];
			if (Member.object_id == 0u || Seen.Contains(Member.object_id) ||
				!HasTerminator(Member.name, AC_SOCIAL_NAME_MAX) ||
				Member.name[0] == '\0' || Member.xp_share_percent > 100u)
			{
				if (OutRejected != nullptr) { *OutRejected = true; }
				return false;
			}
			Seen.Add(Member.object_id);
			FAcFellowshipMemberState Row;
			Row.ObjectId = Member.object_id;
			Row.Level = Member.level;
			Row.CachedCp = Member.cached_cp;
			Row.CachedLuminance = Member.cached_luminance;
			Row.ShareLootFlags = Member.share_loot_flags;
			Row.MaxHealth = Member.max_health;
			Row.MaxStamina = Member.max_stamina;
			Row.MaxMana = Member.max_mana;
			Row.CurrentHealth = Member.current_health;
			Row.CurrentStamina = Member.current_stamina;
			Row.CurrentMana = Member.current_mana;
			Row.XpSharePercent = static_cast<int32>(Member.xp_share_percent);
			Row.Name = UTF8_TO_TCHAR(Member.name);
			Tmp.Members.Add(MoveTemp(Row));
		}
		Out = MoveTemp(Tmp);
		InOutLastSeq = Seq0;
		return true;
	}
	return false;
}

bool FAcBridgeReader::ReadBridgeTitles(
	uint32& InOutLastSeq, FAcTitleSnapshotState& Out,
	bool* OutRejected) const
{
	if (OutRejected != nullptr) { *OutRejected = false; }
	if (Shared == nullptr)
	{
		return false;
	}
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		if (OutRejected != nullptr) { *OutRejected = true; }
		return false;
	}
	const AcTitleSnapshot& Source = Shared->title_extension.snapshot;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Source.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u || Seq0 == InOutLastSeq)
		{
			return false;
		}
		FPlatformMisc::MemoryBarrier();
		const AcTitleSnapshot Copy = Source;
		FPlatformMisc::MemoryBarrier();
		if (Source.seq != Seq0)
		{
			continue;
		}
		constexpr uint32 KnownFlags = AC_TITLE_SNAPSHOT_VALID |
			AC_TITLE_SNAPSHOT_COMPLETE | AC_TITLE_SNAPSHOT_OVERFLOW;
		if (Copy.schema != AC_TITLE_SCHEMA ||
			Copy.byte_size != sizeof(AcTitleSnapshot) ||
			(Copy.flags & ~KnownFlags) != 0u ||
			Copy.title_count > AC_TITLE_MAX_ENTRIES ||
			Copy._reserved[0] != 0u || Copy._reserved[1] != 0u ||
			Copy._reserved[2] != 0u)
		{
			if (OutRejected != nullptr) { *OutRejected = true; }
			return false;
		}

		FAcTitleSnapshotState Tmp;
		Tmp.bValid = (Copy.flags & AC_TITLE_SNAPSHOT_VALID) != 0u;
		Tmp.bComplete = (Copy.flags & AC_TITLE_SNAPSHOT_COMPLETE) != 0u;
		Tmp.Flags = Copy.flags;
		Tmp.BridgeEpoch = Copy.bridge_epoch;
		Tmp.PlayerEpoch = Copy.player_epoch;
		Tmp.PlayerIid = Copy.player_iid;
		Tmp.Generation = (static_cast<uint64>(Copy.generation_hi) << 32) |
			Copy.generation_lo;
		Tmp.ObservedFrame = (static_cast<uint64>(Copy.observed_frame_hi) << 32) |
			Copy.observed_frame_lo;
		Tmp.DisplayTitleId = Copy.display_title_id;
		if (Tmp.bValid && (!Tmp.bComplete ||
			(Copy.flags & AC_TITLE_SNAPSHOT_OVERFLOW) != 0u ||
			Tmp.BridgeEpoch == 0u || Tmp.PlayerEpoch == 0u ||
			Tmp.PlayerIid == 0u || Tmp.Generation == 0u))
		{
			if (OutRejected != nullptr) { *OutRejected = true; }
			return false;
		}
		TSet<uint32> Seen;
		Tmp.TitleIds.Reserve(static_cast<int32>(Copy.title_count));
		for (uint32 Index = 0; Index < Copy.title_count; ++Index)
		{
			const uint32 Id = Copy.title_ids[Index];
			if (Id == 0u || Seen.Contains(Id))
			{
				if (OutRejected != nullptr) { *OutRejected = true; }
				return false;
			}
			Seen.Add(Id);
			Tmp.TitleIds.Add(Id);
		}
		if (Tmp.DisplayTitleId != 0u && !Seen.Contains(Tmp.DisplayTitleId))
		{
			if (OutRejected != nullptr) { *OutRejected = true; }
			return false;
		}
		Out = MoveTemp(Tmp);
		InOutLastSeq = Seq0;
		return true;
	}
	return false;
}

/** ADR 0039's producer contract: the bridge's seqlocked snapshot and the native session's (#5677) both pass it. */
static bool AcDecodeLinkStatus(const AcLinkStatusSnapshot& Copy, FAcLinkStatusState& Out)
{
	constexpr uint32 KnownFlags = AC_LINK_STATUS_VALID |
		AC_LINK_STATUS_CONNECTED | AC_LINK_STATUS_HEARTBEAT_VALID |
		AC_LINK_STATUS_LATENCY_VALID | AC_LINK_STATUS_PACKET_LOSS_VALID |
		AC_LINK_STATUS_PING_PENDING;
	if (Copy.schema != AC_LINK_STATUS_SCHEMA ||
		Copy.byte_size != sizeof(AcLinkStatusSnapshot) ||
		(Copy.flags & ~KnownFlags) != 0u ||
		Copy.connection_state > AC_LINK_CONNECTION_DISCONNECTED ||
		Copy.packet_loss_ppm > 1000000u ||
		Copy._reserved[0] != 0u || Copy._reserved[1] != 0u ||
		Copy._reserved[2] != 0u)
	{
		return false;
	}
	FAcLinkStatusState Tmp;
	Tmp.bValid = (Copy.flags & AC_LINK_STATUS_VALID) != 0u;
	Tmp.bConnected = (Copy.flags & AC_LINK_STATUS_CONNECTED) != 0u;
	Tmp.bHeartbeatValid = (Copy.flags & AC_LINK_STATUS_HEARTBEAT_VALID) != 0u;
	Tmp.bLatencyValid = (Copy.flags & AC_LINK_STATUS_LATENCY_VALID) != 0u;
	Tmp.bPacketLossValid = (Copy.flags & AC_LINK_STATUS_PACKET_LOSS_VALID) != 0u;
	Tmp.bPingPending = (Copy.flags & AC_LINK_STATUS_PING_PENDING) != 0u;
	Tmp.Flags = Copy.flags;
	Tmp.BridgeEpoch = Copy.bridge_epoch;
	Tmp.Generation = Copy.generation;
	Tmp.ConnectionState = Copy.connection_state;
	Tmp.LatencyMs = Copy.latency_ms;
	Tmp.PacketLossPpm = Copy.packet_loss_ppm;
	Tmp.HeartbeatAgeMs = Copy.heartbeat_age_ms;
	Tmp.SampleAgeMs = Copy.sample_age_ms;
	Tmp.ObservedFrame = (static_cast<uint64>(Copy.observed_frame_hi) << 32) |
		Copy.observed_frame_lo;
	if ((Tmp.bValid && (Tmp.BridgeEpoch == 0u || Tmp.Generation == 0u)) ||
		Tmp.bConnected != (Tmp.bValid &&
			Tmp.ConnectionState == AC_LINK_CONNECTION_CONNECTED) ||
		(!Tmp.bValid && (Copy.flags & ~AC_LINK_STATUS_VALID) != 0u) ||
		(!Tmp.bConnected && (Tmp.bHeartbeatValid || Tmp.bLatencyValid ||
			Tmp.bPacketLossValid || Tmp.bPingPending)))
	{
		return false;
	}
	Out = Tmp;
	return true;
}

bool FAcBridgeReader::ReadLinkStatus(
	uint32& InOutLastSeq, FAcLinkStatusState& Out,
	bool* OutRejected) const
{
	if (OutRejected != nullptr) { *OutRejected = false; }
	if (NativeLobby)
	{
		// The native session publishes the same snapshot from its transport, by change revision (#5677).
		AcLinkStatusSnapshot Copy{};
		uint32 Revision = InOutLastSeq;
		if (!NativeLobby->CopyNativeLinkStatus(Revision, Copy))
		{
			return false;
		}
		if (!AcDecodeLinkStatus(Copy, Out))
		{
			if (OutRejected != nullptr) { *OutRejected = true; }
			return false;
		}
		InOutLastSeq = Revision;
		return true;
	}
	if (Shared == nullptr)
	{
		return false;
	}
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		if (OutRejected != nullptr) { *OutRejected = true; }
		return false;
	}
	const AcLinkStatusSnapshot& Source = Shared->link_status;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Source.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u || Seq0 == InOutLastSeq)
		{
			return false;
		}
		FPlatformMisc::MemoryBarrier();
		const AcLinkStatusSnapshot Copy = Source;
		FPlatformMisc::MemoryBarrier();
		if (Source.seq != Seq0)
		{
			continue;
		}
		if (!AcDecodeLinkStatus(Copy, Out))
		{
			if (OutRejected != nullptr) { *OutRejected = true; }
			return false;
		}
		InOutLastSeq = Seq0;
		return true;
	}
	return false;
}
