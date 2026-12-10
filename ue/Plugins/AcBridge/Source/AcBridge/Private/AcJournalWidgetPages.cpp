// The Journal window's page tabs: the Journal tab (the current page's editor, on vellum) and the
// Pages tab (the page list, its search and no-match state, and Delete).

#include "AcJournalWidget.h"

#include "AcJournalDomain.h"
#include "AcJournalModel.h"
#include "AcJournalPageStore.h"
#include "AcJournalWidgetParts.h"
#include "AcTextStyle.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiPage.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTextArea.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiKitStyle.h"

#include "Blueprint/WidgetTree.h"
#include "Components/GridPanel.h"
#include "Components/GridSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/Spacer.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WrapBox.h"

// What a page row's and Delete's payload say they stand for.
static const FName GAcJournalPageKey(TEXT("Page"));
static const FName GAcJournalDeleteKey(TEXT("Delete"));

/** A kit text field for the page editor (on the vellum page) or the page search (on the panel). */
static UAcUiTextField* MakeJournalField(UWidgetTree& Tree, FName Name, EAcUiTextFieldRole Role,
	EAcUiSurface Surface = EAcUiSurface::Panel)
{
	UAcUiTextField* Field = Tree.ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(), Name);
	Field->SetRole(Role);
	Field->SetSurface(Surface);
	return Field;
}

/** One part of the timer's length on the page: a stepper from 0 to Maximum, then its unit, added to Fields. */
static UAcUiStepper* AddJournalTimerPart(UWidgetTree& Tree, UPanelWidget& Fields, FName Name, int32 Maximum,
	const FText& ValueName, FName UnitName, const FText& Unit)
{
	UAcUiStepper* Stepper = Tree.ConstructWidget<UAcUiStepper>(UAcUiStepper::StaticClass(), Name);
	Stepper->SetRange(0, Maximum);
	Stepper->SetValueName(ValueName);
	Stepper->SetSurface(EAcUiSurface::Vellum);
	UHorizontalBox* Part = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		FName(*(Name.ToString() + TEXT("Part"))));
	if (UHorizontalBoxSlot* StepperSlot = Part->AddChildToHorizontalBox(Stepper))
	{
		StepperSlot->SetVerticalAlignment(VAlign_Center);
	}
	if (UHorizontalBoxSlot* UnitSlot = Part->AddChildToHorizontalBox(UAcUiPage::MakeText(Tree, UnitName, Unit,
		AcTextStyle::EAcTextRole::Body, true, false)))
	{
		UnitSlot->SetVerticalAlignment(VAlign_Center);
		UnitSlot->SetPadding(FMargin(AcJournalWidgetParts::ButtonGap, 0.0f, AcJournalWidgetParts::TimerPartGap, 0.0f));
	}
	Fields.AddChild(Part);
	return Stepper;
}

/** "12.3N, 45.6E": a recorded location in the game's own coordinates. */
static FText JournalCoordinatesText(double EastWest, double NorthSouth)
{
	const TCHAR* NorthSouthSuffix = NorthSouth < 0.0 ? TEXT("S") : NorthSouth > 0.0 ? TEXT("N") : TEXT("");
	const TCHAR* EastWestSuffix = EastWest < 0.0 ? TEXT("W") : EastWest > 0.0 ? TEXT("E") : TEXT("");
	return FText::AsCultureInvariant(FString::Printf(TEXT("%.1f%s, %.1f%s"), FMath::Abs(NorthSouth),
		NorthSouthSuffix, FMath::Abs(EastWest), EastWestSuffix));
}

UWidget* UAcJournalWidget::BuildJournalPage()
{
	using namespace AcJournalWidgetParts;
	UWidgetTree& Tree = *WidgetTree;
	UVerticalBox* Page = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PersonalJournalPage"));
	// ADR 0046 section 3: a journal page is a document, so the page being written sits on vellum.
	PageSheet = Tree.ConstructWidget<UAcUiPage>(UAcUiPage::StaticClass(), TEXT("JournalPageSheet"));
	if (UVerticalBoxSlot* SheetSlot = Page->AddChildToVerticalBox(PageSheet))
	{
		SheetSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	UVerticalBox* Sheet = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("JournalPageLines"));
	PageSheet->SetContent(Sheet);
	// Read-only pages say why at the top of the page; their fields and actions are off.
	PageReadOnly = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("JournalPageReadOnly"));
	PageReadOnly->SetSurface(EAcUiSurface::Vellum);
	PageReadOnly->SetVisibility(ESlateVisibility::Collapsed);
	Sheet->AddChildToVerticalBox(PageReadOnly);

	// The page's parts, each beside its caption: label, title, the notes (which take the height the
	// others leave), the location and the timer (each with its action at the end of its line). Two columns,
	// the captions' and the parts' (#2475 S2): an action shares its part's cell, so no cell spans a column
	// whose width a wrapping part's first, unwrapped paint would set.
	UGridPanel* Form = Tree.ConstructWidget<UGridPanel>(UGridPanel::StaticClass(), TEXT("JournalPageForm"));
	Form->SetColumnFill(1, 1.0f);
	Form->SetRowFill(2, 1.0f);
	if (UVerticalBoxSlot* FormSlot = Sheet->AddChildToVerticalBox(Form))
	{
		FormSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	const auto AddCaption = [&Tree, Form](int32 Row, FName Name, const FText& Caption, bool bTop = false)
	{
		UTextBlock* Text = UAcUiPage::MakeText(Tree, Name, Caption, AcTextStyle::EAcTextRole::Body, true, false);
		if (UGridSlot* CaptionSlot = Form->AddChildToGrid(Text, Row, 0))
		{
			// A caption beside a text area lines up with its first line.
			CaptionSlot->SetVerticalAlignment(bTop ? VAlign_Top : VAlign_Center);
			CaptionSlot->SetPadding(FMargin(0.0f, RowGap + (bTop ? AcUiKitMetrics::FieldPaddingY : 0.0f), CaptionGap,
				RowGap));
		}
	};
	const auto AddCell = [Form](int32 Row, UWidget& Widget)
	{
		UGridSlot* CellSlot = Form->AddChildToGrid(&Widget, Row, 1);
		if (CellSlot != nullptr)
		{
			CellSlot->SetVerticalAlignment(VAlign_Center);
			CellSlot->SetPadding(FMargin(0.0f, RowGap));
		}
		return CellSlot;
	};
	// A part and its action at the end of its line, in one cell.
	const auto AddLine = [&Tree, &AddCell](int32 Row, FName Name, UWidget& Part, UWidget& Button)
	{
		UHorizontalBox* Line = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), Name);
		if (UHorizontalBoxSlot* PartSlot = Line->AddChildToHorizontalBox(&Part))
		{
			PartSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			PartSlot->SetVerticalAlignment(VAlign_Center);
		}
		if (UHorizontalBoxSlot* ActionSlot = Line->AddChildToHorizontalBox(&Button))
		{
			ActionSlot->SetVerticalAlignment(VAlign_Center);
			ActionSlot->SetPadding(FMargin(ButtonGap * 2.0f, 0.0f, 0.0f, 0.0f));
		}
		AddCell(Row, *Line);
	};

	AddCaption(0, TEXT("JournalLabelCaption"), NSLOCTEXT("MattekarJournal", "LabelCaption", "Label"));
	LabelEdit = MakeJournalField(Tree, TEXT("JournalLabel"), EAcUiTextFieldRole::Entry, EAcUiSurface::Vellum);
	AddCell(0, *LabelEdit);
	AddCaption(1, TEXT("JournalTitleCaption"), NSLOCTEXT("MattekarJournal", "TitleCaption", "Title"));
	TitleEdit = MakeJournalField(Tree, TEXT("JournalTitle"), EAcUiTextFieldRole::Entry, EAcUiSurface::Vellum);
	AddCell(1, *TitleEdit);

	AddCaption(2, TEXT("JournalNotesCaption"), NSLOCTEXT("MattekarJournal", "NotesCaption", "Notes"), true);
	USizeBox* NotesFrame = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("JournalNotesFrame"));
	NotesFrame->SetMinDesiredHeight(NotesMinHeight);
	NotesEdit = Tree.ConstructWidget<UAcUiTextArea>(UAcUiTextArea::StaticClass(), TEXT("JournalNotes"));
	NotesEdit->SetSurface(EAcUiSurface::Vellum);
	NotesFrame->AddChild(NotesEdit);
	if (UGridSlot* NotesSlot = AddCell(2, *NotesFrame))
	{
		NotesSlot->SetVerticalAlignment(VAlign_Fill);
	}

	AddCaption(3, TEXT("JournalLocationCaption"), NSLOCTEXT("MattekarJournal", "LocationCaption", "Location"));
	LocationText = UAcUiPage::MakeText(Tree, TEXT("JournalLocation"), NSLOCTEXT("MattekarJournal", "NoLocation", "None"),
		AcTextStyle::EAcTextRole::Body, false, false);
	RecordButton = MakeButton(Tree, TEXT("JournalRecordLocation"), NSLOCTEXT("MattekarJournal", "RecordLocation", "Record"));
	RecordButton->OnClicked.AddUniqueDynamic(this, &UAcJournalWidget::HandleRecordLocation);
	AddLine(3, TEXT("JournalLocationLine"), *LocationText, *RecordButton);

	// The timer: whether it runs (its time left while it does) and Start or Reset; under them, while
	// it is stopped, its length, one stepper per part, wrapping when the page is narrow.
	AddCaption(4, TEXT("JournalTimerCaption"), NSLOCTEXT("MattekarJournal", "TimerCaption", "Timer"));
	TimerText = UAcUiPage::MakeText(Tree, TEXT("JournalTimerLeft"), FText::GetEmpty(), AcTextStyle::EAcTextRole::Body,
		false, false);
	TimerButton = MakeButton(Tree, TEXT("JournalTimer"), NSLOCTEXT("MattekarJournal", "StartTimer", "Start"));
	TimerButton->OnClicked.AddUniqueDynamic(this, &UAcJournalWidget::HandleTimer);
	AddLine(4, TEXT("JournalTimerLine"), *TimerText, *TimerButton);
	UWrapBox* Fields = Tree.ConstructWidget<UWrapBox>(UWrapBox::StaticClass(), TEXT("JournalTimerFields"));
	Fields->SetInnerSlotPadding(FVector2D(0.0f, RowGap));
	TimerFields = Fields;
	AddCell(5, *Fields);
	// The ranges the page store keeps (UAcJournalDomain::UpdateCurrentPage clamps to the same).
	DaysStepper = AddJournalTimerPart(Tree, *Fields, TEXT("JournalTimerDays"), 3650,
		NSLOCTEXT("MattekarJournal", "DaysName", "days"), TEXT("JournalDaysUnit"),
		NSLOCTEXT("MattekarJournal", "DaysUnit", "d"));
	HoursStepper = AddJournalTimerPart(Tree, *Fields, TEXT("JournalTimerHours"), 23,
		NSLOCTEXT("MattekarJournal", "HoursName", "hours"), TEXT("JournalHoursUnit"),
		NSLOCTEXT("MattekarJournal", "HoursUnit", "h"));
	MinutesStepper = AddJournalTimerPart(Tree, *Fields, TEXT("JournalTimerMinutes"), 59,
		NSLOCTEXT("MattekarJournal", "MinutesName", "minutes"), TEXT("JournalMinutesUnit"),
		NSLOCTEXT("MattekarJournal", "MinutesUnit", "m"));

	// Under the page: New page, then the paging arrows either side of where the page is.
	UHorizontalBox* NavigationRow = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("JournalNavigation"));
	if (UVerticalBoxSlot* NavigationSlot = Page->AddChildToVerticalBox(NavigationRow))
	{
		NavigationSlot->SetPadding(FMargin(0.0f, ControlGap - ButtonGap, 0.0f, 0.0f));
	}
	NewPageButton = MakeButton(Tree, TEXT("JournalNewPage"), NSLOCTEXT("MattekarJournal", "NewPage", "New page"));
	NewPageButton->OnClicked.AddUniqueDynamic(this, &UAcJournalWidget::HandleNewPage);
	AddButton(*NavigationRow, *NewPageButton);
	if (UHorizontalBoxSlot* SpaceSlot = NavigationRow->AddChildToHorizontalBox(
		Tree.ConstructWidget<USpacer>(USpacer::StaticClass(), TEXT("JournalNavigationSpace"))))
	{
		SpaceSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	FirstPageButton = MakeGlyphButton(Tree, TEXT("JournalFirstPage"), TEXT("<<"),
		NSLOCTEXT("MattekarJournal", "FirstPage", "First page"));
	PreviousPageButton = MakeGlyphButton(Tree, TEXT("JournalPreviousPage"), TEXT("<"),
		NSLOCTEXT("MattekarJournal", "PreviousPage", "Previous page"));
	NextPageButton = MakeGlyphButton(Tree, TEXT("JournalNextPage"), TEXT(">"),
		NSLOCTEXT("MattekarJournal", "NextPage", "Next page"));
	LastPageButton = MakeGlyphButton(Tree, TEXT("JournalLastPage"), TEXT(">>"),
		NSLOCTEXT("MattekarJournal", "LastPage", "Last page"));
	AddButton(*NavigationRow, *FirstPageButton);
	AddButton(*NavigationRow, *PreviousPageButton);
	PageNumberText = MakeText(Tree, TEXT("JournalPageNumber"), FText::GetEmpty(), AcTextStyle::EAcTextRole::Body, false);
	PageNumberText->SetJustification(ETextJustify::Center);
	if (UHorizontalBoxSlot* NumberSlot = NavigationRow->AddChildToHorizontalBox(PageNumberText))
	{
		NumberSlot->SetVerticalAlignment(VAlign_Center);
		NumberSlot->SetPadding(FMargin(ButtonGap * 2.0f, 0.0f));
	}
	AddButton(*NavigationRow, *NextPageButton);
	AddButton(*NavigationRow, *LastPageButton);
	FirstPageButton->OnClicked.AddUniqueDynamic(this, &UAcJournalWidget::HandleFirstPage);
	PreviousPageButton->OnClicked.AddUniqueDynamic(this, &UAcJournalWidget::HandlePreviousPage);
	NextPageButton->OnClicked.AddUniqueDynamic(this, &UAcJournalWidget::HandleNextPage);
	LastPageButton->OnClicked.AddUniqueDynamic(this, &UAcJournalWidget::HandleLastPage);
	return Page;
}

UWidget* UAcJournalWidget::BuildPagesPage()
{
	using namespace AcJournalWidgetParts;
	UWidgetTree& Tree = *WidgetTree;
	UVerticalBox* Page = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PageListPage"));
	// The search above the list it filters.
	UHorizontalBox* SearchRow = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("JournalSearchRow"));
	if (UVerticalBoxSlot* SearchSlot = Page->AddChildToVerticalBox(SearchRow))
	{
		SearchSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, ControlGap));
	}
	SearchEdit = MakeJournalField(Tree, TEXT("JournalSearch"), EAcUiTextFieldRole::Search);
	SearchEdit->SetPlaceholder(NSLOCTEXT("MattekarJournal", "SearchHint", "Search pages"));
	SearchEdit->OnTextChanged.AddUniqueDynamic(this, &UAcJournalWidget::HandleSearchChanged);
	if (UHorizontalBoxSlot* EditSlot = SearchRow->AddChildToHorizontalBox(SearchEdit))
	{
		EditSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		EditSlot->SetVerticalAlignment(VAlign_Center);
	}
	UAcUiButton* ResetButton = MakeButton(Tree, TEXT("JournalResetSearch"),
		NSLOCTEXT("MattekarJournal", "ClearSearch", "Clear"));
	ResetButton->OnClicked.AddUniqueDynamic(this, &UAcJournalWidget::HandleResetSearch);
	AddButton(*SearchRow, *ResetButton);

	UAcUiListRow* Header = UAcUiListRow::MakeHeader(Tree, TEXT("JournalPageHeader"), PageColumns(),
		{NSLOCTEXT("MattekarJournal", "PageNumberColumn", "#"), NSLOCTEXT("MattekarJournal", "TitleColumn", "Title"),
			NSLOCTEXT("MattekarJournal", "TimerColumn", "Timer"), NSLOCTEXT("MattekarJournal", "LabelColumn", "Label")});
	if (UVerticalBoxSlot* HeaderSlot = Page->AddChildToVerticalBox(Header))
	{
		HeaderSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, HeaderGap));
	}
	UOverlay* ListArea = Tree.ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("PageListArea"));
	if (UVerticalBoxSlot* AreaSlot = Page->AddChildToVerticalBox(ListArea))
	{
		AreaSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	PageRows = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("JournalPageRows"));
	PageRows->SetScrollbarThickness(FVector2D(AcUiKitStyle::ScrollBarThickness()));
	if (UOverlaySlot* RowsSlot = ListArea->AddChildToOverlay(PageRows))
	{
		RowsSlot->SetHorizontalAlignment(HAlign_Fill);
		RowsSlot->SetVerticalAlignment(VAlign_Fill);
	}
	// A search that matches no page says so, and offers to clear itself.
	PageState = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("JournalPageState"));
	PageState->SetVisibility(ESlateVisibility::Collapsed);
	PageState->OnPayloadActionClicked().AddUObject(this, &UAcJournalWidget::HandlePageStateAction);
	if (UOverlaySlot* StateSlot = ListArea->AddChildToOverlay(PageState))
	{
		StateSlot->SetHorizontalAlignment(HAlign_Fill);
		StateSlot->SetVerticalAlignment(VAlign_Top);
	}
	// ADR 0046 P3 kit: Delete asks first, in place, for a page with writing on it.
	DeletePrompt = Tree.ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(), TEXT("JournalDeletePrompt"));
	DeletePrompt->SetCancelLabel(NSLOCTEXT("MattekarJournal", "KeepPage", "Keep"));
	DeletePrompt->OnPayloadConfirmed().AddUObject(this, &UAcJournalWidget::HandlePromptConfirmed);
	UHorizontalBox* DeleteRow = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("JournalDeleteRow"));
	DeleteButton = MakeButton(Tree, TEXT("JournalDeletePage"), NSLOCTEXT("MattekarJournal", "DeletePage", "Delete page"),
		EAcUiButtonRole::Destructive);
	DeleteButton->OnClicked.AddUniqueDynamic(this, &UAcJournalWidget::HandleDeletePage);
	DeleteRow->AddChildToHorizontalBox(DeleteButton);
	DeletePrompt->SetContent(DeleteRow);
	if (UVerticalBoxSlot* PromptSlot = Page->AddChildToVerticalBox(DeletePrompt))
	{
		PromptSlot->SetPadding(FMargin(0.0f, ControlGap, 0.0f, 0.0f));
	}
	return Page;
}

bool UAcJournalWidget::HasSearchField() const
{
	return bJournalOpen && SearchEdit != nullptr;
}

bool UAcJournalWidget::FocusSearchField()
{
	if (!HasSearchField())
	{
		return false;
	}
	// The field filters the page list; leaving the Journal tab saves its edits first, and the
	// switch is refused when they cannot be saved.
	SetActiveTab(2);
	if (ActiveTab != 2)
	{
		return false;
	}
	SearchEdit->SetKeyboardFocus();
	return SearchEdit->HasKeyboardFocus();
}

void UAcJournalWidget::ActivatePage(int32 PageNumber)
{
	if (!CommitJournalEdits())
	{
		return;
	}
	DismissDeletePrompt();
	SelectedPageNumber = PageNumber;
	for (int32 SlotIndex = 0; SlotIndex < ShownPageRows && SlotIndex < PageRowPool.Num(); ++SlotIndex)
	{
		PageRowPool[SlotIndex]->SetSelected(PageRowPool[SlotIndex]->GetPayload().Id == SelectedPageNumber);
	}
	if (Domain != nullptr)
	{
		Domain->GoToPage(PageNumber);
	}
}

void UAcJournalWidget::HandlePageRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	(void)Row;
	ActivatePage(static_cast<int32>(Payload.Id));
}

bool UAcJournalWidget::CommitJournalEdits()
{
	if (ActiveTab != 1 || bApplyingPage)
	{
		return true;
	}
	if (Domain == nullptr || Model == nullptr || LabelEdit == nullptr || TitleEdit == nullptr ||
		NotesEdit == nullptr || DaysStepper == nullptr || HoursStepper == nullptr || MinutesStepper == nullptr)
	{
		return false;
	}
	if (!Model->ArePagesWritable())
	{
		return true;
	}
	// The steppers read what they show, typed or not, clamped to the ranges the store keeps.
	return Domain->UpdateCurrentPage(LabelEdit->GetText().ToString(), TitleEdit->GetText().ToString(),
		NotesEdit->GetText().ToString(), DaysStepper->GetValue(), HoursStepper->GetValue(),
		MinutesStepper->GetValue());
}

void UAcJournalWidget::HandleNewPage()
{
	if (CommitJournalEdits() && Domain != nullptr)
	{
		Domain->NewPage();
	}
}

void UAcJournalWidget::HandleRecordLocation()
{
	if (CommitJournalEdits() && Domain != nullptr)
	{
		Domain->RecordPageLocation();
	}
}

void UAcJournalWidget::HandleTimer()
{
	if (CommitJournalEdits() && Domain != nullptr)
	{
		Domain->TogglePageTimer();
	}
}

void UAcJournalWidget::HandleFirstPage()
{
	if (CommitJournalEdits() && Domain != nullptr)
	{
		Domain->GoToPage(1);
	}
}

void UAcJournalWidget::HandlePreviousPage()
{
	if (CommitJournalEdits() && Domain != nullptr && Model != nullptr)
	{
		Domain->GoToPage(FMath::Max(1, Model->GetCurrentPageNumber() - 1));
	}
}

void UAcJournalWidget::HandleNextPage()
{
	if (CommitJournalEdits() && Domain != nullptr && Model != nullptr)
	{
		Domain->GoToPage(FMath::Min(Model->GetPageValues().Num(), Model->GetCurrentPageNumber() + 1));
	}
}

void UAcJournalWidget::HandleLastPage()
{
	if (CommitJournalEdits() && Domain != nullptr && Model != nullptr)
	{
		Domain->GoToPage(Model->GetPageValues().Num());
	}
}

void UAcJournalWidget::HandleDeletePage()
{
	if (!CommitJournalEdits() || Domain == nullptr || Model == nullptr || DeletePrompt == nullptr)
	{
		return;
	}
	const TArray<FAcJournalPageValue>& Pages = Model->GetPageValues();
	if (!Pages.IsValidIndex(SelectedPageNumber - 1))
	{
		return;
	}
	const FAcJournalPageValue& Page = Pages[SelectedPageNumber - 1];
	if (Page.Label.IsEmpty() && Page.Title.IsEmpty() && Page.Notes.IsEmpty())
	{
		// Nothing written on it: nothing to lose, so no question.
		if (Domain->DeletePage(SelectedPageNumber))
		{
			SelectedPageNumber = Model->GetCurrentPageNumber();
		}
		return;
	}
	FAcUiPayload Payload;
	Payload.Key = GAcJournalDeleteKey;
	Payload.Id = SelectedPageNumber;
	DeletePrompt->Ask(FText::Format(NSLOCTEXT("MattekarJournal", "DeleteQuestion",
		"Delete page {0}? Its title, label and notes are lost."), SelectedPageNumber),
		NSLOCTEXT("MattekarJournal", "Delete", "Delete"), EAcUiButtonRole::Destructive, Payload);
}

void UAcJournalWidget::DismissDeletePrompt()
{
	if (DeletePrompt != nullptr)
	{
		DeletePrompt->Dismiss();
	}
}

void UAcJournalWidget::HandleResetSearch()
{
	if (SearchEdit != nullptr)
	{
		SearchEdit->SetText(FText::GetEmpty());
	}
	RebuildPageList();
}

void UAcJournalWidget::HandlePageStateAction(UAcUiStateBlock& Block, const FAcUiPayload& Payload)
{
	(void)Block;
	(void)Payload;
	HandleResetSearch();
}

void UAcJournalWidget::HandleSearchChanged(const FText&)
{
	if (bApplyingPage)
	{
		return;
	}
	DismissDeletePrompt();
	RebuildPageList();
}

void UAcJournalWidget::ApplyJournalPage()
{
	// #2475: what the page shows changed; its next paint lays it out.
	RequestLayoutSettle();
	if (Model == nullptr || LabelEdit == nullptr)
	{
		return;
	}
	const TArray<FAcJournalPageValue>& Pages = Model->GetPageValues();
	const int32 Current = Model->GetCurrentPageNumber();
	if (!Pages.IsValidIndex(Current - 1))
	{
		return;
	}
	const FAcJournalPageValue& Page = Pages[Current - 1];
	SelectedPageNumber = Current;
	bApplyingPage = true;
	LabelEdit->SetText(FText::FromString(Page.Label));
	TitleEdit->SetText(FText::FromString(Page.Title));
	NotesEdit->SetText(FText::FromString(Page.Notes));
	DaysStepper->SetValue(Page.Days);
	HoursStepper->SetValue(Page.Hours);
	MinutesStepper->SetValue(Page.Minutes);
	LocationText->SetText(Page.bLocationSet ? JournalCoordinatesText(Page.EastWest, Page.NorthSouth)
		: NSLOCTEXT("MattekarJournal", "NoLocation", "None"));
	PageNumberText->SetText(FText::Format(NSLOCTEXT("MattekarJournal", "PageOf", "Page {0} of {1}"),
		Current, Pages.Num()));
	// The arrows that would page past either end are off there.
	FirstPageButton->SetIsEnabled(Current > 1);
	PreviousPageButton->SetIsEnabled(Current > 1);
	NextPageButton->SetIsEnabled(Current < Pages.Num());
	LastPageButton->SetIsEnabled(Current < Pages.Num());
	const bool bWritable = Model->ArePagesWritable();
	for (UWidget* Field : {static_cast<UWidget*>(LabelEdit.Get()), static_cast<UWidget*>(TitleEdit.Get()),
		static_cast<UWidget*>(NotesEdit.Get()), static_cast<UWidget*>(DaysStepper.Get()),
		static_cast<UWidget*>(HoursStepper.Get()), static_cast<UWidget*>(MinutesStepper.Get()),
		static_cast<UWidget*>(TimerButton.Get()), static_cast<UWidget*>(RecordButton.Get()),
		static_cast<UWidget*>(NewPageButton.Get())})
	{
		Field->SetIsEnabled(bWritable);
	}
	if (!bWritable)
	{
		PageReadOnly->SetState(EAcUiStateKind::Unavailable, NSLOCTEXT("MattekarJournal", "JournalReadOnly",
			"Your journal is read-only"), FText::FromString(Model->GetPageStatusMessage()));
	}
	PageReadOnly->SetVisibility(bWritable ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
	// The length is set while the timer is stopped; while it runs, the time left shows instead.
	TimerFields->SetVisibility(Page.bTimerRunning ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
	TimerButton->SetLabel(Page.bTimerRunning ? NSLOCTEXT("MattekarJournal", "ResetTimer", "Reset")
		: NSLOCTEXT("MattekarJournal", "StartTimer", "Start"));
	LastAppliedPageRevision = Model->GetPageRevision();
	bApplyingPage = false;
	UpdatePageTimers();
}

void UAcJournalWidget::UpdatePageTimers()
{
	if (Model == nullptr)
	{
		return;
	}
	const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
	const TArray<FAcJournalPageValue>& Pages = Model->GetPageValues();
	const auto TimeLeft = [Now](const FAcJournalPageValue& Page)
	{
		return AcJournalWidgetParts::PageTimerText(Page, Now);
	};
	const int32 Current = Model->GetCurrentPageNumber();
	if (TimerText != nullptr && Pages.IsValidIndex(Current - 1))
	{
		const FAcJournalPageValue& Page = Pages[Current - 1];
		TimerText->SetText(Page.bTimerRunning
			? (FAcJournalPageStore::RemainingTimerSeconds(Page, Now) > 0
				? FText::Format(NSLOCTEXT("MattekarJournal", "TimeLeft", "{0} left"), TimeLeft(Page)) : TimeLeft(Page))
			: NSLOCTEXT("MattekarJournal", "TimerStopped", "Not running"));
	}
	for (int32 SlotIndex = 0; SlotIndex < ShownPageRows && SlotIndex < PageRowPool.Num(); ++SlotIndex)
	{
		UAcUiListRow* Row = PageRowPool[SlotIndex];
		const int32 PageNumber = static_cast<int32>(Row->GetPayload().Id);
		if (Pages.IsValidIndex(PageNumber - 1))
		{
			Row->SetCellText(AcJournalWidgetParts::PageTimer, TimeLeft(Pages[PageNumber - 1]));
		}
	}
}

UAcUiListRow* UAcJournalWidget::AcquirePageRow(int32 SlotIndex)
{
	while (PageRowPool.Num() <= SlotIndex)
	{
		// Named by slot; the payload says which page the row shows now.
		UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
			FName(*FString::Printf(TEXT("JournalPageRow%d"), PageRowPool.Num())));
		Row->SetColumns(AcJournalWidgetParts::PageColumns());
		Row->SetCellTone(AcJournalWidgetParts::PageNumberColumn, EAcUiTone::Muted);
		Row->SetCellTone(AcJournalWidgetParts::PageLabel, EAcUiTone::Muted);
		Row->OnPayloadClicked().AddUObject(this, &UAcJournalWidget::HandlePageRowClicked);
		if (UScrollBoxSlot* RowSlot = Cast<UScrollBoxSlot>(PageRows->AddChild(Row)))
		{
			RowSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, AcJournalWidgetParts::RowGap));
		}
		PageRowPool.Add(Row);
	}
	return PageRowPool[SlotIndex];
}

void UAcJournalWidget::RebuildPageList()
{
	// #2475: what the page shows changed; its next paint lays it out.
	RequestLayoutSettle();
	if (PageRows == nullptr || Model == nullptr)
	{
		return;
	}
	const FString Search = SearchEdit != nullptr ? SearchEdit->GetText().ToString() : FString();
	const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
	bool bSelectedPageVisible = false;
	int32 Shown = 0;
	for (const FAcJournalPageValue& Page : Model->GetPageValues())
	{
		if (!FAcJournalPageStore::MatchesSearch(Page, Search))
		{
			continue;
		}
		bSelectedPageVisible |= Page.PageNumber == SelectedPageNumber;
		UAcUiListRow* Row = AcquirePageRow(Shown++);
		Row->SetCells({FText::AsNumber(Page.PageNumber), FText::FromString(Page.Title),
			AcJournalWidgetParts::PageTimerText(Page, Now), FText::FromString(Page.Label)});
		FAcUiPayload Payload;
		Payload.Key = GAcJournalPageKey;
		Payload.Id = Page.PageNumber;
		Row->SetPayload(Payload);
		Row->SetSelected(Page.PageNumber == SelectedPageNumber);
		Row->SetRowTooltip(FText::FromString(Page.Notes));
		Row->SetVisibility(ESlateVisibility::Visible);
	}
	for (int32 SlotIndex = Shown; SlotIndex < PageRowPool.Num(); ++SlotIndex)
	{
		PageRowPool[SlotIndex]->SetSelected(false);
		PageRowPool[SlotIndex]->SetVisibility(ESlateVisibility::Collapsed);
	}
	ShownPageRows = Shown;
	if (PageState != nullptr)
	{
		const bool bNoMatch = Shown == 0 && !Search.TrimStartAndEnd().IsEmpty();
		if (bNoMatch)
		{
			PageState->SetState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarJournal", "NoMatchingPages",
				"No matching pages"), NSLOCTEXT("MattekarJournal", "NoMatchingPagesDetail",
				"No page's title, label or notes matches this search."));
			PageState->SetAction(NSLOCTEXT("MattekarJournal", "ClearSearchAction", "Clear search"), FAcUiPayload());
		}
		PageState->SetVisibility(bNoMatch ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	}
	if (DeleteButton != nullptr)
	{
		DeleteButton->SetIsEnabled(Model->ArePagesWritable() && bSelectedPageVisible);
	}
	LastAppliedPageRevision = Model->GetPageRevision();
}
