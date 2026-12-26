#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "Kit/AcUiRichTooltip.h"
#include "Misc/Optional.h"

class UAcCharacterModel;
class UAcInventoryDomain;
class UAcMagicModel;
class UTexture2D;
struct FAcUiInventoryDetail;
struct FAcItemUse;
struct FAcUiInventoryItem;

/**
 * ADR 0046 P3-14c: the retail examine panel's lines for one item (re/offsets/item-examine-panel.md), in its
 * order and words: value and make, weapon, armor, spells and the enchantments on it, requirements and the rarer
 * properties. The Inventory's item tooltip lays them out in columns; the target frame's Details shows them in
 * one (#3173 follow-up: everything retail's examine pane shows). Each Append adds nothing it cannot say.
 */
namespace AcItemExamineLines
{
	// How many of the item's own spells, and of the enchantments on it, are named before "and N more".
	inline constexpr int32 MaxSpellRows = 8;
	inline constexpr int32 MaxEnchantmentRows = 6;

	/** What the lines read for one item, gathered once per build. */
	struct FContext
	{
		/** What the client holds of the item outside its appraisal (an Inventory or loot row; else only its Iid). */
		const FAcUiInventoryItem& Item;
		const FAcUiInventoryDetail* Detail = nullptr;
		/** The Pyreal's icon for the Value row, or null while the player holds none (#1915). */
		UTexture2D* PyrealIcon = nullptr;
		const UAcMagicModel* Magic = nullptr;
		const UAcCharacterModel* Character = nullptr;
		const UAcInventoryDomain* Domain = nullptr;
		/** Ctrl is held (or a full-detail preview, or the target frame's Details): each spell's description follows its row. */
		bool bFullDetail = false;
		/**
		 * In full detail, the most lines a spell's description takes at DescriptionMeasure (layout
		 * units; -1 whole), and how many listed spells from the top keep theirs (the item's own first,
		 * OwnListed of them, then the enchantments; -1 every one): the tooltip's DescriptionLineSteps.
		 */
		int32 DescriptionLines = -1;
		int32 DescriptionsKept = -1;
		int32 OwnListed = 0;
		float DescriptionMeasure = 0.0f;
		bool bRetailExamination = false;
		/**
		 * #7751: how many of the item's own spells, and of the enchantments on it, are listed before "and N more"
		 * (-1 every one). The target frame's Details list them all, as retail's examine panel does.
		 */
		int32 OwnSpellRowLimit = MaxSpellRows;
		int32 EnchantmentRowLimit = MaxEnchantmentRows;
		/**
		 * #7751: in full detail, where the descriptions go. Null (the default) puts each under its spell's row; else
		 * each listed spell's name and description go here instead, for the builder to place after everything else, so
		 * the spell list stays one line a spell. bOmitDescriptions shows none (the player's choice in Settings).
		 */
		FAcUiRichTooltipContent* SeparateDescriptions = nullptr;
		bool bOmitDescriptions = false;
	};

	/** One group of lines, and where a column may start inside it. */
	struct FLines
	{
		FAcUiRichTooltipContent Content;
		/**
		 * Lines inside the block a column may start at (each spell after the first, so a long list
		 * of spells, with their descriptions in full detail, can run on into the next column). Ascending.
		 */
		TArray<int32> BreakPoints;
	};

	/** Original View places these paragraphs away from the detailed spell and enchantment lists. */
	struct FRetailMagicParagraphs
	{
		FAcUiRichTooltipContent Summary;
		FAcUiRichTooltipContent Facts;
	};

	/** A protection's short label (the Armor block's heading says what they are): 0 Slashing .. 7 Nether, cold before fire. */
	FText ProtectionLabel(int32 Index);

	/**
	 * What the item is worth: the client's own record of it, which the server keeps current (#9637), else the
	 * appraisal's word, which is as old as the appraisal. Retail's examine panel shows its appraisal's. Unset: not known.
	 */
	TOptional<int32> CurrentValue(const FContext& Context);
	/**
	 * What the item weighs: the appraisal's word, but for a stack the client's own record, which follows its size
	 * (#9655). Retail's examine panel shows its appraisal's. Unset: not known.
	 */
	TOptional<int32> CurrentBurden(const FContext& Context);
	/** Value and burden, then its make: workmanship, material, gems, tinkering, set and ratings. Detail may be null. */
	void AppendBasics(const FContext& Context, FAcUiRichTooltipContent& Out);
	/** The weapon and caster lines (Detail required). */
	void AppendWeapon(const FContext& Context, FAcUiRichTooltipContent& Out);
	/** Armor level and a protection per damage type (Detail required); nothing at armor level 0. */
	void AppendArmor(const FContext& Context, FAcUiRichTooltipContent& Out);
	/**
	 * The item's own spells, its mana, spellcraft and mana cost; and the enchantments on it (Detail required).
	 * bOutHasDescription: a listed spell has a description full detail shows; bOutLeftOut: a step left one out.
	 * The retail page takes a short spell summary and magic facts separately from the detailed lists.
	 */
	void AppendMagic(const FContext& Context, FLines& SpellsBlock, FLines& EnchantmentsBlock, bool& bOutHasDescription,
		bool& bOutLeftOut, FRetailMagicParagraphs* OutRetailParagraphs = nullptr);
	/**
	 * #3832: how it is used, retail's first use lines (Detail required): its use text and destination, then (v163) a
	 * portal's restrictions; before Requirements.
	 */
	void AppendUsage(const FContext& Context, FAcUiRichTooltipContent& Out);
	/**
	 * #3832: the rest of retail's use lines, after Requirements (Detail required): what it restores, a healing kit's
	 * bonuses, capacity, pages, lock, a mana stone's charge, keys, uses remaining and its maker, in retail's order.
	 */
	void AppendUse(const FContext& Context, FAcUiRichTooltipContent& Out, bool bIncludeBookPageCount = true);
	/** The uses line can also be present on a failed appraisal. */
	void AppendRemainingUses(const FAcItemUse& Use, FAcUiRichTooltipContent& Out);
	/** #3832: retail's level restriction in a row's words ("Level 10 or greater"); empty without one. */
	FText LevelRestriction(const FAcItemUse& Use);
	/** v163: a character of Level falls outside the restriction (false without one). */
	bool IsOutsideLevelRestriction(const FAcItemUse& Use, int32 Level);
	/** What it takes to wield it and use its magic, and its item level (Detail required). */
	void AppendRequirements(const FContext& Context, FAcUiRichTooltipContent& Out);
	/** The rarer Properties lines, in full detail only (Detail required); bOutHasMore: there are some. */
	void AppendProperties(const FContext& Context, FAcUiRichTooltipContent& Out, bool& bOutHasMore);
}
