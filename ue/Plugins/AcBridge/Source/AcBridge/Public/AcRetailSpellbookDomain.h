#pragma once

#include "AcDomain.h"
#include "Templates/SharedPointer.h"
#include "AcRetailSpellbookDomain.generated.h"

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcBridgeSubsystem;
class UAcRetailDialogSurface;
class UAcRetailWindowSurface;
class UDragDropOperation;
struct FKeyEvent;
struct FAcMagicSpellValue;

/**
 * #5403: retail's spellbook (the panels window's page 13, gmSpellbookUI; re/wire/ui-spellbook.md) on Original View's
 * retail UI host, drawn from the player's DATs and the learned spells the Magic model holds. The page lists the learned
 * spells in display order through the spellbook filter word, with its school and level check boxes; a press selects a
 * spell, a double-click adds it to the open spell bar tab, and Delete asks before forgetting it. The Magic window's
 * open, close and toggle reach it while the host shows retail's UI (UAcMagicDomain), and it shows as the panels window's
 * page (UAcRetailUiDomain::HostPanelPage). Registered after the Magic and action bar domains it reads (ADR 0010).
 */
UCLASS()
class ACBRIDGE_API UAcRetailSpellbookDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** Whether retail's spellbook is open (in Original View; the Mattekar Magic window keeps its own state). */
	bool IsOpen() const { return bOpen; }
	void SetOpen(bool bInOpen);
	/**
	 * Retail's F5 / F6 (re/wire/ui-spellbook.md, "The F5 and F6 keys"): opens the page on the tab, switches to it when the
	 * page shows the other, and closes the page when that tab is already showing.
	 */
	void ToggleTab(bool bComponents);
	bool IsComponentsTabShown() const { return bComponentsTab; }

private:
	friend class FAcRetailSpellbookComponentInputTest;
	friend class FAcRetailSpellbookDragIdentityTest;
	friend class FAcRetailSpellbookFilterBoxesTest;
	void Release();
	UAcRetailWindowSurface* EnsureSurfaceOrNull();
	void SyncSpellbook();
	void SyncComponents(const IAcOriginalViewUiAppearance& Appearance);
	void SelectComponent(int32 Row);
	bool BeginComponentEdit(uint32 ListId, int32 Row, const FIntPoint& Pixel);
	bool EditComponentCharacter(TCHAR Character);
	bool EditComponentKey(const FKeyEvent& Event);
	void FinishComponentEdit(bool bCommit);
	void SwitchTab(bool bShowComponents);
	void SyncDeleteQuestion(const IAcOriginalViewUiAppearance& Appearance);
	/** IsFilteredOut: a spell shows when the filter word has both its school's bit and its level's. */
	static bool IsShown(const FAcMagicSpellValue& Spell, uint32 Filters);
	void HandleButton(uint32 ElementId);
	/** Whether a tab or other control of the page took the press. */
	bool HandlePressed(const FIntPoint& Pixel);
	void HandleSlotPressed(uint32 ListId, int32 Index);
	void HandleSlotDoubleClicked(uint32 ListId, int32 Index);
	int64 TakePressedSpellForDrag(uint32 ListId, int32 Index);
	UDragDropOperation* BeginSpellDrag(uint32 ListId, int32 Index);
	/** The list's examine message (a right press) on a spell's row examines the spell. */
	/** Whether the right press examined something (a spell or an endowment). */
	bool HandleRightPressed(const FIntPoint& Pixel);
	/** A check box's click: its bit the other way, kept by the session (UpdateFilter). */
	void ToggleFilter(uint32 Bit);
	/** Whether the server has the school or level a filter is for. */
	bool IsFilterOffered(uint32 Bit) const;
	int64 FindSlotSpell(int32 Index) const;

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> Surface = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailDialogSurface> DeleteQuestion = nullptr;
	TSharedPtr<IAcOriginalViewRetailWindow> Window;
	/** The appearance the window was drawn from; a new one draws it again. */
	TWeakPtr<const IAcOriginalViewUiAppearance> WindowAppearance;
	/** The spells the list's rows show, in row order. */
	TArray<int64> RowSpells;
	int64 PressedSpellIdForDrag = 0;
	/** The selected spell (m_selectedSpellID), kept while a filter hides it. */
	int64 SelectedSpellId = 0;
	TOptional<uint32> LastSpellFilters;
	bool bRevealSelectedSpell = false;
	struct FDeletePrompt
	{
		int64 SpellId = 0;
		uint32 PlayerIid = 0;
		uint32 BridgeEpoch = 0;
		uint32 PlayerEpoch = 0;
	};
	FDeletePrompt DeletePrompt;
	uint32 PresentedPlayerIid = 0;
	uint32 PresentedBridgeEpoch = 0;
	struct FComponentRow
	{
		uint32 WeenieClass = 0;
		int64 FirstItem = 0;
	};
	TArray<FComponentRow> ComponentRows;
	uint32 SelectedComponentClass = 0;
	uint32 EditingComponentClass = 0;
	uint32 EditingComponentPlayerEpoch = 0;
	FString ComponentEditText;
	bool bReplaceComponentText = false;
	bool bOpen = false;
	bool bComponentsTab = false;
};
