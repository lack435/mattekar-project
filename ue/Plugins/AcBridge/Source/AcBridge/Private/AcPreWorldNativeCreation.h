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
	/**
	 * Apply the template's build only for a profession choice or a new heritage. bMatched: a new heritage, whose dyes and
	 * hair are others, wears colours that go together too, until the player has chosen something of the look.
	 */
	bool Apply(const AcPreWorldCreationProposal& Proposal, bool bChooseProfession, bool bMatched = false);
	/**
	 * Random over one page's choices (the creator's per-page Random); false when nothing valid came up. bMatched: a whole
	 * look comes in colours that go together (AcPreWorldMatchedLook), where retail draws each from all it has.
	 */
	bool Randomize(EAcPreWorldCreationRandomScope Scope, bool bMatched = false);
	/**
	 * A whole random character for the creator to open on, in matched colours, of Heritage where the server's random draw could give it. It
	 * wears no headgear: most of it hides the face.
	 */
	bool RandomizeFirst(uint32 Heritage);
	void CopyPresentation(FAcPreWorldCreationCatalogState& OutCatalog, FAcPreWorldCreationStateState& OutState);
	/** The draft and its figure, without the catalog, which holds from Open on. */
	void CopyState(FAcPreWorldCreationStateState& OutState);
	/** The draft's figure without its headgear, for choosing its hair; the draft keeps it. */
	void CopyBareHeaded(FAcPreWorldCreationStateState& OutState) const;
	/** How the draft's character looks, as the world will show it; false when the DATs cannot dress it. */
	bool CopyLook(FAcNativeCharacterLook& OutLook) const;
	/** How large the draft's people stand, as the server makes them: an Empyrean man is 1.2 times his setup. */
	float GetBodyScale() const;
	bool BuildSubmission(const AcPreWorldCreationProposal& Proposal, AcCore::FCharacterCreation& OutChoice,
		FString& OutReason) const;
	/** What the server's own skill table says of a skill, or null for one it lacks. */
	const FAcCharacterCatalogEntry* FindSkillDefinition(uint32 SkillId) const { return SkillDefinitions.Find(SkillId); }
	/** The server's skill table lets a character train Bow, Sword or another weapon skill older than ACE's. */
	bool OffersOlderWeaponSkills() const;

private:
	/** Heritage: the one to roll a character of; 0 for any. */
	bool Roll(EAcPreWorldCreationRandomScope Scope, uint32 Heritage, bool bMatched);
	friend class FAcPreWorldNativeHeritageTemplateTest;
	friend class FAcPreWorldNativeRandomScopeTest;
	friend class FAcPreWorldNativeCustomDatTest;
	friend class FAcCharacterLeaveQuestionTest;
	friend class FAcPreWorldAttributeDragTest;
	/** The heritages the creator lists, in order, up to id Last. */
	TArray<uint32> FindOfferedHeritages(uint32 Last) const;
	/** One of them at random, of those the server's random draw covers; 0 for none. */
	uint32 DrawHeritage() const;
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
	/** The player has chosen something of the look since it was last rolled. */
	bool bLookChosen = false;
	FAcPreWorldCreationCatalogState Catalog;
	/** The figure last composed, and the choice it was composed of: composing reads the DATs, and most edits change no look. */
	FAcPreWorldCreationStateState Figure;
	AcCore::FCharacterCreation FigureChoice;
	TMap<uint32, FAcCharacterCatalogEntry> SkillDefinitions;
	uint64 Generation = 0;
	/** Moves with the figure alone: the stage dresses it again for a new one. */
	uint64 StateGeneration = 0;
};
