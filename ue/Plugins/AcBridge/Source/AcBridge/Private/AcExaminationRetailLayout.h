#pragma once

#include "HAL/Platform.h"

/**
 * Retail's floating examination window (gmFloatyExaminationUI, layout 0x2100006B) and its pages;
 * re/wire/ui-examination.md. The gameplay layout places it as its EXAM window (AcRetailUiWindow::Examination).
 */
namespace AcExaminationRetail
{
	inline constexpr uint32 LayoutId = 0x2100006Bu;
	inline constexpr uint32 RootKey = 0x100005F2u;

	/** The displayed name over the pages, the close button and the title row it stands in. */
	inline constexpr uint32 DisplayedName = 0x1000012Du;
	inline constexpr uint32 CloseButton = 0x100005F3u;
	inline constexpr uint32 TitleDrag = 0x10000529u;

	/** The pages, one shown at a time: items, creatures and characters (one page, two headers), spells. */
	inline constexpr uint32 ItemPage = 0x1000012Eu;
	inline constexpr uint32 CreaturePage = 0x10000140u;
	inline constexpr uint32 SpellPage = 0x10000153u;

	/** The item page: its examine lines, the inscription with its signature, and the paper under them. */
	inline constexpr uint32 ItemText = 0x1000013Cu;
	inline constexpr uint32 InscriptionText = 0x1000013Eu;
	inline constexpr uint32 InscriptionSignature = 0x1000013Fu;
	inline constexpr uint32 InscriptionPaper = 0x10000137u;
	/** The inscription field's states: inscribed, and the prompt's (uninscribed). */
	inline constexpr uint32 InscribedState = 1u;
	inline constexpr uint32 UninscribedState = 0x10000050u;

	/**
	 * The creature and character page (BasicCreatureExamineUI): the level value, the creature's header (its type) or the
	 * character's (heritage, profession, PK status), the attributes list over the paper doll, the misc-info list and the
	 * allegiance name.
	 */
	inline constexpr uint32 LevelValue = 0x1000014Cu;
	inline constexpr uint32 CreatureHeader = 0x1000014Du;
	inline constexpr uint32 CreatureType = 0x1000014Eu;
	inline constexpr uint32 CharacterHeader = 0x1000014Fu;
	inline constexpr uint32 HeritageText = 0x10000150u;
	inline constexpr uint32 ProfessionText = 0x10000151u;
	inline constexpr uint32 PlayerKillerText = 0x10000152u;
	inline constexpr uint32 AllegianceText = 0x1000053Au;
	inline constexpr uint32 PaperDoll = 0x10000148u;
	inline constexpr uint32 AttributeList = 0x10000149u;
	inline constexpr uint32 MiscInfoList = 0x10000335u;
	/** The two lists' row templates, in the window's own layout, and a row's label and value. */
	inline constexpr uint32 AttributeRow = 0x10000166u;
	inline constexpr uint32 MiscInfoRow = 0x10000337u;
	inline constexpr uint32 RowLabel = 0x1000012Au;
	inline constexpr uint32 RowValue = 0x1000012Bu;

	/**
	 * The spell page (SpellExamineUI): the school text and the spell's icon over the mana, duration (on the mana's row)
	 * and range texts, the description with the component lines, and the formula's icons in a one-row list.
	 */
	inline constexpr uint32 SchoolText = 0x1000015Eu;
	inline constexpr uint32 SpellIcon = 0x1000015Fu;
	inline constexpr uint32 ManaText = 0x10000160u;
	inline constexpr uint32 DurationText = 0x10000161u;
	inline constexpr uint32 RangeText = 0x10000162u;
	inline constexpr uint32 SpellText = 0x10000163u;
	inline constexpr uint32 FormulaList = 0x1000032Du;
	/** A formula icon's row template, in the window's own layout, and its "not held" overlay. */
	inline constexpr uint32 FormulaRow = 0x1000032Eu;
	inline constexpr uint32 FormulaGhost = 0x10000330u;
	/** The formula list's layout spot in the page (m_componentListX), its top, and one icon's width (m_componentListW). */
	inline constexpr int32 FormulaListX = 134;
	inline constexpr int32 FormulaListY = 298;
	inline constexpr int32 FormulaIconSize = 32;
}
