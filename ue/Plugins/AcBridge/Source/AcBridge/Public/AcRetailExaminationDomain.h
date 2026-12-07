#pragma once

#include "AcDomain.h"
#include "AcUiModel.h"
#include "Templates/SharedPointer.h"
#include "AcRetailExaminationDomain.generated.h"

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcBridgeSubsystem;
class UAcInscriptionDomain;
class UAcRetailWindowSurface;
struct FKeyEvent;
namespace AcOriginalView { class FPaperDoll; }

/**
 * #5403: retail's floating examination window (gmFloatyExaminationUI; re/wire/ui-examination.md) on Original View's
 * retail UI host, drawn from the player's DATs. An examine the player asks for (every Examine path sends the examine
 * verb through UAcBridgeInput) is the object the window waits on; the appraisal answering it fills the page for the
 * object and shows the window, and a later answer for the object shown fills it again without showing it. Any other
 * appraisal (the Inventory's background queue, the world tooltip's) leaves it alone. While it shows, a new selection is
 * examined in turn and no selection hides it; its close button hides it. An answer without a creature profile shows
 * the item page; one with a creature profile shows the creature page, or the character page when it is a character's
 * (FAcUiAppraisal::bCharacter). A spell examined (ExamineSpell: a spell slot's right press, or its pick in the examine
 * target mode) shows the spell page at once, filled from the installed spell table, until an object's examine is
 * answered. Registered after the UI model, the Inventory, the character, the world tooltip and the host it reads
 * (ADR 0010).
 */
UCLASS()
class ACBRIDGE_API UAcRetailExaminationDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** Whether the window shows (on the host, or would once it builds). */
	bool IsOpen() const { return bOpen; }
	/** The object the page shows, 0 for none. */
	int64 GetShownIid() const { return Shown.Iid; }
	/** The spell the spell page shows, 0 for none. */
	uint32 GetShownSpellId() const { return ShownSpellId; }
	/**
	 * gmExaminationUI::ExamineSpell: the spell page fills from the installed spell table and the window shows. An object
	 * examine waited on is dropped and the object shown forgotten; a later selection is examined as before.
	 */
	void ExamineSpell(uint32 SpellId);

private:
	friend class FAcRetailExaminationWindowTest;
	friend class FAcRetailExaminationInscriptionTest;
	friend class FAcRetailExaminationSpellPageTest;

	/** CM_Examine's answer, from the UI model: the page fills when it answers the examine or is the object shown. */
	UFUNCTION()
	void HandleAppraisal(const FAcUiAppraisal& Appraisal);
	/** RecvNotice_ExamineObject: a dispatched Examine replaces the object being waited on. */
	void HandleExamineRequested(uint32 ObjectId);
	void SetAwaitingIid(int64 ObjectId);
	/** RecvNotice_SelectionChanged: while the window shows, a new selection is examined and none hides it. */
	void FollowSelection(const FAcUiSelection& Selection);
	void Close();
	void Release();
	void HideWindow();
	void ClearPortrait();
	/** Builds the window from Appearance when it is new; false while it does not build. */
	bool EnsureWindow(const TSharedPtr<const IAcOriginalViewUiAppearance>& Appearance);
	UAcRetailWindowSurface* EnsureSurface();
	/** Shows the page for the appraisal shown (SetActiveExamineUI) and fills it and the title. */
	void SyncPage();
	/** The item page, from the appraisal shown and what the client holds of the object. */
	void SyncItemPage();
	UAcInscriptionDomain* GetInscriptionAuthority() const;
	bool HandleInscriptionPress(const FIntPoint& Pixel);
	bool HandleInscriptionCharacter(TCHAR Character);
	bool HandleInscriptionKey(const FKeyEvent& Event);
	void ReplaceInscriptionText(int32 Start, int32 Count, const FString& Insertion);
	void FinishInscription(bool bCommit);
	/** The creature or character page (BasicCreatureExamineUI and its two kinds) from the appraisal shown. */
	void SyncCreaturePage(bool bCharacter);
	void UpdatePortrait(const FAcFrameContextV2& Context);
	/** The spell page (SpellExamineUI::ExamineSpell, then UpdateComponents) for the spell shown. */
	void SyncSpellPage();
	void HandleButtonClicked(uint32 ElementId);

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiModel> UiModel = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> Surface = nullptr;
	TSharedPtr<IAcOriginalViewRetailWindow> Window;
	TSharedPtr<AcOriginalView::FPaperDoll> Portrait;
	/** The appearance the window was drawn from; a new one draws it again. */
	TWeakPtr<const IAcOriginalViewUiAppearance> WindowAppearance;
	/** The object an examine waits on (awaiting_appraisal_ID) and the one the page shows (current_appraisal_ID). */
	int64 AwaitingIid = 0;
	int64 CurrentIid = 0;
	/** The latest answer for CurrentIid. */
	FAcUiAppraisal Shown;
	/** The page's object changed: its lines start from the top again. */
	bool bNewObject = false;
	/** The lines the item page shows. */
	TArray<FString> ShownLines;
	int64 EditingInscriptionItem = 0;
	FString InscriptionDraft;
	int32 InscriptionCaret = 0;
	/** The spell the spell page shows (cur_spellid), 0 while an object's page shows; and its text's lines. */
	uint32 ShownSpellId = 0;
	TArray<FString> ShownSpellLines;
	/** The selection last seen, so a change is told. */
	int64 SeenSelectionIid = 0;
	bool bOpen = false;
};
