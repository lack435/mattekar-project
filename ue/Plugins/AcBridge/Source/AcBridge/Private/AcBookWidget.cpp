#include "AcBookWidget.h"

#include "AcBookDomain.h"
#include "AcTextStyle.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiPage.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTextArea.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Framework/Application/SlateApplication.h"

#define LOCTEXT_NAMESPACE "MattekarBook"

static const FName GAcBookWidgetPanelId(TEXT("Book"));
/** The registry's sizes when its row is missing (never in practice). */
static const FVector2D GAcBookFallbackSize(460.0, 600.0);
static const FVector2D GAcBookFallbackMinimum(360.0, 440.0);
/** The gap between the page's text and the lines under it (the cut-short note, the author). */
static constexpr float GAcBookAfterTextGap = 10.0f;

UAcBookWidget::UAcBookWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = GAcBookWidgetPanelId;
}

TSharedRef<SWidget> UAcBookWidget::RebuildWidget()
{
	if (!WidgetTree->RootWidget)
	{
		UWidgetTree& Tree = *WidgetTree;
		UCanvasPanel* Canvas = Tree.ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("BookCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Tree.RootWidget = Canvas;
		// ADR 0046 P3: the registry gives the window's outer size and its minimum.
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(GAcBookWidgetPanelId);
		const FVector2D DefaultSize = Descriptor && Descriptor->DefaultSize.X > 0.0
			? Descriptor->DefaultSize : GAcBookFallbackSize;
		const FVector2D MinSize = Descriptor && Descriptor->MinSize.X > 0.0 ? Descriptor->MinSize : GAcBookFallbackMinimum;
		Frame = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("BookFrame"));
		Frame->SetWidthOverride(static_cast<float>(DefaultSize.X));
		Frame->SetHeightOverride(static_cast<float>(DefaultSize.Y));
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			// Only where the window manager has no placement for it (it opens centred on screen).
			FrameSlot->SetAnchors(FAnchors(0.5f, 0.5f));
			FrameSlot->SetAlignment(FVector2D(0.5, 0.5));
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);
		SetHudResizableRoot(Frame, MinSize);
		WindowChrome = Tree.ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(), TEXT("BookWindowFrame"));
		WindowChrome->SetTitle(LOCTEXT("WindowTitle", "Book"));
		Frame->AddChild(WindowChrome);

		// ADR 0046 section 3: a book's page is a document, so it sits on vellum and fills the window.
		Sheet = Tree.ConstructWidget<UAcUiPage>(UAcUiPage::StaticClass(), TEXT("BookPage"));
		WindowChrome->AddChild(Sheet);
		UOverlay* Area = Tree.ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("BookPageArea"));
		Sheet->SetContent(Area);
		PageScroll = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("BookPageScroll"));
		PageScroll->SetScrollbarThickness(FVector2D(AcUiKitMetrics::ListScrollBarThickness));
		if (UOverlaySlot* ScrollSlot = Area->AddChildToOverlay(PageScroll))
		{
			ScrollSlot->SetHorizontalAlignment(HAlign_Fill);
			ScrollSlot->SetVerticalAlignment(VAlign_Fill);
		}
		PageText = UAcUiPage::MakeText(Tree, TEXT("BookPageText"), FText::GetEmpty(), AcTextStyle::EAcTextRole::Lore);
		PageScroll->AddChild(PageText);
		TruncatedNote = UAcUiPage::MakeText(Tree, TEXT("BookPageCutShort"),
			LOCTEXT("CutShort", "This page is too long to show in full."), AcTextStyle::EAcTextRole::Body, true);
		if (UScrollBoxSlot* NoteSlot = Cast<UScrollBoxSlot>(PageScroll->AddChild(TruncatedNote)))
		{
			NoteSlot->SetPadding(FMargin(0.0f, GAcBookAfterTextGap, 0.0f, 0.0f));
		}
		// Retail names each page by its author alone (gmBookUI::UpdateMenu's page list): the name, muted, under the
		// page as its signature.
		AuthorText = UAcUiPage::MakeText(Tree, TEXT("BookPageAuthor"), FText::GetEmpty(), AcTextStyle::EAcTextRole::Body,
			true);
		AuthorText->SetJustification(ETextJustify::Right);
		if (UScrollBoxSlot* AuthorSlot = Cast<UScrollBoxSlot>(PageScroll->AddChild(AuthorText)))
		{
			AuthorSlot->SetPadding(FMargin(0.0f, GAcBookAfterTextGap, 0.0f, 0.0f));
			AuthorSlot->SetHorizontalAlignment(HAlign_Fill);
		}
		PageState = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("BookPageState"));
		PageState->SetSurface(EAcUiSurface::Vellum);
		if (UOverlaySlot* StateSlot = Area->AddChildToOverlay(PageState))
		{
			StateSlot->SetHorizontalAlignment(HAlign_Fill);
			StateSlot->SetVerticalAlignment(VAlign_Top);
		}
		// v160: a page the player may write on is the kit's text area, drawn for the vellum, filling the page. It
		// takes the keyboard only when clicked into.
		PageEditor = Tree.ConstructWidget<UAcUiTextArea>(UAcUiTextArea::StaticClass(), TEXT("BookPageEditor"));
		PageEditor->SetSurface(EAcUiSurface::Vellum);
		PageEditor->SetVisibility(ESlateVisibility::Collapsed);
		PageEditor->OnTextChanged.AddUniqueDynamic(this, &UAcBookWidget::HandleEditorTextChanged);
		if (UOverlaySlot* EditorSlot = Area->AddChildToOverlay(PageEditor))
		{
			EditorSlot->SetHorizontalAlignment(HAlign_Fill);
			EditorSlot->SetVerticalAlignment(VAlign_Fill);
		}

		// The footer: Previous and Next, beside the frame's page line.
		UHorizontalBox* Actions = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("BookFooterActions"));
		PreviousButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("BookPrevious"));
		PreviousButton->SetRole(EAcUiButtonRole::Secondary);
		PreviousButton->SetLabel(LOCTEXT("Previous", "Previous"));
		PreviousButton->OnPayloadClicked().AddUObject(this, &UAcBookWidget::HandlePreviousClicked);
		if (UHorizontalBoxSlot* PreviousSlot = Actions->AddChildToHorizontalBox(PreviousButton))
		{
			PreviousSlot->SetPadding(FMargin(0.0f, 0.0f, AcUiKitMetrics::ConfirmationButtonGap, 0.0f));
			PreviousSlot->SetVerticalAlignment(VAlign_Center);
		}
		NextButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("BookNext"));
		NextButton->SetRole(EAcUiButtonRole::Secondary);
		NextButton->SetLabel(LOCTEXT("Next", "Next"));
		NextButton->OnPayloadClicked().AddUObject(this, &UAcBookWidget::HandleNextClicked);
		if (UHorizontalBoxSlot* NextSlot = Actions->AddChildToHorizontalBox(NextButton))
		{
			NextSlot->SetVerticalAlignment(VAlign_Center);
		}
		WindowChrome->SetFooterActions(Actions);
		ShownGeneration = 0u;
		ShownPage = INDEX_NONE;
		bShownBefore = false;
	}
	return Super::RebuildWidget();
}

void UAcBookWidget::NativeConstruct()
{
	Super::NativeConstruct();
	// #2475: a page that grows past its view moves nothing.
	if (PageScroll)
	{
		KeepScrollBarRoom(*PageScroll);
	}
	// The scroll bar is drawn for the vellum and follows the theme and contrast.
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]()
	{
		ApplyTheme();
		Refresh();
	});
	ApplyTheme();
	Refresh();
}

void UAcBookWidget::NativeDestruct()
{
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	Super::NativeDestruct();
}

void UAcBookWidget::ApplyTheme()
{
	if (PageScroll)
	{
		PageScroll->SetWidgetBarStyle(AcUiKitStyle::MakeScrollBarStyle(AcUiPresentation::IsHighContrast(),
			EAcUiSurface::Vellum));
	}
}

void UAcBookWidget::Refresh()
{
	if (!Domain || !Domain->IsWindowShown())
	{
		SetVisibility(ESlateVisibility::Collapsed);
		bShownBefore = false;
		return;
	}
	// The widget owns a viewport-sized canvas: it stays out of the hit-test path outside the painted frame.
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	if (!WindowChrome || !PageText || !PageState || !PageEditor || !PreviousButton || !NextButton)
	{
		return;
	}
	// Retail's title, never an id: the inscription, else the book's name.
	const FString& Title = Domain->GetTitle();
	const FText TitleText = Title.IsEmpty() ? LOCTEXT("WindowTitle", "Book") : FText::FromString(Title);
	if (!WindowChrome->GetTitle().EqualTo(TitleText))
	{
		WindowChrome->SetTitle(TitleText);
	}
	ApplyPage();
	ApplyFooter();
	if (!bShownBefore)
	{
		RequestLayoutSettle();
		bShownBefore = true;
	}
}

void UAcBookWidget::ApplyPage()
{
	const FAcBookPageState* Page = Domain->FindCurrentPage();
	const bool bNewPage = Domain->GetBookGeneration() != ShownGeneration || Domain->GetCurrentPage() != ShownPage;
	ShownGeneration = Domain->GetBookGeneration();
	ShownPage = Domain->GetCurrentPage();

	// A page the player may write on is their draft in the text area; any other is read.
	const bool bEditable = Domain->IsPageEditable();
	bool bShowState = true;
	if (bEditable)
	{
		bShowState = false;
	}
	else if (Domain->GetPageCount() == 0)
	{
		if (Domain->IsNativeBook() && Domain->IsPageRequestPending())
		{
			PageState->SetState(EAcUiStateKind::Loading, LOCTEXT("AddingPage", "Adding a page..."), FText::GetEmpty());
		}
		else
		{
			PageState->SetState(EAcUiStateKind::Empty, LOCTEXT("BlankBook", "This book is blank."), FText::GetEmpty());
		}
	}
	else if (Page && !Page->bTextIncluded)
	{
		if (Domain->IsNativeBook() && !Domain->IsPageRequestPending())
		{
			PageState->SetState(EAcUiStateKind::Empty, LOCTEXT("PageUnavailable", "This page is unavailable."),
				FText::GetEmpty());
		}
		else
		{
			// Retail asks the server for a page sent without its text when it turns to it.
			PageState->SetState(EAcUiStateKind::Loading, LOCTEXT("Fetching", "Fetching this page..."), FText::GetEmpty());
		}
	}
	else if (!Page || Page->Text.TrimStartAndEnd().IsEmpty())
	{
		PageState->SetState(EAcUiStateKind::Empty, LOCTEXT("BlankPage", "This page is blank."), FText::GetEmpty());
	}
	else
	{
		bShowState = false;
	}
	const bool bReading = !bShowState && !bEditable;
	PageState->SetVisibility(bShowState ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	PageScroll->SetVisibility(bReading ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	bool bChanged = bNewPage;
	if (ApplyEditor(bEditable))
	{
		bChanged = true;
	}

	const FText Text = bReading ? FText::FromString(Page->Text) : FText::GetEmpty();
	const FText Author = Page && !Page->Author.IsEmpty() ? FText::FromString(Page->Author) : FText::GetEmpty();
	const bool bCutShort = bReading && Page->bTextTruncated;
	if (!PageText->GetText().EqualTo(Text))
	{
		PageText->SetText(Text);
		bChanged = true;
	}
	if (!AuthorText->GetText().EqualTo(Author))
	{
		AuthorText->SetText(Author);
		bChanged = true;
	}
	// The author signs a page that has words on it; a blank or fetching page shows only its state.
	const ESlateVisibility AuthorVisibility = bReading && !Author.IsEmpty()
		? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
	if (AuthorText->GetVisibility() != AuthorVisibility)
	{
		AuthorText->SetVisibility(AuthorVisibility);
		bChanged = true;
	}
	const ESlateVisibility NoteVisibility = bCutShort ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
	if (TruncatedNote->GetVisibility() != NoteVisibility)
	{
		TruncatedNote->SetVisibility(NoteVisibility);
		bChanged = true;
	}
	if (bNewPage)
	{
		// Another page, or another book: read from its top.
		PageScroll->ScrollToStart();
	}
	if (bChanged)
	{
		// #2475: wrapping text that changed lays the window out on its next paint.
		RequestLayoutSettle();
	}
}

bool UAcBookWidget::ApplyEditor(bool bEditable)
{
	bool bChanged = false;
	const ESlateVisibility EditorVisibility = bEditable ? ESlateVisibility::Visible : ESlateVisibility::Collapsed;
	if (PageEditor->GetVisibility() != EditorVisibility)
	{
		if (!bEditable && PageEditor->HasKeyboardFocus() && FSlateApplication::IsInitialized())
		{
			// The page can no longer be written on: the keyboard goes back to the game, never to a hidden area.
			FSlateApplication::Get().SetAllUserFocusToGameViewport(EFocusCause::SetDirectly);
		}
		PageEditor->SetVisibility(EditorVisibility);
		bChanged = true;
	}
	if (!bEditable)
	{
		return bChanged;
	}
	// The area shows the draft: the page's own text when it shows, what the page kept of the player's typing after.
	const FString& Draft = Domain->GetDraft();
	if (!PageEditor->GetText().ToString().Equals(Draft, ESearchCase::CaseSensitive))
	{
		PageEditor->SetText(FText::FromString(Draft));
		bChanged = true;
	}
	// While a save, turn or close is on its way the page holds still, so what goes is what the player sees.
	const bool bBusy = Domain->IsBusy();
	if (PageEditor->GetIsReadOnly() != bBusy)
	{
		PageEditor->SetIsReadOnly(bBusy);
	}
	return bChanged;
}

void UAcBookWidget::ApplyFooter()
{
	const int32 PageCount = Domain->GetPageCount();
	const int32 Current = Domain->GetCurrentPage();
	const bool bHasPrevious = Domain->HasPreviousPage();
	const bool bHasNext = Domain->HasNextPage();
	const FText NoPages = LOCTEXT("NoPages", "This book has no pages.");
	PreviousButton->SetIsEnabled(bHasPrevious);
	PreviousButton->SetTooltip(PageCount == 0 ? NoPages
		: bHasPrevious ? LOCTEXT("PreviousTooltip", "Turn to the previous page.")
		: LOCTEXT("FirstPage", "This is the first page."), true);
	// On the last page of a book with room, Next adds a page, as retail's does.
	const bool bAddPage = Domain->IsAddPageOffered();
	const bool bCanAddPage = bAddPage && Domain->CanAddPage();
	const FText NextLabel = bAddPage ? LOCTEXT("AddPage", "Add page") : LOCTEXT("Next", "Next");
	if (!NextButton->GetLabel().EqualTo(NextLabel))
	{
		NextButton->SetLabel(NextLabel);
	}
	NextButton->SetIsEnabled(bAddPage ? bCanAddPage : bHasNext);
	NextButton->SetTooltip(bAddPage ? (bCanAddPage ? LOCTEXT("AddPageTooltip", "Add a page to this book.")
			: LOCTEXT("WriteFirst", "Write on this page first."))
		: PageCount == 0 ? NoPages
		: bHasNext ? LOCTEXT("NextTooltip", "Turn to the next page.")
		: LOCTEXT("LastPage", "This is the last page."), true);
	// The footer's line: the window's own warning while it has one, else where the reader is in the book.
	if (!Domain->GetStatus().IsEmpty())
	{
		WindowChrome->SetStatus(Domain->GetStatus(), Domain->GetStatusTone());
	}
	else if (Current >= 0 && Current < PageCount)
	{
		WindowChrome->SetStatus(FText::Format(LOCTEXT("PageOf", "Page {0} of {1}"), FText::AsNumber(Current + 1),
			FText::AsNumber(PageCount)), EAcUiTone::Muted);
	}
	else
	{
		WindowChrome->SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
	}
}

FText UAcBookWidget::GetPageText() const
{
	return PageText ? PageText->GetText() : FText::GetEmpty();
}

FText UAcBookWidget::GetAuthorText() const
{
	return AuthorText ? AuthorText->GetText() : FText::GetEmpty();
}

bool UAcBookWidget::IsAuthorShown() const
{
	return AuthorText && PageScroll && PageScroll->IsVisible() && AuthorText->IsVisible();
}

bool UAcBookWidget::IsTruncatedNoteShown() const
{
	return TruncatedNote && PageScroll && PageScroll->IsVisible() && TruncatedNote->IsVisible();
}

bool UAcBookWidget::IsStateShown() const
{
	return PageState && PageState->IsVisible();
}

bool UAcBookWidget::IsEditorShown() const
{
	return PageEditor && PageEditor->IsVisible();
}

void UAcBookWidget::HandlePreviousClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	if (Domain)
	{
		Domain->ShowPreviousPage();
	}
}

void UAcBookWidget::HandleNextClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	if (!Domain)
	{
		return;
	}
	if (Domain->IsAddPageOffered())
	{
		Domain->AddPage();
	}
	else
	{
		Domain->ShowNextPage();
	}
}

void UAcBookWidget::HandleEditorTextChanged(const FText& Text)
{
	if (!Domain)
	{
		return;
	}
	Domain->SetDraft(Text.ToString());
	// The area shows what the page kept (a character it cannot hold is gone), and Add page follows the draft.
	Refresh();
}

#undef LOCTEXT_NAMESPACE
