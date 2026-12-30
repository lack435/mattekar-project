#include "AcChat.h"

#include "AcChatDomain.h"
#include "AcServerFeatures.h"
#include "AcTextStyle.h"
#include "AcUiClassicArt.h"
#include "AcUiHudZones.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiSkinBorder.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/BorderSlot.h"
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
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformApplicationMisc.h"

// ADR 0046 P3: the Chat window's tree (its tab strip, log and entry) and its menus: the tab menu, the
// filter menu (a check box per kind), the rename menu, the log's right-click menu (Copy selection, Copy line,
// Copy all lines, Chat Settings), and a speaker's name menu (P4-8: Tell, Select, Copy selection, Copy line).

#define LOCTEXT_NAMESPACE "MattekarChat"

/** The tab menu's entries, by payload key. */
static const FName GAcChatMenuFilters(TEXT("Filters"));
static const FName GAcChatMenuRename(TEXT("Rename"));
static const FName GAcChatMenuNewTab(TEXT("NewTab"));
static const FName GAcChatMenuNewWindow(TEXT("NewWindow"));
static const FName GAcChatMenuMoveLeft(TEXT("MoveLeft"));
static const FName GAcChatMenuMoveRight(TEXT("MoveRight"));
static const FName GAcChatMenuPopOut(TEXT("PopOut"));
static const FName GAcChatMenuReturn(TEXT("Return"));
static const FName GAcChatMenuRemove(TEXT("Remove"));
static const FName GAcChatMenuSettings(TEXT("ChatSettings"));
static const FName GAcChatMenuCountUnread(TEXT("CountUnread"));
static const FName GAcChatMenuTimestamps(TEXT("Timestamps"));
/** The name menu's entries (P4-8). */
static const FName GAcChatMenuTell(TEXT("Tell"));
static const FName GAcChatMenuSelect(TEXT("Select"));
/** The log's and the name menu's copies. */
static const FName GAcChatMenuCopyLine(TEXT("CopyLine"));
static const FName GAcChatMenuCopyAll(TEXT("CopyAll"));
static const FName GAcChatMenuCopySelection(TEXT("CopySelection"));

/** "Copy selection", the first copy entry while the window's log holds a selection. */
static FAcUiMenuItem AcChatCopySelectionItem()
{
	FAcUiMenuItem Item;
	Item.Label = LOCTEXT("MenuCopySelection", "Copy Selection");
	Item.Payload.Key = GAcChatMenuCopySelection;
	return Item;
}

static UTextBlock* AcMakeChatText(UWidgetTree& Tree, FName Name, const FText& Text, AcTextStyle::EAcTextRole TextRole,
	int32 FontSize, AcTextStyle::EAcPaletteRole Color)
{
	UTextBlock* Result = Tree.ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), Name);
	Result->SetText(Text);
	AcTextStyle::RegisterText(Result, TextRole, AcTextStyle::EAcTextSurface::Hud, FontSize);
	AcTextStyle::RegisterTextColor(Result, Color);
	return Result;
}

TSharedRef<SWidget> UAcChatWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		BuildChatTree();
	}
	if (USizeBox* Frame = Cast<USizeBox>(WidgetTree->FindWidget(TEXT("ChatFrame"))))
	{
		// The canvas also holds the menus' anchors, so the frame is named as the layout root.
		SetHudLayoutRoot(Frame);
		SetHudResizableRoot(Frame, FVector2D(320.0f, 180.0f));
	}
	return Super::RebuildWidget();
}

void UAcChatWidget::BuildChatTree()
{
	UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
	Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	WidgetTree->RootWidget = Canvas;

	USizeBox* Frame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ChatFrame"));
	Frame->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Frame->SetWidthOverride(430.0f);
	Frame->SetHeightOverride(250.0f);
	if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
	{
		// Bottom-left: the Chat zone's slot (ADR 0046 P4), for every chat window; the main one follows
		// the narrow rule per viewport (UAcHudPanel::ApplyHudZoneDefault).
		AcUiHudZones::ApplySlot(*FrameSlot, TEXT("Chat"), AcUiHudZones::GReferenceViewport);
		FrameSlot->SetAutoSize(true);
	}

	// Under an interface skin with window art (ACUI), the HUD plate wears the thin border (#8689).
	UAcUiSkinBorder* Panel = WidgetTree->ConstructWidget<UAcUiSkinBorder>(UAcUiSkinBorder::StaticClass(), TEXT("Panel"));
	Panel->SetThinBorder(true);
	Panel->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	AcTextStyle::RegisterBrushColor(Panel, AcTextStyle::EAcPaletteRole::PanelInset, 0.92f);
	ChatPanel = Panel;
	Frame->AddChild(Panel);

	UVerticalBox* Stack = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("Stack"));
	Stack->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Panel->AddChild(Stack);
	if (UBorderSlot* StackSlot = Cast<UBorderSlot>(Stack->Slot))
	{
		StackSlot->SetHorizontalAlignment(HAlign_Fill);
		StackSlot->SetVerticalAlignment(VAlign_Fill);
	}

	// The header: the tabs, and on a tab's own window the control that returns it to Chat.
	UHorizontalBox* Header = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("Header"));
	if (UVerticalBoxSlot* HeaderSlot = Stack->AddChildToVerticalBox(Header))
	{
		HeaderSlot->SetHorizontalAlignment(HAlign_Fill);
	}
	ChatTabs = WidgetTree->ConstructWidget<UAcUiTabStrip>(UAcUiTabStrip::StaticClass(), TEXT("ChatTabs"));
	ChatTabs->SetClassicFilledOpenTab(true);
	if (UHorizontalBoxSlot* TabsSlot = Header->AddChildToHorizontalBox(ChatTabs))
	{
		TabsSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		TabsSlot->SetVerticalAlignment(VAlign_Bottom);
	}
	if (IsPrimaryWindow())
	{
		AddButton = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("ChatAdd"));
		AddButton->SetRole(EAcUiButtonRole::Compact);
		AddButton->SetLabel(FText::AsCultureInvariant(TEXT("+")));
		AddButton->SetAccessibleLabel(LOCTEXT("AddTabOrWindow", "New Chat Tab or Window"));
		AddButton->OnPayloadClicked().AddUObject(this, &UAcChatWidget::HandleAddClicked);
		// Plated, as the strip stands over the world in Classic; the size the radar's "+" has, the least a Compact
		// control shows its glyph in.
		USizeBox* AddBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ChatAddBox"));
		AddBox->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		AddBox->SetWidthOverride(28.0f);
		AddBox->SetHeightOverride(22.0f);
		AddBox->AddChild(AddButton);
		if (UHorizontalBoxSlot* AddSlot = Header->AddChildToHorizontalBox(AddBox))
		{
			AddSlot->SetHorizontalAlignment(HAlign_Right);
			AddSlot->SetVerticalAlignment(VAlign_Center);
			AddSlot->SetPadding(FMargin(4.0f, 0.0f, 0.0f, 0.0f));
		}
	}
	UAcUiButton* Return = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("DetachedCloseButton"));
	Return->SetRole(EAcUiButtonRole::Icon);
	Return->SetAccessibleLabel(LOCTEXT("ReturnToChat", "Return to Chat"));
	Return->AddChild(BuildReturnGlyph());
	DetachedCloseButton = Return;
	if (UHorizontalBoxSlot* ReturnSlot = Header->AddChildToHorizontalBox(Return))
	{
		ReturnSlot->SetHorizontalAlignment(HAlign_Right);
		ReturnSlot->SetVerticalAlignment(VAlign_Center);
		ReturnSlot->SetPadding(FMargin(4.0f, 0.0f, 0.0f, 0.0f));
	}

	// The body under the tabs: the log and the entry. In Classic it carries the window's ground, so the tabs stand
	// over the world as retail's do (ApplyPanelInset); elsewhere the panel around everything does.
	UBorder* Body = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("ChatBody"));
	Body->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	AcTextStyle::RegisterBrushColor(Body, AcTextStyle::EAcPaletteRole::PanelInset, 0.92f);
	ChatBody = Body;
	if (UVerticalBoxSlot* BodySlot = Stack->AddChildToVerticalBox(Body))
	{
		BodySlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		BodySlot->SetHorizontalAlignment(HAlign_Fill);
		BodySlot->SetVerticalAlignment(VAlign_Fill);
	}
	UVerticalBox* BodyStack = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ChatBodyStack"));
	BodyStack->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Body->AddChild(BodyStack);
	if (UBorderSlot* BodyStackSlot = Cast<UBorderSlot>(BodyStack->Slot))
	{
		BodyStackSlot->SetHorizontalAlignment(HAlign_Fill);
		BodyStackSlot->SetVerticalAlignment(VAlign_Fill);
	}

	ChatScroll = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("ChatScroll"));
	ChatScroll->SetClipping(EWidgetClipping::ClipToBounds);
	ChatScroll->SetScrollBarVisibility(ESlateVisibility::Visible);
	ChatScroll->SetAlwaysShowScrollbar(false);
	ChatScroll->SetAnimateWheelScrolling(false);
	// A right-click on the log opens its menu (P3-27c): the scroll box must not take the right button.
	ChatScroll->SetAllowRightClickDragScrolling(false);
	ApplyScrollBarTheme();
	UOverlay* LogArea = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("ChatLogArea"));
	LogArea->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	if (UVerticalBoxSlot* AreaSlot = BodyStack->AddChildToVerticalBox(LogArea))
	{
		AreaSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		AreaSlot->SetHorizontalAlignment(HAlign_Fill);
		AreaSlot->SetVerticalAlignment(VAlign_Fill);
		AreaSlot->SetPadding(FMargin(0.0f, 6.0f));
	}
	if (UOverlaySlot* ScrollSlot = LogArea->AddChildToOverlay(ChatScroll))
	{
		ScrollSlot->SetHorizontalAlignment(HAlign_Fill);
		ScrollSlot->SetVerticalAlignment(VAlign_Fill);
	}
	// #10364: over the log, so that nothing moves when it comes and goes; at the right, where a line's text seldom reaches,
	// clear of the scroll bar.
	NewLinesSign = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("ChatNewLines"));
	NewLinesSign->SetRole(EAcUiButtonRole::Secondary);
	NewLinesSign->SetLow(true);
	NewLinesSign->SetTooltip(LOCTEXT("NewLinesTooltip", "Go to the newest line"), true);
	NewLinesSign->SetVisibility(ESlateVisibility::Collapsed);
	NewLinesSign->OnPayloadClicked().AddUObject(this, &UAcChatWidget::HandleNewLinesClicked);
	if (UOverlaySlot* SignSlot = LogArea->AddChildToOverlay(NewLinesSign))
	{
		SignSlot->SetHorizontalAlignment(HAlign_Right);
		SignSlot->SetVerticalAlignment(VAlign_Bottom);
		SignSlot->SetPadding(FMargin(0.0f, 0.0f, 24.0f, 0.0f));
	}
	// The log: its empty state, then a pool of line blocks each in its kind's colour (AcChatLines.cpp).
	ChatLogLines = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ChatLogLines"));
	ChatLogLines->SetVisibility(ESlateVisibility::HitTestInvisible);
	if (UScrollBoxSlot* LinesSlot = Cast<UScrollBoxSlot>(ChatScroll->AddChild(ChatLogLines)))
	{
		LinesSlot->SetHorizontalAlignment(HAlign_Fill);
		LinesSlot->SetVerticalAlignment(VAlign_Top);
	}
	ChatLogEmpty = AcMakeChatText(*WidgetTree, TEXT("ChatLogEmpty"), FText::GetEmpty(), AcTextStyle::EAcTextRole::Chat, 12,
		AcTextStyle::EAcPaletteRole::TextMuted);
	ChatLogEmpty->SetAutoWrapText(true);
	if (UVerticalBoxSlot* EmptySlot = ChatLogLines->AddChildToVerticalBox(ChatLogEmpty))
	{
		EmptySlot->SetHorizontalAlignment(HAlign_Fill);
	}

	UAcUiTextField* Entry = WidgetTree->ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(), TEXT("ChatEntry"));
	ChatEntry = Entry;
	if (IsPrimaryWindow())
	{
		ChatEntryRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("ChatEntryRow"));
		ChatEntryRow->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		BuildTalkFocusControls(*ChatEntryRow);
		// Original View moves the field to retail's surface and returns it to this holder.
		USizeBox* EntryHolder = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ChatEntryHolder"));
		EntryHolder->SetContent(Entry);
		ChatEntryRow->AddChildToHorizontalBox(EntryHolder)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	UWidget* EntryContent = ChatEntryRow ? static_cast<UWidget*>(ChatEntryRow.Get()) : Entry;
	UVerticalBoxSlot* EntrySlot = BodyStack->AddChildToVerticalBox(EntryContent);
	EntrySlot->SetHorizontalAlignment(HAlign_Fill);
	EntrySlot->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 0.0f));
	ApplyPanelInset();
	BuildChatMenus(*Canvas);
}

void UAcChatWidget::ApplyPanelInset()
{
	if (ChatPanel == nullptr || ChatBody == nullptr)
	{
		return;
	}
	// #7687 Classic: the tabs are outlined, and stand over the world at the window's top as retail's do; the ground
	// starts under them, in the body. The other themes' tabs are bare labels, so the panel's ground and even inset
	// go around everything.
	static constexpr float Inset = 10.0f;
	static constexpr float ClassicBodyTop = 4.0f;
	const bool bClassicTabs = AcUiClassicArt::FindTab(true) != nullptr;
	// Nothing is drawn beside the tabs then, so a press there is the world's (IsWorldRoomAt).
	bClassicTabRoom = bClassicTabs;
	FSlateBrush PanelBrush = ChatPanel->Background;
	PanelBrush.DrawAs = bClassicTabs ? ESlateBrushDrawType::NoDrawType : ESlateBrushDrawType::Image;
	ChatPanel->SetBrush(PanelBrush);
	// A little clear room over the tabs, so the window's own edge does not clip their outline.
	static constexpr float ClassicTabsTop = 3.0f;
	ChatPanel->SetPadding(bClassicTabs ? FMargin(0.0f, ClassicTabsTop, 0.0f, 0.0f) : FMargin(Inset));
	FSlateBrush BodyBrush = ChatBody->Background;
	BodyBrush.DrawAs = bClassicTabs ? ESlateBrushDrawType::Image : ESlateBrushDrawType::NoDrawType;
	ChatBody->SetBrush(BodyBrush);
	ChatBody->SetPadding(bClassicTabs ? FMargin(Inset, ClassicBodyTop, Inset, Inset) : FMargin(0.0f));
}

bool UAcChatWidget::ApplyScrollBarTheme()
{
	if (ChatScroll == nullptr)
	{
		return false;
	}
	if (AcUiKitStyle::ApplyScrollBarSkin(*ChatScroll, EAcUiScrollLook::Chain))
	{
		// #8689: drop the default scroll-box fade shadows under ACUI so clipped scrolled lines below tab_line
		// cut cleanly without a dark band over the top row.
		FScrollBoxStyle BoxStyle = GetDefault<UScrollBox>()->GetWidgetStyle();
		FSlateBrush NoDraw;
		NoDraw.DrawAs = ESlateBrushDrawType::NoDrawType;
		BoxStyle.SetTopShadowBrush(NoDraw);
		BoxStyle.SetBottomShadowBrush(NoDraw);
		BoxStyle.SetLeftShadowBrush(NoDraw);
		BoxStyle.SetRightShadowBrush(NoDraw);
		ChatScroll->SetWidgetStyle(BoxStyle);
		const bool bChanged = !bScrollBarSkinned;
		bScrollBarSkinned = true;
		return bChanged;
	}
	if (!bScrollBarSkinned)
	{
		return false;
	}
	bScrollBarSkinned = false;
	const UScrollBox* Defaults = GetDefault<UScrollBox>();
	ChatScroll->SetWidgetStyle(Defaults->GetWidgetStyle());
	ChatScroll->SetWidgetBarStyle(Defaults->GetWidgetBarStyle());
	ChatScroll->SetScrollbarThickness(Defaults->GetScrollbarThickness());
	return true;
}

UWidget* UAcChatWidget::BuildReturnGlyph()
{
	// A tray with an arrow down into it (review C9-1), drawn from whole-pixel marks as the Map's Follow
	// is: the tray in the muted text colour, the arrow in the text colour, 16 x 16.
	USizeBox* GlyphBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ChatReturnGlyph"));
	GlyphBox->SetWidthOverride(16.0f);
	GlyphBox->SetHeightOverride(16.0f);
	GlyphBox->SetVisibility(ESlateVisibility::HitTestInvisible);
	UCanvasPanel* Marks = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("ChatReturnMarks"));
	GlyphBox->AddChild(Marks);
	const auto AddMark = [this, Marks](const TCHAR* Name, float X, float Y, float Width, float Height,
		AcTextStyle::EAcPaletteRole Color)
	{
		UBorder* Mark = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), FName(Name));
		AcTextStyle::RegisterBrushColor(Mark, Color, 1.0f);
		Mark->SetPadding(FMargin(0.0f));
		if (UCanvasPanelSlot* MarkSlot = Marks->AddChildToCanvas(Mark))
		{
			MarkSlot->SetPosition(FVector2D(X, Y));
			MarkSlot->SetSize(FVector2D(Width, Height));
		}
	};
	using AcTextStyle::EAcPaletteRole;
	AddMark(TEXT("ReturnTrayLeft"), 1.0f, 9.0f, 2.0f, 5.0f, EAcPaletteRole::TextMuted);
	AddMark(TEXT("ReturnTrayRight"), 13.0f, 9.0f, 2.0f, 5.0f, EAcPaletteRole::TextMuted);
	AddMark(TEXT("ReturnTrayBottom"), 1.0f, 14.0f, 14.0f, 2.0f, EAcPaletteRole::TextMuted);
	AddMark(TEXT("ReturnArrowShaft"), 7.0f, 0.0f, 2.0f, 5.0f, EAcPaletteRole::Text);
	AddMark(TEXT("ReturnArrowHead1"), 3.0f, 5.0f, 10.0f, 2.0f, EAcPaletteRole::Text);
	AddMark(TEXT("ReturnArrowHead2"), 5.0f, 7.0f, 6.0f, 2.0f, EAcPaletteRole::Text);
	AddMark(TEXT("ReturnArrowTip"), 7.0f, 9.0f, 2.0f, 2.0f, EAcPaletteRole::Text);
	return GlyphBox;
}

void UAcChatWidget::BuildChatMenus(UCanvasPanel& Canvas)
{
	// The menus are zero-size anchors in the tree, so the walks and ac_ui reach their entries
	// (ChatTabMenu/Item0, ChatFilterMenu/ChatFilterMagic); each shows above every window while open.
	TabMenu = WidgetTree->ConstructWidget<UAcUiContextMenu>(UAcUiContextMenu::StaticClass(), TEXT("ChatTabMenu"));
	TabMenu->OnItemChosen().AddUObject(this, &UAcChatWidget::HandleTabMenuChosen);

	AddMenu = WidgetTree->ConstructWidget<UAcUiContextMenu>(UAcUiContextMenu::StaticClass(), TEXT("ChatAddMenu"));
	AddMenu->OnItemChosen().AddUObject(this, &UAcChatWidget::HandleAddMenuChosen);

	// Two columns of headed check boxes (ADR 0046 P3-27c): every kind, grouped as a player looks for it.
	UHorizontalBox* Filters = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("ChatFilterList"));
	FilterBoxes.Reset();
	int32 ColumnIndex = 0;
	for (const TArray<FAcChatKindSection>& Sections : AcChatTabs::KindColumns())
	{
		UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
			FName(*FString::Printf(TEXT("ChatFilterColumn%d"), ColumnIndex)));
		if (UHorizontalBoxSlot* ColumnSlot = Filters->AddChildToHorizontalBox(Column))
		{
			ColumnSlot->SetVerticalAlignment(VAlign_Top);
			ColumnSlot->SetPadding(FMargin(ColumnIndex == 0 ? 0.0f : 16.0f, 0.0f, 0.0f, 0.0f));
		}
		for (int32 SectionIndex = 0; SectionIndex < Sections.Num(); ++SectionIndex)
		{
			const FAcChatKindSection& Section = Sections[SectionIndex];
			UTextBlock* Heading = AcMakeChatText(*WidgetTree, Section.HeadingName, Section.Heading,
				AcTextStyle::EAcTextRole::Caption, 0, AcTextStyle::EAcPaletteRole::TextMuted);
			if (UVerticalBoxSlot* HeadingSlot = Column->AddChildToVerticalBox(Heading))
			{
				HeadingSlot->SetPadding(FMargin(0.0f, SectionIndex == 0 ? 0.0f : 8.0f, 0.0f, 2.0f));
			}
			for (const FAcChatKindRow& Row : Section.Rows)
			{
				UAcUiCheckBox* Box = WidgetTree->ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), Row.FilterName);
				Box->SetLabel(Row.Label);
				FAcUiPayload Payload;
				Payload.Aux = static_cast<int32>(Row.Kind);
				Box->SetPayload(Payload);
				Box->OnPayloadCheckChanged().AddUObject(this, &UAcChatWidget::HandleFilterChanged);
				Column->AddChildToVerticalBox(Box);
				FilterBoxes.Add(Box);
			}
		}
		++ColumnIndex;
	}
	FilterMenu = WidgetTree->ConstructWidget<UAcUiContextMenu>(UAcUiContextMenu::StaticClass(), TEXT("ChatFilterMenu"));
	FilterMenu->SetContent(Filters);

	UVerticalBox* Rename = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ChatRenameList"));
	RenameField = WidgetTree->ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(), TEXT("ChatRenameField"));
	RenameField->SetPlaceholder(LOCTEXT("RenamePlaceholder", "Tab Name"));
	RenameField->OnTextChanged.AddUniqueDynamic(this, &UAcChatWidget::HandleRenameTextChanged);
	RenameField->OnTextCommitted.AddUniqueDynamic(this, &UAcChatWidget::HandleRenameTextCommitted);
	if (USizeBox* FieldWidth = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ChatRenameWidth")))
	{
		FieldWidth->SetMinDesiredWidth(200.0f);
		FieldWidth->AddChild(RenameField);
		Rename->AddChildToVerticalBox(FieldWidth);
	}
	RenameConfirm = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("ChatRenameConfirm"));
	RenameConfirm->SetRole(EAcUiButtonRole::Primary);
	RenameConfirm->SetLabel(LOCTEXT("RenameConfirm", "Rename"));
	RenameConfirm->OnPayloadClicked().AddUObject(this, &UAcChatWidget::HandleRenameConfirmed);
	if (UVerticalBoxSlot* ConfirmSlot = Rename->AddChildToVerticalBox(RenameConfirm))
	{
		ConfirmSlot->SetHorizontalAlignment(HAlign_Right);
		ConfirmSlot->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 0.0f));
	}
	RenameMenu = WidgetTree->ConstructWidget<UAcUiContextMenu>(UAcUiContextMenu::StaticClass(), TEXT("ChatRenameMenu"));
	RenameMenu->SetContent(Rename);

	LogMenu = WidgetTree->ConstructWidget<UAcUiContextMenu>(UAcUiContextMenu::StaticClass(), TEXT("ChatLogMenu"));
	LogMenu->OnItemChosen().AddUObject(this, &UAcChatWidget::HandleLogMenuChosen);
	NameMenu = WidgetTree->ConstructWidget<UAcUiContextMenu>(UAcUiContextMenu::StaticClass(), TEXT("ChatNameMenu"));
	NameMenu->OnItemChosen().AddUObject(this, &UAcChatWidget::HandleNameMenuChosen);

	for (UAcUiContextMenu* Menu : {TabMenu.Get(), FilterMenu.Get(), RenameMenu.Get(), LogMenu.Get(), NameMenu.Get(),
		AddMenu.Get()})
	{
		if (UCanvasPanelSlot* MenuSlot = Canvas.AddChildToCanvas(Menu))
		{
			MenuSlot->SetAutoSize(false);
			MenuSlot->SetSize(FVector2D::ZeroVector);
		}
	}
	if (TalkFocusMenu)
	{
		Canvas.AddChildToCanvas(TalkFocusMenu)->SetSize(FVector2D::ZeroVector);
	}
}

//~ The menus

void UAcChatWidget::OpenTabMenu(const FString& InTabId, const FVector2D& ScreenPosition)
{
	const FAcLayoutChatTab* Tab = OwnerDomain != nullptr ? OwnerDomain->FindTab(InTabId) : nullptr;
	if (TabMenu == nullptr || Tab == nullptr)
	{
		return;
	}
	MenuTabId = Tab->Id;
	MenuPoint = ScreenPosition;
	const auto Entry = [](FName Key, const FText& Label, const FText& Refusal = FText::GetEmpty())
	{
		FAcUiMenuItem Item;
		Item.Label = Label;
		Item.Payload.Key = Key;
		Item.bEnabled = Refusal.IsEmpty();
		Item.DisabledReason = Refusal;
		return Item;
	};
	TArray<FAcUiMenuItem> Items;
	Items.Add(Entry(GAcChatMenuFilters, LOCTEXT("MenuFilters", "Filters...")));
	Items.Add(Entry(GAcChatMenuRename, LOCTEXT("MenuRename", "Rename...")));
	// #2621: the entry says what a click does (the Inventory's favorites entry's form); #2657 worded it.
	Items.Add(Entry(GAcChatMenuCountUnread, AcChatTabs::CountsUnread(*Tab)
		? LOCTEXT("MenuHideUnread", "Hide Unread Lines")
		: LOCTEXT("MenuShowUnread", "Show Unread Lines")));
	// #7805: the Remastered tab's own timestamps (Options' Display Timestamps is Original View's).
	Items.Add(Entry(GAcChatMenuTimestamps, Tab->bShowTimestamps
		? LOCTEXT("MenuHideTimestamps", "Hide Timestamps")
		: LOCTEXT("MenuShowTimestamps", "Show Timestamps")));
	// Colours are every window's, not the tab's (P3-27c): the same entry as the log's menu.
	Items.Add(Entry(GAcChatMenuSettings, LOCTEXT("MenuChatSettings", "Chat Settings...")));
	const int32 StripIndex = StripTabIds.IndexOfByKey(MenuTabId);
	const auto AddMoves = [&Items, &Entry, StripIndex, this](bool bSeparatorBefore)
	{
		FAcUiMenuItem& Left = Items.Add_GetRef(Entry(GAcChatMenuMoveLeft, LOCTEXT("MenuMoveLeft", "Move Left"),
			StripIndex <= 0 ? LOCTEXT("AlreadyFirst", "This tab is already first.") : FText::GetEmpty()));
		Left.bSeparatorBefore = bSeparatorBefore;
		Items.Add(Entry(GAcChatMenuMoveRight, LOCTEXT("MenuMoveRight", "Move Right"),
			StripIndex >= StripTabIds.Num() - 1 ? LOCTEXT("AlreadyLast", "This tab is already last.") : FText::GetEmpty()));
	};
	if (Role == EAcChatWindowRole::Primary)
	{
		FAcUiMenuItem& Add = Items.Add_GetRef(Entry(GAcChatMenuNewTab, LOCTEXT("MenuNewTab", "New Tab"),
			OwnerDomain->WhyCannotAddTab()));
		Add.bSeparatorBefore = true;
		Items.Add(Entry(GAcChatMenuNewWindow, LOCTEXT("MenuNewWindow", "New Window"), OwnerDomain->WhyCannotAddTab()));
		AddMoves(false);
		FAcUiMenuItem& PopOut = Items.Add_GetRef(Entry(GAcChatMenuPopOut, LOCTEXT("MenuPopOut", "Pop Out"),
			OwnerDomain->WhyCannotDetachTab(MenuTabId)));
		PopOut.bSeparatorBefore = true;
	}
	else
	{
		// A window of several tabs (P3-27c): each moves on its strip and pops out into a window of its own.
		const bool bGroup = StripTabIds.Num() > 1;
		if (bGroup)
		{
			AddMoves(true);
			FAcUiMenuItem& PopOut = Items.Add_GetRef(Entry(GAcChatMenuPopOut, LOCTEXT("MenuPopOut", "Pop Out"),
				OwnerDomain->WhyCannotDetachTab(MenuTabId)));
			PopOut.bSeparatorBefore = true;
		}
		// Return to Chat moves this tab alone; the window's own return control takes every tab.
		FAcUiMenuItem& Return = Items.Add_GetRef(Entry(GAcChatMenuReturn, LOCTEXT("MenuReturn", "Return to Chat")));
		Return.bSeparatorBefore = !bGroup;
	}
	// No confirmation: a removed tab is a new tab and a few ticks away (ADR 0046 P3, decision 4).
	FAcUiMenuItem& Remove = Items.Add_GetRef(Entry(GAcChatMenuRemove, LOCTEXT("MenuRemove", "Remove Tab"),
		OwnerDomain->WhyCannotRemoveTab(MenuTabId)));
	Remove.Role = EAcUiButtonRole::Destructive;
	TabMenu->SetItems(Items);
	TabMenu->OpenAt(ScreenPosition);
}

void UAcChatWidget::HandleTabMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload)
{
	(void)Menu;
	if (OwnerDomain == nullptr || OwnerDomain->FindTab(MenuTabId) == nullptr)
	{
		return;
	}
	const FString Id = MenuTabId;
	if (Payload.Key == GAcChatMenuFilters)
	{
		OpenFilterMenu();
	}
	else if (Payload.Key == GAcChatMenuSettings)
	{
		OwnerDomain->OpenChatSettings();
	}
	else if (Payload.Key == GAcChatMenuRename)
	{
		OpenRenameMenu();
	}
	else if (Payload.Key == GAcChatMenuCountUnread)
	{
		OwnerDomain->SetTabCountsUnread(Id, !AcChatTabs::CountsUnread(*OwnerDomain->FindTab(Id)));
	}
	else if (Payload.Key == GAcChatMenuTimestamps)
	{
		OwnerDomain->SetTabShowsTimestamps(Id, !OwnerDomain->FindTab(Id)->bShowTimestamps);
	}
	else if (Payload.Key == GAcChatMenuNewTab)
	{
		AddNamedTab();
	}
	else if (Payload.Key == GAcChatMenuNewWindow)
	{
		OwnerDomain->AddWindow();
	}
	else if (Payload.Key == GAcChatMenuMoveLeft || Payload.Key == GAcChatMenuMoveRight)
	{
		// One place along this window's strip.
		OwnerDomain->MoveTab(Id, Payload.Key == GAcChatMenuMoveLeft ? -1 : 1);
	}
	else if (Payload.Key == GAcChatMenuPopOut)
	{
		OwnerDomain->DetachTab(Id, nullptr);
	}
	else if (Payload.Key == GAcChatMenuReturn)
	{
		OwnerDomain->ReattachTab(Id);
	}
	else if (Payload.Key == GAcChatMenuRemove)
	{
		OwnerDomain->RemoveTab(Id);
	}
}

void UAcChatWidget::AddNamedTab()
{
	const FString Added = OwnerDomain != nullptr ? OwnerDomain->AddTab() : FString();
	if (!Added.IsEmpty())
	{
		MenuTabId = Added;
		OpenRenameMenu();
	}
}

void UAcChatWidget::HandleAddClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Payload;
	// Under the button, as a menu button's menu opens.
	const FGeometry& Geometry = Button.GetCachedGeometry();
	OpenAddMenu(FVector2D(Geometry.LocalToAbsolute(FVector2D(0.0, Geometry.GetLocalSize().Y))));
}

void UAcChatWidget::OpenAddMenu(const FVector2D& ScreenPosition)
{
	if (AddMenu == nullptr || OwnerDomain == nullptr)
	{
		return;
	}
	MenuPoint = ScreenPosition;
	const FText Refusal = OwnerDomain->WhyCannotAddTab();
	TArray<FAcUiMenuItem> Items;
	for (const TPair<FName, FText>& Choice : {
		TPair<FName, FText>(GAcChatMenuNewTab, LOCTEXT("MenuNewTab", "New Tab")),
		TPair<FName, FText>(GAcChatMenuNewWindow, LOCTEXT("MenuNewWindow", "New Window"))})
	{
		FAcUiMenuItem& Item = Items.AddDefaulted_GetRef();
		Item.Label = Choice.Value;
		Item.Payload.Key = Choice.Key;
		Item.bEnabled = Refusal.IsEmpty();
		Item.DisabledReason = Refusal;
	}
	AddMenu->SetItems(Items);
	AddMenu->OpenAt(ScreenPosition);
}

void UAcChatWidget::HandleAddMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload)
{
	(void)Menu;
	if (Payload.Key == GAcChatMenuNewTab)
	{
		AddNamedTab();
	}
	else if (OwnerDomain != nullptr && Payload.Key == GAcChatMenuNewWindow)
	{
		OwnerDomain->AddWindow();
	}
}

void UAcChatWidget::OpenFilterMenu()
{
	const FAcLayoutChatTab* Tab = OwnerDomain != nullptr ? OwnerDomain->FindTab(MenuTabId) : nullptr;
	if (FilterMenu == nullptr || Tab == nullptr)
	{
		return;
	}
	for (UAcUiCheckBox* Box : FilterBoxes)
	{
		const EAcChatKind Kind = static_cast<EAcChatKind>(Box->GetPayload().Aux);
		Box->SetIsChecked(AcChatTabs::Selects(Tab->Filters, Kind));
		Box->SetVisibility(AcServerFeatures::IsChatKindOffered(*this, Kind)
			? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	FilterMenu->OpenAt(MenuPoint);
}

void UAcChatWidget::HandleFilterChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload)
{
	(void)CheckBox;
	if (OwnerDomain != nullptr)
	{
		OwnerDomain->SetTabFilter(MenuTabId, static_cast<EAcChatKind>(Payload.Aux), bChecked);
	}
}

void UAcChatWidget::OpenRenameMenu()
{
	const FAcLayoutChatTab* Tab = OwnerDomain != nullptr ? OwnerDomain->FindTab(MenuTabId) : nullptr;
	if (RenameMenu == nullptr || Tab == nullptr)
	{
		return;
	}
	RenameField->SetText(FText::FromString(Tab->Name));
	HandleRenameTextChanged(RenameField->GetText());
	RenameMenu->OpenAt(MenuPoint);
	// Typing is text entry: the field takes the keyboard once the menu has built it (NativeTick).
	bFocusRenameField = true;
	if (RenameField->GetCachedWidget().IsValid())
	{
		bFocusRenameField = false;
		RenameField->SetKeyboardFocus();
	}
}

void UAcChatWidget::HandleRenameTextChanged(const FText& Text)
{
	FString Name;
	if (RenameConfirm != nullptr)
	{
		RenameConfirm->SetIsEnabled(AcChatTabs::NormalizeName(Text.ToString(), Name));
	}
}

void UAcChatWidget::HandleRenameTextCommitted(const FText& Text, ETextCommit::Type CommitMethod)
{
	(void)Text;
	if (RenameMenu == nullptr || !RenameMenu->IsOpen())
	{
		return;
	}
	if (CommitMethod == ETextCommit::OnEnter)
	{
		CommitRename();
	}
	else if (CommitMethod == ETextCommit::OnCleared)
	{
		// Escape: the name stays as it was.
		RenameMenu->Close();
		FSlateApplication::Get().SetAllUserFocusToGameViewport();
	}
}

void UAcChatWidget::HandleRenameConfirmed(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	CommitRename();
}

void UAcChatWidget::CommitRename()
{
	if (OwnerDomain == nullptr || RenameField == nullptr || RenameMenu == nullptr)
	{
		return;
	}
	// A blank or over-long name is refused: the menu stays open with Rename off.
	if (OwnerDomain->RenameTab(MenuTabId, RenameField->GetText().ToString()))
	{
		RenameMenu->Close();
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().SetAllUserFocusToGameViewport();
		}
	}
}

bool UAcChatWidget::IsPointOnLog(const FVector2D& ScreenPosition) const
{
	return ChatScroll != nullptr && ChatScroll->IsVisible() &&
		ChatScroll->GetCachedGeometry().IsUnderLocation(ScreenPosition);
}

void UAcChatWidget::OpenLogMenu(const FVector2D& ScreenPosition)
{
	if (LogMenu == nullptr || OwnerDomain == nullptr)
	{
		return;
	}
	MenuPoint = ScreenPosition;
	// The line is kept as it shows now: a line arriving while the menu is open moves the log under it.
	FLinearColor Color;
	MenuLineText.Reset();
	GetShownLine(FindLineAt(ScreenPosition), MenuLineText, Color);
	TArray<FAcUiMenuItem> Items;
	if (HasLogSelection())
	{
		Items.Add(AcChatCopySelectionItem());
	}
	if (!MenuLineText.IsEmpty())
	{
		FAcUiMenuItem CopyLine;
		CopyLine.Label = LOCTEXT("MenuCopyLine", "Copy Line");
		CopyLine.Payload.Key = GAcChatMenuCopyLine;
		Items.Add(CopyLine);
	}
	FAcUiMenuItem CopyAll;
	CopyAll.Label = LOCTEXT("MenuCopyAll", "Copy All Lines");
	CopyAll.Payload.Key = GAcChatMenuCopyAll;
	CopyAll.bEnabled = !GetCopyableLogText().IsEmpty();
	if (!CopyAll.bEnabled)
	{
		CopyAll.DisabledReason = LOCTEXT("CopyAllEmpty", "This tab has no lines to copy.");
	}
	Items.Add(CopyAll);
	FAcUiMenuItem Settings;
	Settings.Label = LOCTEXT("MenuChatSettings", "Chat Settings...");
	Settings.Payload.Key = GAcChatMenuSettings;
	Settings.bSeparatorBefore = true;
	Items.Add(Settings);
	LogMenu->SetItems(Items);
	LogMenu->OpenAt(ScreenPosition);
}

void UAcChatWidget::HandleLogMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload)
{
	(void)Menu;
	if (Payload.Key == GAcChatMenuCopySelection)
	{
		CopyLogSelection();
	}
	else if (Payload.Key == GAcChatMenuCopyLine)
	{
		CopyToClipboard(MenuLineText);
	}
	else if (Payload.Key == GAcChatMenuCopyAll)
	{
		CopyToClipboard(GetCopyableLogText());
	}
	else if (OwnerDomain != nullptr && Payload.Key == GAcChatMenuSettings)
	{
		OwnerDomain->OpenChatSettings();
	}
}

void UAcChatWidget::CopyToClipboard(const FString& Text) const
{
	if (Text.IsEmpty())
	{
		return;
	}
	if (ClipboardForTesting)
	{
		ClipboardForTesting(Text);
		return;
	}
	FPlatformApplicationMisc::ClipboardCopy(*Text);
}

void UAcChatWidget::OpenNameMenu(int32 LineIndex, const FVector2D& ScreenPosition)
{
	if (NameMenu == nullptr || OwnerDomain == nullptr || LineIndex < 0 || LineIndex >= GetShownLineCount() ||
		!ShownLines[LineIndex].HasSpeaker())
	{
		return;
	}
	MenuPoint = ScreenPosition;
	MenuSpeakerName = ShownLines[LineIndex].SpeakerName;
	MenuSpeakerIid = ShownLines[LineIndex].SpeakerIid;
	FAcUiMenuItem Tell;
	Tell.Label = LOCTEXT("MenuTell", "Tell");
	Tell.Payload.Key = GAcChatMenuTell;
	Tell.bEnabled = OwnerDomain->CanBeginTell();
	if (!Tell.bEnabled)
	{
		Tell.DisabledReason = LOCTEXT("TellNoChatTab", "A tab on the Chat window must show chat to start a tell.");
	}
	// Select needs the speaker's id (UAcUiModel::Select(0) deselects) and the speaker in the world around you.
	FAcUiMenuItem Select;
	Select.Label = LOCTEXT("MenuSelect", "Select");
	Select.Payload.Key = GAcChatMenuSelect;
	Select.bEnabled = OwnerDomain->IsSpeakerNearby(MenuSpeakerIid);
	if (!Select.bEnabled)
	{
		Select.DisabledReason = MenuSpeakerIid == 0 ? LOCTEXT("SpeakerUnknown", "This speaker can't be selected.")
			: LOCTEXT("SpeakerNotNearby", "Not nearby.");
	}
	FLinearColor Color;
	MenuLineText.Reset();
	GetShownLine(LineIndex, MenuLineText, Color);
	FAcUiMenuItem CopyLine;
	CopyLine.Label = LOCTEXT("MenuCopyLine", "Copy Line");
	CopyLine.Payload.Key = GAcChatMenuCopyLine;
	TArray<FAcUiMenuItem> Items{Tell, Select};
	if (HasLogSelection())
	{
		FAcUiMenuItem CopySelection = AcChatCopySelectionItem();
		CopySelection.bSeparatorBefore = true;
		Items.Add(CopySelection);
	}
	else
	{
		CopyLine.bSeparatorBefore = true;
	}
	Items.Add(CopyLine);
	NameMenu->SetItems(Items);
	NameMenu->OpenAt(ScreenPosition);
}

void UAcChatWidget::HandleNameMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload)
{
	(void)Menu;
	if (Payload.Key == GAcChatMenuCopySelection)
	{
		CopyLogSelection();
		return;
	}
	if (Payload.Key == GAcChatMenuCopyLine)
	{
		CopyToClipboard(MenuLineText);
		return;
	}
	if (OwnerDomain == nullptr || MenuSpeakerName.IsEmpty())
	{
		return;
	}
	if (Payload.Key == GAcChatMenuTell)
	{
		OwnerDomain->BeginTellSpeaker(MenuSpeakerName, MenuSpeakerIid);
	}
	else if (Payload.Key == GAcChatMenuSelect)
	{
		OwnerDomain->SelectSpeaker(MenuSpeakerIid);
	}
}

FReply UAcChatWidget::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	const FVector2D Point(InMouseEvent.GetScreenSpacePosition());
	// The right button on the log is the window's: its press is taken here, so it never reaches the game.
	if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton && OwnerDomain != nullptr && IsPointOnLog(Point))
	{
		bLogRightPressed = true;
		// While the HUD layout is unlocked a name does not act: its right click is the log's, as anywhere.
		RightPressedSpeaker = IsHudLayoutUnlocked() ? INDEX_NONE : FindSpeakerAt(Point);
		RightPressedName = RightPressedSpeaker != INDEX_NONE ? ShownLines[RightPressedSpeaker].SpeakerName : FString();
		RightPressedIid = RightPressedSpeaker != INDEX_NONE ? ShownLines[RightPressedSpeaker].SpeakerIid : 0u;
		return FReply::Handled();
	}
	// A left press on the log holds the mouse until its release: a drag selects text (AcChatSelection.cpp), and on
	// a speaker's name (P4-8) a release without one starts a tell, as a button does. While the HUD layout is
	// unlocked the press is the panel's drag, as anywhere on it.
	if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && OwnerDomain != nullptr && !IsHudLayoutUnlocked() &&
		IsPointOnLog(Point))
	{
		BeginLogSelectionPress(Point);
		const int32 Speaker = AreNamesActionable() ? FindSpeakerAt(Point) : INDEX_NONE;
		if (Speaker != INDEX_NONE)
		{
			NamePressedLine = Speaker;
			NamePressedName = ShownLines[Speaker].SpeakerName;
		}
		int32 Link = INDEX_NONE;
		const int32 LinkLine = FindLinkAt(Point, Link);
		LinkPressedSerial = LinkLine != INDEX_NONE ? ShownLines[LinkLine].Serial : 0;
		LinkPressedIndex = LinkLine != INDEX_NONE ? Link : INDEX_NONE;
		return FReply::Handled().CaptureMouse(TakeWidget());
	}
	return Super::NativeOnMouseButtonDown(InGeometry, InMouseEvent);
}

FReply UAcChatWidget::NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	const FVector2D Point(InMouseEvent.GetScreenSpacePosition());
	if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton && bLogRightPressed)
	{
		bLogRightPressed = false;
		const int32 Pressed = RightPressedSpeaker;
		const FString PressedName = MoveTemp(RightPressedName);
		const uint32 PressedIid = RightPressedIid;
		RightPressedSpeaker = INDEX_NONE;
		RightPressedName.Reset();
		RightPressedIid = 0;
		if (IsPointOnLog(Point))
		{
			// On the name it pressed (the same speaker: a new line may have moved the log), the name's menu;
			// anywhere else on the log, the log's.
			const int32 Speaker = FindSpeakerAt(Point);
			if (Speaker != INDEX_NONE && Speaker == Pressed && ShownLines[Speaker].SpeakerName == PressedName &&
				ShownLines[Speaker].SpeakerIid == PressedIid)
			{
				OpenNameMenu(Speaker, Point);
			}
			else
			{
				OpenLogMenu(Point);
			}
		}
		return FReply::Handled();
	}
	if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && (bLogSelectPressed || NamePressedLine != INDEX_NONE))
	{
		const int32 Pressed = NamePressedLine;
		const FString Name = MoveTemp(NamePressedName);
		NamePressedLine = INDEX_NONE;
		NamePressedName.Reset();
		const uint64 PressedLinkSerial = LinkPressedSerial;
		const int32 PressedLink = LinkPressedIndex;
		LinkPressedSerial = 0;
		LinkPressedIndex = INDEX_NONE;
		// A drag selected text; else, released on the name it pressed (the log may have moved under it), a tell to them.
		const bool bDragged = EndLogSelectionDrag();
		const int32 Released = !bDragged && Pressed != INDEX_NONE ? FindSpeakerAt(Point) : INDEX_NONE;
		if (Released != INDEX_NONE && Released == Pressed && ShownLines[Released].SpeakerName == Name && OwnerDomain != nullptr)
		{
			OwnerDomain->BeginTellSpeaker(Name, ShownLines[Released].SpeakerIid);
		}
		// Released on the link it pressed (the same line, by serial), the link's click goes to the plugin that wrote it.
		int32 ReleasedLink = INDEX_NONE;
		const int32 LinkLine = !bDragged && PressedLinkSerial != 0 ? FindLinkAt(Point, ReleasedLink) : INDEX_NONE;
		if (LinkLine != INDEX_NONE && ShownLines[LinkLine].Serial == PressedLinkSerial && ReleasedLink == PressedLink &&
			OwnerDomain != nullptr)
		{
			OwnerDomain->ClickLink(ShownLines[LinkLine].Links[ReleasedLink]);
		}
		return FReply::Handled().ReleaseMouseCapture();
	}
	return Super::NativeOnMouseButtonUp(InGeometry, InMouseEvent);
}

FReply UAcChatWidget::NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (bLogSelectPressed)
	{
		UpdateLogSelectionDrag(FVector2D(InMouseEvent.GetScreenSpacePosition()));
		return FReply::Handled();
	}
	return Super::NativeOnMouseMove(InGeometry, InMouseEvent);
}

void UAcChatWidget::NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	NamePressedLine = INDEX_NONE;
	NamePressedName.Reset();
	LinkPressedSerial = 0;
	LinkPressedIndex = INDEX_NONE;
	EndLogSelectionDrag();
	Super::NativeOnMouseCaptureLost(CaptureLostEvent);
}

bool UAcChatWidget::AreNamesActionable() const
{
	return OwnerDomain != nullptr && !IsHudLayoutUnlocked() && OwnerDomain->CanBeginTell();
}

void UAcChatWidget::NativeOnMouseLeave(const FPointerEvent& InMouseEvent)
{
	// The press holds no capture, so a release off the window is never seen: a later release over the log
	// must not open a menu for it.
	bLogRightPressed = false;
	RightPressedSpeaker = INDEX_NONE;
	RightPressedName.Reset();
	RightPressedIid = 0;
	Super::NativeOnMouseLeave(InMouseEvent);
}

FCursorReply UAcChatWidget::NativeOnCursorQuery(const FGeometry& InGeometry, const FPointerEvent& InCursorEvent)
{
	const FVector2D Point(InCursorEvent.GetScreenSpacePosition());
	int32 Link = INDEX_NONE;
	if ((AreNamesActionable() && FindSpeakerAt(Point) != INDEX_NONE)
		|| (!IsHudLayoutUnlocked() && FindLinkAt(Point, Link) != INDEX_NONE))
	{
		return FCursorReply::Cursor(EMouseCursor::Hand);
	}
	return Super::NativeOnCursorQuery(InGeometry, InCursorEvent);
}

void UAcChatWidget::HandleChatColorsChanged()
{
	PaintLogLines();
}

void UAcChatWidget::CloseMenus()
{
	bFocusRenameField = false;
	bLogRightPressed = false;
	RightPressedSpeaker = INDEX_NONE;
	RightPressedName.Reset();
	RightPressedIid = 0;
	for (UAcUiContextMenu* Menu : {TabMenu.Get(), FilterMenu.Get(), RenameMenu.Get(), LogMenu.Get(), NameMenu.Get(),
		AddMenu.Get()})
	{
		if (Menu != nullptr)
		{
			Menu->Close();
		}
	}
	MenuTabId.Reset();
	if (TalkFocusMenu)
	{
		TalkFocusMenu->Close();
	}
}

#undef LOCTEXT_NAMESPACE
