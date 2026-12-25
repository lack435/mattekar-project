#pragma once

#include "AcHudPanel.h"
#include "AcSocialRequestWidget.generated.h"

class IAcOriginalViewUiAppearance;
class UAcRetailDialogSurface;
class UAcRetailUiDomain;
class UAcSocialDomain;
class UAcUiButton;
class UBorder;
class UHorizontalBox;
class UTextBlock;

/** What a social request plate asks. */
enum class EAcSocialRequestKind : uint8
{
	/** #2414: a fellowship invitation (panel `FellowshipInvite`). */
	Fellowship,
	/** #3336: another player asking to swear allegiance to you (panel `AllegianceRequest`). */
	Allegiance,
};

/** Word a request from a bare player name, or keep a server-authored question. */
FText AcFormatSocialInviteText(EAcSocialRequestKind Kind, const FString& Requester, bool bMayBeServerQuestion);

/**
 * A social request on the HUD, for the player who is adventuring with the Social window closed: a fellowship
 * invitation (#2414) or an allegiance swear request (#3336). A small plate top centre, under the game's
 * centre-screen lines (Notifications) and above every window, its line over kit buttons Accept (Primary) and
 * Decline (`FellowshipInviteAccept` / `FellowshipInviteDecline`, `AllegianceRequestAccept` /
 * `AllegianceRequestDecline`). Both answer through the Social domain (UAcSocialDomain::AnswerFellowshipInvite,
 * AnswerAllegianceInvite), the same path as the Social window's plates, so the two surfaces read one model and
 * close together.
 *
 * The Social domain owns one per kind and shows it only while that request is pending and the Social window is
 * closed (Social shows its own); one shows at a time, the fellowship invitation first. It takes no HUD layout
 * and is never placed, takes no keyboard (Enter still opens chat, Escape still reaches the game's steps) and
 * only its plate takes the pointer.
 */
UCLASS()
class ACBRIDGE_API UAcSocialRequestWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	/** The plate's top: under the Notifications zone (its top margin and 120 rows) and a gap. */
	static constexpr float TopOffset = 152.0f;

	UAcSocialRequestWidget(const FObjectInitializer& ObjectInitializer);

	/** What the plate asks: its panel id, widget names, words and answer. Set before it is presented. */
	void SetKind(EAcSocialRequestKind InKind);
	EAcSocialRequestKind GetKind() const { return Kind; }

	/** Send Accept and Decline to Domain (null detaches). */
	void SetSocialDomain(UAcSocialDomain* InDomain) { Domain = InDomain; }

	/** Show the request from the named player, or collapse with bShow false. Words change only when the name does. */
	void ShowInvite(bool bShow, const FString& PlayerName);

	/**
	 * Original View's retail UI (#5387): while Host is given, the request shows as retail's own ConfirmationDialog
	 * (re/wire/ui-dialogs.md) on it, in the server's words (ServerPrompt) or, without them, the plate's; null takes it
	 * back.
	 */
	void SyncRetailDialog(UAcRetailUiDomain* Host, const IAcOriginalViewUiAppearance* Appearance,
		const FString& ServerPrompt);

	bool IsShowingInvite() const { return bShowing; }
	UAcUiButton* GetAcceptButton() const { return AcceptButton; }
	UAcUiButton* GetDeclineButton() const { return DeclineButton; }
	UTextBlock* GetInviteText() const { return InviteText; }
	/** The plate holds the pointer from the world (a HUD pointer blocker) now. */
	bool IsPointerBlockerRegisteredForTesting() const;

	bool TakesHudLayout() const override { return false; }
	bool DescribeGamepadQuestion(FAcGamepadQuestion& Out) const override;

protected:
	TSharedRef<SWidget> RebuildWidget() override;
	void NativeConstruct() override;
	void NativeDestruct() override;
	void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	/**
	 * The plate is a HUD pointer blocker while it shows (it takes no HUD layout, so the base registers none): a
	 * click on Accept or Decline stays with the prompt and never reaches the world.
	 */
	void SyncPointerBlocker();
	/** Put the player's name in the line once the tree is built (an unchanged name is not set again). */
	void ApplyInviteText();
	/** #8689: apply ACUI question-dialog padding and button spacing (or Mattekar defaults when leaving ACUI). */
	void ApplyThemeSpacing();
	/** The plate's words for the requester. */
	FText MakeInviteText() const;
	/** This kind's widget-name prefix: its panel id. */
	FString NamePrefix() const;
	void Answer(bool bAccept) const;
	UFUNCTION()
	void HandleAccept();
	UFUNCTION()
	void HandleDecline();

	UPROPERTY(Transient)
	TObjectPtr<UAcSocialDomain> Domain = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> Plate = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> InviteText = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UHorizontalBox> ButtonsRow = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> AcceptButton = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> DeclineButton = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailDialogSurface> RetailDialog = nullptr;

	FDelegateHandle PresentationRefreshHandle;
	EAcSocialRequestKind Kind = EAcSocialRequestKind::Fellowship;
	/** The name to show, and the one the line shows now. */
	FString Requester;
	FString ShownRequester;
	bool bShowing = false;
	/** Counts the requests shown. */
	int32 ShownSerial = 0;
	bool bBlockerRegistered = false;
};
