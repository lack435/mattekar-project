// The lobby screen's one-time widget-tree build (ADR 0054). Its refresh and handlers are AcLobbyScreen.cpp.

#include "AcLobbyScreen.h"

#include "AcPreWorldScreenInternal.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SafeZone.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WidgetSwitcher.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"

using EAcLobbyTextRole = AcTextStyle::EAcTextRole;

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

/** A page of two columns: a list on the left and its details on a panel on the right. */
static void AcLobbyTwoColumns(UWidgetTree& Tree, UWidgetSwitcher& Pages, const TCHAR* Stem,
	UVerticalBox*& OutLeft, UVerticalBox*& OutRight)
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
	RightSize.Value = 1.15f;
	RightSlot->SetSize(RightSize);
	UScrollBox* RightScroll = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(),
		FName(FString(Stem) + TEXT("DetailScroll")));
	Panel->SetContent(RightScroll);
	OutRight = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), FName(FString(Stem) + TEXT("Detail")));
	RightScroll->AddChild(OutRight);
}

/** The list half: an optional heading row, the scrolling list, and its state block in its place when empty. */
static UScrollBox* AcLobbyList(UWidgetTree& Tree, UVerticalBox& Column, const TCHAR* Name, UAcUiStateBlock*& OutEmpty)
{
	UOverlay* Stack = Tree.ConstructWidget<UOverlay>(UOverlay::StaticClass(), FName(FString(Name) + TEXT("Stack")));
	Column.AddChildToVerticalBox(Stack)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	UScrollBox* List = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), FName(Name));
	if (UOverlaySlot* ListSlot = Stack->AddChildToOverlay(List))
	{
		ListSlot->SetHorizontalAlignment(HAlign_Fill);
		ListSlot->SetVerticalAlignment(VAlign_Fill);
	}
	OutEmpty = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(),
		FName(FString(Name) + TEXT("State")));
	OutEmpty->SetVisibility(ESlateVisibility::Collapsed);
	if (UOverlaySlot* EmptySlot = Stack->AddChildToOverlay(OutEmpty))
	{
		EmptySlot->SetHorizontalAlignment(HAlign_Fill);
		EmptySlot->SetVerticalAlignment(VAlign_Top);
		EmptySlot->SetPadding(FMargin(0.0f, 24.0f, 0.0f, 0.0f));
	}
	return List;
}

static UHorizontalBox* AcLobbyButtonRow(UWidgetTree& Tree, UVerticalBox& Box, const TCHAR* Name,
	std::initializer_list<UWidget*> Buttons)
{
	UHorizontalBox* Row = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), FName(Name));
	for (UWidget* Button : Buttons)
	{
		if (Button)
		{
			Row->AddChildToHorizontalBox(Button)->SetPadding(FMargin(0.0f, 0.0f, 8.0f, 0.0f));
		}
	}
	Box.AddChildToVerticalBox(Row)->SetPadding(FMargin(0.0f, 12.0f, 0.0f, 0.0f));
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
}

UVerticalBox* UAcLobbyScreen::BuildFrame()
{
	USafeZone* SafeRoot = WidgetTree->ConstructWidget<USafeZone>(USafeZone::StaticClass(), TEXT("LobbySafeZone"));
	WidgetTree->RootWidget = SafeRoot;
	UBorder* Backdrop = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("LobbyBackdrop"));
	AcTextStyle::RegisterBackdrop(Backdrop);
	Backdrop->SetBrushColor(AcTextStyle::Backdrop());
	Backdrop->SetPadding(FMargin(24.0f));
	Backdrop->SetHorizontalAlignment(HAlign_Center);
	Backdrop->SetVerticalAlignment(VAlign_Center);
	SafeRoot->SetContent(Backdrop);

	// The frame's size is fixed in layout units and a smaller viewport shrinks it (a centred slot is never
	// given more than the room there is): the page never scrolls, its lists do.
	USizeBox* Frame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("LobbyFrame"));
	Frame->SetWidthOverride(1400.0f);
	Frame->SetHeightOverride(860.0f);
	Backdrop->SetContent(Frame);
	UVerticalBox* Root = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("LobbyRoot"));
	Frame->SetContent(Root);

	UTextBlock* Kicker = AcLobbyText(*WidgetTree, TEXT("LobbyKicker"),
		NSLOCTEXT("MattekarLobby", "Kicker", "MATTEKAR"), EAcLobbyTextRole::Caption);
	AcTextStyle::RegisterTextColor(Kicker, AcTextStyle::EAcPaletteRole::Accent);
	UHorizontalBox* Header = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("LobbyHeader"));
	Header->AddChildToHorizontalBox(Kicker)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	AcPreWorldScreenPrivate::AddBuildStamp(*WidgetTree, *Header, TEXT("LobbyBuildStamp"));
	Root->AddChildToVerticalBox(Header);
	Root->AddChildToVerticalBox(AcLobbyText(*WidgetTree, TEXT("LobbyTitle"),
		NSLOCTEXT("MattekarLobby", "Title", "Choose a server"), EAcLobbyTextRole::Title))
		->SetPadding(FMargin(0.0f, 2.0f, 0.0f, 6.0f));
	Root->AddChildToVerticalBox(AcTextStyle::MakeRule(WidgetTree, TEXT("LobbyTitleRule")))
		->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 10.0f));

	Tabs = WidgetTree->ConstructWidget<UAcUiTabStrip>(UAcUiTabStrip::StaticClass(), TEXT("LobbyTabs"));
	Tabs->SetShellFocusable(true);
	Tabs->SetStyle(EAcUiTabStripStyle::Tabs);
	Tabs->SetLabels({
		NSLOCTEXT("MattekarLobby", "TabPlay", "Play"),
		NSLOCTEXT("MattekarLobby", "TabBrowse", "Browse servers"),
		NSLOCTEXT("MattekarLobby", "TabServers", "My servers"),
		NSLOCTEXT("MattekarLobby", "TabAccounts", "Accounts")});
	Tabs->OnTabSelected.AddUniqueDynamic(this, &UAcLobbyScreen::HandleTabSelected);
	Root->AddChildToVerticalBox(Tabs)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 12.0f));

	Pages = WidgetTree->ConstructWidget<UWidgetSwitcher>(UWidgetSwitcher::StaticClass(), TEXT("LobbyPages"));
	Root->AddChildToVerticalBox(Pages)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	return Root;
}

void UAcLobbyScreen::BuildPlayPage()
{
	UVerticalBox* Left = nullptr;
	UVerticalBox* Right = nullptr;
	AcLobbyTwoColumns(*WidgetTree, *Pages, TEXT("LobbyPlay"), Left, Right);
	Left->AddChildToVerticalBox(AcLobbyText(*WidgetTree, TEXT("LobbyPlayHeading"),
		NSLOCTEXT("MattekarLobby", "PlayHeading", "My servers"), EAcLobbyTextRole::Heading))
		->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 8.0f));
	UAcUiStateBlock* Empty = nullptr;
	PlayList = AcLobbyList(*WidgetTree, *Left, TEXT("LobbyPlayServers"), Empty);
	PlayEmpty = Empty;
	PlayEmpty->SetState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarLobby", "PlayEmptyTitle", "No saved servers"),
		NSLOCTEXT("MattekarLobby", "PlayEmptyDetail",
			"Pick one from the community list, or add your own under My servers."));
	FAcUiPayload BrowsePayload;
	BrowsePayload.Key = TEXT("Browse");
	PlayEmpty->SetAction(NSLOCTEXT("MattekarLobby", "PlayEmptyAction", "Browse servers"), BrowsePayload);
	PlayEmpty->OnPayloadActionClicked().AddUObject(this, &UAcLobbyScreen::HandleStateAction);

	PlayDetail = Right;
	PlayName = AcLobbyText(*WidgetTree, TEXT("LobbyPlayName"), FText::GetEmpty(), EAcLobbyTextRole::Heading, true);
	Right->AddChildToVerticalBox(PlayName);
	PlayEndpoint = AcLobbyText(*WidgetTree, TEXT("LobbyPlayEndpoint"), FText::GetEmpty(), EAcLobbyTextRole::Caption);
	Right->AddChildToVerticalBox(PlayEndpoint)->SetPadding(FMargin(0.0f, 2.0f, 0.0f, 6.0f));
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

	Right->AddChildToVerticalBox(AcTextStyle::MakeRule(WidgetTree, TEXT("LobbyPlayRule")))
		->SetPadding(FMargin(0.0f, 16.0f, 0.0f, 4.0f));
	PlayAccount = WidgetTree->ConstructWidget<UAcUiDropdown>(UAcUiDropdown::StaticClass(), TEXT("LobbyPlayAccount"));
	PlayAccount->SetAccessibleLabel(NSLOCTEXT("MattekarLobby", "PlayAccountLabel", "Account"));
	PlayAccount->OnDropdownKeyChanged().AddUObject(this, &UAcLobbyScreen::HandleAccountChosen);
	AcLobbyAddLabeled(*WidgetTree, *Right, TEXT("LobbyPlayAccountCaption"),
		NSLOCTEXT("MattekarLobby", "PlayAccountCaption", "Account"), *PlayAccount);
	PlayAccountNote = AcLobbyText(*WidgetTree, TEXT("LobbyPlayAccountNote"), FText::GetEmpty(),
		EAcLobbyTextRole::Caption, true);
	Right->AddChildToVerticalBox(PlayAccountNote)->SetPadding(FMargin(0.0f, 4.0f, 0.0f, 0.0f));

	// Load Decal (ADR 0054 "Decal"): the host loads it into the client before the client runs.
	PlayDecal = WidgetTree->ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), TEXT("LobbyPlayDecal"));
	PlayDecal->SetShellFocusable(true);
	PlayDecal->SetLabel(NSLOCTEXT("MattekarLobby", "PlayDecal", "Load Decal plugins"));
	PlayDecal->OnPayloadCheckChanged().AddUObject(this, &UAcLobbyScreen::HandleDecalChanged);
	// Left-aligned, so the box and its focus edge hug the label rather than span the column.
	UVerticalBoxSlot* DecalSlot = Right->AddChildToVerticalBox(PlayDecal);
	DecalSlot->SetPadding(FMargin(0.0f, 14.0f, 0.0f, 0.0f));
	DecalSlot->SetHorizontalAlignment(HAlign_Left);
	PlayDecalNote = AcLobbyText(*WidgetTree, TEXT("LobbyPlayDecalNote"), FText::GetEmpty(), EAcLobbyTextRole::Caption,
		true);
	Right->AddChildToVerticalBox(PlayDecalNote)->SetPadding(FMargin(0.0f, 4.0f, 0.0f, 0.0f));

	PlayRynthCore = WidgetTree->ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), TEXT("LobbyPlayRynthCore"));
	PlayRynthCore->SetShellFocusable(true);
	PlayRynthCore->SetLabel(NSLOCTEXT("MattekarLobby", "PlayRynthCore", "Load RynthCore plugins"));
	PlayRynthCore->SetVisibility(ESlateVisibility::Collapsed);
	PlayRynthCore->OnPayloadCheckChanged().AddUObject(this, &UAcLobbyScreen::HandleRynthCoreChanged);
	UAcTooltipWidget::Apply(PlayRynthCore, NSLOCTEXT("MattekarLobby", "PlayRynthCoreTooltip",
		"Start RynthHost separately. Mattekar will look for it every five seconds after your next login."));
	UVerticalBoxSlot* RynthCoreSlot = Right->AddChildToVerticalBox(PlayRynthCore);
	RynthCoreSlot->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 0.0f));
	RynthCoreSlot->SetHorizontalAlignment(HAlign_Left);

	PlayButton = AcLobbyButton(*WidgetTree, TEXT("LobbyPlay"), NSLOCTEXT("MattekarLobby", "Play", "Play"),
		EAcUiButtonRole::Primary);
	PlayButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandlePlay);
	USizeBox* PlaySize = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("LobbyPlaySize"));
	PlaySize->SetMinDesiredWidth(220.0f);
	PlaySize->SetContent(PlayButton);
	Right->AddChildToVerticalBox(PlaySize)->SetPadding(FMargin(0.0f, 18.0f, 0.0f, 0.0f));
	PlayReason = AcLobbyText(*WidgetTree, TEXT("LobbyPlayReason"), FText::GetEmpty(), EAcLobbyTextRole::Caption, true);
	Right->AddChildToVerticalBox(PlayReason)->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 0.0f));
}

void UAcLobbyScreen::BuildBrowsePage()
{
	UVerticalBox* Left = nullptr;
	UVerticalBox* Right = nullptr;
	AcLobbyTwoColumns(*WidgetTree, *Pages, TEXT("LobbyBrowse"), Left, Right);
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
	UAcUiStateBlock* Empty = nullptr;
	BrowseList = AcLobbyList(*WidgetTree, *Left, TEXT("LobbyBrowseServers"), Empty);
	BrowseEmpty = Empty;

	BrowseDetail = Right;
	BrowseName = AcLobbyText(*WidgetTree, TEXT("LobbyBrowseName"), FText::GetEmpty(), EAcLobbyTextRole::Heading, true);
	Right->AddChildToVerticalBox(BrowseName);
	BrowseEndpoint = AcLobbyText(*WidgetTree, TEXT("LobbyBrowseEndpoint"), FText::GetEmpty(),
		EAcLobbyTextRole::Caption, true);
	Right->AddChildToVerticalBox(BrowseEndpoint)->SetPadding(FMargin(0.0f, 2.0f, 0.0f, 6.0f));
	BrowseDescription = AcLobbyText(*WidgetTree, TEXT("LobbyBrowseDescription"), FText::GetEmpty(),
		EAcLobbyTextRole::Body, true);
	Right->AddChildToVerticalBox(BrowseDescription);
	BrowseAddButton = AcLobbyButton(*WidgetTree, TEXT("LobbyBrowseAdd"),
		NSLOCTEXT("MattekarLobby", "BrowseAdd", "Add to my servers"), EAcUiButtonRole::Primary);
	BrowseAddButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleBrowseAdd);
	BrowseWebsiteButton = AcLobbyButton(*WidgetTree, TEXT("LobbyBrowseWebsite"),
		NSLOCTEXT("MattekarLobby", "Website", "Website"), EAcUiButtonRole::Secondary);
	BrowseWebsiteButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleBrowseWebsite);
	BrowseDiscordButton = AcLobbyButton(*WidgetTree, TEXT("LobbyBrowseDiscord"),
		NSLOCTEXT("MattekarLobby", "Discord", "Discord"), EAcUiButtonRole::Secondary);
	BrowseDiscordButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleBrowseDiscord);
	AcLobbyButtonRow(*WidgetTree, *Right, TEXT("LobbyBrowseActions"),
		{BrowseAddButton, BrowseWebsiteButton, BrowseDiscordButton});
	Right->AddChildToVerticalBox(AcLobbyText(*WidgetTree, TEXT("LobbyBrowseNote"),
		NSLOCTEXT("MattekarLobby", "BrowseNote",
			"The community list comes from acresources/serverslist. Browsing sends nothing about your accounts."),
		EAcLobbyTextRole::Caption, true))->SetPadding(FMargin(0.0f, 16.0f, 0.0f, 0.0f));
}

void UAcLobbyScreen::BuildServersPage()
{
	UVerticalBox* Left = nullptr;
	UVerticalBox* Right = nullptr;
	AcLobbyTwoColumns(*WidgetTree, *Pages, TEXT("LobbyServers"), Left, Right);
	UAcUiStateBlock* Empty = nullptr;
	ServersList = AcLobbyList(*WidgetTree, *Left, TEXT("LobbyServersList"), Empty);
	ServersEmpty = Empty;
	ServersEmpty->SetState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarLobby", "ServersEmptyTitle", "No saved servers"),
		NSLOCTEXT("MattekarLobby", "ServersEmptyDetail", "Fill in the form to add one, or pick one from the community list."));
	UAcUiButton* NewServer = AcLobbyButton(*WidgetTree, TEXT("LobbyServersNew"),
		NSLOCTEXT("MattekarLobby", "ServersNew", "New server"), EAcUiButtonRole::Secondary);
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
	ServerEmulator->SetOptions({
		{TEXT("ACE"), NSLOCTEXT("MattekarLobby", "EmulatorAce", "ACE")},
		{TEXT("GDLE"), NSLOCTEXT("MattekarLobby", "EmulatorGdle", "GDLE")}});
	ServerEmulator->SetAccessibleLabel(NSLOCTEXT("MattekarLobby", "ServerEmulatorLabel", "Server software"));
	AcLobbyAddLabeled(*WidgetTree, *Right, TEXT("LobbyServerEmulatorCaption"),
		NSLOCTEXT("MattekarLobby", "ServerEmulatorCaption", "Server software"), *ServerEmulator);
	ServerDataFolderRow = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("LobbyServerDataFolderRow"));
	ServerDataFolder = WidgetTree->ConstructWidget<UAcUiDropdown>(UAcUiDropdown::StaticClass(), TEXT("LobbyServerDataFolder"));
	const FText DataFolderLabel = NSLOCTEXT("MattekarLobby", "ServerDataFolderLabel", "Game data folder");
	ServerDataFolder->SetAccessibleLabel(DataFolderLabel);
	AcLobbyAddLabeled(*WidgetTree, *ServerDataFolderRow, TEXT("LobbyServerDataFolderCaption"), DataFolderLabel, *ServerDataFolder);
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
	ServerRemovePrompt->SetCancelLabel(NSLOCTEXT("MattekarLobby", "Keep", "Keep"));
	ServerRemovePrompt->OnPayloadConfirmed().AddUObject(this, &UAcLobbyScreen::HandleRemoveServerConfirmed);
	UHorizontalBox* Actions = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("LobbyServerActions"));
	Actions->AddChildToHorizontalBox(ServerSaveButton)->SetPadding(FMargin(0.0f, 0.0f, 8.0f, 0.0f));
	Actions->AddChildToHorizontalBox(ServerRemoveButton);
	ServerRemovePrompt->SetContent(Actions);
	Right->AddChildToVerticalBox(ServerRemovePrompt)->SetPadding(FMargin(0.0f, 14.0f, 0.0f, 0.0f));
}

void UAcLobbyScreen::BuildAccountsPage()
{
	UVerticalBox* Left = nullptr;
	UVerticalBox* Right = nullptr;
	AcLobbyTwoColumns(*WidgetTree, *Pages, TEXT("LobbyAccounts"), Left, Right);
	UAcUiStateBlock* Empty = nullptr;
	AccountsList = AcLobbyList(*WidgetTree, *Left, TEXT("LobbyAccountsList"), Empty);
	AccountsEmpty = Empty;
	AccountsEmpty->SetState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarLobby", "AccountsEmptyTitle", "No saved accounts"),
		NSLOCTEXT("MattekarLobby", "AccountsEmptyDetail", "Fill in the form to add the account you log in with."));
	UAcUiButton* NewAccount = AcLobbyButton(*WidgetTree, TEXT("LobbyAccountsNew"),
		NSLOCTEXT("MattekarLobby", "AccountsNew", "New account"), EAcUiButtonRole::Secondary);
	NewAccount->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleNewAccount);
	AcLobbyButtonRow(*WidgetTree, *Left, TEXT("LobbyAccountsListActions"), {NewAccount});

	AccountFormTitle = AcLobbyText(*WidgetTree, TEXT("LobbyAccountFormTitle"), FText::GetEmpty(),
		EAcLobbyTextRole::Heading, true);
	Right->AddChildToVerticalBox(AccountFormTitle);
	AccountNameField = AcLobbyField(*WidgetTree, TEXT("LobbyAccountName"),
		NSLOCTEXT("MattekarLobby", "AccountNamePlaceholder", "The name you log in with"));
	AcLobbyAddLabeled(*WidgetTree, *Right, TEXT("LobbyAccountNameCaption"),
		NSLOCTEXT("MattekarLobby", "AccountNameCaption", "Account name"), *AccountNameField);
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
	AccountRemovePrompt->SetCancelLabel(NSLOCTEXT("MattekarLobby", "Keep", "Keep"));
	AccountRemovePrompt->OnPayloadConfirmed().AddUObject(this, &UAcLobbyScreen::HandleRemoveAccountConfirmed);
	UHorizontalBox* Actions = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("LobbyAccountActions"));
	Actions->AddChildToHorizontalBox(AccountSaveButton)->SetPadding(FMargin(0.0f, 0.0f, 8.0f, 0.0f));
	Actions->AddChildToHorizontalBox(AccountRemoveButton);
	AccountRemovePrompt->SetContent(Actions);
	Right->AddChildToVerticalBox(AccountRemovePrompt)->SetPadding(FMargin(0.0f, 14.0f, 0.0f, 0.0f));
	Right->AddChildToVerticalBox(AcLobbyText(*WidgetTree, TEXT("LobbyAccountsNote"),
		NSLOCTEXT("MattekarLobby", "AccountsNote",
			"Passwords are kept in Windows Credential Manager, never in Mattekar's files. Every server can use "
			"every account."), EAcLobbyTextRole::Caption, true))->SetPadding(FMargin(0.0f, 16.0f, 0.0f, 0.0f));
}

void UAcLobbyScreen::BuildFooter(UVerticalBox& Root)
{
	Root.AddChildToVerticalBox(AcTextStyle::MakeRule(WidgetTree, TEXT("LobbyFooterRule")))
		->SetPadding(FMargin(0.0f, 12.0f, 0.0f, 8.0f));
	UHorizontalBox* Footer = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("LobbyFooter"));
	Root.AddChildToVerticalBox(Footer);
	StatusText = AcLobbyText(*WidgetTree, TEXT("LobbyStatus"), FText::GetEmpty(), EAcLobbyTextRole::Body, true);
	UHorizontalBoxSlot* StatusSlot = Footer->AddChildToHorizontalBox(StatusText);
	StatusSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	StatusSlot->SetVerticalAlignment(VAlign_Center);
	SettingsButton = AcLobbyButton(*WidgetTree, TEXT("LobbySettings"),
		NSLOCTEXT("MattekarLobby", "Settings", "Settings"), EAcUiButtonRole::Secondary);
	SettingsButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleSettings);
	QuitButton = AcLobbyButton(*WidgetTree, TEXT("LobbyQuit"), NSLOCTEXT("MattekarLobby", "Quit", "Quit"),
		EAcUiButtonRole::Secondary);
	QuitButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleQuit);
	Footer->AddChildToHorizontalBox(SettingsButton)->SetPadding(FMargin(12.0f, 0.0f, 0.0f, 0.0f));
	Footer->AddChildToHorizontalBox(QuitButton)->SetPadding(FMargin(8.0f, 0.0f, 0.0f, 0.0f));
}
