// The Social window's four tabs: Allegiance, Fellowship, Friends and Squelch, each built as one page
// of the tab switcher (UAcSocialWidget::RebuildWidget adds them in tab order). Copy follows the
// retail window's terms in sentence case (ADR 0034's inventory; ADR 0046 section 9).

#include "AcSocialWidget.h"

#include "AcSocialWidgetParts.h"
#include "AcTextStyle.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTextField.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

namespace AcSocialWidgetPages
{
	/** A state block, first in a list (in place of its rows while it has none). */
	UAcUiStateBlock* MakeState(UWidgetTree& Tree, const TCHAR* Name)
	{
		UAcUiStateBlock* State = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), FName(Name));
		State->SetVisibility(ESlateVisibility::Collapsed);
		return State;
	}

	/** A list's column header, with the gap under it before the rows. */
	UAcUiListRow* AddHeader(UWidgetTree& Tree, UPanelWidget& Parent, const TCHAR* Name,
		const TArray<FAcUiListColumn>& Columns, const TArray<FText>& Labels)
	{
		UAcUiListRow* Header = UAcUiListRow::MakeHeader(Tree, FName(Name), Columns, Labels);
		UPanelSlot* HeaderSlot = Parent.AddChild(Header);
		const FMargin Gap(0.0f, 4.0f, 0.0f, AcSocialWidgetParts::RowGap);
		if (UVerticalBoxSlot* BoxSlot = Cast<UVerticalBoxSlot>(HeaderSlot))
		{
			BoxSlot->SetPadding(Gap);
		}
		else if (UScrollBoxSlot* ListSlot = Cast<UScrollBoxSlot>(HeaderSlot))
		{
			ListSlot->SetPadding(Gap);
		}
		return Header;
	}

	/** A list that takes the room its page leaves. */
	UScrollBox* AddList(UWidgetTree& Tree, UVerticalBox& Page, const TCHAR* Name)
	{
		UScrollBox* List = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), FName(Name));
		if (UVerticalBoxSlot* ListSlot = Page.AddChildToVerticalBox(List))
		{
			ListSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		return List;
	}

	/** An incoming request's plate: its line over Accept and Decline (neither claims the keyboard). */
	UBorder* AddInvite(UWidgetTree& Tree, UVerticalBox& Page, const TCHAR* Name, UTextBlock*& OutText,
		UAcUiButton*& OutAccept, UAcUiButton*& OutDecline, const TCHAR* AcceptName, const TCHAR* DeclineName)
	{
		using namespace AcSocialWidgetParts;
		UBorder* Plate = MakePlate(&Tree, Name);
		UVerticalBox* Content = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
			FName(*FString::Printf(TEXT("%sContent"), Name)));
		Plate->AddChild(Content);
		OutText = MakeText(&Tree, *FString::Printf(TEXT("%sText"), Name), FText::GetEmpty());
		Content->AddChildToVerticalBox(OutText);
		UHorizontalBox* Buttons = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
			FName(*FString::Printf(TEXT("%sButtons"), Name)));
		Content->AddChildToVerticalBox(Buttons);
		OutAccept = MakeButton(&Tree, AcceptName, NSLOCTEXT("MattekarSocial", "Accept", "Accept"),
			EAcUiButtonRole::Primary);
		OutDecline = MakeButton(&Tree, DeclineName, NSLOCTEXT("MattekarSocial", "Decline", "Decline"));
		AddButton(Buttons, OutAccept);
		AddButton(Buttons, OutDecline);
		if (UVerticalBoxSlot* PlateSlot = Page.AddChildToVerticalBox(Plate))
		{
			PlateSlot->SetPadding(FMargin(0.0f, 4.0f));
		}
		return Plate;
	}

	/** A question the page asks first, in place of Controls (its buttons). */
	UAcUiConfirmation* AddPrompt(UWidgetTree& Tree, UVerticalBox& Page, const TCHAR* Name, UWidget& Controls)
	{
		UAcUiConfirmation* Prompt = Tree.ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(),
			FName(Name));
		Prompt->SetContent(&Controls);
		Page.AddChildToVerticalBox(Prompt);
		return Prompt;
	}
}

UWidget* UAcSocialWidget::BuildAllegiancePage()
{
	using namespace AcSocialWidgetParts;
	using namespace AcSocialWidgetPages;
	UWidgetTree& Tree = *WidgetTree;
	UVerticalBox* AllegiancePage = Tree.ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("AllegiancePage"));
	// The allegiance's name and the player's place in it (retail's Followers and Rank).
	AllegianceHeading = MakeText(WidgetTree, TEXT("AllegianceHeading"), FText::GetEmpty(),
		AcTextStyle::EAcTextRole::Heading);
	AllegiancePage->AddChildToVerticalBox(AllegianceHeading);
	AllegianceSummary = MakeText(WidgetTree, TEXT("AllegianceSummary"), FText::GetEmpty());
	AllegiancePage->AddChildToVerticalBox(AllegianceSummary);
	UTextBlock* InviteLine = nullptr;
	UAcUiButton* Accept = nullptr;
	UAcUiButton* Decline = nullptr;
	AllegianceInviteArea = AddInvite(Tree, *AllegiancePage, TEXT("SocialAllegianceInvite"), InviteLine, Accept, Decline,
		TEXT("SocialAllegianceAccept"), TEXT("SocialAllegianceDecline"));
	AllegianceInviteText = InviteLine;
	Accept->OnClicked.AddUniqueDynamic(this, &UAcSocialWidget::HandleAllegianceInviteAccept);
	Decline->OnClicked.AddUniqueDynamic(this, &UAcSocialWidget::HandleAllegianceInviteDecline);

	// The roster: the monarch and the patron (one row when they are one), then the vassals.
	AllegianceRoster = AddList(Tree, *AllegiancePage, TEXT("AllegianceRoster"));
	AllegianceState = MakeState(Tree, TEXT("SocialAllegianceState"));
	AllegianceRoster->AddChild(AllegianceState);
	MonarchHeader = AddHeader(Tree, *AllegianceRoster, TEXT("SocialMonarchHeader"), VassalColumns(),
		{NSLOCTEXT("MattekarSocial", "MonarchColumn", "Monarch"),
			NSLOCTEXT("MattekarSocial", "FollowersColumn", "Followers")});
	MonarchRow = Tree.ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(), TEXT("SocialMonarchRow"));
	MonarchRow->SetColumns(VassalColumns());
	MonarchRow->SetCellTone(VassalXpColumn, EAcUiTone::Muted);
	MonarchRow->OnPayloadClicked().AddUObject(this, &UAcSocialWidget::HandleAllegianceRowClicked);
	AllegianceRoster->AddChild(MonarchRow);
	PatronHeader = AddHeader(Tree, *AllegianceRoster, TEXT("SocialPatronHeader"), VassalColumns(),
		{NSLOCTEXT("MattekarSocial", "PatronColumn", "Patron"),
			NSLOCTEXT("MattekarSocial", "XpProducedColumn", "XP produced")});
	PatronRow = Tree.ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(), TEXT("SocialPatronRow"));
	PatronRow->SetColumns(VassalColumns());
	PatronRow->SetCellTone(VassalXpColumn, EAcUiTone::Muted);
	PatronRow->OnPayloadClicked().AddUObject(this, &UAcSocialWidget::HandleAllegianceRowClicked);
	AllegianceRoster->AddChild(PatronRow);
	VassalHeader = AddHeader(Tree, *AllegianceRoster, TEXT("SocialVassalHeader"), VassalColumns(),
		{NSLOCTEXT("MattekarSocial", "VassalsColumn", "Vassals"),
			NSLOCTEXT("MattekarSocial", "XpProducedColumn", "XP produced")});

	IgnoreAllegianceCheck = MakeCheck(WidgetTree, TEXT("SocialIgnoreAllegiance"),
		NSLOCTEXT("MattekarSocial", "IgnoreAllegiance", "Ignore allegiance requests"));
	AllegiancePage->AddChildToVerticalBox(IgnoreAllegianceCheck);
	IgnoreAllegianceCheck->OnCheckStateChanged.AddUniqueDynamic(
		this, &UAcSocialWidget::HandleIgnoreAllegianceChanged);
	// Swear, Break and Kick ask first (retail confirms each before it is sent).
	UHorizontalBox* AllegianceControls = Tree.ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("AllegianceControls"));
	SwearButton = MakeButton(WidgetTree, TEXT("SocialSwear"), NSLOCTEXT("MattekarSocial", "Swear", "Swear"));
	BreakButton = MakeButton(WidgetTree, TEXT("SocialBreak"), NSLOCTEXT("MattekarSocial", "Break", "Break"),
		EAcUiButtonRole::Destructive);
	KickButton = MakeButton(WidgetTree, TEXT("SocialKick"), NSLOCTEXT("MattekarSocial", "Kick", "Kick"),
		EAcUiButtonRole::Destructive);
	AddButton(AllegianceControls, SwearButton);
	AddButton(AllegianceControls, BreakButton);
	AddButton(AllegianceControls, KickButton);
	SwearButton->OnClicked.AddUniqueDynamic(this, &UAcSocialWidget::HandleSwear);
	BreakButton->OnClicked.AddUniqueDynamic(this, &UAcSocialWidget::HandleBreak);
	KickButton->OnClicked.AddUniqueDynamic(this, &UAcSocialWidget::HandleKick);
	AllegiancePrompt = AddPrompt(Tree, *AllegiancePage, TEXT("SocialAllegiancePrompt"), *AllegianceControls);
	AllegiancePrompt->OnPayloadConfirmed().AddUObject(this, &UAcSocialWidget::HandlePromptConfirmed);
	AllegiancePrompt->OnPayloadDismissed().AddUObject(this, &UAcSocialWidget::HandlePromptDismissed);
	return AllegiancePage;
}

UWidget* UAcSocialWidget::BuildFellowshipPage()
{
	using namespace AcSocialWidgetParts;
	using namespace AcSocialWidgetPages;
	UWidgetTree& Tree = *WidgetTree;
	UVerticalBox* FellowshipPage = Tree.ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("FellowshipPage"));
	FellowshipHeading = MakeText(WidgetTree, TEXT("FellowshipHeading"), FText::GetEmpty(),
		AcTextStyle::EAcTextRole::Heading);
	FellowshipPage->AddChildToVerticalBox(FellowshipHeading);
	UTextBlock* InviteLine = nullptr;
	UAcUiButton* Accept = nullptr;
	UAcUiButton* Decline = nullptr;
	InviteArea = AddInvite(Tree, *FellowshipPage, TEXT("SocialFellowshipInvite"), InviteLine, Accept, Decline,
		TEXT("SocialFellowshipAccept"), TEXT("SocialFellowshipDecline"));
	InviteText = InviteLine;
	Accept->OnClicked.AddUniqueDynamic(this, &UAcSocialWidget::HandleInviteAccept);
	Decline->OnClicked.AddUniqueDynamic(this, &UAcSocialWidget::HandleInviteDecline);
	FellowshipState = MakeState(Tree, TEXT("SocialFellowshipState"));
	FellowshipPage->AddChildToVerticalBox(FellowshipState);

	// Not in a fellowship: retail's explanation and its creation form, which scrolls when a large Text
	// Scale (and an invite above it) leaves it less height than it needs.
	UScrollBox* CreateScroll = AddList(Tree, *FellowshipPage, TEXT("FellowshipCreateScroll"));
	CreateArea = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("FellowshipCreateArea"));
	CreateScroll->AddChild(CreateArea);
	CreateArea->AddChildToVerticalBox(MakeText(WidgetTree, TEXT("FellowshipEmptyHelp"),
		NSLOCTEXT("MattekarSocial", "NoFellowshipHelp", "You do not belong to a fellowship. Name one to create it.")));
	FellowshipNameInput = MakeField(WidgetTree, TEXT("SocialFellowshipName"),
		NSLOCTEXT("MattekarSocial", "FellowshipName", "Fellowship name"));
	CreateArea->AddChildToVerticalBox(FellowshipNameInput);
	ShareXpCheck = MakeCheck(WidgetTree, TEXT("SocialShareXp"),
		NSLOCTEXT("MattekarSocial", "ShareXp", "Share fellowship experience and luminance"));
	CreateArea->AddChildToVerticalBox(ShareXpCheck);
	IgnoreFellowshipCheck = MakeCheck(WidgetTree, TEXT("SocialIgnoreFellowship"),
		NSLOCTEXT("MattekarSocial", "IgnoreFellowship", "Ignore fellowship requests"));
	CreateArea->AddChildToVerticalBox(IgnoreFellowshipCheck);
	AutoAcceptCheck = MakeCheck(WidgetTree, TEXT("SocialAutoAccept"),
		NSLOCTEXT("MattekarSocial", "AutoAccept", "Automatically accept fellowship requests"));
	CreateArea->AddChildToVerticalBox(AutoAcceptCheck);
	ShareLootCheck = MakeCheck(WidgetTree, TEXT("SocialShareLoot"),
		NSLOCTEXT("MattekarSocial", "ShareLoot", "Share fellowship loot"));
	CreateArea->AddChildToVerticalBox(ShareLootCheck);
	IgnoreFellowshipCheck->OnCheckStateChanged.AddUniqueDynamic(
		this, &UAcSocialWidget::HandleIgnoreFellowshipChanged);
	AutoAcceptCheck->OnCheckStateChanged.AddUniqueDynamic(
		this, &UAcSocialWidget::HandleAutoAcceptChanged);
	ShareXpCheck->OnCheckStateChanged.AddUniqueDynamic(
		this, &UAcSocialWidget::HandleShareXpChanged);
	ShareLootCheck->OnCheckStateChanged.AddUniqueDynamic(
		this, &UAcSocialWidget::HandleShareLootChanged);
	UAcUiButton* Create = MakeButton(WidgetTree, TEXT("SocialCreateFellowship"),
		NSLOCTEXT("MattekarSocial", "CreateFellowship", "Create fellowship"), EAcUiButtonRole::Primary);
	Create->OnClicked.AddUniqueDynamic(this, &UAcSocialWidget::HandleCreate);
	CreateArea->AddChildToVerticalBox(Create);

	// In a fellowship: its fellows under retail's columns, then its actions (Quit, Dismiss and
	// Disband ask first).
	ActiveArea = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("FellowshipActiveArea"));
	if (UVerticalBoxSlot* ActiveBoxSlot = FellowshipPage->AddChildToVerticalBox(ActiveArea))
	{
		ActiveBoxSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	FellowHeader = AddHeader(Tree, *ActiveArea, TEXT("SocialFellowHeader"), FellowColumns(),
		{NSLOCTEXT("MattekarSocial", "FellowColumn", "Fellow"),
			NSLOCTEXT("MattekarSocial", "LevelColumn", "Level"),
			NSLOCTEXT("MattekarSocial", "XpShareColumn", "XP share")});
	Roster = AddList(Tree, *ActiveArea, TEXT("FellowshipRoster"));
	UVerticalBox* Controls = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
		TEXT("FellowshipControls"));
	UHorizontalBox* Controls1 = Tree.ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("FellowshipControls1"));
	UHorizontalBox* Controls2 = Tree.ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("FellowshipControls2"));
	Controls->AddChildToVerticalBox(Controls1);
	Controls->AddChildToVerticalBox(Controls2);
	LeaderButton = MakeButton(WidgetTree, TEXT("SocialLeader"), NSLOCTEXT("MattekarSocial", "Leader", "Leader"));
	QuitButton = MakeButton(WidgetTree, TEXT("SocialQuit"), NSLOCTEXT("MattekarSocial", "Quit", "Quit"),
		EAcUiButtonRole::Destructive);
	OpennessButton = MakeButton(WidgetTree, TEXT("SocialOpenness"), NSLOCTEXT("MattekarSocial", "Open", "Open"));
	RecruitButton = MakeButton(WidgetTree, TEXT("SocialRecruit"), NSLOCTEXT("MattekarSocial", "Recruit", "Recruit"));
	DismissButton = MakeButton(WidgetTree, TEXT("SocialDismiss"), NSLOCTEXT("MattekarSocial", "Dismiss", "Dismiss"),
		EAcUiButtonRole::Destructive);
	DisbandButton = MakeButton(WidgetTree, TEXT("SocialDisband"), NSLOCTEXT("MattekarSocial", "Disband", "Disband"),
		EAcUiButtonRole::Destructive);
	for (UAcUiButton* Button : { LeaderButton, QuitButton, OpennessButton }) AddButton(Controls1, Button);
	for (UAcUiButton* Button : { RecruitButton, DismissButton, DisbandButton }) AddButton(Controls2, Button);
	LeaderButton->OnClicked.AddUniqueDynamic(this, &UAcSocialWidget::HandleLeader);
	QuitButton->OnClicked.AddUniqueDynamic(this, &UAcSocialWidget::HandleQuit);
	OpennessButton->OnClicked.AddUniqueDynamic(this, &UAcSocialWidget::HandleOpenness);
	RecruitButton->OnClicked.AddUniqueDynamic(this, &UAcSocialWidget::HandleRecruit);
	DismissButton->OnClicked.AddUniqueDynamic(this, &UAcSocialWidget::HandleDismiss);
	DisbandButton->OnClicked.AddUniqueDynamic(this, &UAcSocialWidget::HandleDisband);
	FellowshipPrompt = AddPrompt(Tree, *ActiveArea, TEXT("SocialFellowshipPrompt"), *Controls);
	FellowshipPrompt->OnPayloadConfirmed().AddUObject(this, &UAcSocialWidget::HandlePromptConfirmed);
	return FellowshipPage;
}

UWidget* UAcSocialWidget::BuildFriendsPage()
{
	using namespace AcSocialWidgetParts;
	using namespace AcSocialWidgetPages;
	UWidgetTree& Tree = *WidgetTree;
	UVerticalBox* FriendsPage = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("FriendsPage"));
	FriendHeader = AddHeader(Tree, *FriendsPage, TEXT("SocialFriendHeader"), FriendColumns(),
		{NSLOCTEXT("MattekarSocial", "FriendColumn", "Friend"),
			NSLOCTEXT("MattekarSocial", "StatusColumn", "Status")});
	FriendsRoster = AddList(Tree, *FriendsPage, TEXT("FriendsRoster"));
	FriendsState = MakeState(Tree, TEXT("SocialFriendsState"));
	FriendsRoster->AddChild(FriendsState);
	AppearOfflineCheck = MakeCheck(WidgetTree, TEXT("SocialAppearOffline"),
		NSLOCTEXT("MattekarSocial", "AppearOffline", "Appear offline"));
	AppearOfflineCheck->OnCheckStateChanged.AddUniqueDynamic(
		this, &UAcSocialWidget::HandleAppearOfflineChanged);
	FriendsPage->AddChildToVerticalBox(AppearOfflineCheck);
	UHorizontalBox* FriendControls = Tree.ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("FriendControls"));
	FriendsPage->AddChildToVerticalBox(FriendControls);
	FriendTellButton = MakeButton(WidgetTree, TEXT("SocialFriendTell"),
		NSLOCTEXT("MattekarSocial", "SendTell", "Send tell"));
	FriendRemoveButton = MakeButton(WidgetTree, TEXT("SocialFriendRemove"),
		NSLOCTEXT("MattekarSocial", "Remove", "Remove"));
	AddButton(FriendControls, FriendTellButton);
	AddButton(FriendControls, FriendRemoveButton);
	FriendTellButton->OnClicked.AddUniqueDynamic(
		this, &UAcSocialWidget::HandleFriendTell);
	FriendRemoveButton->OnClicked.AddUniqueDynamic(
		this, &UAcSocialWidget::HandleFriendRemove);
	FriendNameInput = MakeField(WidgetTree, TEXT("SocialFriendName"),
		NSLOCTEXT("MattekarSocial", "FriendName", "Friend name"));
	FriendsPage->AddChildToVerticalBox(FriendNameInput);
	FriendAddButton = MakeButton(WidgetTree, TEXT("SocialFriendAdd"), NSLOCTEXT("MattekarSocial", "Add", "Add"));
	FriendAddButton->OnClicked.AddUniqueDynamic(
		this, &UAcSocialWidget::HandleFriendAdd);
	FriendsPage->AddChildToVerticalBox(FriendAddButton);
	return FriendsPage;
}

UWidget* UAcSocialWidget::BuildSquelchPage()
{
	using namespace AcSocialWidgetParts;
	using namespace AcSocialWidgetPages;
	UWidgetTree& Tree = *WidgetTree;
	UVerticalBox* SquelchPage = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("SquelchPage"));
	SquelchHeader = AddHeader(Tree, *SquelchPage, TEXT("SocialSquelchHeader"), SquelchColumns(),
		{NSLOCTEXT("MattekarSocial", "SquelchColumn", "Squelch"),
			NSLOCTEXT("MattekarSocial", "TypeColumn", "Type")});
	SquelchRoster = AddList(Tree, *SquelchPage, TEXT("SquelchRoster"));
	SquelchState = MakeState(Tree, TEXT("SocialSquelchState"));
	SquelchRoster->AddChild(SquelchState);
	SquelchRemoveButton = MakeButton(WidgetTree, TEXT("SocialSquelchRemove"),
		NSLOCTEXT("MattekarSocial", "Remove", "Remove"));
	SquelchRemoveButton->OnClicked.AddUniqueDynamic(
		this, &UAcSocialWidget::HandleSquelchRemove);
	SquelchPage->AddChildToVerticalBox(SquelchRemoveButton);
	SquelchNameInput = MakeField(WidgetTree, TEXT("SocialSquelchName"),
		NSLOCTEXT("MattekarSocial", "CharacterName", "Character name"));
	SquelchNameInput->OnTextChanged.AddUniqueDynamic(
		this, &UAcSocialWidget::HandleSquelchNameChanged);
	SquelchPage->AddChildToVerticalBox(SquelchNameInput);
	// Squelching a whole account asks first; a character's squelch is sent at once.
	UHorizontalBox* SquelchControls = Tree.ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("SquelchControls"));
	SquelchCharacterButton = MakeButton(WidgetTree, TEXT("SocialSquelchCharacter"),
		NSLOCTEXT("MattekarSocial", "SquelchCharacter", "Squelch character"));
	SquelchAccountButton = MakeButton(WidgetTree, TEXT("SocialSquelchAccount"),
		NSLOCTEXT("MattekarSocial", "SquelchAccount", "Squelch account"));
	AddButton(SquelchControls, SquelchCharacterButton);
	AddButton(SquelchControls, SquelchAccountButton);
	SquelchCharacterButton->OnClicked.AddUniqueDynamic(
		this, &UAcSocialWidget::HandleSquelchCharacter);
	SquelchAccountButton->OnClicked.AddUniqueDynamic(
		this, &UAcSocialWidget::HandleSquelchAccount);
	SquelchPrompt = AddPrompt(Tree, *SquelchPage, TEXT("SocialSquelchPrompt"), *SquelchControls);
	SquelchPrompt->OnPayloadConfirmed().AddUObject(this, &UAcSocialWidget::HandlePromptConfirmed);
	return SquelchPage;
}
