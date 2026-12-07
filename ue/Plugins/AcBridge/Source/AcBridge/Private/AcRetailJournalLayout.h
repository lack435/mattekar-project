#pragma once

#include "HAL/Platform.h"

/**
 * Retail's Quest Journal page (the panels window's page 25; re/wire/ui-journal.md): layout 0x21000063, a tab panel with
 * the Contracts (gmContractsUI, layout 0x21000069), Journal (gmJournalUI, layout 0x21000066) and Page List
 * (gmPageListUI, layout 0x21000067) tabs.
 */
namespace AcRetailJournalLayout
{
	inline constexpr uint32 LayoutId = 0x21000063u;
	inline constexpr uint32 RootKey = 0x1000055Fu;
	inline constexpr uint32 ContractsTab = 0x100005D3u;
	inline constexpr uint32 JournalTab = 0x10000560u;
	inline constexpr uint32 PageListTab = 0x10000561u;
	inline constexpr uint32 CloseButton = 0x10000562u;
	inline constexpr uint32 ContractsPage = 0x100005D4u;
	inline constexpr uint32 JournalPage = 0x10000563u;
	inline constexpr uint32 PageListPage = 0x10000564u;
	inline constexpr uint32 TabOpenState = 0x0Cu;
	inline constexpr uint32 TabClosedState = 0x0Bu;

	// The Journal tab.
	inline constexpr uint32 PreviousButton = 0x10000565u;
	inline constexpr uint32 NextButton = 0x10000566u;
	inline constexpr uint32 NewButton = 0x10000567u;
	inline constexpr uint32 LabelBox = 0x10000569u;
	inline constexpr uint32 TitleBox = 0x1000056Bu;
	inline constexpr uint32 NotesBox = 0x1000056Du;
	inline constexpr uint32 FirstButton = 0x1000056Fu;
	inline constexpr uint32 PageNumberLabel = 0x10000570u;
	inline constexpr uint32 LastButton = 0x10000571u;
	inline constexpr uint32 LocationText = 0x10000573u;
	inline constexpr uint32 RecordButton = 0x10000574u;
	inline constexpr uint32 DaysBox = 0x10000576u;
	inline constexpr uint32 DaysLabel = 0x10000577u;
	inline constexpr uint32 HoursBox = 0x10000578u;
	inline constexpr uint32 HoursLabel = 0x10000579u;
	inline constexpr uint32 MinutesBox = 0x1000057Au;
	inline constexpr uint32 MinutesLabel = 0x1000057Bu;
	inline constexpr uint32 TimerText = 0x1000057Cu;
	inline constexpr uint32 TimerButton = 0x1000057Du;

	// The Page List tab.
	inline constexpr uint32 PageListLayoutId = 0x21000067u;
	inline constexpr uint32 NumberSortButton = 0x1000057Fu;
	inline constexpr uint32 TitleSortButton = 0x10000580u;
	inline constexpr uint32 TimerSortButton = 0x10000581u;
	inline constexpr uint32 LabelSortButton = 0x10000582u;
	inline constexpr uint32 PageList = 0x10000583u;
	inline constexpr uint32 DeleteButton = 0x10000585u;
	inline constexpr uint32 SearchButton = 0x10000586u;
	inline constexpr uint32 SearchBox = 0x10000587u;
	inline constexpr uint32 ResetButton = 0x10000588u;
	inline constexpr uint32 RowTemplate = 0x10000589u;
	inline constexpr uint32 RowNumber = 0x1000058Au;
	inline constexpr uint32 RowTitle = 0x1000058Bu;
	inline constexpr uint32 RowTimer = 0x1000058Cu;
	inline constexpr uint32 RowLabel = 0x1000058Du;
	// The Contracts tab (gmContractsUI, layout 0x21000069, root 0x100005CD).
	inline constexpr uint32 ContractsLayoutId = 0x21000069u;
	inline constexpr uint32 ContractsRoot = 0x100005CDu;
	inline constexpr uint32 ContractNameSortButton = 0x100005CEu;
	inline constexpr uint32 ContractStatusSortButton = 0x100005D6u;
	inline constexpr uint32 ContractList = 0x100005CFu;
	inline constexpr uint32 ContractStatusText = 0x100005DFu;
	inline constexpr uint32 ContractContactText = 0x100005E0u;
	inline constexpr uint32 ContractContactLocationText = 0x100005E1u;
	inline constexpr uint32 ContractQuestLocationText = 0x100005E2u;
	inline constexpr uint32 ContractNotes = 0x100005DEu;
	inline constexpr uint32 ContractTimedText = 0x100005E3u;
	inline constexpr uint32 ContractAbandonButton = 0x100005DCu;
	inline constexpr uint32 ContractRowTemplate = 0x100005D7u;
	inline constexpr uint32 ContractRowName = 0x100005D1u;
	inline constexpr uint32 ContractRowStatus = 0x100005D2u;
	/** While the Contracts tab shows, its rows and detail are rewritten this often (seconds of game time). */
	inline constexpr double ContractRefreshSeconds = 0.5;

	/** A row's selected look. */
	inline constexpr uint32 RowSelectedState = 6u;
	/** A second press on the selected row within this many seconds opens its page (CheckForDoubleClick). */
	inline constexpr double DoubleClickSeconds = 1.0;
}
