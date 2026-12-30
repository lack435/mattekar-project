// The lobby screen's one-time widget-tree build (ADR 0054). Its refresh and handlers are AcLobbyScreen.cpp.

#include "AcLobbyScreen.h"

#include "AcCharacterScreenStyle.h"
#include "AcPreWorldArt.h"
#include "AcPreWorldScreenInternal.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiBrandImage.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SafeZone.h"
#include "Components/ScaleBox.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Engine/GameInstance.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WidgetSwitcher.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiHeadedList.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiPage.h"
#include "Kit/AcUiSkinBorder.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiTextWrap.h"
#include "AcUiSkin.h"

using EAcLobbyTextRole = AcTextStyle::EAcTextRole;

/** #8689: the skin piece a lobby rule is drawn as, where the skin has it (ACUI's `hairline`). */
static const FName LobbyRuleFamily(TEXT("hairline"));

/** A shell action: shell-focusable, its label shrinking to fit (the pre-world's own maker). */
static UAcUiButton* AcLobbyButton(UWidgetTree& Tree, const TCHAR* Name, const FText& Label, EAcUiButtonRole Role)
{
	return AcPreWorldScreenPrivate::MakeShellButton(Tree, FName(Name), Label, Role);
}

static UTextBlock* AcLobbyText(UWidgetTree& Tree, const TCHAR* Name, const FText& Text, EAcLobbyTextRole Role,
	bool bWrap = false)
{
	UTextBlock* Block = AcTextStyle::MakeText(&Tree, FName(Name), Text, Role);
	Block->SetAutoWrapText(bWrap);
	return Block;
}

/** A server's name over its details (#7714): the identity face, at character select's selection size. */
static UTextBlock* AcLobbyServerName(UWidgetTree& Tree, const TCHAR* Name)
{
	UTextBlock* Block = AcTextStyle::MakeText(&Tree, FName(Name), FText::GetEmpty(), EAcLobbyTextRole::Identity, 28);
	Block->SetAutoWrapText(true);
	return Block;
}

static UAcUiTextField* AcLobbyField(UWidgetTree& Tree, const TCHAR* Name, const FText& Placeholder,
	EAcUiTextFieldRole Role = EAcUiTextFieldRole::Entry)
{
	UAcUiTextField* Field = Tree.ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(), FName(Name));
	Field->SetRole(Role);
	Field->SetPlaceholder(Placeholder);
	return Field;
}

/** A caption over a form control, then the control. */
static void AcLobbyAddLabeled(UWidgetTree& Tree, UVerticalBox& Box, const TCHAR* LabelName, const FText& Label,
	UWidget& Control)
{
	Box.AddChildToVerticalBox(AcLobbyText(Tree, LabelName, Label, EAcLobbyTextRole::Caption))
		->SetPadding(FMargin(0.0f, 8.0f, 0.0f, 3.0f));
	Box.AddChildToVerticalBox(&Control);
}

/**
 * One of the Play page's option check boxes, so they all line up (#8831): left-aligned, so the box and its focus
 * edge hug the label rather than span the column, and in by the edge's outset: the edge is drawn outside the box,
 * and the column clips at its own edge.
 */
static void AcLobbyAddPlayOption(UVerticalBox& Box, UAcUiCheckBox& Option, float TopGap)
{
	UVerticalBoxSlot* OptionSlot = Box.AddChildToVerticalBox(&Option);
	OptionSlot->SetPadding(FMargin(AcUiKitMetrics::ShellFocusOutset, TopGap, 0.0f, 0.0f));
	OptionSlot->SetHorizontalAlignment(HAlign_Left);
}

/**
 * A page of two columns: a list on the left and its details on a panel on the right. The details scroll; the
 * panel's footer (OutActions) stays at its foot, so a page's actions sit in one place whatever the details hold.
 */
static UScrollBox* AcLobbyTwoColumns(UWidgetTree& Tree, UWidgetSwitcher& Pages, const TCHAR* Stem,
	UVerticalBox*& OutLeft, UVerticalBox*& OutRight, UVerticalBox*& OutActions, float DetailShare = 1.15f)
{
	UHorizontalBox* Columns = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		FName(FString(Stem) + TEXT("Page")));
	Pages.AddChild(Columns);
	OutLeft = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), FName(FString(Stem) + TEXT("ListColumn")));
	UHorizontalBoxSlot* LeftSlot = Columns->AddChildToHorizontalBox(OutLeft);
	LeftSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	LeftSlot->SetPadding(FMargin(0.0f, 0.0f, 16.0f, 0.0f));
	UBorder* Panel = AcTextStyle::MakePanel(&Tree, FName(FString(Stem) + TEXT("DetailPanel")), AcTextStyle::Panel(),
		FMargin(18.0f, 14.0f));
	UHorizontalBoxSlot* RightSlot = Columns->AddChildToHorizontalBox(Panel);
	FSlateChildSize RightSize(ESlateSizeRule::Fill);
	RightSize.Value = DetailShare;
	RightSlot->SetSize(RightSize);
	UVerticalBox* Body = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
		FName(FString(Stem) + TEXT("DetailBody")));
	Panel->SetContent(Body);
	UScrollBox* RightScroll = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(),
		FName(FString(Stem) + TEXT("DetailScroll")));
	Body->AddChildToVerticalBox(RightScroll)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	OutRight = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), FName(FString(Stem) + TEXT("Detail")));
	RightScroll->AddChild(OutRight);
	OutActions = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), FName(FString(Stem) + TEXT("Footer")));
	Body->AddChildToVerticalBox(OutActions)->SetPadding(FMargin(0.0f, 12.0f, 0.0f, 0.0f));
	return RightScroll;
}

/**
 * The list half: the scrolling list, under Header when there is one, and its state block in its place when empty.
 * #8779: a header stands HeaderGap over the rows (inside their list_box under ACUI) and keeps the bar's room.
 */
static UScrollBox* AcLobbyList(UWidgetTree& Tree, UVerticalBox& Column, const TCHAR* Name, UAcUiStateBlock*& OutEmpty,
	UAcUiListRow* Header = nullptr, float HeaderGap = 0.0f)
{
	const FMargin EmptyPadding(0.0f, 24.0f, 0.0f, 0.0f);
	UScrollBox* List = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), FName(Name));
	OutEmpty = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(),
		FName(FString(Name) + TEXT("State")));
	OutEmpty->SetVisibility(ESlateVisibility::Collapsed);
	const FName StackName(FString(Name) + TEXT("Stack"));
	if (Header)
	{
		UAcUiHeadedList* Stack = UAcUiHeadedList::Make(Tree, StackName, *Header, *List, HeaderGap, true);
		Column.AddChildToVerticalBox(Stack)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		Stack->AddOverlay(*OutEmpty, EmptyPadding);
		return List;
	}
	UOverlay* Stack = Tree.ConstructWidget<UOverlay>(UOverlay::StaticClass(), StackName);
	Column.AddChildToVerticalBox(Stack)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	if (UOverlaySlot* ListSlot = Stack->AddChildToOverlay(List))
	{
		ListSlot->SetHorizontalAlignment(HAlign_Fill);
		ListSlot->SetVerticalAlignment(VAlign_Fill);
	}
	if (UOverlaySlot* EmptySlot = Stack->AddChildToOverlay(OutEmpty))
	{
		EmptySlot->SetHorizontalAlignment(HAlign_Fill);
		EmptySlot->SetVerticalAlignment(VAlign_Top);
		EmptySlot->SetPadding(EmptyPadding);
	}
	return List;
}

/**
 * A row of buttons. bShare: they share the row's width, each label shrinking to fit its button (the kit's rule), so a
 * panel's footer never runs past its edge at Text Scale 1.5.
 */
static UHorizontalBox* AcLobbyButtonRow(UWidgetTree& Tree, UVerticalBox& Box, const TCHAR* Name,
	std::initializer_list<UWidget*> Buttons, float TopPadding = 12.0f, bool bShare = false)
{
	UHorizontalBox* Row = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), FName(Name));
	int32 Index = 0;
	for (UWidget* Button : Buttons)
	{
		if (Button)
		{
			UHorizontalBoxSlot* ButtonSlot = Row->AddChildToHorizontalBox(Button);
			ButtonSlot->SetPadding(FMargin(Index > 0 ? 8.0f : 0.0f, 0.0f, 0.0f, 0.0f));
			if (bShare)
			{
				ButtonSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			}
			++Index;
		}
	}
	Box.AddChildToVerticalBox(Row)->SetPadding(FMargin(0.0f, TopPadding, 0.0f, 0.0f));
	return Row;
}

void UAcLobbyScreen::BuildLayout()
{
	if (!WidgetTree || WidgetTree->RootWidget)
	{
		return;
	}
	UVerticalBox* Root = BuildFrame();
	BuildPlayPage();
	BuildBrowsePage();
	BuildServersPage();
	BuildAccountsPage();
	BuildFooter(*Root);
	DressForScene();
	BuildFolderWait();
	PaintCodexSurfaces();
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { PaintCodexSurfaces(); });
}

UVerticalBox* UAcLobbyScreen::BuildFrame()
{
	USafeZone* SafeRoot = WidgetTree->ConstructWidget<USafeZone>(USafeZone::StaticClass(), TEXT("LobbySafeZone"));
	WidgetTree->RootWidget = SafeRoot;
	UBorder* Backdrop = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("LobbyBackdrop"));
	AcTextStyle::RegisterBackdrop(Backdrop);
	Backdrop->SetBrushColor(AcTextStyle::Backdrop());
	Backdrop->SetPadding(FMargin(8.0f));
	SafeRoot->SetContent(Backdrop);

	// #7714: the dimmed map of Dereth behind the frame, character select's ground (ApplyBackdropArt).
	UOverlay* BackdropStack = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("LobbyBackdropStack"));
	Backdrop->SetContent(BackdropStack);
	BackdropArt = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("LobbyBackdropArt"));
	BackdropArt->SetVisibility(ESlateVisibility::Collapsed);
	if (UOverlaySlot* ArtSlot = BackdropStack->AddChildToOverlay(BackdropArt))
	{
		ArtSlot->SetHorizontalAlignment(HAlign_Fill);
		ArtSlot->SetVerticalAlignment(VAlign_Fill);
	}

	// The frame's size is fixed in layout units and a smaller viewport shrinks it (a centred slot is never
	// given more than the room there is): the page never scrolls, its lists do. Character select's size.
	USizeBox* Frame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("LobbyFrame"));
	Frame->SetWidthOverride(1600.0f);
	Frame->SetHeightOverride(900.0f);
	if (UOverlaySlot* FrameSlot = BackdropStack->AddChildToOverlay(Frame))
	{
		FrameSlot->SetHorizontalAlignment(HAlign_Center);
		FrameSlot->SetVerticalAlignment(VAlign_Center);
		FrameSlot->SetPadding(FMargin(16.0f));
	}
	UHorizontalBox* Columns = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("LobbyColumns"));
	Frame->SetContent(Columns);
	BuildBrand(*Columns);
	UVerticalBox* Root = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("LobbyRoot"));
	Columns->AddChildToHorizontalBox(Root)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));

	UHorizontalBox* Header = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("LobbyHeader"));
	UHorizontalBoxSlot* TitleSlot = Header->AddChildToHorizontalBox(AcLobbyText(*WidgetTree, TEXT("LobbyTitle"),
		NSLOCTEXT("MattekarLobby", "Title", "Choose a Server"), EAcLobbyTextRole::Title));
	TitleSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	TitleSlot->SetVerticalAlignment(VAlign_Bottom);
	AcPreWorldScreenPrivate::AddBuildStamp(*WidgetTree, *Header, TEXT("LobbyBuildStamp"));
	Root->AddChildToVerticalBox(Header)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	Root->AddChildToVerticalBox(MakeLobbyRule(TEXT("LobbyTitleRule")))
		->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 10.0f));

	Tabs = WidgetTree->ConstructWidget<UAcUiTabStrip>(UAcUiTabStrip::StaticClass(), TEXT("LobbyTabs"));
	Tabs->SetShellFocusable(true);
	Tabs->SetStyle(EAcUiTabStripStyle::Tabs);
	Tabs->SetLabels({
		NSLOCTEXT("MattekarLobby", "TabPlay", "Play"),
		NSLOCTEXT("MattekarLobby", "TabBrowse", "Browse Servers"),
		NSLOCTEXT("MattekarLobby", "TabServers", "My Servers"),
		NSLOCTEXT("MattekarLobby", "TabAccounts", "Accounts")});
	Tabs->OnTabSelected.AddUniqueDynamic(this, &UAcLobbyScreen::HandleTabSelected);
	Root->AddChildToVerticalBox(Tabs)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 12.0f));

	Pages = WidgetTree->ConstructWidget<UWidgetSwitcher>(UWidgetSwitcher::StaticClass(), TEXT("LobbyPages"));
	// Clip active page content so oversized tall pages never paint over LobbyFooter (Settings / Quit).
	Pages->SetClipping(EWidgetClipping::ClipToBounds);
	Root->AddChildToVerticalBox(Pages)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	return Root;
}

void UAcLobbyScreen::BuildBrand(UHorizontalBox& Columns)
{
	// #7714: the first screen a player sees names the game as character select does (ADR 0007, ADR 0046 section 3):
	// the emblem on a vellum plate (its ink would vanish on the dark ground), PROJECT over the wordmark, a gilt
	// double rule, then the tagline. It is decoration: the controls keep the larger share of the width.
	UVerticalBox* Brand = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("LobbyBrandColumn"));
	UHorizontalBoxSlot* BrandSlot = Columns.AddChildToHorizontalBox(Brand);
	FSlateChildSize BrandSize(ESlateSizeRule::Fill);
	BrandSize.Value = 0.42f;
	BrandSlot->SetSize(BrandSize);
	BrandSlot->SetHorizontalAlignment(HAlign_Fill);
	BrandSlot->SetVerticalAlignment(VAlign_Center);
	BrandSlot->SetPadding(FMargin(0.0f, 0.0f, 40.0f, 0.0f));

	constexpr float EmblemSize = 220.0f;
	UAcUiPage* EmblemPlate = WidgetTree->ConstructWidget<UAcUiPage>(UAcUiPage::StaticClass(), TEXT("LobbyEmblemPlate"));
	UImage* Emblem = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("LobbyEmblem"));
	Emblem->SetVisibility(ESlateVisibility::HitTestInvisible);
	EmblemPlate->SetContent(Emblem);
	UVerticalBoxSlot* PlateSlot = Brand->AddChildToVerticalBox(EmblemPlate);
	PlateSlot->SetHorizontalAlignment(HAlign_Center);
	PlateSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 18.0f));
	FSlateBrush EmblemBrush;
	if (AcUiBrandImage::MakeEmblemBrush(AcUiBrandImage::BrandDirectory(), EmblemSize, EmblemBrush))
	{
		Emblem->SetBrush(EmblemBrush);
		AcPreWorldScreenPrivate::SetPreWorldAccessibleText(Emblem, NSLOCTEXT("MattekarLobby", "Emblem",
			"The Project Mattekar emblem"));
	}
	else
	{
		// Without its file only the plate goes; the wordmark still names the game.
		EmblemPlate->SetVisibility(ESlateVisibility::Collapsed);
	}

	// "PROJECT" in the theme's red over MATTEKAR (character select's lockup), shrinking to fit the column when Text
	// Scale or a small screen would cut it off.
	BrandKicker = AcTextStyle::MakeText(WidgetTree, TEXT("LobbyBrandKicker"), FText::FromString(TEXT("PROJECT")),
		EAcLobbyTextRole::Brand, 16);
	BrandKicker->SetJustification(ETextJustify::Center);
	AcTextStyle::RegisterTextColor(BrandKicker, AcTextStyle::EAcPaletteRole::Negative);
	UTextBlock* Wordmark = AcTextStyle::MakeText(WidgetTree, TEXT("LobbyBrand"), FText::FromString(TEXT("MATTEKAR")),
		EAcLobbyTextRole::Brand);
	Wordmark->SetJustification(ETextJustify::Center);
	UVerticalBox* Lockup = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("LobbyBrandLockup"));
	Lockup->AddChildToVerticalBox(BrandKicker)->SetHorizontalAlignment(HAlign_Center);
	Lockup->AddChildToVerticalBox(Wordmark)->SetHorizontalAlignment(HAlign_Center);
	UScaleBox* Fit = WidgetTree->ConstructWidget<UScaleBox>(UScaleBox::StaticClass(), TEXT("LobbyBrandFit"));
	Fit->SetStretch(EStretch::ScaleToFit);
	Fit->SetStretchDirection(EStretchDirection::DownOnly);
	Fit->SetContent(Lockup);
	Brand->AddChildToVerticalBox(Fit)->SetHorizontalAlignment(HAlign_Fill);

	USizeBox* RuleWidth = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("LobbyBrandRuleWidth"));
	RuleWidth->SetWidthOverride(260.0f);
	RuleWidth->SetContent(AcPreWorldScreenPrivate::MakeBrandDoubleRule(*WidgetTree, TEXT("LobbyBrandRule")));
	UVerticalBoxSlot* RuleSlot = Brand->AddChildToVerticalBox(RuleWidth);
	RuleSlot->SetHorizontalAlignment(HAlign_Center);
	RuleSlot->SetPadding(FMargin(0.0f, 4.0f, 0.0f, 0.0f));
	UTextBlock* Tagline = AcTextStyle::MakeText(WidgetTree, TEXT("LobbyBrandTagline"),
		NSLOCTEXT("MattekarLobby", "Tagline", "A familiar world, seen anew."), EAcLobbyTextRole::Caption, 18);
	Tagline->SetJustification(ETextJustify::Center);
	Tagline->SetAutoWrapText(true);
	Brand->AddChildToVerticalBox(Tagline)->SetPadding(FMargin(0.0f, 10.0f, 0.0f, 0.0f));
}

void UAcLobbyScreen::PaintCodexSurfaces()
{
	// The map takes the vellum's ground as a sepia ghost (character select's PaintCodexSurfaces).
	if (BackdropArt)
	{
		BackdropArt->SetColorAndOpacity(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::DocumentGround, 0.11f));
	}
	// The kicker is tracked wider than the wordmark (0.3 em); a Text Scale change restyles it from its role first.
	if (BrandKicker)
	{
		FSlateFontInfo KickerFont = BrandKicker->GetFont();
		KickerFont.LetterSpacing = 300;
		BrandKicker->SetFont(KickerFont);
	}
	if (ApplyScrollBarTheme())
	{
		AlignBrowseHeader();
	}
	ApplyRuleTheme();
	if (Stage)
	{
		PaintStagePanels();
	}
}

UBorder* UAcLobbyScreen::MakeLobbyRule(FName Name)
{
	UAcUiSkinBorder* Rule = Cast<UAcUiSkinBorder>(AcTextStyle::MakeRule(WidgetTree, Name,
		UAcUiSkinBorder::StaticClass()));
	Rule->SetSkinFamily(LobbyRuleFamily);
	LobbyRules.Add(Rule);
	return Rule;
}

void UAcLobbyScreen::ApplyRuleTheme()
{
	// UBorder's own room (4 x 2) around the 1-unit band, as every theme had it; the skin's piece fills the rule's
	// whole box, so it takes no room and the box is the piece's height.
	static const FMargin BandRoom = GetDefault<UBorder>()->GetPadding();
	const AcUiSkin::FPiece* Hairline = AcUiSkin::Find(LobbyRuleFamily);
	for (UBorder* Rule : LobbyRules)
	{
		if (!Rule)
		{
			continue;
		}
		Rule->SetPadding(Hairline ? FMargin(0.0f) : BandRoom);
		if (USizeBox* Height = Cast<USizeBox>(Rule->GetContent()))
		{
			Height->SetHeightOverride(Hairline ? FMath::Max(1.0f, static_cast<float>(Hairline->GetBoxSize().Y)) : 1.0f);
		}
	}
}

bool UAcLobbyScreen::ApplyScrollBarTheme()
{
	if (Stage)
	{
		for (UScrollBox* Scroll : LobbyScrolls)
		{
			AcCharacterScreenStyle::StyleScroll(*Scroll);
		}
		return false;
	}
	bool bAnySkinned = false;
	for (UScrollBox* Scroll : LobbyScrolls)
	{
		if (Scroll && AcUiKitStyle::ApplyScrollBarSkin(*Scroll, EAcUiScrollLook::Standard))
		{
			bAnySkinned = true;
		}
	}
	if (bAnySkinned)
	{
		const bool bChanged = !bScrollBarsSkinned;
		bScrollBarsSkinned = true;
		return bChanged;
	}
	if (!bScrollBarsSkinned)
	{
		return false;
	}
	bScrollBarsSkinned = false;
	const UScrollBox* Defaults = GetDefault<UScrollBox>();
	for (UScrollBox* Scroll : LobbyScrolls)
	{
		if (Scroll)
		{
			Scroll->SetWidgetBarStyle(Defaults->GetWidgetBarStyle());
			Scroll->SetScrollbarThickness(Defaults->GetScrollbarThickness());
		}
	}
	return true;
}

void UAcLobbyScreen::AlignBrowseHeader()
{
	// The community list keeps its bar's room whether or not it scrolls (under ACUI, #8689 F04, a list in list_box
	// gives it up while nothing scrolls); its header follows the bar (UAcUiHeadedList), so the header's columns
	// stand over the rows'.
	if (BrowseList)
	{
		AcUiTextWrap::ReserveScrollBarRoom(*BrowseList);
	}
}

void UAcLobbyScreen::ApplyBackdropArt()
{
	if (!BackdropArt)
	{
		return;
	}
	UGameInstance* GameInstance = GetGameInstance();
	UAcPreWorldArtSubsystem* Art = GameInstance ? GameInstance->GetSubsystem<UAcPreWorldArtSubsystem>() : nullptr;
	const bool bShown = Art && AcPreWorldScreenPrivate::ApplyArtTexture(BackdropArt, Art, Art->GetMap().Image);
	BackdropArt->SetVisibility(bShown ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

void UAcLobbyScreen::BuildPlayPage()
{
	UVerticalBox* Left = nullptr;
	UVerticalBox* Right = nullptr;
	UVerticalBox* Actions = nullptr;
	PlayDetailScroll = AcLobbyTwoColumns(*WidgetTree, *Pages, TEXT("LobbyPlay"), Left, Right, Actions);
	LobbyScrolls.Add(PlayDetailScroll);
	PlayDetailBody = Cast<UVerticalBox>(PlayDetailScroll->GetParent());
	Left->AddChildToVerticalBox(AcLobbyText(*WidgetTree, TEXT("LobbyPlayHeading"),
		NSLOCTEXT("MattekarLobby", "PlayHeading", "My Servers"), EAcLobbyTextRole::Heading))
		->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 8.0f));
	UAcUiStateBlock* Empty = nullptr;
	PlayList = AcLobbyList(*WidgetTree, *Left, TEXT("LobbyPlayServers"), Empty);
	LobbyScrolls.Add(PlayList);
	PlayEmpty = Empty;
	PlayEmpty->SetState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarLobby", "PlayEmptyTitle", "No saved servers"),
		NSLOCTEXT("MattekarLobby", "PlayEmptyDetail",
			"Pick one from the community list, or add your own under My Servers."));
	FAcUiPayload BrowsePayload;
	BrowsePayload.Key = TEXT("Browse");
	PlayEmpty->SetAction(NSLOCTEXT("MattekarLobby", "PlayEmptyAction", "Browse Servers"), BrowsePayload);
	PlayEmpty->OnPayloadActionClicked().AddUObject(this, &UAcLobbyScreen::HandleStateAction);

	// #7714: the chosen server's name leads the panel; what to play as and Play itself stay at its foot.
	PlayDetail = Right;
	PlayName = AcLobbyServerName(*WidgetTree, TEXT("LobbyPlayName"));
	Right->AddChildToVerticalBox(PlayName);
	PlayEndpoint = AcLobbyText(*WidgetTree, TEXT("LobbyPlayEndpoint"), FText::GetEmpty(), EAcLobbyTextRole::Caption);
	Right->AddChildToVerticalBox(PlayEndpoint)->SetPadding(FMargin(0.0f, 2.0f, 0.0f, 10.0f));
	PlayDescription = AcLobbyText(*WidgetTree, TEXT("LobbyPlayDescription"), FText::GetEmpty(),
		EAcLobbyTextRole::Body, true);
	Right->AddChildToVerticalBox(PlayDescription);
	PlayWebsiteButton = AcLobbyButton(*WidgetTree, TEXT("LobbyPlayWebsite"),
		NSLOCTEXT("MattekarLobby", "Website", "Website"), EAcUiButtonRole::Secondary);
	PlayDiscordButton = AcLobbyButton(*WidgetTree, TEXT("LobbyPlayDiscord"),
		NSLOCTEXT("MattekarLobby", "Discord", "Discord"), EAcUiButtonRole::Secondary);
	PlayWebsiteButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandlePlayWebsite);
	PlayDiscordButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandlePlayDiscord);
	AcLobbyButtonRow(*WidgetTree, *Right, TEXT("LobbyPlayLinks"), {PlayWebsiteButton, PlayDiscordButton});

	PlayFooterRule = MakeLobbyRule(TEXT("LobbyPlayRule"));
	Actions->AddChildToVerticalBox(PlayFooterRule)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 4.0f));
	// Wrap the account and plugin options in a scroll frame so Play and its note stay inside the panel above
	// LobbyFooter even at UI 1.5 + Text 1.5; MaxDesiredHeight is only set when the panel is too short to fit all.
	PlayOptionsFrame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("LobbyPlayOptionsFrame"));
	PlayOptionsScroll = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("LobbyPlayOptionsScroll"));
	// Hide the scroll bar until the panel actually needs to scroll, so roomier layouts keep zero scroll bar inset.
	PlayOptionsScroll->SetScrollBarVisibility(ESlateVisibility::Collapsed);
	PlayOptionsBox = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("LobbyPlayOptions"));
	PlayOptionsScroll->AddChild(PlayOptionsBox);
	PlayOptionsFrame->SetContent(PlayOptionsScroll);
	Actions->AddChildToVerticalBox(PlayOptionsFrame);
	LobbyScrolls.Add(PlayOptionsScroll);

	PlayAccount = WidgetTree->ConstructWidget<UAcUiDropdown>(UAcUiDropdown::StaticClass(), TEXT("LobbyPlayAccount"));
	PlayAccount->SetShellFocusable(true);
	PlayAccount->SetAccessibleLabel(NSLOCTEXT("MattekarLobby", "PlayAccountLabel", "Account"));
	PlayAccount->OnDropdownKeyChanged().AddUObject(this, &UAcLobbyScreen::HandleAccountChosen);
	AcLobbyAddLabeled(*WidgetTree, *PlayOptionsBox, TEXT("LobbyPlayAccountCaption"),
		NSLOCTEXT("MattekarLobby", "PlayAccountCaption", "Account"), *PlayAccount);
	PlayAccountNote = AcLobbyText(*WidgetTree, TEXT("LobbyPlayAccountNote"), FText::GetEmpty(),
		EAcLobbyTextRole::Caption, true);
	PlayOptionsBox->AddChildToVerticalBox(PlayAccountNote)->SetPadding(FMargin(0.0f, 4.0f, 0.0f, 0.0f));

	// Load Decal (ADR 0054 "Decal"): the host loads it into the client before the client runs.
	PlayDecal = WidgetTree->ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), TEXT("LobbyPlayDecal"));
	PlayDecal->SetShellFocusable(true);
	PlayDecal->SetLabel(NSLOCTEXT("MattekarLobby", "PlayDecal", "Load Decal Plugins"));
	PlayDecal->OnPayloadCheckChanged().AddUObject(this, &UAcLobbyScreen::HandleDecalChanged);
	AcLobbyAddPlayOption(*PlayOptionsBox, *PlayDecal, 14.0f);
	PlayDecalNote = AcLobbyText(*WidgetTree, TEXT("LobbyPlayDecalNote"), FText::GetEmpty(), EAcLobbyTextRole::Caption,
		true);
	PlayOptionsBox->AddChildToVerticalBox(PlayDecalNote)->SetPadding(FMargin(0.0f, 4.0f, 0.0f, 0.0f));

	PlayRynthCore = WidgetTree->ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), TEXT("LobbyPlayRynthCore"));
	PlayRynthCore->SetShellFocusable(true);
	PlayRynthCore->SetLabel(NSLOCTEXT("MattekarLobby", "PlayRynthCore", "Load RynthCore Plugins"));
	PlayRynthCore->SetVisibility(ESlateVisibility::Collapsed);
	PlayRynthCore->OnPayloadCheckChanged().AddUObject(this, &UAcLobbyScreen::HandleRynthCoreChanged);
	UAcTooltipWidget::Apply(PlayRynthCore, NSLOCTEXT("MattekarLobby", "PlayRynthCoreTooltip",
		"Mattekar starts RynthHost when you log in with this option on."));
	AcLobbyAddPlayOption(*PlayOptionsBox, *PlayRynthCore, 6.0f);

	// The screen's one primary action: the panel's width, taller than any other button.
	PlayButton = AcLobbyButton(*WidgetTree, TEXT("LobbyPlay"), NSLOCTEXT("MattekarLobby", "Play", "Play"),
		EAcUiButtonRole::Primary);
	PlayButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandlePlay);
	PlaySizeBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("LobbyPlaySize"));
	PlaySizeBox->SetMinDesiredWidth(220.0f);
	PlaySizeBox->SetMinDesiredHeight(56.0f);
	PlaySizeBox->SetContent(PlayButton);
	Actions->AddChildToVerticalBox(PlaySizeBox)->SetPadding(FMargin(0.0f, 18.0f, 0.0f, 0.0f));
	PlayReason = AcLobbyText(*WidgetTree, TEXT("LobbyPlayReason"), FText::GetEmpty(), EAcLobbyTextRole::Caption, true);
	Actions->AddChildToVerticalBox(PlayReason)->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 0.0f));
}

void UAcLobbyScreen::BuildBrowsePage()
{
	UVerticalBox* Left = nullptr;
	UVerticalBox* Right = nullptr;
	UVerticalBox* Actions = nullptr;
	// The community list has four columns to the details' few lines: it takes the larger share.
	LobbyScrolls.Add(AcLobbyTwoColumns(*WidgetTree, *Pages, TEXT("LobbyBrowse"), Left, Right, Actions, 0.8f));
	UHorizontalBox* Header = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("LobbyBrowseHeader"));
	BrowseStatus = AcLobbyText(*WidgetTree, TEXT("LobbyBrowseStatus"), FText::GetEmpty(), EAcLobbyTextRole::Caption, true);
	UHorizontalBoxSlot* StatusSlot = Header->AddChildToHorizontalBox(BrowseStatus);
	StatusSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	StatusSlot->SetVerticalAlignment(VAlign_Center);
	BrowseRefreshButton = AcLobbyButton(*WidgetTree, TEXT("LobbyBrowseRefresh"),
		NSLOCTEXT("MattekarLobby", "Refresh", "Refresh"), EAcUiButtonRole::Secondary);
	BrowseRefreshButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleBrowseRefresh);
	Header->AddChildToHorizontalBox(BrowseRefreshButton)->SetPadding(FMargin(8.0f, 0.0f, 0.0f, 0.0f));
	Left->AddChildToVerticalBox(Header)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 8.0f));
	// #7714: fifty-odd servers want a search; the list under it runs A to Z (BrowseOrder).
	BrowseSearch = AcLobbyField(*WidgetTree, TEXT("LobbyBrowseSearch"),
		NSLOCTEXT("MattekarLobby", "BrowseSearch", "Search Servers"), EAcUiTextFieldRole::Search);
	BrowseSearch->OnTextChanged.AddUniqueDynamic(this, &UAcLobbyScreen::HandleBrowseSearchChanged);
	Left->AddChildToVerticalBox(BrowseSearch)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 8.0f));
	// #7714: the list's columns say what they are. Its right inset is the scroll bar's room (NativeConstruct).
	BrowseHeader = UAcUiListRow::MakeHeader(*WidgetTree, TEXT("LobbyBrowseColumns"), BrowseColumns(), {
		NSLOCTEXT("MattekarLobby", "BrowseColumnServer", "Server"),
		NSLOCTEXT("MattekarLobby", "BrowseColumnType", "Type"),
		NSLOCTEXT("MattekarLobby", "BrowseColumnSoftware", "Software"),
		NSLOCTEXT("MattekarLobby", "BrowseColumnStatus", "Status")});
	UAcUiStateBlock* Empty = nullptr;
	BrowseList = AcLobbyList(*WidgetTree, *Left, TEXT("LobbyBrowseServers"), Empty, BrowseHeader, 2.0f);
	LobbyScrolls.Add(BrowseList);
	BrowseEmpty = Empty;

	BrowseDetail = Right;
	BrowseFooter = Actions;
	BrowseName = AcLobbyServerName(*WidgetTree, TEXT("LobbyBrowseName"));
	Right->AddChildToVerticalBox(BrowseName);
	BrowseEndpoint = AcLobbyText(*WidgetTree, TEXT("LobbyBrowseEndpoint"), FText::GetEmpty(),
		EAcLobbyTextRole::Caption, true);
	Right->AddChildToVerticalBox(BrowseEndpoint)->SetPadding(FMargin(0.0f, 2.0f, 0.0f, 10.0f));
	BrowseDescription = AcLobbyText(*WidgetTree, TEXT("LobbyBrowseDescription"), FText::GetEmpty(),
		EAcLobbyTextRole::Body, true);
	Right->AddChildToVerticalBox(BrowseDescription);
	BrowseAddButton = AcLobbyButton(*WidgetTree, TEXT("LobbyBrowseAdd"),
		NSLOCTEXT("MattekarLobby", "BrowseAdd", "Add to My Servers"), EAcUiButtonRole::Primary);
	BrowseAddButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleBrowseAdd);
	BrowseWebsiteButton = AcLobbyButton(*WidgetTree, TEXT("LobbyBrowseWebsite"),
		NSLOCTEXT("MattekarLobby", "Website", "Website"), EAcUiButtonRole::Secondary);
	BrowseWebsiteButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleBrowseWebsite);
	BrowseDiscordButton = AcLobbyButton(*WidgetTree, TEXT("LobbyBrowseDiscord"),
		NSLOCTEXT("MattekarLobby", "Discord", "Discord"), EAcUiButtonRole::Secondary);
	BrowseDiscordButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleBrowseDiscord);
	Right->AddChildToVerticalBox(AcLobbyText(*WidgetTree, TEXT("LobbyBrowseNote"),
		NSLOCTEXT("MattekarLobby", "BrowseNote",
			"Community volunteers run these servers. Looking through the list shares nothing about your accounts."),
		EAcLobbyTextRole::Caption, true))->SetPadding(FMargin(0.0f, 16.0f, 0.0f, 0.0f));
	AcLobbyButtonRow(*WidgetTree, *Actions, TEXT("LobbyBrowseActions"),
		{BrowseAddButton, BrowseWebsiteButton, BrowseDiscordButton}, 0.0f, true);
}

void UAcLobbyScreen::BuildServersPage()
{
	UVerticalBox* Left = nullptr;
	UVerticalBox* Right = nullptr;
	UVerticalBox* FormActions = nullptr;
	ServersFormScroll = AcLobbyTwoColumns(*WidgetTree, *Pages, TEXT("LobbyServers"), Left, Right, FormActions);
	LobbyScrolls.Add(ServersFormScroll);
	UAcUiStateBlock* Empty = nullptr;
	ServersList = AcLobbyList(*WidgetTree, *Left, TEXT("LobbyServersList"), Empty);
	LobbyScrolls.Add(ServersList);
	ServersEmpty = Empty;
	ServersEmpty->SetState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarLobby", "ServersEmptyTitle", "No saved servers"),
		NSLOCTEXT("MattekarLobby", "ServersEmptyDetail", "Fill in the form to add one, or pick one from the community list."));
	UAcUiButton* NewServer = AcLobbyButton(*WidgetTree, TEXT("LobbyServersNew"),
		NSLOCTEXT("MattekarLobby", "ServersNew", "New Server"), EAcUiButtonRole::Secondary);
	NewServer->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleNewServer);
	AcLobbyButtonRow(*WidgetTree, *Left, TEXT("LobbyServersListActions"), {NewServer});

	ServerFormTitle = AcLobbyText(*WidgetTree, TEXT("LobbyServerFormTitle"), FText::GetEmpty(),
		EAcLobbyTextRole::Heading, true);
	Right->AddChildToVerticalBox(ServerFormTitle);
	ServerNameField = AcLobbyField(*WidgetTree, TEXT("LobbyServerName"),
		NSLOCTEXT("MattekarLobby", "ServerNamePlaceholder", "What to call it"));
	AcLobbyAddLabeled(*WidgetTree, *Right, TEXT("LobbyServerNameCaption"),
		NSLOCTEXT("MattekarLobby", "ServerNameCaption", "Name"), *ServerNameField);
	ServerHostField = AcLobbyField(*WidgetTree, TEXT("LobbyServerHost"),
		NSLOCTEXT("MattekarLobby", "ServerHostPlaceholder", "play.example.org or 127.0.0.1"));
	AcLobbyAddLabeled(*WidgetTree, *Right, TEXT("LobbyServerHostCaption"),
		NSLOCTEXT("MattekarLobby", "ServerHostCaption", "Address"), *ServerHostField);
	ServerPortField = AcLobbyField(*WidgetTree, TEXT("LobbyServerPort"),
		NSLOCTEXT("MattekarLobby", "ServerPortPlaceholder", "9000"), EAcUiTextFieldRole::Numeric);
	AcLobbyAddLabeled(*WidgetTree, *Right, TEXT("LobbyServerPortCaption"),
		NSLOCTEXT("MattekarLobby", "ServerPortCaption", "Port"), *ServerPortField);
	ServerEmulator = WidgetTree->ConstructWidget<UAcUiDropdown>(UAcUiDropdown::StaticClass(), TEXT("LobbyServerEmulator"));
	ServerEmulator->SetShellFocusable(true);
	ServerEmulator->SetOptions({
		{TEXT("ACE"), NSLOCTEXT("MattekarLobby", "EmulatorAce", "ACE")},
		{TEXT("GDLE"), NSLOCTEXT("MattekarLobby", "EmulatorGdle", "GDLE")}});
	ServerEmulator->SetAccessibleLabel(NSLOCTEXT("MattekarLobby", "ServerEmulatorLabel", "Server Software"));
	AcLobbyAddLabeled(*WidgetTree, *Right, TEXT("LobbyServerEmulatorCaption"),
		NSLOCTEXT("MattekarLobby", "ServerEmulatorCaption", "Server Software"), *ServerEmulator);
	ServerDataFolderRow = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("LobbyServerDataFolderRow"));
	ServerDataFolder = WidgetTree->ConstructWidget<UAcUiDropdown>(UAcUiDropdown::StaticClass(), TEXT("LobbyServerDataFolder"));
	ServerDataFolder->SetShellFocusable(true);
	const FText DataFolderLabel = NSLOCTEXT("MattekarLobby", "ServerDataFolderLabel", "Game Data Folder");
	ServerDataFolder->SetAccessibleLabel(DataFolderLabel);
	AcLobbyAddLabeled(*WidgetTree, *ServerDataFolderRow, TEXT("LobbyServerDataFolderCaption"), DataFolderLabel, *ServerDataFolder);
	ServerDataFolderCurrent = AcLobbyText(*WidgetTree, TEXT("LobbyServerDataFolderCurrent"), FText::GetEmpty(),
		EAcLobbyTextRole::Caption, true);
	ServerDataFolderRow->AddChildToVerticalBox(ServerDataFolderCurrent)->SetPadding(FMargin(0.0f, 4.0f, 0.0f, 0.0f));
	Right->AddChildToVerticalBox(ServerDataFolderRow);
	ServerDescriptionField = AcLobbyField(*WidgetTree, TEXT("LobbyServerDescription"),
		NSLOCTEXT("MattekarLobby", "ServerDescriptionPlaceholder", "Optional"));
	AcLobbyAddLabeled(*WidgetTree, *Right, TEXT("LobbyServerDescriptionCaption"),
		NSLOCTEXT("MattekarLobby", "ServerDescriptionCaption", "Description"), *ServerDescriptionField);
	ServerFormNote = AcLobbyText(*WidgetTree, TEXT("LobbyServerFormNote"), FText::GetEmpty(), EAcLobbyTextRole::Caption, true);
	Right->AddChildToVerticalBox(ServerFormNote)->SetPadding(FMargin(0.0f, 8.0f, 0.0f, 0.0f));

	ServerSaveButton = AcLobbyButton(*WidgetTree, TEXT("LobbyServerSave"),
		NSLOCTEXT("MattekarLobby", "ServerSave", "Save"), EAcUiButtonRole::Primary);
	ServerSaveButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleSaveServer);
	ServerRemoveButton = AcLobbyButton(*WidgetTree, TEXT("LobbyServerRemove"),
		NSLOCTEXT("MattekarLobby", "ServerRemove", "Remove"), EAcUiButtonRole::Destructive);
	ServerRemoveButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleRemoveServer);
	ServerRemovePrompt = WidgetTree->ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(),
		TEXT("LobbyServerRemovePrompt"));
	ServerRemovePrompt->SetPadFocusable(true);
	ServerRemovePrompt->SetCancelLabel(NSLOCTEXT("MattekarLobby", "Keep", "Keep"));
	ServerRemovePrompt->OnPayloadConfirmed().AddUObject(this, &UAcLobbyScreen::HandleRemoveServerConfirmed);
	UHorizontalBox* Actions = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("LobbyServerActions"));
	Actions->AddChildToHorizontalBox(ServerSaveButton)->SetPadding(FMargin(0.0f, 0.0f, 8.0f, 0.0f));
	Actions->AddChildToHorizontalBox(ServerRemoveButton);
	ServerRemovePrompt->SetContent(Actions);
	FormActions->AddChildToVerticalBox(ServerRemovePrompt);
}

void UAcLobbyScreen::BuildAccountsPage()
{
	UVerticalBox* Left = nullptr;
	UVerticalBox* Right = nullptr;
	UVerticalBox* FormActions = nullptr;
	LobbyScrolls.Add(AcLobbyTwoColumns(*WidgetTree, *Pages, TEXT("LobbyAccounts"), Left, Right, FormActions));
	UAcUiStateBlock* Empty = nullptr;
	AccountsList = AcLobbyList(*WidgetTree, *Left, TEXT("LobbyAccountsList"), Empty);
	LobbyScrolls.Add(AccountsList);
	AccountsEmpty = Empty;
	AccountsEmpty->SetState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarLobby", "AccountsEmptyTitle", "No saved accounts"),
		NSLOCTEXT("MattekarLobby", "AccountsEmptyDetail", "Fill in the form to add the account you log in with."));
	UAcUiButton* NewAccount = AcLobbyButton(*WidgetTree, TEXT("LobbyAccountsNew"),
		NSLOCTEXT("MattekarLobby", "AccountsNew", "New Account"), EAcUiButtonRole::Secondary);
	NewAccount->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleNewAccount);
	AcLobbyButtonRow(*WidgetTree, *Left, TEXT("LobbyAccountsListActions"), {NewAccount});

	AccountFormTitle = AcLobbyText(*WidgetTree, TEXT("LobbyAccountFormTitle"), FText::GetEmpty(),
		EAcLobbyTextRole::Heading, true);
	Right->AddChildToVerticalBox(AccountFormTitle);
	AccountNameField = AcLobbyField(*WidgetTree, TEXT("LobbyAccountName"),
		NSLOCTEXT("MattekarLobby", "AccountNamePlaceholder", "The name you log in with"));
	AcLobbyAddLabeled(*WidgetTree, *Right, TEXT("LobbyAccountNameCaption"),
		NSLOCTEXT("MattekarLobby", "AccountNameCaption", "Account Name"), *AccountNameField);
	AccountPasswordField = AcLobbyField(*WidgetTree, TEXT("LobbyAccountPassword"), FText::GetEmpty());
	AccountPasswordField->SetIsPassword(true);
	AcLobbyAddLabeled(*WidgetTree, *Right, TEXT("LobbyAccountPasswordCaption"),
		NSLOCTEXT("MattekarLobby", "AccountPasswordCaption", "Password"), *AccountPasswordField);
	AccountAliasField = AcLobbyField(*WidgetTree, TEXT("LobbyAccountAlias"),
		NSLOCTEXT("MattekarLobby", "AccountAliasPlaceholder", "Optional, shown instead of the account name"));
	AcLobbyAddLabeled(*WidgetTree, *Right, TEXT("LobbyAccountAliasCaption"),
		NSLOCTEXT("MattekarLobby", "AccountAliasCaption", "Nickname"), *AccountAliasField);
	AccountFormNote = AcLobbyText(*WidgetTree, TEXT("LobbyAccountFormNote"), FText::GetEmpty(), EAcLobbyTextRole::Caption, true);
	Right->AddChildToVerticalBox(AccountFormNote)->SetPadding(FMargin(0.0f, 8.0f, 0.0f, 0.0f));

	AccountSaveButton = AcLobbyButton(*WidgetTree, TEXT("LobbyAccountSave"),
		NSLOCTEXT("MattekarLobby", "AccountSave", "Save"), EAcUiButtonRole::Primary);
	AccountSaveButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleSaveAccount);
	AccountRemoveButton = AcLobbyButton(*WidgetTree, TEXT("LobbyAccountRemove"),
		NSLOCTEXT("MattekarLobby", "AccountRemove", "Remove"), EAcUiButtonRole::Destructive);
	AccountRemoveButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleRemoveAccount);
	AccountRemovePrompt = WidgetTree->ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(),
		TEXT("LobbyAccountRemovePrompt"));
	AccountRemovePrompt->SetPadFocusable(true);
	AccountRemovePrompt->SetCancelLabel(NSLOCTEXT("MattekarLobby", "Keep", "Keep"));
	AccountRemovePrompt->OnPayloadConfirmed().AddUObject(this, &UAcLobbyScreen::HandleRemoveAccountConfirmed);
	UHorizontalBox* Actions = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("LobbyAccountActions"));
	Actions->AddChildToHorizontalBox(AccountSaveButton)->SetPadding(FMargin(0.0f, 0.0f, 8.0f, 0.0f));
	Actions->AddChildToHorizontalBox(AccountRemoveButton);
	AccountRemovePrompt->SetContent(Actions);
	FormActions->AddChildToVerticalBox(AccountRemovePrompt);
	Right->AddChildToVerticalBox(AcLobbyText(*WidgetTree, TEXT("LobbyAccountsNote"),
		NSLOCTEXT("MattekarLobby", "AccountsNote",
			"Passwords are kept in Windows Credential Manager, never in Mattekar's files. Every server can use "
			"every account."), EAcLobbyTextRole::Caption, true))->SetPadding(FMargin(0.0f, 16.0f, 0.0f, 0.0f));
}

void UAcLobbyScreen::BuildFooter(UVerticalBox& Root)
{
	Root.AddChildToVerticalBox(MakeLobbyRule(TEXT("LobbyFooterRule")))
		->SetPadding(FMargin(0.0f, 12.0f, 0.0f, 8.0f));
	SkippedUpdateText = AcLobbyText(*WidgetTree, TEXT("LobbySkippedUpdate"), FText::GetEmpty(),
		EAcLobbyTextRole::Caption, true);
	SkippedUpdateText->SetVisibility(ESlateVisibility::Collapsed);
	Root.AddChildToVerticalBox(SkippedUpdateText)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	UHorizontalBox* Footer = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("LobbyFooter"));
	Root.AddChildToVerticalBox(Footer);
	StatusText = AcLobbyText(*WidgetTree, TEXT("LobbyStatus"), FText::GetEmpty(), EAcLobbyTextRole::Body, true);
	UHorizontalBoxSlot* StatusSlot = Footer->AddChildToHorizontalBox(StatusText);
	StatusSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	StatusSlot->SetVerticalAlignment(VAlign_Center);
	PrepareDatFolderButton = AcLobbyButton(*WidgetTree, TEXT("LobbyPrepareDatFolder"),
		NSLOCTEXT("MattekarLobby", "PrepareDatFolderAction", "Prepare Now"), EAcUiButtonRole::Secondary);
	PrepareDatFolderButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandlePrepareDatFolder);
	PrepareDatFolderButton->SetVisibility(ESlateVisibility::Collapsed);
	Footer->AddChildToHorizontalBox(PrepareDatFolderButton)->SetPadding(FMargin(12.0f, 0.0f, 0.0f, 0.0f));
	CheckForUpdatesButton = AcLobbyButton(*WidgetTree, TEXT("LobbyCheckForUpdates"),
		NSLOCTEXT("MattekarLobby", "CheckForUpdates", "Check for Updates"), EAcUiButtonRole::Ghost);
	CheckForUpdatesButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleCheckForUpdates);
	CheckForUpdatesButton->SetVisibility(ESlateVisibility::Collapsed);
	Footer->AddChildToHorizontalBox(CheckForUpdatesButton)->SetPadding(FMargin(12.0f, 0.0f, 0.0f, 0.0f));
	// #7714: quiet, so Play is the action that reads first.
	SettingsButton = AcLobbyButton(*WidgetTree, TEXT("LobbySettings"),
		NSLOCTEXT("MattekarLobby", "Settings", "Settings"), EAcUiButtonRole::Ghost);
	SettingsButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleSettings);
	QuitButton = AcLobbyButton(*WidgetTree, TEXT("LobbyQuit"), NSLOCTEXT("MattekarLobby", "Quit", "Quit"),
		EAcUiButtonRole::Ghost);
	QuitButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleQuit);
	Footer->AddChildToHorizontalBox(SettingsButton)->SetPadding(FMargin(12.0f, 0.0f, 0.0f, 0.0f));
	Footer->AddChildToHorizontalBox(QuitButton)->SetPadding(FMargin(8.0f, 0.0f, 0.0f, 0.0f));
}
