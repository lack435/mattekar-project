#pragma once

#include "AcHudPanel.h"
#include "AcServerDialogWidget.generated.h"

class IAcOriginalViewUiAppearance;
class UAcRetailDialogSurface;
class UAcRetailUiDomain;
class UAcServerDialogDomain;
class UAcUiButton;
class UBorder;
class UHorizontalBox;
class UScrollBox;
class USizeBox;
class UTextBlock;

/**
 * #2902: one of the server's dialogs on the HUD -- an OK popup (the welcome line, the Training Academy's hints)
 * or a yes/no question (a barber's offer) -- which retail opens in its own window and Mattekar's player never
 * sees. A dark plate centred a little above the middle of the screen, as retail's dialogs sit: the server's text
 * over kit buttons, OK (Primary) alone for a popup, or Yes (Primary) and No (`ServerDialogAccept`,
 * `ServerDialogDecline`). Both answer through the server-dialog domain (UAcServerDialogDomain::Answer), which shows
 * the newest dialog (a new popup replaces the one up).
 *
 * The domain owns it and shows it only in world, while a dialog waits. It takes no HUD layout and is never placed,
 * takes no keyboard (Enter still opens chat; Escape answers through the domain's Escape step) and only its plate
 * takes the pointer.
 */
UCLASS()
class ACBRIDGE_API UAcServerDialogWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	/** The plate's centre, as a share of the viewport's height from the top (retail's dialogs sit a little high). */
	static constexpr float VerticalAnchor = 0.4f;

	UAcServerDialogWidget(const FObjectInitializer& ObjectInitializer);

	/** Send the buttons' answers to Domain (null detaches). */
	void SetServerDialogDomain(UAcServerDialogDomain* InDomain) { Domain = InDomain; }

	/** Show Text with OK (bQuestion false) or Yes and No, or collapse with bShow false. */
	void ShowDialog(bool bShow, const FString& Text, bool bQuestion);

	/**
	 * Original View's retail UI (#5387): while Host is given, the dialog shows as retail's own (re/wire/ui-dialogs.md)
	 * on it, a MessageDialog for a popup or a ConfirmationDialog for a question; null takes it back.
	 */
	void SyncRetailDialog(UAcRetailUiDomain* Host, const IAcOriginalViewUiAppearance* Appearance);

	bool IsShowingDialog() const { return bShowing; }
	bool IsShowingQuestion() const { return bShowing && bQuestion; }
	UAcUiButton* GetAcceptButton() const { return AcceptButton; }
	UAcUiButton* GetDeclineButton() const { return DeclineButton; }
	UTextBlock* GetDialogText() const { return DialogText; }
	UBorder* GetPlate() const { return Plate; }
	UScrollBox* GetDialogScroll() const { return DialogScroll; }
	/** Bound the plate height and anchor position to ViewportSize (layout units) so tall notices scroll instead of clipping. */
	void UpdateViewportBounds(const FVector2D& ViewportSize);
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
	/** The plate is a HUD pointer blocker while it shows, so a click on a button never reaches the world. */
	void SyncPointerBlocker();
	/** Put the text and the buttons' words on a built tree (an unchanged dialog is not set again). */
	void ApplyDialog();
	/** Update plate padding and button spacing from the active theme's `size` tokens. */
	void ApplyThemeSpacing();
	UFUNCTION()
	void HandleAccept();
	UFUNCTION()
	void HandleDecline();

	UPROPERTY(Transient)
	TObjectPtr<UAcServerDialogDomain> Domain = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> Plate = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> WidthBox = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> TextBox = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UScrollBox> DialogScroll = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> DialogText = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UHorizontalBox> ButtonsRow = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> AcceptButton = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> DeclineButton = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailDialogSurface> RetailDialog = nullptr;

	/** The dialog to show, and the one the tree shows now. */
	FString Text;
	bool bQuestion = false;
	FString ShownText;
	bool bShownQuestion = false;
	bool bApplied = false;
	bool bShowing = false;
	/** Counts the dialogs shown. */
	int32 ShownSerial = 0;
	bool bBlockerRegistered = false;
};
