#pragma once

#include "CoreMinimal.h"
#include "GenericPlatform/GenericApplication.h"
#include "InputCoreTypes.h"

struct FKeyEvent;
class FAcOriginalViewKeymap;

enum class EAcInputContext : uint8
{
	Gameplay,
	Ui,
	Shell,
};

enum class EAcInputValueType : uint8
{
	Digital,
	Axis1D,
	Axis2D,
};

enum class EAcInputBindingDevice : uint8
{
	KeyboardMouse,
	Gamepad,
};

enum class EAcInputBindingSlot : uint8
{
	Primary,
	Secondary,
};

/**
 * #3698: the combat modes an action runs in, with retail's COMBAT_MODE bits (1 peace, 2 melee, 4 missile, 8 magic).
 * Any (no bit) is mode-independent. A mode-specific binding layers over a mode-independent one on the same chord, as
 * retail's MagicCombat section layers over its quickslot section: in its modes it wins, elsewhere the other runs.
 */
enum class EAcInputCombatModes : uint8
{
	Any = 0,
	Peace = 1 << 0,
	Melee = 1 << 1,
	Missile = 1 << 2,
	Magic = 1 << 3,
	MeleeOrMissile = Melee | Missile,
};
ENUM_CLASS_FLAGS(EAcInputCombatModes);

/** #3698: the group an action's row is listed under in Settings > Controls, in this order. Presentation only. */
enum class EAcInputCategory : uint8
{
	Movement,
	Interaction,
	Selection,
	Emotes,
	Camera,
	Interface,
	Combat,
	ItemShortcuts,
	Magic,
	/** #10577: the hotkeys installed UI mods declare (SetModActions), above the long list of spell slot keys so players find them. */
	Mods,
	/** The spell bar's per-tab slot keys (`spell_bar.<tab>.<slot>`), last: 96 rows under their own tab headings. */
	SpellTabKeys,
};

/** Stable, layout-independent chord persisted by FKey name plus explicit modifiers. */
struct ACBRIDGE_API FAcInputChord
{
	FKey Key;
	bool bShift = false;
	bool bControl = false;
	bool bAlt = false;
	bool bCommand = false;

	bool IsValid() const { return Key.IsValid(); }
	bool IsGamepad() const { return Key.IsGamepadKey(); }
	bool Equals(const FAcInputChord& Other) const;
	bool MatchesModifiers(const FModifierKeysState& Modifiers,
		bool bAllowAdditionalModifiers) const;
	/** The chord in full ("Ctrl+Middle Mouse Button"): status messages, notes and tooltips. */
	FString ToDisplayString() const;
	/**
	 * #3718: the chord in a key cap's few letters ("Ctrl+MMB", "Mouse 4", "Wheel", "PgDn") for a label with little
	 * room (a Settings binding button, a slot's key label); its full words stay ToDisplayString's.
	 */
	FString ToShortDisplayString() const;
	FString ToConfigString() const;
	static bool FromConfigString(const FString& Text, FAcInputChord& OutChord);
};

/** One-frame action presses. Consumers cannot replay an event after its input frame. */
struct ACBRIDGE_API FAcInputPressBuffer
{
	void Record(FName ActionId, uint64 FrameNumber, double SourceSeconds = 0.0);
	bool HasPress(FName ActionId, uint64 FrameNumber) const;
	bool Consume(FName ActionId, uint64 FrameNumber,
		double* OutSourceSeconds = nullptr);
	void DiscardBefore(uint64 FrameNumber);
	void Reset() { PressFrames.Reset(); }
	int32 Num() const { return PressFrames.Num(); }
	uint64 GetStaleDropCount() const { return StaleDropCount; }

private:
	struct FPress
	{
		uint64 FrameNumber = 0u;
		double SourceSeconds = 0.0;
	};
	TMap<FName, FPress> PressFrames;
	uint64 StaleDropCount = 0;
};

struct ACBRIDGE_API FAcInputDefaultBinding
{
	EAcInputBindingDevice Device = EAcInputBindingDevice::KeyboardMouse;
	EAcInputBindingSlot Slot = EAcInputBindingSlot::Primary;
	FAcInputChord Chord;
};

/** Product action metadata. Ids and defaults are stable persistence/API contracts. */
struct ACBRIDGE_API FAcInputActionDefinition
{
	FName Id;
	FText DisplayName;
	EAcInputContext Context = EAcInputContext::Gameplay;
	EAcInputValueType ValueType = EAcInputValueType::Digital;
	EAcInputCategory Category = EAcInputCategory::Interface;
	EAcInputCombatModes CombatModes = EAcInputCombatModes::Any;
	TArray<FAcInputDefaultBinding> Defaults;
	bool bRebindable = true;
	bool bEnhancedInput = true;
	uint32 BridgeButtonBit = 0;
	/** #9506: an action of gamepad play, which neither maps nor shows in Settings while ac.Gamepad is off. */
	bool bGamepadPlay = false;
	/** #9506: held only, it leaves the button's tap to the action bound with it, so sharing one is no conflict. */
	bool bSharesButton = false;
	/**
	 * #10577: a UI mod's hotkey (SetModActions). While ac.UiMods is off it neither maps, shows in Settings nor conflicts,
	 * and it never shares a chord with a game action, whatever combat mode that one runs in: the game action keeps it.
	 */
	bool bModAction = false;
	/**
	 * #3698: retail's own keymap action this one runs, by its input action id and the input map that binds it
	 * (re/offsets/retail-input-actions.md); 0 for none. A press queues it for the client's own handler (v154).
	 */
	uint32 RetailAction = 0;
	uint32 RetailInputMap = 0;
};

/** #3698: the retail input maps (keymap sections) the catalog's retail actions are bound in. */
namespace AcRetailInputMap
{
	inline constexpr uint32 MovementCommands = 0x4u;
	inline constexpr uint32 Emotes = 0x10000006u;
	inline constexpr uint32 ItemSelectionCommands = 0x10000007u;
	inline constexpr uint32 QuickslotCommands = 0x10000008u;
	inline constexpr uint32 UiCommands = 0x10000009u;
}

/** Keys UE has no FKey for. */
namespace AcInputKeys
{
	/**
	 * #3713: Num Enter, retail's map-mode key. UE reads it as Enter; the game input preprocessor tells the two apart
	 * (AcBridgeInputPreprocessor.cpp) and sends this key instead, so it binds like any other.
	 */
	ACBRIDGE_API extern const FKey NumPadEnter;
	/**
	 * #8569: "the key that types / (or @) on the player's keyboard layout", the chat start actions' default chords. No
	 * device sends them: the chat domain finds the layout's key for the character (AcChatStartKeys) and runs the action
	 * while it is bound to this key. Only that action may hold one (IsChordAllowed).
	 */
	ACBRIDGE_API extern const FKey TypedSlash;
	ACBRIDGE_API extern const FKey TypedAt;
	/** The chat start action a typed character's key belongs to; NAME_None for any other key. */
	ACBRIDGE_API FName TypedCharacterAction(const FKey& Key);
	/** Add the keys above to EKeys: module startup, before any binding is read. */
	void Register();
}

struct ACBRIDGE_API FAcInputBindingEntry
{
	FName ActionId;
	EAcInputBindingDevice Device = EAcInputBindingDevice::KeyboardMouse;
	EAcInputBindingSlot Slot = EAcInputBindingSlot::Primary;
	FAcInputChord Chord;
};

/**
 * #3699: a binding preset. Modern is the catalog's defaults; Classic is retail Asheron's Call's factory keymap
 * (re/offsets/retail-keymap.md), with Mouse Look on the middle button. Presets seed and reset keybind profiles.
 * The values are persisted (UMattekarPlayerSettings::DefaultKeybindPreset).
 */
enum class EAcInputPreset : uint8
{
	Modern = 0,
	Classic = 1,
};

/** Complete resolved binding set. Missing/invalid persisted entries retain per-slot defaults. */
struct ACBRIDGE_API FAcInputBindingSet
{
	TArray<FAcInputBindingEntry> Entries;

	const FAcInputChord* Find(FName ActionId, EAcInputBindingDevice Device,
		EAcInputBindingSlot Slot) const;
	FAcInputChord* FindMutable(FName ActionId, EAcInputBindingDevice Device,
		EAcInputBindingSlot Slot);
	/** Whether Key with exactly Modifiers is one of ActionId's keyboard and mouse chords: a screen that reads keys itself. */
	bool MatchesKeyboardPress(FName ActionId, const FKey& Key, const FModifierKeysState& Modifiers) const;
	/** Whether ActionId has a keyboard and mouse chord at all. */
	bool HasKeyboardBinding(FName ActionId) const;
	/** The Modern preset. */
	void ResetToDefaults();
	/**
	 * #3699: Preset's bindings. Classic gives retail's actions retail's keys; every other action keeps its Modern
	 * key where no Classic key took it and is unbound where one did. The gamepad keeps its Modern bindings.
	 */
	void ResetToPreset(EAcInputPreset Preset);
	/**
	 * Original View uses retail's keyboard map, the player's gamepad bindings and any
	 * toggle keys that are free in the retail map. F7 is the fallback toggle.
	 */
	void ResetToOriginalView(const FAcInputBindingSet& PlayerBindings,
		const FAcOriginalViewKeymap* RetailKeymap = nullptr);
	bool Equals(const FAcInputBindingSet& Other) const;
	bool ValidateAndRepair();
	bool TryAssign(FName ActionId, EAcInputBindingDevice Device,
		EAcInputBindingSlot Slot, const FAcInputChord& Chord,
		FName& OutConflictAction, EAcInputBindingDevice& OutConflictDevice,
		EAcInputBindingSlot& OutConflictSlot);
	bool ReplaceConflictAndAssign(FName ActionId, EAcInputBindingDevice Device,
		EAcInputBindingSlot Slot, const FAcInputChord& Chord);
};

namespace AcInputActionCatalog
{
	ACBRIDGE_API const TArray<FAcInputActionDefinition>& Definitions();
	/**
	 * #10577: put the installed UI mods' hotkeys after the game's own actions, replacing any set before. A default chord
	 * that any action already has by default, or that no action may hold, is dropped. Called once at module startup,
	 * before a binding is read; pointers and indexes into Definitions do not survive it.
	 */
	ACBRIDGE_API void SetModActions(TConstArrayView<FAcInputActionDefinition> Actions);
	ACBRIDGE_API const FAcInputActionDefinition* Find(FName ActionId);
	/** Whether Settings > Controls lists the action: rebindable, and not switched off with ac.Gamepad or ac.UiMods. */
	ACBRIDGE_API bool IsListedInSettings(const FAcInputActionDefinition& Definition);
	/** Whether Definition reaches Enhanced Input: a gamepad play action does only while ac.Gamepad is on, a mod's only while ac.UiMods is. */
	ACBRIDGE_API bool IsMapped(const FAcInputActionDefinition& Definition, bool bOriginalView);
	ACBRIDGE_API bool ContextsOverlap(EAcInputContext A, EAcInputContext B);
	ACBRIDGE_API bool IsReservedChord(const FAcInputChord& Chord, FName& OutActionId);
	ACBRIDGE_API bool MatchesReservedAction(
		FName ActionId, const FKey& Key, const FModifierKeysState& Modifiers);
	ACBRIDGE_API bool IsModifierKey(const FKey& Key);
	ACBRIDGE_API bool TryBuildCaptureChord(const FKeyEvent& Event, FAcInputChord& OutChord);
	ACBRIDGE_API bool IsBestModifierMatch(const FAcInputChord& Candidate,
		TConstArrayView<FAcInputChord> SameKeyChords,
		const FModifierKeysState& Modifiers);

	/** #3699: the mouse buttons mouse-look may hold: right, middle and the two side buttons. */
	ACBRIDGE_API bool IsAuxiliaryMouseButton(const FKey& Key);
	ACBRIDGE_API bool IsMouseLookButton(const FKey& Key);
	/**
	 * #3699: whether ActionId may be bound to Chord. Mouse-look takes only a mouse-look button (no modifiers), and
	 * those buttons belong to mouse-look alone, so a press there never runs an action too (a right click examines).
	 */
	ACBRIDGE_API bool IsChordAllowed(FName ActionId, const FAcInputChord& Chord);
	/** #3698: two bindings on one chord conflict when both are mode-independent or their modes overlap. */
	ACBRIDGE_API bool CombatModesConflict(EAcInputCombatModes A, EAcInputCombatModes B);
	/** Whether an action with Modes runs in Current (a single mode bit); a mode-independent one always does. */
	ACBRIDGE_API bool RunsInCombatMode(EAcInputCombatModes Modes, EAcInputCombatModes Current);
	/** Retail's COMBAT_MODE value (1/2/4/8) as a mode; anything else (none read yet) is Peace. */
	ACBRIDGE_API EAcInputCombatModes CombatModeFromRetail(uint32 RetailCombatMode);

	/** A binding on the pressed key and the action it invokes. */
	struct FAcInputKeyCandidate
	{
		FAcInputChord Chord;
		EAcInputCombatModes CombatModes = EAcInputCombatModes::Any;
		FName ActionId = NAME_None;
	};
	/**
	 * #3698: Candidate is the binding a press of its key with Modifiers fires in combat mode Current, among SameKey
	 * (every binding on that key whose context overlaps it). Bindings that do not run in Current are left out; of the
	 * rest the most specific modifier chord wins (IsBestModifierMatch), and on a tie a mode-specific binding wins over
	 * a mode-independent one.
	 */
	ACBRIDGE_API bool WinsKeyPress(const FAcInputKeyCandidate& Candidate,
		TConstArrayView<FAcInputKeyCandidate> SameKey, const FModifierKeysState& Modifiers,
		EAcInputCombatModes Current);
	/** A binding that a mode-specific one layers over, in the modes where that one wins. */
	struct FAcInputLayeredBinding
	{
		FAcInputChord Chord;
		FName OverridingAction;
		EAcInputCombatModes Modes = EAcInputCombatModes::Any;
	};
	/** #3698: each of ActionId's chords in Bindings that a mode-specific action's same chord wins over, and where. */
	ACBRIDGE_API TArray<FAcInputLayeredBinding> FindLayeredBindings(
		const FAcInputBindingSet& Bindings, FName ActionId);
	/** #3698: the catalog's indexes in Settings > Controls order: by category, then catalog order within one. */
	ACBRIDGE_API const TArray<int32>& PresentationOrder();
	/** #3698: retail's keyboard power step (re/offsets/combat-bar.md): the desired power bar moves in sixths. */
	inline constexpr float CombatPowerKeyStep = 1.0f / 6.0f;
	/** The attack height (AcAttackHeight: 1 high, 2 medium, 3 low) a combat.attack_* action holds; 0 for any other. */
	ACBRIDGE_API int32 AttackHeightOfAction(FName ActionId);
	ACBRIDGE_API bool ValidateCatalog(FString& OutError);
	ACBRIDGE_API const TCHAR* DeviceName(EAcInputBindingDevice Device);
	ACBRIDGE_API const TCHAR* SlotName(EAcInputBindingSlot Slot);

	/** #2590 PR6: the spell bar's slot keys, `spell_bar.<tab>.<slot>`: twelve per retail spell tab, unbound by default. */
	inline constexpr int32 SpellBarSlotKeyTabs = 8;
	inline constexpr int32 SpellBarSlotKeysPerTab = 12;
	/** The slot key of Tab (0-7) and Slot (0-11), or NAME_None outside them. */
	ACBRIDGE_API FName SpellBarSlotKeyId(int32 Tab, int32 Slot);
	/** The tab (0-7) and slot (0-11) of a slot key; false for any other action. */
	ACBRIDGE_API bool ParseSpellBarSlotKey(FName ActionId, int32& OutTab, int32& OutSlot);

	/** #10577: a UI mod's hotkey is `mod.<mod>.<hotkey>`. */
	inline constexpr const TCHAR* ModActionPrefix = TEXT("mod.");

	/** #3698: retail's 18 item shortcut slots, `item_shortcut.1` to `item_shortcut.18`. */
	inline constexpr int32 ItemShortcutKeyCount = 18;

	/** #8569: the chat start actions, "/" and "@" (bound to AcInputKeys::TypedSlash / TypedAt by default). */
	inline const FName ChatStartSlashAction{TEXT("ui.chat_start_slash")};
	inline const FName ChatStartAtAction{TEXT("ui.chat_start_at")};
}
