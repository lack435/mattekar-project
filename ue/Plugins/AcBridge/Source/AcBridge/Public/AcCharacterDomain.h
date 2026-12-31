#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcBridgeReaderTypes.h"
#include "AcCharacterModel.h"
#include "AcProgressRateTracker.h"
#include "Templates/SubclassOf.h"
#include "AcCharacterDomain.generated.h"

class UAcBridgeSubsystem;
class UAcCharacterSheetWidget;
class UAcExperienceBarWidget;
class UAcTitleModel;
class UAcHousingModel;
class UAcCharacterOperationController;
class UAcNotificationsDomain;
class UAcRetailCharacterPages;

struct FAcCharacterCatalogEntry
{
	FString Name;
	FString Description;
	FString CategoryName;
	uint32 Category = 0;
	uint32 Attribute1 = 0;
	uint32 Attribute2 = 0;
	/** A skill's formula (retail's SkillFormula): (FormulaX * Attribute1 + FormulaY * Attribute2 + FormulaW) / FormulaDivisor. */
	uint32 FormulaW = 0;
	uint32 FormulaX = 0;
	uint32 FormulaY = 0;
	uint32 FormulaDivisor = 0;
	/** A skill's lowest level that has a score (the DAT's MinLevel: 2 when it is unusable untrained). */
	uint32 MinimumLevel = 0;
	uint32 MaximumRank = 0;
};

struct FAcCharacterPendingOperation
{
	bool bActive = false;
	bool bHasSucceededTerminal = false;
	uint64 RequestId = 0;
	uint32 RequestSeq = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint64 SubmittedGeneration = 0;
	uint64 ObservedGeneration = 0;
	uint32 Operation = 0;
	EAcCharacterAdvancementTarget Target =
		EAcCharacterAdvancementTarget::None;
	uint32 TargetId = 0;
	uint32 BeforeValue = 0;
	uint32 AdvancementClass = 0;
	uint64 ExactCost = 0;
	uint64 BeforeInvestedXp = 0;
	// A quarantined operation's bounded pause: past this (FPlatformTime seconds) raising resumes (#8679).
	double QuarantineExpiresAtSeconds = 0.0;
};

struct FAcCharacterTrainProposal
{
	bool bActive = false;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint64 Generation = 0;
	uint32 SkillId = 0;
	uint32 ExpectedBaseValue = 0;
	uint32 ExpectedEffectiveValue = 0;
	uint32 ExpectedAdvancementClass = 0;
	uint32 ExactCreditCost = 0;
	uint32 AvailableSkillCredits = 0;
	double ExpiresAtSeconds = 0.0;
	FString SkillName;
};

/** ADR 0018 character snapshot, static catalog, and immutable model domain. */
class UAcUiWindowManager;

UCLASS(Config = Game, DefaultConfig)
class ACBRIDGE_API UAcCharacterDomain : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	/**
	 * ADR 0046 P2: register this domain's window hooks with the window manager (Initialize
	 * calls it; public so a test can register them without a bridge).
	 */
	void RegisterWindowHooks(UAcUiWindowManager& WindowManager);
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	UAcCharacterModel* GetModel() const { return Model; }
	/**
	 * Who the character is, as the sheet's header shows it: the name, "Male Sho" with the current title, and the
	 * player killer status; each part empty while nothing has said it. Read when asked, from the domains that know.
	 */
	struct FAcCharacterSheetIdentity GetSheetIdentity() const;
	/**
	 * Retail's Character Information facts (birth, time played, deaths, enlightenment, resistances, innate attributes,
	 * chess, fishing, masteries, burden) from the player qualities and inventory burden. False when qualities have not
	 * arrived yet.
	 */
	bool GetCharacterInformation(struct FAcCharacterInformation& OutInformation) const;
	UAcTitleModel* GetTitleModel() const;
	UAcHousingModel* GetHousingModel() const;
	bool CanRequestRaise(
		EAcCharacterAdvancementTarget Target, int32 TargetId, bool bRaise10,
		FString& OutReason) const;
	bool RequestRaise(
		EAcCharacterAdvancementTarget Target, int32 TargetId, bool bRaise10);
	bool CanRequestTrain(int32 SkillId, FString& OutReason) const;
	/** Creates the opaque proposal and opens confirmation; never dispatches. */
	bool RequestTrain(int32 SkillId);
	bool IsTrainConfirmationPending() const;
	uint32 GetTrainProposalSkillId() const;
	/**
	 * MCP live-proof seam: answers the sheet's pending training prompt as its
	 * Train or Cancel button does. It cannot create or submit a proposal directly.
	 */
	bool ActivateTrainConfirmationForDiagnostic(bool bConfirm);
	/** Live-proof seam: selects an earned row and activates the visible title button. */
	bool ActivateSetTitleForDiagnostic(int32 TitleId);
	bool HasDiagnosticOperationResult() const;
	uint32 GetDiagnosticOperation() const;
	uint32 GetDiagnosticTerminalState() const;
	uint32 GetDiagnosticAfterValue() const;
	bool IsCharacterSheetPresent() const { return CharacterSheetWidget != nullptr; }
	bool IsCharacterSheetVisible() const;
	/** #8746: true while the native Character sheet is visible on screen and showing its Cantrips tab. */
	bool IsCantripsPageShown() const;
	/** #8746: resolve a spell icon texture at the player's rendition through the Magic domain. */
	class UTexture2D* ResolveSpellIcon(uint32 IconId) const;
	uint64 GetSpellIconResidencyGeneration() const;
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Character")
	void SetCharacterSheetVisible(bool bVisible);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Character")
	void ToggleCharacterSheet();
	/**
	 * Open the sheet on a tab exactly as a tab click does (selection and search untouched).
	 * False when the sheet does not exist or the tab is out of range.
	 */
	bool ShowCharacterSheetTab(int32 Tab);
	/** #3698: a tab's own key: opens the sheet at Tab, or closes it when it already shows that tab. */
	void ToggleCharacterSheetTab(int32 Tab);
	int32 GetCharacterSheetTab() const;
	int32 GetCharacterSheetVisibleRows() const;
	int32 GetCharacterSheetSelectedRow() const;
	FString GetCharacterSheetSearchText() const;
	FString GetResolvedCharacterSheetClassPath() const;
	uint64 GetSnapshotApplyCount() const { return SnapshotApplyCount; }
	uint64 GetCharacterSheetContentRebuildCount() const;
	FVector2D GetCharacterSheetFrameSize() const;
	bool ConfigureCharacterSheetDiagnostic(
		bool bVisible, int32 Tab, const FString& SearchText);
	/** #8324: what the character earned this session and how fast (the experience bar's tooltip). */
	FAcProgressRates GetProgressRates() const;
	/** #8324: the bar's "Reset tracking": the session starts over now. */
	void ResetProgressTracking();
	/**
	 * #8324: post the session's summary (AcExperienceProgress::BuildReport) to the fellowship's channel (else the
	 * allegiance's), as the plugin trackers' report did. False when nothing could be sent (no character or no chat).
	 */
	bool ReportProgress(bool bFellowship);
	/** A skill's catalog definition (ADR 0018), or null when the catalog did not load or has no such skill. */
	const FAcCharacterCatalogEntry* FindSkillDefinition(uint32 SkillId) const
	{
		return bCatalogValid ? SkillDefinitions.Find(SkillId) : nullptr;
	}
	/** An attribute's name and description by its id (1 Strength .. 6 Self); null when unknown. */
	const FAcCharacterCatalogEntry* FindAttributeDefinition(uint32 AttributeId) const
	{
		return bCatalogValid ? PrimaryDefinitions.Find(AttributeId) : nullptr;
	}

private:
	friend class UAcCharacterSheetWidget;
	friend class UAcCharacterOperationController;
	friend class UAcRetailCharacterPages;
	/** Automation tests give the domain a model without a bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;

	bool LoadCatalog();
	void ApplySnapshot(const struct FAcCharacterSnapshotState& Snapshot);
	FAcCharacterCatalogEntry StatDefinition(uint32 Kind, uint32 Id) const;
	void EnsureCharacterSheet();
	void TeardownCharacterSheet();
	/** #2624: the HUD's experience bar, present in world (it hides itself while the model is not valid). */
	void EnsureExperienceBar();
	void TeardownExperienceBar();
	void HandleToggleKey();
	TSubclassOf<UAcCharacterSheetWidget> ResolveCharacterSheetClass();
	// Advancement operation surface: thin delegators to the owned UAcCharacterOperationController
	// (the raise/train/reconcile state machine lives there). ConfirmTrainProposal / CancelTrainProposal
	// keep their private, friend-reachable identity so the character-sheet widget calls them unchanged.
	bool ConfirmTrainProposal();
	void CancelTrainProposal(
		const FString& Message, bool bSetOperationState = true);

	UPROPERTY(EditAnywhere, Config, Category = "Mattekar|UI")
	TSoftClassPtr<UAcCharacterSheetWidget> CharacterSheetWidgetClass;
	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem;
	UPROPERTY(Transient) TObjectPtr<UAcCharacterModel> Model;
	UPROPERTY(Transient) TObjectPtr<UAcCharacterSheetWidget> CharacterSheetWidget;
	UPROPERTY(Transient) TObjectPtr<UAcRetailCharacterPages> RetailPages = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcExperienceBarWidget> ExperienceBar = nullptr;
	/** Where what came of a raise or a train is said (#2533: centre-screen, so the sheet never moves). */
	UPROPERTY(Transient) TObjectPtr<UAcNotificationsDomain> Notifications = nullptr;
	UPROPERTY(Transient) TSubclassOf<UAcCharacterSheetWidget> ResolvedCharacterSheetClass;
	/** Owned advancement operation controller: the raise/train optimistic-op + reconcile state machine
	 *  (pending/quarantined ops, the train proposal, result read/ack + diagnostic mirror). The public
	 *  advancement methods delegate here; TickDomain / ApplySnapshot / OnBridgeLost drive it through
	 *  its lifecycle hooks. */
	UPROPERTY(Transient) TObjectPtr<UAcCharacterOperationController> OperationController;
	TMap<uint32, FAcCharacterCatalogEntry> PrimaryDefinitions;
	TMap<uint32, FAcCharacterCatalogEntry> VitalDefinitions;
	TMap<uint32, FAcCharacterCatalogEntry> SkillDefinitions;
	TMap<uint32, FAcCharacterCatalogEntry> AugmentationDefinitions;
	TArray<uint32> AugmentationOrder;
	TArray<int64> LevelThresholds;
	/** #8324: the session's XP and luminance gains, observed each tick (also in Original View, which has no bar). */
	FAcProgressRateTracker ProgressTracker;
	uint32 LastCharacterSeq = 0;
	/** v107 (#1926): the last buff-split tail read, attached to the model when it matches. */
	uint32 LastBuffSplitSeq = 0;
	FAcCharacterBuffSplitState LatestBuffSplit;
	uint32 PresentedWriterPid = 0;
	uint32 PresentedPlayerEpoch = 0;
	uint32 PresentedPlayerIid = 0;
	uint64 PresentedCharacterGeneration = 0;
	bool bPresentedFromCore = false;
	uint64 SnapshotApplyCount = 0;
	bool bCharacterSheetClassResolved = false;
	bool bCatalogValid = false;
};
