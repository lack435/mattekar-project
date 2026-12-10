#pragma once

#include "AcEscapeDismissable.h"
#include "AcRetailTooltipDisplay.h"
#include "Blueprint/UserWidget.h"
#include "Styling/SlateBrush.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "AcRetailWindowSurface.generated.h"

class IAcOriginalViewRetailWindow;
class UCanvasPanel;
class UDragDropOperation;
class UImage;
class UTextureRenderTarget2D;

/**
 * #5387: a retail window a domain draws on Original View's retail UI host (the toolbar, the environment panel), at one
 * texel per screen pixel. The pointer drives retail's own model in the core (hover and press states, scrollbars, the
 * wheel; re/wire/ui-input.md); a click on a button and a press or double-click on an item slot go to the owner, which
 * acts as the retail window does. The window takes the world's press while it shows, and shows retail's tooltips for
 * what the pointer rests on (re/wire/ui-tooltips.md). One of its boxes can take the keyboard (BeginKeyboardEdit).
 */
UCLASS(NotBlueprintable)
class UAcRetailWindowSurface final : public UUserWidget, public IAcEscapeDismissable
{
	GENERATED_BODY()

public:
	void Bind(TSharedPtr<IAcOriginalViewRetailWindow> InWindow);
	/** Shows the window's current drawing at one texel per pixel. */
	void Present();
	/** A premultiplied live figure over the window art, below the viewport's foreground text. */
	void SetViewportFigure(UTextureRenderTarget2D* Figure, const FIntRect& Rect);
#if WITH_DEV_AUTOMATION_TESTS
	const UTextureRenderTarget2D* GetViewportFigureForAudit() const { return ViewportFigure.Get(); }
#endif
	/**
	 * One of the window's boxes takes the keyboard until EndKeyboardEdit or the surface loses focus: the surface takes
	 * keyboard focus and keeps it from gameplay's focus return (AcUiFocusPolicy), the keys and characters it handles go
	 * no further (OnEditKey, OnEditCharacter), and the shell's Escape reaches OnEditKey before it closes anything.
	 */
	void BeginKeyboardEdit();
	/** The box lets the keyboard go: focus goes back to the game when the surface still has it. */
	void EndKeyboardEdit();
	/** Slate's keyboard focus is a retail window surface one of whose boxes has the keyboard. */
	static bool IsFocusedKeyboardEdit();
	void SetBindingCaptureQuery(TFunction<bool()> Query) { BindingCaptureQuery = MoveTemp(Query); }
	bool IsCapturingBinding() const { return BindingCaptureQuery && BindingCaptureQuery(); }
	/** The shell's Escape while a box has the keyboard: OnEditKey hears it as an Escape key. */
	bool DismissForEscape() override;
	/**
	 * A left press anywhere on the window, before it acts: whether one of its boxes took it (its owner then calls
	 * BeginKeyboardEdit). A press it declines acts as usual.
	 */
	TFunction<bool(const FIntPoint& Pixel)> OnEditPressed;
	/** The button a click hit (its element id). */
	TFunction<void(uint32 ElementId)> OnButtonClicked;
	/** A button a left press took (the combat bar's attack buttons act on the press), and its release, wherever. */
	TFunction<void(uint32 ElementId)> OnButtonPressed;
	TFunction<void(uint32 ElementId)> OnButtonReleased;
	/** The item slot a left press hit: its list's element id and its place in the list. */
	TFunction<void(uint32 ListId, int32 Index)> OnSlotPressed;
	/** A row field can take keyboard focus instead of selecting the whole slot. */
	TFunction<bool(uint32 ListId, int32 Index, const FIntPoint& Pixel)> OnSlotEditPressed;
	TFunction<bool(TCHAR Character)> OnEditCharacter;
	TFunction<bool(const FKeyEvent& Event)> OnEditKey;
	TFunction<bool(const FKeyEvent& Event)> OnEditKeyUp;
	TFunction<void()> OnEditFocusLost;
	/** An item slot pressed and released over itself without a drag (the toolbar's shortcuts use on the click). */
	TFunction<void(uint32 ListId, int32 Index)> OnSlotClicked;
	/**
	 * The item slot the pointer is over, when it changes: its list's element id and its place, or (0, INDEX_NONE) once
	 * it is over none (it left, or the window was replaced).
	 */
	TFunction<void(uint32 ListId, int32 Index)> OnSlotHovered;
	/** The item slot a left double-click hit. */
	TFunction<void(uint32 ListId, int32 Index)> OnSlotDoubleClicked;
	/** A left drag from an item slot (the pointer moving after a press on it): its operation, or null for none. */
	TFunction<UDragDropOperation*(uint32 ListId, int32 Index)> OnSlotDrag;
	/**
	 * A left press on neither a button nor an item slot (a tab, a menu), at its window pixel: whether the owner took it.
	 * One nothing takes, where no element of the window takes the pointer, goes on to the window beneath (PassPress).
	 */
	TFunction<bool(const FIntPoint& Pixel)> OnPressed;
	TFunction<bool(const FIntPoint& Pixel)> OnDoubleClicked;
	/** A right press, at its window pixel: whether the owner took it (else it may pass beneath, as OnPressed's). */
	TFunction<bool(const FIntPoint& Pixel)> OnRightPressed;
	/**
	 * Before the window takes a press: whether the owner holds it (a slider it drives itself); a
	 * held press sends the pointer's moves to OnHeldMove until its release.
	 */
	TFunction<bool(const FIntPoint& Pixel)> OnHold;
	TFunction<void(const FIntPoint& Pixel)> OnHeldMove;
	/** A held press ended. A lost capture or replaced window cancels the edit. */
	TFunction<void(bool bCancelled)> OnHeldEnded;
	/** A drag over the window at a window pixel: whether a drop there would be taken. */
	TFunction<bool(UDragDropOperation& Operation, const FIntPoint& Pixel)> OnDragOver;
	/** A drop on the window at a window pixel: whether it was taken. */
	TFunction<bool(UDragDropOperation& Operation, const FIntPoint& Pixel)> OnDrop;
	/** A drag leaving the window: its marks go back to normal. */
	TFunction<void()> OnDragLeave;
	/**
	 * A drag this window started that nothing took: bReleased when the left button was let go (over nothing), false
	 * for a true cancellation (Escape, the world ending).
	 */
	TFunction<void(UDragDropOperation& Operation, bool bReleased)> OnDragCancelled;
	/**
	 * Shows Popup (a menu's pop-up, its own retail window on its own surface) over this window with its corner at Origin
	 * (window pixels), where it may reach past this window's box; null takes it away.
	 */
	void SetPopup(UAcRetailWindowSurface* Popup, const FIntPoint& Origin);

protected:
	TSharedRef<SWidget> RebuildWidget() override;
	void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override;
	void NativeDestruct() override;
	FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnKeyChar(const FGeometry& Geometry, const FCharacterEvent& Event) override;
	FReply NativeOnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
	FReply NativeOnKeyUp(const FGeometry& Geometry, const FKeyEvent& Event) override;
	void NativeOnFocusLost(const FFocusEvent& Event) override;
	FReply NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	void NativeOnDragDetected(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent,
		UDragDropOperation*& OutOperation) override;
	FReply NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	void NativeOnMouseLeave(const FPointerEvent& InMouseEvent) override;
	void NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;
	bool NativeOnDragOver(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
		UDragDropOperation* InOperation) override;
	bool NativeOnDrop(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
		UDragDropOperation* InOperation) override;
	void NativeOnDragLeave(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;
	void NativeOnDragCancelled(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;

private:
	friend class FAcRetailUiCrawl;
	FIntPoint ToWindowPixel(const FGeometry& Geometry, const FVector2D& ScreenPosition) const;
	FReply TryPressEdit(const FIntPoint& Pixel);
	FReply PressWindowButton(const FIntPoint& Pixel);
	/** A press nothing of the window takes, offered to the windows beneath it on the retail UI host. */
	FReply PassPress(const FPointerEvent& Event);
	/** Ends the press on PressedButton: OnButtonReleased hears it. */
	void ReleaseButton();
	void EndHold(bool bCancelled);
	/** The surface holds the world's press while it shows (UAcHudPanel's retail blockers). */
	void SyncBlocking();
	/** The tooltip of the element under the pointer, while no press holds it. */
	void UpdateTooltip(double Now);
	/** The slot the pointer is over now (OnSlotHovered hears a change). */
	void NoteHoveredSlot(uint32 ListId, int32 Index);
	/** A box's edit is over: the surface stops keeping the keyboard and the shell's Escape. */
	void StopKeepingKeyboard();

	UPROPERTY(Transient)
	TObjectPtr<UCanvasPanel> Canvas = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UImage> WindowImage = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> ViewportFigure = nullptr;
	FIntRect ViewportFigureRect{};
	FSlateBrush ViewportFigureBrush;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> PopupSurface = nullptr;
	FIntPoint PopupOrigin{0, 0};
	TSharedPtr<IAcOriginalViewRetailWindow> Window;
	/** The button the press took, or 0. */
	uint32 PressedButton = 0;
	/** The item slot a press took, which a release over it clicks. */
	uint32 PressedSlotList = 0;
	int32 PressedSlotIndex = INDEX_NONE;
	/** The item slot a press took, which a drag may start from. */
	uint32 DragList = 0;
	int32 DragIndex = INDEX_NONE;
	bool bPressing = false;
	bool bHolding = false;
	bool bBlocking = false;
	/** A box has the keyboard (BeginKeyboardEdit), and whether the surface took focus before it did. */
	bool bKeyboardEdit = false;
	bool bFocusableBeforeEdit = false;
	TFunction<bool()> BindingCaptureQuery;
	FAcRetailTooltipDisplay Tooltip;
	/** The item slot the pointer is over, as OnSlotHovered last heard it. */
	uint32 HoveredSlotList = 0;
	int32 HoveredSlotIndex = INDEX_NONE;
};
