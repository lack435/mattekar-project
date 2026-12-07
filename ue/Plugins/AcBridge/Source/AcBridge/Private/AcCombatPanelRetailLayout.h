#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"

struct FAcOriginalViewItemSlot;
struct FAcUiActionBarState;

/**
 * Retail's floating combat panel (layout 0x21000073) with its spellcasting and combat pages, and the floating power bar
 * (layout 0x21000072); re/wire/ui-combat-panel.md.
 */
namespace AcCombatPanelRetail
{
	inline constexpr uint32 LayoutId = 0x21000073u;
	inline constexpr uint32 RootKey = 0x100006A4u;

	/** The pages, one shown at a time: gmCombatUI (melee and missile) and gmSpellcastingUI (magic). */
	inline constexpr uint32 CombatPage = 0x1000005Cu;
	inline constexpr uint32 SpellPage = 0x10000061u;

	/** gmSpellcastingUI: the spell name, the eight tabs and their banks, and the cast button. */
	inline constexpr uint32 SpellName = 0x1000048Bu;
	inline constexpr uint32 Tabs[] = {0x100000A3u, 0x100000A4u, 0x100000A5u, 0x100000A6u, 0x100000A7u, 0x100000A8u,
		0x100000A9u, 0x100005C2u};
	inline constexpr uint32 Banks[] = {0x100000AAu, 0x100000ABu, 0x100000ACu, 0x100000ADu, 0x100000AEu, 0x100000AFu,
		0x100000B0u, 0x100005C3u};
	/** Each bank's spell list (one id in every bank: the host fills the first bank's with the open tab's spells). */
	inline constexpr uint32 SpellList = 0x100000B6u;
	inline constexpr uint32 EndowmentIcon = 0x100000B1u;
	inline constexpr uint32 EndowmentUnderlay = 0x10000452u;
	inline constexpr uint32 EndowmentOverlay = 0x10000453u;
	inline constexpr uint32 EndowmentSelected = 0x10000454u;
	inline constexpr uint32 CastButton = 0x100000B2u;
	/** UIElement_Panel's tab states: the open tab, the others. */
	inline constexpr uint32 TabOpenState = 0x0Cu;
	inline constexpr uint32 TabClosedState = 0x0Bu;
	/** The number overlay covers at most nine places. */
	inline constexpr int32 NumberedSpells = 9;

	/** Saved favorites get the initial badges. A shortcut refresh also numbers empty places (#6779). */
	TArray<FAcOriginalViewItemSlot> BuildFavoriteSlots(const FAcUiActionBarState& Bar, bool bNumberEmptyPlaces);

	/** gmCombatUI: its stance states, the power slider and meter, the recklessness band and the attack buttons. */
	inline constexpr uint32 MeleeState = 0x10000003u;
	inline constexpr uint32 MissileState = 0x10000004u;
	inline constexpr uint32 PowerLabel = 0x10000052u;
	inline constexpr uint32 PowerSlider = 0x1000004Fu;
	inline constexpr uint32 PowerMeter = 0x10000050u;
	inline constexpr uint32 RecklessnessBand = 0x100005EFu;
	inline constexpr uint32 RepeatAttacks = 0x10000053u;
	inline constexpr uint32 AutoTarget = 0x10000054u;
	inline constexpr uint32 KeepTargetInView = 0x10000055u;
	inline constexpr uint32 OptionStringTable = 0x10000003u;
	inline constexpr uint32 HighAttack = 0x10000057u;
	inline constexpr uint32 MediumAttack = 0x10000058u;
	inline constexpr uint32 LowAttack = 0x10000059u;
	/** The slider's thumb (its child 1) is this wide. */
	inline constexpr int32 SliderThumbWidth = 12;

	/** The floating power bar (gmPowerbarUI): its meter, its text and its states by the power bar's mode. */
	inline constexpr uint32 PowerBarLayoutId = 0x21000072u;
	inline constexpr uint32 PowerBarRootKey = 0x10000612u;
	inline constexpr uint32 PowerBarMeter = 0x10000034u;
	inline constexpr uint32 PowerBarRecklessnessBand = 0x100005EEu;
	inline constexpr uint32 PowerBarJumpState = 0x10000042u;
	inline constexpr uint32 PowerBarMeleeState = 0x10000043u;
	inline constexpr uint32 PowerBarMissileState = 0x10000044u;

	/** The Recklessness skill: the band shows when it is trained or specialized. */
	inline constexpr int32 RecklessnessSkill = 0x32;
}
