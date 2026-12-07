#pragma once

#include "AcBridgeReaderTypes.h"

/**
 * The character creator's credit prediction (ADR 0020 "Optimistic draft"): what a draft costs, from the
 * client's own catalog costs, so a choice can answer at once and refuse a step the credits cannot pay for
 * as retail does. Pure over the catalog and the client's echo. The echo stays the truth: a prediction is
 * a delta from the echo's own remaining credits, and the echo replaces it when it arrives.
 *
 * Skill levels follow the proposal: 0 unavailable, 1 untrained, 2 trained, 3 specialized.
 */
namespace AcPreWorldCreationCredits
{
	/** A skill's cost to train, and its total cost to specialize (training included). */
	struct FSkillCosts
	{
		int32 Train = 0;
		int32 SpecTotal = 0;
	};

	/** A step of this many credits or more is unavailable (retail's sentinel). */
	constexpr int32 UnavailableStepCost = 999;

	/**
	 * A skill's costs for a heritage: the heritage's own entry first (value0 the trained cost, value1 the
	 * specialized total), else the skill's base catalog option. Zero for a skill the catalog does not list.
	 */
	FSkillCosts SkillCosts(const FAcPreWorldCreationCatalogState& Catalog, uint32 HeritageKey, uint32 SkillId);

	/** What holding a skill at Level costs: nothing untrained, Train trained, SpecTotal specialized. */
	int32 SkillLevelCost(const FSkillCosts& Costs, uint32 Level);

	/** The credits one level step of a skill from FromLevel to ToLevel costs (negative refunds). */
	int32 SkillStepCost(const FSkillCosts& Costs, uint32 FromLevel, uint32 ToLevel);

	/** The skill credits Draft would leave: the echo's remaining, less what Draft's skills cost beyond the echo's. */
	int32 PredictedRemainingSkillCredits(const FAcPreWorldCreationCatalogState& Catalog,
		const FAcPreWorldCreationStateState& State, const AcPreWorldCreationProposal& Draft);

	/** The attribute credits Draft would leave: the echo's remaining, less Draft's attribute points beyond the echo's. */
	int32 PredictedRemainingAttributeCredits(
		const FAcPreWorldCreationStateState& State, const AcPreWorldCreationProposal& Draft);

	/**
	 * Whether the credits can pay for moving from Current to Next: false when Next spends more than Current and
	 * leaves a negative prediction, or when a skill step costs UnavailableStepCost or more. A step that spends
	 * less is always affordable, so a short draft can still be walked back.
	 */
	bool IsAffordable(const FAcPreWorldCreationCatalogState& Catalog, const FAcPreWorldCreationStateState& State,
		const AcPreWorldCreationProposal& Current, const AcPreWorldCreationProposal& Next);

	/**
	 * Drag attribute Index toward Wanted as the creator's slider does (re/wire/original-view-character-creation.md
	 * "Attribute sliders and locks"): a rise stops where every unlocked other attribute would be at 10, and any
	 * excess over Total comes off the unlocked others one point at a time, round-robin in screen order from
	 * InOutNext, which then names the attribute after the last one lowered. Locked holds one bit per attribute.
	 * False (nothing changed) when the value stays.
	 */
	bool DragAttribute(AcPreWorldCreationProposal& InOutDraft, int32 Total, int32 Index, int32 Wanted, uint8 Locked,
		int32& InOutNext);
}
