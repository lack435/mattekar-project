#pragma once

#include "CoreMinimal.h"
#include "AcEscapeDismissable.h"
#include "AcGamepadWindow.h"
#include "AcHudPanel.h"
#include "AcUiModel.h"
#include "Kit/AcUiKitTypes.h"
#include "AcSocialWidget.generated.h"

class UAcSocialDomain;
class UAcSocialModel;
class UAcSettingsModel;
class UAcUiButton;
class UAcUiCheckBox;
class UAcUiConfirmation;
class UAcUiListRow;
class UAcUiStateBlock;
class UAcUiTextField;
class UAcUiVitalMeter;
class UAcUiWindowFrame;
class UBorder;
class UHorizontalBox;
class UScrollBox;
class UTextBlock;
class UVerticalBox;
class UWidgetSwitcher;
struct FAcUiPayload;
namespace AcCore { struct FSocialActionPrompt; }

/**
 * ADR 0034 shared Social window; native fallback is the first-party surface. On the ADR 0046 kit
 * (P3-10): the window frame with the Allegiance, Fellowship, Friends and Squelch tabs, kit buttons,
 * check boxes and name fields, the members as pooled list rows (a fellow's with its vital meters),
 * resizable down to its registry size. Its UX pass (P3-11): what the player starts and cannot take
 * back asks first (Swear, Break, Kick, Quit, Dismiss, Disband, Squelch account); an incoming request
 * waits inline on its tab, marked on the tab, and never takes the keyboard; each tab has its own
 * status line and counts, and a state block where a list is empty or not available.
 */
UCLASS(Blueprintable)
class ACBRIDGE_API UAcSocialWidget final : public UAcHudPanel,
	public IAcEscapeDismissable
{
	GENERATED_BODY()

public:
	/** Sets the panel id, which UAcUiWindowManager::Present reads before construction. */
	UAcSocialWidget(const FObjectInitializer& ObjectInitializer);
	void SetSocialDomain(UAcSocialDomain* InDomain);
	void SetSocialOpen(bool bOpen);
	bool IsSocialOpen() const { return bSocialOpen; }
	virtual bool DismissForEscape() override;
	virtual void DescribeForGamepad(FAcGamepadWindow& Out) override;
	virtual bool DescribeGamepadQuestion(FAcGamepadQuestion& Out) const override;
	void ActivateFellow(uint32 ObjectIid);
	void ActivateVassal(uint32 ObjectIid);
	void ActivateFriend(uint32 ObjectIid);
	void ActivateSquelch(const FString& Name);
	/** Show a tab (0 Allegiance, 1 Fellowship, 2 Friends, 3 Squelch); the frame's strip follows. */
	void SetActiveTabForVerification(int32 Index);
	int32 GetActiveTab() const { return ActiveTab; }
	void AskNativeAllegiance(const AcCore::FSocialActionPrompt& Prompt, uint32 Generation);

	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	UFUNCTION() void HandleModelChanged();
	UFUNCTION() void HandleSelectionChanged(const FAcUiSelection& Selection);
	/** A tab of the frame's strip was clicked. */
	UFUNCTION() void HandleTabSelected(int32 TabIndex);
	UFUNCTION() void HandleCreate();
	UFUNCTION() void HandleLeader();
	UFUNCTION() void HandleQuit();
	UFUNCTION() void HandleOpenness();
	UFUNCTION() void HandleRecruit();
	UFUNCTION() void HandleDismiss();
	UFUNCTION() void HandleDisband();
	UFUNCTION() void HandleInviteAccept();
	UFUNCTION() void HandleInviteDecline();
	UFUNCTION() void HandleIgnoreFellowshipChanged(bool bChecked);
	UFUNCTION() void HandleIgnoreAllegianceChanged(bool bChecked);
	UFUNCTION() void HandleSwear();
	UFUNCTION() void HandleBreak();
	UFUNCTION() void HandleKick();
	UFUNCTION() void HandleAllegianceInviteAccept();
	UFUNCTION() void HandleAllegianceInviteDecline();
	UFUNCTION() void HandleAutoAcceptChanged(bool bChecked);
	UFUNCTION() void HandleShareXpChanged(bool bChecked);
	UFUNCTION() void HandleShareLootChanged(bool bChecked);
	UFUNCTION() void HandleAppearOfflineChanged(bool bChecked);
	UFUNCTION() void HandleFriendAdd();
	UFUNCTION() void HandleFriendRemove();
	UFUNCTION() void HandleFriendTell();
	UFUNCTION() void HandleSquelchCharacter();
	UFUNCTION() void HandleSquelchAccount();
	UFUNCTION() void HandleSquelchRemove();
	UFUNCTION() void HandleSquelchNameChanged(const FText& Text);
	/** A member's row was clicked: its payload says whom it shows now. */
	void HandleFellowRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandleVassalRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandleFriendRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandleSquelchRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	/** The monarch's or patron's row was clicked: it selects them in the world. */
	void HandleAllegianceRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	/** A question the player answered yes (its payload says which action, and on whom). */
	void HandlePromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);
	void HandlePromptDismissed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);
	/** Ask Prompt the question for an action (Key) on a member (Id, Text). */
	void AskPrompt(UAcUiConfirmation* Prompt, FName Key, int64 Id, const FString& Name, const FText& Question,
		const FText& ConfirmLabel, EAcUiButtonRole Role);
	/** Put back every question still asked (an operation started, or the tab changed). */
	void DismissPrompts();
	/** Put back each question whose answer no longer stands (see IsPromptCurrent). */
	void DismissStalePrompts();
	/** Whether a question still stands: nothing is under way, and the one it names is still there. */
	bool IsPromptCurrent(const FAcUiPayload& Payload) const;

	/** The gamepad's mark came to a member's row. */
	void MarkMember(const FAcUiPayload& Payload);
	FAcGamepadWindow::FItemPress DescribeMemberPress(const FAcUiPayload& Payload);
	/** Whether the player targeted in the world is one to recruit now. */
	bool CanRecruitTarget() const;
	/** What the window does with the player targeted in the world. */
	void DescribeTargetAction(FAcGamepadWindow& Out);

	void ApplyModel();
	/** Repaint what the kit controls leave to the window (the lists' scroll bars and themed footer spacing). */
	void ApplyTheme();
	void ApplyFooterSpacing();
	void RebuildRoster();
	void RebuildAllegianceRoster();
	void RebuildFriendsRoster();
	void RebuildSquelchRoster();
	void RefreshSquelchControls();
	void SetActiveTab(int32 Index);
	/** Shows the tabs of what the server supports, and leaves one it does not (AcServerFeatures). */
	void RefreshOfferedTabs();
	/** The frame's status line for the tab shown: an action's outcome, else the tab's own line. */
	void UpdateStatus();
	/** The tabs' counts and alerts (an incoming request marks its tab). */
	void UpdateTabMarks();
	/** Each list's state block (empty, or not available) in place of its rows. */
	void UpdateStates();
	/** The invite plates: an incoming allegiance or fellowship request, with Accept and Decline. */
	void UpdateInvites();
	/**
	 * What the pages lay out from: each list's length and state, the requests, the headings and the status line.
	 * A model change that changes it settles the window on the paint that shows it (#2495); a fellow's vitals
	 * changing alone do not.
	 */
	FString DescribeLayout() const;

	/** The Allegiance page: heading, summary, status, the invite and swear prompts, roster, Swear, Break, Kick. */
	UWidget* BuildAllegiancePage();
	/** The Fellowship page: heading, status, the invite prompt, the create area, the roster and its controls. */
	UWidget* BuildFellowshipPage();
	/** The Friends page: heading, status, roster, Appear Offline, Send Tell, Remove, the name and Add. */
	UWidget* BuildFriendsPage();
	/** The Squelch page: heading, status, roster, Remove, the name, Squelch Character and Squelch Account. */
	UWidget* BuildSquelchPage();

	/** The pooled row for a slot of each list, built on first use (SocialFellowRow0, ...). */
	UAcUiListRow* AcquireFellowRow(int32 SlotIndex);
	UAcUiListRow* AcquireVassalRow(int32 SlotIndex);
	UAcUiListRow* AcquireFriendRow(int32 SlotIndex);
	UAcUiListRow* AcquireSquelchRow(int32 SlotIndex);

	UPROPERTY(Transient) TObjectPtr<UAcSocialDomain> Domain;
	UPROPERTY(Transient) TObjectPtr<UAcSocialModel> Model;
	UPROPERTY(Transient) TObjectPtr<UAcSettingsModel> SettingsModel;
	UPROPERTY(Transient) TObjectPtr<UAcUiModel> UiModel;
	/** The kit's window frame: title, close control, the four tabs; the panel adopts it. */
	UPROPERTY(Transient) TObjectPtr<UAcUiWindowFrame> WindowChrome;
	UPROPERTY(Transient) TObjectPtr<UWidgetSwitcher> TabSwitcher;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> CreateArea;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> ActiveArea;
	/** The incoming fellowship invite and allegiance request, each on the confirmation plate. */
	UPROPERTY(Transient) TObjectPtr<UBorder> InviteArea;
	UPROPERTY(Transient) TObjectPtr<UBorder> AllegianceInviteArea;
	/** The questions an action asks first, each around the controls it asks about. */
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> AllegiancePrompt;
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> FellowshipPrompt;
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> SquelchPrompt;
	/** Each list's state block, first in its list: empty, or not available. */
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> AllegianceState;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> FellowshipState;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> FriendsState;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> SquelchState;
	/** The column headers over the lists. */
	UPROPERTY(Transient) TObjectPtr<UAcUiListRow> FellowHeader;
	UPROPERTY(Transient) TObjectPtr<UAcUiListRow> VassalHeader;
	UPROPERTY(Transient) TObjectPtr<UAcUiListRow> FriendHeader;
	UPROPERTY(Transient) TObjectPtr<UAcUiListRow> SquelchHeader;
	/** The allegiance's monarch and patron, each under its own header (one row when they are one). */
	UPROPERTY(Transient) TObjectPtr<UAcUiListRow> MonarchHeader;
	UPROPERTY(Transient) TObjectPtr<UAcUiListRow> MonarchRow;
	UPROPERTY(Transient) TObjectPtr<UAcUiListRow> PatronHeader;
	UPROPERTY(Transient) TObjectPtr<UAcUiListRow> PatronRow;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> Roster;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> AllegianceRoster;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> FriendsRoster;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> SquelchRoster;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> FellowshipNameInput;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> ShareXpCheck;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> IgnoreFellowshipCheck;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> IgnoreAllegianceCheck;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> AutoAcceptCheck;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> ShareLootCheck;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> AppearOfflineCheck;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> FriendNameInput;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> SquelchNameInput;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> FellowshipHeading;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> InviteText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> AllegianceHeading;
	/** The headings' rows (AcSocialWidgetPages::AddHeading), which show and hide with them. */
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> AllegianceHeadingRow = nullptr;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> FellowshipHeadingRow = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> AllegianceSummary;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> AllegianceInviteText;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> LeaderButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> QuitButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> OpennessButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> RecruitButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> DismissButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> DisbandButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SwearButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> BreakButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> KickButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> FriendTellButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> FriendRemoveButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> FriendAddButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SquelchCharacterButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SquelchAccountButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SquelchRemoveButton;
	/** Each list's rows, by slot; a slot past what the list shows is collapsed. */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> FellowRowPool;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> VassalRowPool;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> FriendRowPool;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> SquelchRowPool;
	/** A fellow's slot (its row over its meters), and its health, stamina and mana meters, by slot. */
	UPROPERTY(Transient) TArray<TObjectPtr<UVerticalBox>> FellowSlotPool;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiVitalMeter>> FellowHealthPool;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiVitalMeter>> FellowStaminaPool;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiVitalMeter>> FellowManaPool;
	UPROPERTY(Transient) TArray<TObjectPtr<UHorizontalBox>> ActionButtonRows;
	UPROPERTY(Transient) TArray<TObjectPtr<UWidget>> PageFooterWidgets;
	uint32 SelectedFellowIid = 0u;
	uint32 SelectedVassalIid = 0u;
	uint32 SelectedFriendIid = 0u;
	FString SelectedSquelchName;
	/** DescribeLayout as the last model change left it. */
	FString AppliedLayout;
	int32 ActiveTab = 0;
	bool bSocialOpen = false;
	bool bApplyingOptions = false;
	FDelegateHandle PresentationRefreshHandle;
};
