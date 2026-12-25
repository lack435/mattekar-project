#pragma once

#include "AcBridgeReaderTypes.h"
#include "AcCharacterDomain.h"
#include "AcPreWorldCreationField.h"
#include "AcCore/AcCharacterGenerationDat.h"
#include "AcCore/AcClientRuleProfile.h"
#include "AcCore/AcDatContainer.h"

struct FAcNativeCharacterLook;

/** The native creator's local draft; the session and server own submission. */
class FAcPreWorldNativeCreation final
{
public:
	bool Open(const FString& Directory, bool bAllowExpansion, const AcCore::FClientRuleProfile& ClientRules);
	/** Apply the template's build only for a profession choice or a new heritage. */
	bool Apply(const AcPreWorldCreationProposal& Proposal, bool bChooseProfession);
	/** Random over one page's choices (the creator's per-page Random); false when nothing valid came up. */
	bool Randomize(EAcPreWorldCreationRandomScope Scope);
	/**
	 * A whole random character for the creator to open on, of Heritage where the server's random draw could give it. It
	 * wears no headgear: most of it hides the face.
	 */
	bool RandomizeFirst(uint32 Heritage);
	void CopyPresentation(FAcPreWorldCreationCatalogState& OutCatalog, FAcPreWorldCreationStateState& OutState) const;
	/** The draft's figure without its headgear, for choosing its hair; the draft keeps it. */
	void CopyBareHeaded(FAcPreWorldCreationStateState& OutState) const;
	/** How the draft's character looks, as the world will show it; false when the DATs cannot dress it. */
	bool CopyLook(FAcNativeCharacterLook& OutLook) const;
	bool BuildSubmission(const AcPreWorldCreationProposal& Proposal, AcCore::FCharacterCreation& OutChoice,
		FString& OutReason) const;
	/** What the server's own skill table says of a skill, or null for one it lacks. */
	const FAcCharacterCatalogEntry* FindSkillDefinition(uint32 SkillId) const { return SkillDefinitions.Find(SkillId); }

private:
	/** Heritage: the one to roll a character of; 0 for any. */
	bool Roll(EAcPreWorldCreationRandomScope Scope, uint32 Heritage);
	friend class FAcPreWorldNativeHeritageTemplateTest;
	friend class FAcPreWorldNativeRandomScopeTest;
	friend class FAcPreWorldNativeCustomDatTest;
	friend class FAcCharacterLeaveQuestionTest;
	bool Refit(AcCore::FCharacterCreation& InOutChoice, bool bResetBuild, bool bResetStartingArea) const;
	void BuildCatalog();
	void RandomizeFace(AcCore::FCharacterCreation& InOutChoice) const;
	void RandomizeClothing(AcCore::FCharacterCreation& InOutChoice) const;
	bool RandomizeProfession(AcCore::FCharacterCreation& InOutChoice) const;
	void RandomizeSkills(AcCore::FCharacterCreation& InOutChoice) const;
	bool RandomizePrimaryStartingArea(AcCore::FCharacterCreation& InOutChoice) const;
	void BuildPreview(const AcCore::FCharacterCreation& Of, FAcPreWorldCreationStateState& OutState) const;
	AcCore::FCharacterCreationRules Rules;
	AcCore::FClientRuleProfile ClientRules;
	AcCore::FDatContainer Portal;
	AcCore::FCharacterGenerationTables Tables;
	AcCore::FCharacterCreation Choice;
	FAcPreWorldCreationCatalogState Catalog;
	TMap<uint32, FAcCharacterCatalogEntry> SkillDefinitions;
	uint64 Generation = 0;
	uint64 StateGeneration = 0;
};
