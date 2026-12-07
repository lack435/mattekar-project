#pragma once

#include "AcChatTabs.h"
#include "AcHudPanel.h"
#include "Types/SlateEnums.h"

#include "AcChatSettingsWidget.generated.h"

class UAcChatDomain;
class UAcUiButton;
class UAcUiCheckBox;
class UAcUiColorWheel;
class UAcUiConfirmation;
class UAcUiListRow;
class UAcUiTextField;
class UAcUiWindowFrame;
class UBorder;
class UTextBlock;
struct FAcUiPayload;

/**
 * Chat Settings (ADR 0046 P3-27c, panel id ChatSettings): pick the colour each kind of chat line is
 * drawn in, for every chat window at once (not per tab). A right-click on a chat window's log, or
 * "Chat Settings..." in a tab's menu, opens it. The left lists every kind under Chat, Game, Channels and
 * Combat, each row with its colour's swatch and "Custom" once the player chose one; the right shows the
 * selected kind's colour on a kit colour wheel and as "#rrggbb" in a text field, a line in that colour on
 * the chat log's ground, and a warning when a chosen colour reads poorly there in either contrast.
 * A colour applies at once and is saved when the press that chose it ends (or on Enter in the field);
 * the footer's Reset puts the selected kind back to its default, and Reset all asks first. Under both
 * columns, two combat options (#2114, both off by default) keep hits on the character for 0 damage and
 * attacks it evades out of every chat window. The chat domain owns the window, the colours and the
 * options (UAcChatDomain::SetKindColor, SetCombatOptions).
 */
UCLASS()
class ACBRIDGE_API UAcChatSettingsWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	/** Sets the panel id, which UAcUiWindowManager::Present reads before construction. */
	UAcChatSettingsWidget(const FObjectInitializer& ObjectInitializer);

	void SetChatDomain(UAcChatDomain* InDomain);
	void SetSettingsOpen(bool bOpen);
	bool IsSettingsOpen() const { return bSettingsOpen; }
	/** Show Kind's colour on the right (its row selected). */
	void SelectKind(EAcChatKind Kind);
	EAcChatKind GetSelectedKind() const { return SelectedKind; }
	/** The chosen colour reads poorly on the chat log's ground (the warning shows). */
	bool IsLegibilityWarningShown() const;

	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	/** The kind list: a heading per section and a row per kind (ChatSettingsRow0 ...). */
	UWidget* BuildKindList();
	/** The editor: the kind's name, the wheel, the field, the preview and the warning. */
	UWidget* BuildEditor();
	/** The combat options under both columns (#2114): hide hits on you for 0 damage, hide attacks you evade. */
	UWidget* BuildCombatOptions();
	/** The footer: Reset and Reset all, inside the confirmation that asks for Reset all. */
	UWidget* BuildFooter();
	/** Show the domain's colours: every row's swatch and note, the editor, the footer's buttons. */
	void Refresh();
	void HandleRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandleWheelChanged(UAcUiColorWheel& Wheel, const FColor& Color, bool bCommitted);
	UFUNCTION() void HandleFieldCommitted(const FText& Text, ETextCommit::Type CommitMethod);
	void HandleCombatOptionChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload);
	void HandleResetClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleResetAllClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleResetAllConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);
	/** The selected kind's colour as its lines are drawn now (the player's, else the theme's). */
	FColor GetShownColor() const;

	UPROPERTY(Transient) TObjectPtr<UAcChatDomain> Domain = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiWindowFrame> WindowChrome = nullptr;
	/** One row per kind, in the list's order; RowKinds says which. */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> KindRows;
	TArray<EAcChatKind> RowKinds;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> KindName = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiColorWheel> Wheel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> ColorField = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> PreviewGround = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PreviewText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> Warning = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> HideZeroDamageCheck = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> HideEvadesCheck = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> ResetPrompt = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ResetButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ResetAllButton = nullptr;
	EAcChatKind SelectedKind = EAcChatKind::Speech;
	bool bSettingsOpen = false;
	FDelegateHandle PresentationRefreshHandle;
};
