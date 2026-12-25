#include "AcSettingsWidget.h"

#include "AcSettingsBindingButton.h"
#include "AcSettingsModel.h"
#include "AcSettingsPageBox.h"
#include "AcSettingsSearch.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiKitButton.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiSlider.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "MattekarSettingsSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/ScrollBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/Spacer.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectIterator.h"

// Settings' search (#9542). A search shows the pages' own rows, not copies: every page is in the scroll box at once
// and lays out only the rows found (UAcSettingsPageBox), so a result is the option itself, with its pending mark, its
// disabled state and its Apply, and leaving the search puts each page back as it was. What there is to find is read
// from the rows (ReadSearchPages); only the other words players use are written by hand, beside each row
// (AddSearchWords).

using AcSettingsWidgetPrivate::AddHeadingRow;
using AcSettingsWidgetPrivate::AddVertical;
using AcSettingsWidgetPrivate::CategoryDisplayName;
using AcSettingsWidgetPrivate::MakeBody;
using AcSettingsWidgetPrivate::MakeRowLabel;

#define LOCTEXT_NAMESPACE "MattekarSettings"

/** The rail's order. */
static const TCHAR* const SearchedCategories[] = {TEXT("Interface"), TEXT("Presentation"), TEXT("Graphics"),
	TEXT("Controls"), TEXT("Gamepad"), TEXT("Accessibility"), TEXT("Audio"), TEXT("Gameplay")};

/** Room over a category's name in the results, but the first's. */
static constexpr float SearchCategoryGap = 22.0f;
/** A category's name, in points: the title's own size, but over a section's in ACUI too, whose title is smaller. */
static constexpr int32 SearchCategorySize = 20;

/** The magnifier of the HUD's glyph set (ue/SourceArt/Mattekar/UI/MenuBarIcons) and its size in the field. */
static const TCHAR* const SearchGlyphPath = TEXT("/Game/Mattekar/UI/MenuBarIcons/T_MenuBar_Examine.T_MenuBar_Examine");
static constexpr float SearchGlyphSize = 18.0f;
/** The least room between the title and the field. */
static constexpr float SearchTitleGap = 24.0f;
/** The room under the title and the field that is still the title bar's, so ACUI's bar centers the field. */
static constexpr float SearchTitleFoot = 4.0f;
/** How much of the accent plate a mark shows. */
static constexpr float SearchMarkOpacity = 0.6f;

void UAcSettingsWidget::BuildTitleLine()
{
	SearchIndex = MakeShared<FAcSettingsSearchIndex>();
	SearchField = WidgetTree->ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(), TEXT("SettingsSearch"));
	SearchField->SetRole(EAcUiTextFieldRole::Search);
	SearchField->SetPlaceholder(LOCTEXT("SettingsSearchPlaceholder", "Search settings"));
	SearchField->SetSelectAllTextWhenFocused(true);
	if (UTexture2D* const Glyph = Cast<UTexture2D>(FSoftObjectPath(SearchGlyphPath).TryLoad()))
	{
		SearchField->SetLeadingGlyph(*Glyph, SearchGlyphSize);
	}
	UAcTooltipWidget::Apply(SearchField, LOCTEXT("SettingsSearchTooltip",
		"Finds options and key bindings on every page. Ctrl+F comes here."));
	SearchField->OnTextChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleSearchTextChanged);
	SearchWidth = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("SettingsSearchWidth"));
	SearchWidth->AddChild(SearchField);

	// Equal room either side holds the title in the center; the field takes its width from the end of its side, less
	// where a long title leaves less.
	UHorizontalBox* const Line = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("SettingsTitleLine"));
	USpacer* const Balance = WidgetTree->ConstructWidget<USpacer>(USpacer::StaticClass());
	Line->AddChildToHorizontalBox(Balance)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	UHorizontalBoxSlot* const TitleSlot = Line->AddChildToHorizontalBox(SettingsTitle);
	TitleSlot->SetVerticalAlignment(VAlign_Center);
	TitleSlot->SetPadding(FMargin(SearchTitleGap, 0.0f, SearchTitleGap, SearchTitleFoot));
	UHorizontalBoxSlot* const FieldSlot = Line->AddChildToHorizontalBox(SearchWidth);
	FieldSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	FieldSlot->SetHorizontalAlignment(HAlign_Right);
	FieldSlot->SetVerticalAlignment(VAlign_Center);
	FieldSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, SearchTitleFoot));
	AddVertical(SettingsPanel, Line, FMargin(0.0f, 0.0f, 0.0f, 8.0f - SearchTitleFoot));
}

void UAcSettingsWidget::SearchFor(const FString& Typed)
{
	// The keyboard sits where a player's would: in the field, or on the page's category once cleared.
	if (Typed.IsEmpty())
	{
		FocusActiveCategoryButton();
	}
	else
	{
		FocusSearchField();
	}
	SearchField->SetText(FText::FromString(Typed));
	HandleSearchTextChanged(SearchField->GetText());
}

#if !UE_BUILD_SHIPPING
static FAutoConsoleCommandWithWorldAndArgs GSettingsSearchCommand(
	TEXT("ac.Settings.Search"),
	TEXT("ac.Settings.Search <words> -- put the words in the open Settings' search field (none: clear it), for captures."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Words, UWorld* World)
	{
		for (TObjectIterator<UAcSettingsWidget> Settings; Settings; ++Settings)
		{
			if (Settings->GetWorld() == World && Settings->IsInViewport())
			{
				Settings->SearchFor(FString::Join(Words, TEXT(" ")));
			}
		}
	}));
#endif

bool UAcSettingsWidget::IsSearching() const
{
	return SearchIndex && SearchIndex->bActive;
}

void UAcSettingsWidget::AddSearchWords(const FText& Words)
{
	UWidget* const Row = SettingsRows ? SettingsRows->GetChildAt(SettingsRows->GetChildrenCount() - 1) : nullptr;
	if (Row && !Words.IsEmpty())
	{
		SearchIndex->Notes.FindOrAdd(Row).Words = Words;
	}
}

void UAcSettingsWidget::JoinSearchRows(int32 FirstRow, const FText& Name, const FText& Words)
{
	if (UWidget* const Row = SettingsRows->GetChildAt(FirstRow))
	{
		FAcSettingsSearchIndex::FRowNote& Note = SearchIndex->Notes.FindOrAdd(Row);
		Note.RowCount = SettingsRows->GetChildrenCount() - FirstRow;
		Note.Name = Name;
		Note.Words = Words;
	}
}

void UAcSettingsWidget::AddSearchSectionNote(UWidget& Row)
{
	SearchIndex->Notes.FindOrAdd(&Row).bSectionNote = true;
}

void UAcSettingsWidget::AddUnavailableRow(FName Name, const FText& Label, const FText& Description, const FText& Reason,
	const UWidget* StandsFor)
{
	UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), Name);
	UVerticalBox* Copy = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	UTextBlock* LabelText = MakeRowLabel(WidgetTree, *FString::Printf(TEXT("%sLabel"), *Name.ToString()), Label);
	LabelText->SetColorAndOpacity(FSlateColor(AcTextStyle::TextMuted()));
	AddVertical(Copy, LabelText);
	AddVertical(Copy, MakeBody(WidgetTree, *FString::Printf(TEXT("%sDescription"), *Name.ToString()), Description, true),
		FMargin(0.0f, 3.0f, 0.0f, 0.0f));
	AddCopyColumn(Row, Copy, Name, true);
	UTextBlock* ReasonText = MakeBody(WidgetTree, *FString::Printf(TEXT("%sReason"), *Name.ToString()), Reason, true);
	ReasonText->SetJustification(ETextJustify::Center);
	AddControlColumn(Row, ReasonText, *FString::Printf(TEXT("%sReasonWidth"), *Name.ToString()), 12.0f);
	Row->SetVisibility(ESlateVisibility::Collapsed);
	AddVertical(SettingsRows, Row, FMargin(0.0f, 8.0f));
	FAcSettingsSearchIndex::FRowNote& Note = SearchIndex->Notes.FindOrAdd(Row);
	Note.bStandIn = true;
	Note.StandsFor = StandsFor;
}

void UAcSettingsWidget::HandleSearchTextChanged(const FText& Text)
{
	if (!FAcSettingsSearchQuery(Text.ToString()).IsEmpty())
	{
		if (Shell.bShowingSettings)
		{
			RunSearch();
		}
		return;
	}
	const bool bFocused = IsSearchFieldFocused();
	if (!StopSearch())
	{
		return;
	}
	ShowSettingsPage();
	RestorePageScroll();
	if (bFocused)
	{
		FocusSearchField();
	}
}

void UAcSettingsWidget::RunSearch()
{
	FAcSettingsSearchIndex& Index = *SearchIndex;
	const FString Typed = SearchField->GetText().ToString();
	const bool bBegins = !Index.bActive;
	const bool bNewQuery = bBegins || Index.Typed != Typed;
	const bool bFocused = IsSearchFieldFocused();
	if (bBegins)
	{
		RememberPageScroll();
		if (BindingCapture.bActive || BindingCapture.PendingConflictChord.IsValid())
		{
			CancelBindingCapture();
		}
	}
	if (bNewQuery)
	{
		// A question belongs to the rows it was asked on, as on a page switch. Its answer hands the keyboard back to
		// the button that asked, and the player is typing.
		const bool bDismissed = DismissLayoutPrompts();
		if ((DismissBindingProfileName() || bDismissed) && bFocused)
		{
			SearchField->SetKeyboardFocus();
			SearchField->MoveCaretToEnd();
		}
	}
	if (IsGameplayPageStale())
	{
		ClearSettingsRows();
	}
	Index.bActive = true;
	Index.Typed = Typed;
	SettingsRows = nullptr;
	if (bBegins || Index.bStale)
	{
		ReadSearchPages();
	}
	Index.Found = FindSettings(FAcSettingsSearchQuery(Typed), Index.Pages);

	if (SettingsTitle)
	{
		AcSettingsWidgetPrivate::RegisterHeadingText(SettingsTitle, Index.Found.bClosest
			? LOCTEXT("ClosestResultsTitle", "Closest Matches") : LOCTEXT("SearchResultsTitle", "Search Results"));
	}
	ApplyCategorySelection();
	if (bBegins)
	{
		RefreshFromModel();
	}
	else
	{
		LayOutSearchResults();
	}
	MarkSearchResults();
	ApplyRowWrapWidths();
	if (bNewQuery)
	{
		SettingsScroll->SetScrollOffset(0.0f);
		int32 Count = 0;
		for (const FAcSettingsFoundPage& Page : Index.Found.Pages)
		{
			for (const FAcSettingsFoundSection& Section : Page.Sections)
			{
				Count += Section.Options.Num();
			}
		}
		AnnounceAccessibility(FText::Format(LOCTEXT("SearchResultsAnnouncement",
			"{0} {0}|plural(one=setting,other=settings) found"), FText::AsNumber(Count)));
	}
}

/** The words Widget and what is under it show, one after the other; a binding's keys go to OutKeys instead. */
static void CollectWords(UWidget& Widget, TArray<FString>& OutWords, TArray<FString>& OutKeys)
{
	const auto Add = [&OutWords, &OutKeys](UWidget& Part)
	{
		if (const UTextBlock* Text = Cast<UTextBlock>(&Part))
		{
			OutWords.Add(Text->GetText().ToString());
		}
		else if (const UAcSettingsBindingButton* Binding = Cast<UAcSettingsBindingButton>(&Part))
		{
			if (!Binding->GetShownChord().IsEmpty())
			{
				OutKeys.Add(Binding->GetShownChord());
				OutKeys.Add(Binding->GetLabel().ToString());
			}
		}
		else if (const UAcUiButton* Button = Cast<UAcUiButton>(&Part))
		{
			OutWords.Add(Button->GetLabel().ToString());
		}
		else if (const UAcUiTabStrip* Strip = Cast<UAcUiTabStrip>(&Part))
		{
			for (const FText& Label : Strip->GetLabels())
			{
				OutWords.Add(Label.ToString());
			}
		}
	};
	UWidgetTree::ForWidgetAndChildren(&Widget, [&Add](UWidget* Part)
	{
		if (Part)
		{
			Add(*Part);
		}
	});
}

/** The first control in Row the player can use now, a slider or a check box before a button. */
static UWidget* FindRowControl(UWidget& Row, bool bEvenDisabled)
{
	UWidget* Button = nullptr;
	UWidget* Main = nullptr;
	const auto Look = [&Button, &Main, bEvenDisabled](UWidget& Part)
	{
		if (!Part.GetIsEnabled() && !bEvenDisabled)
		{
			return;
		}
		if (!Main && (Part.IsA<UAcUiSlider>() || Part.IsA<UAcUiCheckBox>()))
		{
			Main = &Part;
		}
		else if (!Button && (Part.IsA<UAcUiButton>() || Part.IsA<UAcUiKitButton>()))
		{
			Button = &Part;
		}
	};
	UWidgetTree::ForWidgetAndChildren(&Row, [&Look](UWidget* Part)
	{
		if (Part)
		{
			Look(*Part);
			AcUiKitChrome::ForEachKitControlDeep(*Part, Look);
		}
	});
	return Main ? Main : Button;
}

/** A heading row's words (AddHeadingRow names the row after them); null for any other row. */
static const UTextBlock* FindHeading(const UWidget& Row)
{
	const UHorizontalBox* Box = Cast<UHorizontalBox>(&Row);
	FString Name = Row.GetName();
	if (!Box || !Name.RemoveFromEnd(TEXT("Row")))
	{
		return nullptr;
	}
	for (const UWidget* Child : Box->GetAllChildren())
	{
		if (Child && Child->IsA<UTextBlock>() && Child->GetName() == Name)
		{
			return Cast<UTextBlock>(Child);
		}
	}
	return nullptr;
}

void UAcSettingsWidget::ReadSearchPages()
{
	FAcSettingsSearchIndex& Index = *SearchIndex;
	for (const TCHAR* const Name : SearchedCategories)
	{
		const FName Category(Name);
		if (Category == TEXT("Gamepad") && !bHasGamepadPage)
		{
			continue;
		}
		if (!SettingsPageCache.Contains(Category))
		{
			BuildPageWidgets(Category);
		}
		FinishPageBuiltAhead(Category);
	}
	ResetFocusLists();
	for (const TPair<FName, FSettingsPage>& Page : SettingsPageCache)
	{
		for (const TWeakObjectPtr<UButton>& Button : Page.Value.FocusButtons)
		{
			if (UButton* Kept = Button.Get()) { FocusButtons.Add(Kept); }
		}
		for (const TWeakObjectPtr<UWidget>& Control : Page.Value.FocusControls)
		{
			if (UWidget* Kept = Control.Get()) { FocusControls.Add(Kept); }
		}
	}
	// A hidden page's values wait for its next show.
	if (const UAcSettingsModel* Model = GetSettingsModel())
	{
		TGuardValue<bool> Refreshing(Shell.bRefreshing, true);
		RefreshPageRows(*Model);
	}
	if (!Index.bStale)
	{
		return;
	}
	Index.bStale = false;
	Index.Pages.Reset();
	const FText BindingWords = LOCTEXT("BindingSearchWords",
		"key keys keybind keybinding binding hotkey shortcut keyboard mouse button controls");
	const FText ButtonWords = LOCTEXT("ButtonSearchWords", "binding button controller gamepad joypad pad controls");
	for (const TCHAR* const Name : SearchedCategories)
	{
		const FName Category(Name);
		const UVerticalBox* const Rows = SettingsPageRows.FindRef(Category);
		if (!Rows || (Category == TEXT("Gamepad") && !bHasGamepadPage))
		{
			continue;
		}
		FAcSettingsSearchPage& Page = Index.Pages.AddDefaulted_GetRef();
		Page.Category = Category;
		Page.Sections.AddDefaulted();
		for (int32 RowIndex = 0; RowIndex < Rows->GetChildrenCount(); ++RowIndex)
		{
			UWidget* const Row = Rows->GetChildAt(RowIndex);
			if (!Row)
			{
				continue;
			}
			const FAcSettingsSearchIndex::FRowNote* const Note = Index.Notes.Find(Row);
			if (Note && Note->bColumns)
			{
				Page.ColumnsRow = RowIndex;
				continue;
			}
			if (Note && Note->bSectionNote)
			{
				Page.Sections.Last().NoteRows.Add(RowIndex);
				continue;
			}
			const bool bJoined = Note && Note->RowCount > 0;
			if (const UTextBlock* const Heading = bJoined ? nullptr : FindHeading(*Row))
			{
				FAcSettingsSearchSection& Section = Page.Sections.AddDefaulted_GetRef();
				Section.HeadingRow = RowIndex;
				Section.Title = Heading->GetText();
				continue;
			}
			const FCopyColumn* const Column = CopyColumns.Find(Row);
			const UAcUiButton* const Button = Cast<UAcUiButton>(Row);
			if (!bJoined && !Column && !Button)
			{
				if (FindRowControl(*Row, true))
				{
					Page.UnnamedRows.Add(Row->GetName());
				}
				continue;
			}

			FAcSettingsSearchOption Option;
			Option.FirstRow = RowIndex;
			Option.RowCount = bJoined ? Note->RowCount : 1;
			Option.Section = Page.Sections.Num() - 1;
			TArray<FString> Words;
			TArray<FString> Keys;
			for (int32 Part = 0; Part < Option.RowCount; ++Part)
			{
				if (UWidget* const Child = Rows->GetChildAt(RowIndex + Part))
				{
					CollectWords(*Child, Words, Keys);
				}
			}
			if (bJoined)
			{
				Option.Name = Note->Name;
			}
			else if (Button)
			{
				Option.Name = Button->GetLabel();
			}
			else if (!Words.IsEmpty())
			{
				// The copy column comes first, its label first in it.
				Option.Name = FText::FromString(Words[0]);
			}
			if (Option.Name.IsEmptyOrWhitespace())
			{
				Page.UnnamedRows.Add(Row->GetName());
			}
			if (Note)
			{
				Words.Add(Note->Tooltip.ToString());
			}
			UWidgetTree::ForWidgetAndChildren(Row, [&Index, &Words, &Option, this](UWidget* Part)
			{
				if (const UAcUiStepper* Stepper = Cast<UAcUiStepper>(Part))
				{
					Words.Add(Index.Choices.FindRef(Stepper->GetPayload().Key).ToString()
						.Replace(TEXT("Apply to commit."), TEXT("")));
				}
				Option.bBinding |= Part && Part->IsA<UAcSettingsBindingButton>();
			});
			FString Other = Note ? Note->Words.ToString() : FString();
			if (Option.bBinding)
			{
				Other += TEXT(" ") + (Category == TEXT("Gamepad") ? ButtonWords : BindingWords).ToString();
			}
			Option.Text.Name = FAcSettingsSearchText::Normalize(Option.Name.ToString());
			Option.Text.Words = FAcSettingsSearchText::Normalize(Other + TEXT(" ") + FString::Join(Keys, TEXT(" ")));
			Option.Text.Place = FAcSettingsSearchText::Normalize(Page.Sections[Option.Section].Title.ToString() + TEXT(" ") +
				CategoryDisplayName(Category).ToString());
			Option.Text.Description = FAcSettingsSearchText::Normalize(FString::Join(Words, TEXT(" ")));
			Option.Text.Keys = FString::Join(Keys, TEXT(" "));
			Page.Options.Add(MoveTemp(Option));
			RowIndex += Page.Options.Last().RowCount - 1;
		}
	}
}

void UAcSettingsWidget::LayOutSearchResults()
{
	if (!IsSearching())
	{
		return;
	}
	FAcSettingsSearchIndex& Index = *SearchIndex;
	// A stand-in shows while the row it stands for does not.
	for (const TPair<TWeakObjectPtr<const UWidget>, FAcSettingsSearchIndex::FRowNote>& Note : Index.Notes)
	{
		UWidget* const Row = Note.Value.bStandIn ? const_cast<UWidget*>(Note.Key.Get()) : nullptr;
		if (Row)
		{
			const UWidget* const Real = Note.Value.StandsFor.Get();
			Row->SetVisibility(Real && Real->GetVisibility() != ESlateVisibility::Collapsed
				? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
		}
	}
	TArray<UWidget*> Shown;
	for (const FAcSettingsFoundPage& Found : Index.Found.Pages)
	{
		const FAcSettingsSearchPage& Page = Index.Pages[Found.Page];
		UAcSettingsPageBox* const Rows = Cast<UAcSettingsPageBox>(SettingsPageRows.FindRef(Page.Category));
		if (!Rows)
		{
			continue;
		}
		TArray<int32> ShownRows;
		bool bColumnsShown = false;
		for (const FAcSettingsFoundSection& FoundSection : Found.Sections)
		{
			TArray<int32> OptionRows;
			bool bBindings = false;
			for (const int32 OptionIndex : FoundSection.Options)
			{
				const FAcSettingsSearchOption& Option = Page.Options[OptionIndex];
				bool bOffered = false;
				for (int32 Row = Option.FirstRow; Row < Option.FirstRow + Option.RowCount; ++Row)
				{
					const UWidget* const Part = Rows->GetChildAt(Row);
					bOffered |= Part && Part->GetVisibility() != ESlateVisibility::Collapsed;
				}
				for (int32 Row = 0; bOffered && Row < Option.RowCount; ++Row)
				{
					OptionRows.Add(Option.FirstRow + Row);
				}
				bBindings |= bOffered && Option.bBinding;
			}
			if (OptionRows.IsEmpty())
			{
				continue;
			}
			const FAcSettingsSearchSection& Section = Page.Sections[FoundSection.Section];
			if (Section.HeadingRow != INDEX_NONE)
			{
				ShownRows.Add(Section.HeadingRow);
			}
			ShownRows.Append(Section.NoteRows);
			if (bBindings && !bColumnsShown && Page.ColumnsRow != INDEX_NONE)
			{
				bColumnsShown = true;
				ShownRows.Add(Page.ColumnsRow);
			}
			ShownRows.Append(OptionRows);
		}
		if (ShownRows.IsEmpty())
		{
			continue;
		}
		Rows->ShowOnly(ShownRows);

		TObjectPtr<UWidget>& Heading = SearchCategoryHeadings.FindOrAdd(Page.Category);
		if (!Heading)
		{
			const FText Title = CategoryDisplayName(Page.Category);
			UTextBlock* const Text = AcTextStyle::MakeText(WidgetTree,
				MakeUniqueObjectName(WidgetTree, UTextBlock::StaticClass(), *(TEXT("SearchCategory") + Page.Category.ToString())),
				Title, AcTextStyle::EAcTextRole::Title, AcTextStyle::EAcTextSurface::Settings, SearchCategorySize);
			AcSettingsWidgetPrivate::RegisterHeadingText(Text, Title);
			AddHeadingRow(WidgetTree, SettingsPages, Text, FMargin(0.0f));
			Heading = SettingsPages->GetChildAt(SettingsPages->GetChildrenCount() - 1);
		}
		else if (Heading->GetParent() != SettingsPages)
		{
			SettingsPages->AddChild(Heading);
		}
		if (UVerticalBoxSlot* const HeadingSlot = Cast<UVerticalBoxSlot>(Heading->Slot))
		{
			const FMargin HeadingPadding(0.0f, Shown.IsEmpty() ? 0.0f : SearchCategoryGap, 0.0f, 0.0f);
			if (HeadingSlot->GetPadding() != HeadingPadding)
			{
				HeadingSlot->SetPadding(HeadingPadding);
			}
		}
		if (Rows->GetParent() != SettingsPages)
		{
			SettingsPages->AddChild(Rows);
		}
		Shown.Add(Heading);
		Shown.Add(Rows);
	}
	if (Shown.IsEmpty())
	{
		if (!SearchState)
		{
			SearchState = WidgetTree->ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("SettingsSearchState"));
			SearchState->SetAction(LOCTEXT("ClearSettingsSearch", "Clear Search"), FAcUiPayload());
			SearchState->GetActionButton()->SetShellFocusable(true, AcTextStyle::EAcTextSurface::Settings);
			SearchState->OnPayloadActionClicked().AddWeakLambda(this, [this](UAcUiStateBlock&, const FAcUiPayload&)
			{
				SearchField->ClearSearch();
				FocusSearchField();
			});
		}
		SearchState->SetState(EAcUiStateKind::Empty, FText::Format(LOCTEXT("NoSettingsMatch", "No settings match \"{0}\""),
			FText::FromString(Index.Typed.TrimStartAndEnd())),
			LOCTEXT("NoSettingsMatchDetail", "Try fewer words or another name for it."));
		if (SearchState->GetParent() != SettingsPages)
		{
			AddVertical(SettingsPages, SearchState, FMargin(0.0f, 40.0f, 0.0f, 0.0f));
		}
		Shown.Add(SearchState);
	}
	TArray<int32> Order;
	for (int32 Child = 0; Child < SettingsPages->GetChildrenCount(); ++Child)
	{
		UWidget* const Widget = SettingsPages->GetChildAt(Child);
		const ESlateVisibility Wanted = Shown.Contains(Widget) ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed;
		if (Widget->GetVisibility() != Wanted)
		{
			Widget->SetVisibility(Wanted);
		}
	}
	for (const UWidget* const Widget : Shown)
	{
		Order.Add(SettingsPages->GetChildIndex(Widget));
	}
	SettingsPages->ShowOnly(Order);
}

void UAcSettingsWidget::MarkSearchResults()
{
	if (!IsSearching())
	{
		return;
	}
	const FAcSettingsSearchQuery Query(SearchIndex->Typed);
	TArray<FAcSettingsTextMarks> Marks;
	const auto Mark = [&Marks, &Query](UWidget* Widget)
	{
		UTextBlock* const Text = Cast<UTextBlock>(Widget);
		const FString Shown = Text ? Text->GetText().ToString() : FString();
		TArray<FTextRange> Ranges = Query.FindMarks(Shown);
		if (!Ranges.IsEmpty())
		{
			Marks.Add({Text, Shown, MoveTemp(Ranges)});
		}
	};
	for (UWidget* const Shown : SettingsPages->GetShownChildren())
	{
		const UAcSettingsPageBox* const Rows = Cast<UAcSettingsPageBox>(Shown);
		for (UWidget* const Row : Rows ? Rows->GetShownChildren() : TArray<UWidget*>{Shown})
		{
			UWidgetTree::ForWidgetAndChildren(Row, Mark);
		}
	}
	// Text reads on the plate at 4.5:1: the accent plate alone is too light under gold and muted text.
	SettingsPages->SetMarks(MoveTemp(Marks), AcUiPresentation::IsHighContrast() ? AcTextStyle::Selection()
		: AcTextStyle::AccentPlate().CopyWithNewOpacity(SearchMarkOpacity));
}

bool UAcSettingsWidget::StopSearch()
{
	if (!IsSearching())
	{
		return false;
	}
	FAcSettingsSearchIndex& Index = *SearchIndex;
	Index.bActive = false;
	Index.Typed.Reset();
	Index.Found = FAcSettingsFound();
	SettingsPages->SetMarks({}, FLinearColor::Transparent);
	for (const TPair<TWeakObjectPtr<const UWidget>, FAcSettingsSearchIndex::FRowNote>& Note : Index.Notes)
	{
		UWidget* const Row = Note.Value.bStandIn ? const_cast<UWidget*>(Note.Key.Get()) : nullptr;
		if (Row)
		{
			Row->SetVisibility(ESlateVisibility::Collapsed);
		}
	}
	for (const TPair<FName, TObjectPtr<UVerticalBox>>& Page : SettingsPageRows)
	{
		if (UAcSettingsPageBox* const Rows = Cast<UAcSettingsPageBox>(Page.Value))
		{
			Rows->ShowAll();
		}
	}
	SettingsPages->ShowAll();
	for (UWidget* const Child : SettingsPages->GetAllChildren())
	{
		Child->SetVisibility(ESlateVisibility::Collapsed);
	}
	if (!SearchField->GetText().IsEmpty())
	{
		SearchField->SetText(FText::GetEmpty());
	}
	return true;
}

void UAcSettingsWidget::RebuildSearchedRows()
{
	const FSettingsPage* const Page = SettingsPageCache.Find(Shell.ActiveCategory);
	const float Offset = Page ? Page->ScrollOffset : 0.0f;
	ClearSettingsRows();
	RunSearch();
	if (FSettingsPage* const Rebuilt = SettingsPageCache.Find(Shell.ActiveCategory))
	{
		Rebuilt->ScrollOffset = Offset;
	}
}

void UAcSettingsWidget::ShowBindingChange()
{
	if (!IsSearching())
	{
		RebuildSettingsRows();
		return;
	}
	// The row stays though its new key may not match; the next letter typed reads the keys again.
	SearchIndex->bStale = true;
	RefreshFromModel();
	MarkSearchResults();
}

void UAcSettingsWidget::RefreshDefaultsButton(bool bReady)
{
	if (DefaultsButton)
	{
		DefaultsButton->SetIsEnabled(bReady && !IsSearching());
		DefaultsButton->SetTooltip(IsSearching() ? LOCTEXT("DefaultsWhileSearching",
			"Defaults resets every page, not only these results. Clear the search to use it.") : FText::GetEmpty(), false);
	}
}

bool UAcSettingsWidget::FocusSearchField()
{
	if (!SearchField || !Shell.bShowingSettings)
	{
		return false;
	}
	SearchField->SetKeyboardFocus();
	return true;
}

bool UAcSettingsWidget::IsSearchFieldFocused() const
{
	return SearchField && (SearchField->HasKeyboardFocus() || SearchField->HasFocusedDescendants());
}

bool UAcSettingsWidget::FocusFirstSearchResult()
{
	if (!IsSearching())
	{
		return false;
	}
	for (UWidget* const Shown : SettingsPages->GetShownChildren())
	{
		if (Shown == SearchState)
		{
			SearchState->GetActionButton()->SetKeyboardFocus();
			return true;
		}
		const UAcSettingsPageBox* const Rows = Cast<UAcSettingsPageBox>(Shown);
		if (!Rows)
		{
			continue;
		}
		for (UWidget* const Row : Rows->GetShownChildren())
		{
			UWidget* const Control = Row->GetVisibility() == ESlateVisibility::Collapsed ? nullptr : FindRowControl(*Row, false);
			if (Control)
			{
				Control->SetKeyboardFocus();
				SettingsScroll->ScrollWidgetIntoView(Control);
				return true;
			}
		}
	}
	return false;
}

bool UAcSettingsWidget::HandleSearchKey(const FKeyEvent& KeyEvent)
{
	if (!Shell.bShowingSettings || IsBrightnessCalibrationOpen() || IsThemePickerOpen() ||
		(SettingsSubsystem && SettingsSubsystem->IsDisplayConfirmationPending()))
	{
		return false;
	}
	const FKey Key = KeyEvent.GetKey();
	if (Key == EKeys::F && KeyEvent.IsControlDown() && !KeyEvent.IsAltDown() && !KeyEvent.IsShiftDown())
	{
		return FocusSearchField();
	}
	return (Key == EKeys::Enter || Key == EKeys::Down) && IsSearchFieldFocused() && FocusFirstSearchResult();
}

#undef LOCTEXT_NAMESPACE
