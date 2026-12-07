#pragma once

#include "CoreTypes.h"
#include "Math/UnrealMathUtility.h"

class IAcOriginalViewRetailWindow;
struct FAcUiSelection;

/**
 * #5387: the element ids of retail's floating toolbar (layout 0x21000070, classic_floatytoolbar; re/wire/ui-toolbar.md).
 * Inside its 5-pixel frame stands the whole of classic_toolbar (0x21000016), whose ids these are.
 */
namespace AcToolbarRetail
{
	inline constexpr uint32 LayoutId = 0x21000070u;
	inline constexpr uint32 RootKey = 0x10000602u;

	/** The combat-mode buttons, one shown at a time; the missile button's text is the ammo count. */
	inline constexpr uint32 PeaceButton = 0x10000192u;
	inline constexpr uint32 MeleeButton = 0x10000193u;
	inline constexpr uint32 MissileButton = 0x10000194u;
	inline constexpr uint32 MagicButton = 0x10000195u;

	/** The panel strip and the Inventory button: toggle buttons whose on image follows their panel. */
	inline constexpr uint32 SocialButton = 0x10000197u;
	inline constexpr uint32 SpellbookButton = 0x10000198u;
	inline constexpr uint32 SkillsButton = 0x10000199u;
	inline constexpr uint32 QuestButton = 0x1000055Au;
	inline constexpr uint32 WorldButton = 0x1000019Au;
	inline constexpr uint32 OptionsButton = 0x1000019Bu;
	inline constexpr uint32 InventoryButton = 0x100001B1u;
	/** The Inventory button's drag mark and the item-slot drag states it and the shortcuts show. */
	inline constexpr uint32 BackpackDragMark = 0x1000046Cu;
	inline constexpr uint32 DragNormalState = 0x1000003Fu;
	inline constexpr uint32 DragAcceptState = 0x10000040u;
	inline constexpr uint32 DragDropInState = 0x10000046u;

	inline constexpr uint32 UseButton = 0x1000019Du;
	inline constexpr uint32 ExamineButton = 0x100001A5u;

	/** The selected-object field and what it holds. */
	inline constexpr uint32 SelectedField = 0x1000019Eu;
	inline constexpr uint32 SelectedName = 0x1000019Fu;
	/** The field's overlay, its image chosen by the field's state. */
	inline constexpr uint32 FieldOverlay = 0x100001A0u;
	inline constexpr uint32 HealthMeter = 0x100001A1u;
	inline constexpr uint32 ManaMeter = 0x100001A2u;
	inline constexpr uint32 StackEntry = 0x100001A3u;
	inline constexpr uint32 StackSlider = 0x100001A4u;
	/** The stack slider's thumb width (its track is the slider's 90 pixels). */
	inline constexpr int32 StackSliderThumbWidth = 16;
	/** The field's named states (ObjectSelected, StackedItemSelected); 0 returns it to its embedded state. */
	inline constexpr uint32 ObjectSelectedState = 0x1000000Bu;
	inline constexpr uint32 StackedItemSelectedState = 0x1000000Cu;
	/** A button's normal and ghosted states. */
	inline constexpr uint32 NormalState = 0x01u;
	inline constexpr uint32 GhostedState = 0x0Du;

	/** HandleSelectionChanged, for a resolved selection (re/wire/ui-toolbar.md). */
	inline constexpr bool IsUseGhosted(uint32 ItemType, uint32 Useability, uint32 CombatUse)
	{
		constexpr uint32 Wearable = 0x2u | 0x4u | 0x8u;
		constexpr uint32 CannotUse = 0x1u;
		return CombatUse == 0u && (ItemType & Wearable) == 0u && (Useability & CannotUse) != 0u;
	}

	/**
	 * The meters of a selected object that is not a stack (re/wire/ui-toolbar.md, "Meters"): RecvNotice_UpdateObjectHealth
	 * shows the health meter at the selection's health once it is known, RecvNotice_UpdateItemMana the mana meter at its
	 * item's mana once a query about it succeeded. A meter covers the whole field, so the overlay shows only without one
	 * (Draw order). Defined in AcRetailToolbarDomain.cpp.
	 */
	void ShowObjectMeters(IAcOriginalViewRetailWindow& Window, const FAcUiSelection& Selection);

	/**
	 * The split box's slider move (ListenToElementMessage): with the thumb at Position (0 at the left, 1 at
	 * the right) the slider's value is trunc(Position * 1000), and the split of a stack of Stack is
	 * 1 - trunc(value * Stack * -0.001) within [1, Stack]: one more than the slider's share.
	 */
	inline int32 SplitFromSlider(float Position, int32 Stack)
	{
		const int32 Value = static_cast<int32>(FMath::Clamp(Position, 0.0f, 1.0f) * 1000.0f);
		const int64 Split = 1 - static_cast<int64>(static_cast<double>(Value) * static_cast<double>(Stack) * -0.001);
		return static_cast<int32>(FMath::Clamp<int64>(Split, 1, FMath::Max(1, Stack)));
	}

	/**
	 * The split box losing focus (ListenToElementMessage): its text read as wcstoul reads it (the leading digits; 0 for
	 * none, the largest 32-bit value past it), within [1, Stack].
	 */
	inline int32 SplitFromText(const TCHAR* Text, int32 Stack)
	{
		uint64 Value = 0;
		for (; *Text >= TEXT('0') && *Text <= TEXT('9'); ++Text)
		{
			Value = FMath::Min<uint64>(Value * 10u + static_cast<uint64>(*Text - TEXT('0')), 0xFFFFFFFFull);
		}
		return static_cast<int32>(FMath::Clamp<uint64>(Value, 1u, static_cast<uint64>(FMath::Max(1, Stack))));
	}

	/** The most digits the split box takes (a 32-bit count). */
	inline constexpr int32 SplitEntryMaxDigits = 10;

	/** The 18 shortcut lists, one slot each, in slot order (InitShortcutArray): row 1, then row 2. */
	inline constexpr uint32 ShortcutLists[18] = {
		0x100001A7u, 0x100001A8u, 0x100001A9u, 0x100001AAu, 0x100001ABu, 0x100001ACu, 0x100001ADu, 0x100001AEu,
		0x100001AFu, 0x100006B7u, 0x100006B8u, 0x100006B9u, 0x100006BAu, 0x100006BBu, 0x100006BCu, 0x100006BDu,
		0x100006BEu, 0x100006BFu};

	/** Retail's combat modes (CombatMode). */
	inline constexpr uint32 NonCombatMode = 1u;
	inline constexpr uint32 MeleeMode = 2u;
	inline constexpr uint32 MissileMode = 4u;
	inline constexpr uint32 MagicMode = 8u;

	/** The wield locations the ammo count reads (MISSILE_WEAPON_LOC, MISSILE_AMMO_LOC). */
	inline constexpr uint32 MissileWeaponLocation = 0x400000u;
	inline constexpr uint32 MissileAmmoLocation = 0x800000u;

	/**
	 * GetFirstEmptyShortcutToTheRightOf: the first empty slot after Slot, else from slot 0 up to and including Slot;
	 * INDEX_NONE when every slot is taken.
	 */
	template <typename IsEmptyType>
	int32 FindFirstEmptyToTheRight(int32 Slot, int32 Count, IsEmptyType IsEmpty)
	{
		for (int32 Index = Slot + 1; Index < Count; ++Index)
		{
			if (IsEmpty(Index))
			{
				return Index;
			}
		}
		for (int32 Index = 0; Index <= Slot && Index < Count; ++Index)
		{
			if (IsEmpty(Index))
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}
}
