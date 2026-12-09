#pragma once

#include "AcBridgeReaderTypes.h"
#include "AcPreWorldCreationField.h"
#include "AcCore/AcCharacterGenerationDat.h"
#include "AcCore/AcClientRuleProfile.h"
#include "AcCore/AcDatContainer.h"

/** The native creator's local draft; the session and server own submission. */
class FAcPreWorldNativeCreation final
{
public:
	bool Open(const FString& Directory, bool bAllowExpansion, const AcCore::FClientRuleProfile& ClientRules);
	/** Apply the template's build only for a profession choice or a new heritage. */
	bool Apply(const AcPreWorldCreationProposal& Proposal, bool bChooseProfession);
	/** Random over one page's choices (the creator's per-page Random); false when nothing valid came up. */
	bool Randomize(EAcPreWorldCreationRandomScope Scope);
	void CopyPresentation(FAcPreWorldCreationCatalogState& OutCatalog, FAcPreWorldCreationStateState& OutState) const;
	bool BuildSubmission(const AcPreWorldCreationProposal& Proposal, AcCore::FCharacterCreation& OutChoice,
		FString& OutReason) const;

private:
	friend class FAcPreWorldNativeHeritageTemplateTest;
	friend class FAcPreWorldNativeRandomScopeTest;
	bool Refit(AcCore::FCharacterCreation& InOutChoice, bool bResetBuild, bool bResetStartingArea) const;
	void BuildCatalog();
	void RandomizeFace(AcCore::FCharacterCreation& InOutChoice) const;
	bool RandomizeClothing(AcCore::FCharacterCreation& InOutChoice) const;
	bool RandomizeProfession(AcCore::FCharacterCreation& InOutChoice) const;
	void RandomizeSkills(AcCore::FCharacterCreation& InOutChoice) const;
	bool RandomizePrimaryStartingArea(AcCore::FCharacterCreation& InOutChoice) const;
	void BuildPreview(FAcPreWorldCreationStateState& OutState) const;
	AcCore::FCharacterCreationRules Rules;
	AcCore::FClientRuleProfile ClientRules;
	AcCore::FDatContainer Portal;
	AcCore::FCharacterGenerationTables Tables;
	AcCore::FCharacterCreation Choice;
	FAcPreWorldCreationCatalogState Catalog;
	uint64 Generation = 0;
	uint64 StateGeneration = 0;
};
