#pragma once

#include "Components/Widget.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiKitTypes.h"
#include "Layout/SlateRect.h"

#include "AcUiContextMenu.generated.h"

class FAcUiContextMenuPressWatcher;
class SAcUiContextMenuHost;
class SBox;
class UAcUiButton;
class UBorder;
class UAcUiContextMenu;
class USizeBox;
class UVerticalBox;

/** One entry of a kit context menu (UAcUiContextMenu::SetItems). Experimental with the menu. */
USTRUCT(BlueprintType)
struct FAcUiMenuItem
{
	GENERATED_BODY()

	/** A short sentence-case verb phrase ("Drop quantity..."). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	FText Label;

	/** What a choice of this entry carries back to the window (OnItemChosen). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	FAcUiPayload Payload;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	bool bEnabled = true;

	/** Why a disabled entry is off, shown as its tooltip (empty: none). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	FText DisabledReason;

	/** Ghost for an ordinary entry; Destructive only for what cannot be undone. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	EAcUiButtonRole Role = EAcUiButtonRole::Ghost;

	/** A rule above this entry: the start of a group. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	bool bSeparatorBefore = false;
};

DECLARE_MULTICAST_DELEGATE_TwoParams(FAcUiMenuChosenEvent, UAcUiContextMenu&, const FAcUiPayload&);
DECLARE_MULTICAST_DELEGATE_OneParam(FAcUiMenuClosedEvent, UAcUiContextMenu&);

/**
 * ADR 0046 P3 kit: a context menu a window opens at the pointer (an item's right-click) or under one
 * of its controls (a settings button). It lives in its window's widget tree as a zero-size anchor, so
 * the walks that bind interface audio, check conformance and read the text, and ac_ui's names, reach
 * its entries (`InventoryItemMenu/Item0`, `InventorySettingsMenu/InventoryIconSize/Tab2`); while open,
 * its plate is shown above every window in the game viewport, at the viewport's own UI Scale.
 *
 * Its entries are pooled Ghost kit buttons named Item0, Item1, ... in order (SetItems), grouped by
 * rules; a disabled entry says why in its tooltip. Or it shows the window's own content (SetContent),
 * whose controls are then its own. It sizes to its widest row.
 *
 * It never takes the keyboard (ADR 0046 section 6). It closes when an entry is chosen (before
 * OnItemChosen fires), on a press anywhere outside it, on Escape (before any window's own step; ADR 0046
 * section 7), when another kit menu opens, and through Close; OnClosed fires once each time. One kit
 * menu is open at a time. A window closes its menus when it closes, and closes an item's menu when the
 * item goes.
 *
 * Experimental (mod-facing, may still change: its items, opening and choice are C++ only so
 * far; ADR 0046 Kit exit).
 */
UCLASS(Experimental, meta = (DisplayName = "Context Menu (Mattekar)"))
class ACBRIDGE_API UAcUiContextMenu : public UWidget, public IAcUiKitChrome
{
	GENERATED_BODY()

public:
	UAcUiContextMenu(const FObjectInitializer& ObjectInitializer);

	/** The entries, in order (the menu shows these instead of any content). An open menu shows them at once. */
	void SetItems(const TArray<FAcUiMenuItem>& InItems);

	const TArray<FAcUiMenuItem>& GetItems() const { return Items; }

	/** Show Content instead of entries: a window's own controls (a settings panel), which become the menu's. */
	void SetContent(UWidget* InContent);

	UWidget* GetContent() const { return Content; }

	/** Open with its top-left at ScreenPosition (absolute; flipped or moved to stay in the viewport). */
	void OpenAt(const FVector2D& ScreenPosition);

	/** Open at the pointer. */
	void OpenAtCursor();

	/** Open under Anchor: from its left edge, or ending at its right edge when bAlignRight. */
	void OpenBelow(const UWidget& Anchor, bool bAlignRight);

	/** Close it (OnClosed fires when it was open). */
	void Close();

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Context Menu")
	bool IsOpen() const { return bOpen; }

	/** Open and not under a Slate menu (a dropdown's list) opened since. */
	bool IsTopmost() const;

	/** The entry buttons (pooled: Item0, ...), and how many the menu shows. */
	UAcUiButton* GetItemButton(int32 Index) const;
	int32 GetItemCount() const { return Items.Num(); }

	/** The plate the menu is drawn on (what it shows sits in it). */
	UBorder* GetPlate() const { return Plate; }

	/** Where the open menu's plate is on screen (absolute); false while it is closed or not yet laid out. */
	bool GetOpenRect(FSlateRect& OutAbsoluteRect) const;

	/** ScreenPosition is on the open menu's plate. */
	bool IsPointOnMenu(const FVector2D& ScreenPosition) const;

	/** ScreenPosition is on the control the open menu opened under (OpenBelow), whose own click toggles it. */
	bool IsPointOnOpener(const FVector2D& ScreenPosition) const;

	/** An entry was chosen (the menu has closed), with the payload it carries. */
	FAcUiMenuChosenEvent& OnItemChosen() { return ItemChosen; }

	/** The menu closed: a choice, a press outside it, Escape, another menu, or Close. */
	FAcUiMenuClosedEvent& OnClosed() { return Closed; }

	/** The kit menu open now, or null (one at a time). */
	static UAcUiContextMenu* GetOpenMenu();

	/** Close the kit menu open now; false when none was. */
	static bool CloseOpenMenu();

	//~ IAcUiKitChrome: the entry buttons, or every widget of the content.
	virtual void ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const override;

	//~ UWidget
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
	virtual void BeginDestroy() override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	friend struct FAcUiContextMenuTestAccess;
	friend class FAcUiContextMenuPressWatcher;

	/** A press anywhere (before anything takes it): outside the menu and its opener, it closes the menu. */
	void HandlePress(const FVector2D& ScreenPosition);
	/** Its press watcher is registered with Slate (while open). */
	bool IsWatchingPresses() const;

	/** The plate and its entry list, made once. */
	void EnsurePlate();
	/** Put the entries (or the content) on the plate. */
	void RebuildPlate();
	/** Paint the plate and the rules from the theme and contrast setting. */
	void ApplyTheme();
	/** Show the plate beside Anchor (absolute), above every window. */
	void Present(const FSlateRect& Anchor, bool bAlignRight);
	void HandleItemClicked(UAcUiButton& Button, const FAcUiPayload& Payload);

	UPROPERTY(Transient)
	TObjectPtr<UBorder> Plate = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<USizeBox> EntryWidth = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UVerticalBox> EntryList = nullptr;

	/** The pooled entry buttons and the rules between groups (never shrunk, so a name is made once). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcUiButton>> ItemButtons;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UBorder>> Separators;

	UPROPERTY(Transient)
	TObjectPtr<UWidget> Content = nullptr;

	/** The control it opened under (OpenBelow), whose press does not close it. */
	TWeakObjectPtr<UWidget> Opener;
	TArray<FAcUiMenuItem> Items;
	FAcUiMenuChosenEvent ItemChosen;
	FAcUiMenuClosedEvent Closed;
	TSharedPtr<SBox> MyAnchor;
	TSharedPtr<SAcUiContextMenuHost> Host;
	TSharedPtr<FAcUiContextMenuPressWatcher> PressWatcher;
	/** The game viewport the host was added to (closing removes it there). */
	TWeakObjectPtr<class UGameViewportClient> HostViewport;
	FDelegateHandle PresentationRefreshHandle;
	bool bOpen = false;
};
