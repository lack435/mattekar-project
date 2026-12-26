#pragma once

#include "AcDomain.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/PimplPtr.h"
#include "Templates/SharedPointer.h"
#include "AcRetailJournalDomain.generated.h"

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcBridgeSubsystem;
class UAcRetailUiDomain;
class UAcRetailWindowSurface;
class UWorld;
struct FKeyEvent;

namespace AcRetailJournal
{
	class FJournal;
}
namespace AcRetailContracts
{
	class FPage;
}

/**
 * #5403: retail's Quest Journal page (the panels window's page 25; re/wire/ui-journal.md) on Original View's retail UI
 * host, drawn from the player's DATs: its Contracts tab (gmContractsUI) over the player's contract trackers and the
 * portal's contract table, and its Journal tab (gmJournalUI) and Page List tab (gmPageListUI) over retail's own
 * per-character journal file, read once a login and written as the Journal tab shows and hides, as retail does (ADR
 * 0059: no Mattekar state carried over; the Remastered journal keeps ADR 0037's). The Journal window's open, close and
 * toggle (the toolbar's quill, the journal key) reach it while the host shows retail's UI (UAcJournalDomain).
 * Registered after the journal domain and the retail UI host (ADR 0010).
 */
UCLASS()
class ACBRIDGE_API UAcRetailJournalDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	UAcRetailJournalDomain();

	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** Whether retail's Quest Journal page is open (in Original View; the Mattekar journal keeps its own state). */
	bool IsOpen() const { return bOpen; }
	void SetOpen(bool bInOpen);
	/**
	 * Opens the page on the Journal window's tab InTab (0 Contracts, 1 Journal, 2 Page List, as the Mattekar journal
	 * numbers them). INDEX_NONE keeps the tab it last showed (Contracts, the layout's initial tab, at a login's first).
	 */
	void OpenTab(int32 InTab);

private:
	friend struct FAcRetailJournalPageFixture;

	enum class ETab : uint8
	{
		Contracts,
		Journal,
		PageList,
	};

	void Release();
	UAcRetailWindowSurface* EnsureSurface(UWorld& World);
	/** The frame's game time and where the player stands (InqPlayerCoords). */
	void ReadFrame(const FAcFrameContextV2& Ctx);
	/** The pages from the character's file, once a login, when the world's and the character's names are known. */
	void EnsureLoaded(const UAcRetailUiDomain& Host, uint32 PlayerId);
	/**
	 * The world's and the character's journal file in Directory, loaded; a name that cannot stand in a file name loads
	 * and saves nothing this login (one blank page), with a warning.
	 */
	void LoadNamedPages(const FString& Directory, const FString& World, const FString& Character, uint32 PlayerId);
	/** LoadPages: the file at Path (none: one blank page), then page 1. */
	void LoadPages(const FString& Path, uint32 PlayerId);
	/** The login ended: the open page saved if it showed, and the pages let go. */
	void EndLogin();
	/** Each tab's page showing or not: retail's saves and rebuilds on each change. */
	void ApplyVisibility(bool bContractsShow, bool bJournalShows, bool bPageListShows);
	/** The open tab's page shows, the others hide. */
	void ShowOpenTab() { ApplyVisibility(Tab == ETab::Contracts, Tab == ETab::Journal, Tab == ETab::PageList); }
	void HideTabs() { ApplyVisibility(false, false, false); }
	/** The player's contract trackers when they changed (on the bridge or the native session). */
	void ReadContracts(const FAcFrameContextV2& Ctx);
	void SaveFile();
	/** The page as it is built: shown, its buttons taking clicks. */
	void ShowPage();
	/** The window as the pages and the open tab have it now. */
	void Refresh();
	void RefreshContracts();
	void RefreshJournal();
	void RefreshPageList();
	void HandleButton(uint32 ElementId);
	/** Whether a tab or other control of the page took the press. */
	void SwitchTab(ETab InTab);
	/** Takes the Contracts tab off a new window when the server has no contracts, closing its gap. */
	void HideUnsupportedTab();
	/** Abandon on the Contracts tab: the selected contract, sent at once with no question (UAcJournalDomain). */
	void AbandonSelectedContract();
	/** A press on a Page List row at Now (seconds): selects it; the second within a second opens its page. */
	void PressRow(int32 Index, double Now);
	/** The rows from the pages that pass (Filtered: the Search box's text), sorted; no selection. */
	void RebuildRows(bool bFiltered);
	void Sort();
	void ClickSort(uint8 Column);

	// Keyboard editing of the boxes.
	bool BeginEdit(const FIntPoint& Pixel);
	void EndEdit();
	bool HandleCharacter(TCHAR Character);
	bool HandleEditKey(const FKeyEvent& Event);
	const FString& GetEditText() const;
	void SetEditText(const FString& Text);
	int32 GetEditLimit() const;
	void ReplaceText(int32 Start, int32 Count, const FString& Insertion);

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> Surface = nullptr;
	TSharedPtr<IAcOriginalViewRetailWindow> Window;
	/** The appearance the window was drawn from; a new one draws it again. */
	TWeakPtr<const IAcOriginalViewUiAppearance> WindowAppearance;
	TPimplPtr<AcRetailJournal::FJournal> Journal;
	TPimplPtr<AcRetailContracts::FPage> Contracts;
	/** The journal channel's sequence the Contracts tab last read. */
	uint32 ContractSequence = 0;
	/** Where Abandon goes; unbound, UAcJournalDomain::AbandonContract (tests hear it here). */
	TFunction<bool(uint32)> AbandonSink;
	/** The file the pages came from and are written to; empty when none is written (unloaded, or unreadable). */
	FString FilePath;
	/** The player the pages were loaded for; 0 until a login's load. */
	uint32 LoadedPlayer = 0;
	/** The frame's synchronised game time, the clock the timers run on; unset before the first. */
	TOptional<double> GameTime;
	/** Where the player stands as InqPlayerCoords answers this frame; unset when it fails. */
	TOptional<FVector2D> PlayerCoordinates;
	bool bOpen = false;
	/** The open tab: Contracts at a login's first open, as the layout's tab records have it; then the last shown. */
	ETab Tab = ETab::Contracts;
	bool bContractsShown = false;
	bool bJournalShown = false;
	bool bPageListShown = false;

	// The Page List.
	FString SearchText;
	/** The Search text the rows were last built with (empty: every page). */
	FString RowFilter;
	/** The rows, each a page's number. */
	TArray<int32> RowPages;
	int32 SelectedRow = INDEX_NONE;
	uint8 SortColumn = 0;
	bool bSortReverse = false;
	int32 LastRowPress = INDEX_NONE;
	double LastRowPressSeconds = 0.0;

	// The box with the keyboard (its element id, 0 for none), its caret and when it last moved.
	uint32 EditBox = 0;
	int32 Caret = 0;
	double LastEditSeconds = 0.0;
};
