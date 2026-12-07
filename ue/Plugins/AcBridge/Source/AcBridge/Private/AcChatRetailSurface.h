#pragma once

#include "Blueprint/UserWidget.h"
#include "Templates/SharedPointer.h"
#include "AcChatRetailSurface.generated.h"

class IAcOriginalViewRetailWindow;
class UAcChatWidget;
class UCanvasPanel;
class UImage;
class UWidget;
class FAcChatHistory;

/**
 * Original View's retail main chat (layout 0x2100006F) at one texel per screen pixel. The pointer drives retail's
 * own model in the core (the log's scrollbar, the wheel, button states; re/wire/ui-input.md). Typing goes to the
 * native chat entry, kept here unseen over retail's input line, whose text and caret retail's line shows; its Send
 * button sends as Enter does.
 */
UCLASS(NotBlueprintable)
class UAcChatRetailSurface final : public UUserWidget
{
	GENERATED_BODY()

public:
	void Bind(UAcChatWidget& InOwner, TSharedPtr<IAcOriginalViewRetailWindow> InWindow, int32 InFloatingIndex = INDEX_NONE);
	void MakeFloatingEntry();
	/** Hosts the native entry over retail's input line; it keeps its focus and keys but draws nothing. */
	void AdoptEntry(UWidget& Entry);
	/** Shows the window's current drawing at one texel per pixel and places the entry. */
	void Present();
	void ClearLogSelection();
	FString GetLogSelectionText() const;
	/** The window's size in Slate units as last presented. */
	FVector2D GetPresentedSize() const { return PresentedSize; }
	/**
	 * The window's resting and active opacities (ChatInterface's SetDefaultOpacity and SetActiveOpacity): the resting
	 * one is kept at or below the active one, and the fade's step follows the gap between them.
	 */
	void SetOpacities(float InRest, float InActive);

protected:
	TSharedRef<SWidget> RebuildWidget() override;
	void NativeDestruct() override;
	void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	void NativeOnMouseLeave(const FPointerEvent& InMouseEvent) override;
	void NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;
	FReply NativeOnPreviewKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;

private:
	friend class FAcRetailUiCrawl;
	friend class FAcRetailUiCrawlCustomSurfacesTest;
	friend struct FAcChatRetailSurfaceTestAccess;
	friend class UAcChatWidget;

	/** The window pixel at a screen point, inside the window or not. */
	FIntPoint ToWindowPixel(const FGeometry& Geometry, const FVector2D& ScreenPosition) const;
	void SyncPointerBlocker();
	/** Retail's input line shows the entry's text, and its caret while the entry has the keyboard (blinking). */
	void MirrorEntry(double Now);
	void UpdateOpacity(bool bActive);
	/** Ends a press in progress without a click. */
	void CancelPointer();
	FAcChatHistory* FindFloatingHistory() const;
	UFUNCTION() void HandleFloatingEntryChanged(const FText& Text);
	UFUNCTION() void HandleFloatingEntryCommitted(const FText& Text, ETextCommit::Type CommitMethod);

	UPROPERTY(Transient)
	TObjectPtr<UAcChatWidget> Owner = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UCanvasPanel> Canvas = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UImage> WindowImage = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UWidget> AdoptedEntry = nullptr;
	TSharedPtr<IAcOriginalViewRetailWindow> Window;
	FText LastFittingFloatingEntry;
	int32 FloatingIndex = INDEX_NONE;
	FVector2D PresentedSize = FVector2D::ZeroVector;
	/** ChatInterface's constructor values until the owner sets the window's own. */
	float RestOpacity = 0.5f;
	float ActiveOpacity = 1.0f;
	/** The entry text last shown, and when the caret's blink last restarted (a change shows it at once). */
	FString ShownEntryText;
	int32 ShownCaretIndex = INDEX_NONE;
	double CaretPhaseStart = 0.0;
	bool bPressed = false;
	bool bSelectingLog = false;
	bool bTalkFocusPressed = false;
	bool bBlockingPointer = false;
};
