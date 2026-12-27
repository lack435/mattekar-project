#pragma once

#include "AcPreWorldCreationSkills.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

class UAcPreWorldDomain;
struct FAcCharacterCatalogEntry;

/** One skill the creator offers: what its row, its buttons and the words about it read. */
struct FAcPreWorldSkillLine
{
	int32 SkillId = 0;
	FString Name;
	uint32 Level = 0u;
	AcPreWorldCreationSkills::ESection Section = AcPreWorldCreationSkills::ESection::Hidden;
	const FAcCharacterCatalogEntry* Definition = nullptr;
	/** The step down's refund and the step up's cost (UnavailableStepCost or more: it cannot go there). */
	int32 LowerRefund = 0;
	int32 RaiseCost = 0;
	/** Held at trained: training it is free (AcPreWorldCreationStep::SkillFloor). */
	bool bLocked = false;
	/** The heritage's own entry is what makes it free (Arcane Lore), not the skill's base cost (Run). */
	bool bHeritageTrains = false;
};

/** What both of the creator's skills pages say of the presented draft's skills (#2155, #9476). */
namespace AcPreWorldSkillLines
{
	/** The skills the presented draft offers, in their sections and by name. */
	TArray<FAcPreWorldSkillLine> Gather(const UAcPreWorldDomain& Domain);
	/** Retail's formula line: "(Focus + Self) / 4", "(2 x Coordination + Quickness) / 3", "Focus / 3". */
	FText Formula(const FAcCharacterCatalogEntry& Definition);
	/** Why a raise is off, from the draft alone; empty when it is simply as high as it goes. */
	FText RaiseReason(const FAcPreWorldSkillLine& Line, int32 Remaining);
	/** Why a skill held at trained cannot be lowered. */
	FText LockedReason(const FAcPreWorldSkillLine& Line);
}
