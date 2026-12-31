#pragma once

#include "CoreMinimal.h"
#include "AcChatHistory.h"
#include "AcChatTabs.h"
#include "AcEscapeDismissable.h"
#include "AcTargetHud.h"
#include "Kit/AcUiTabGroupWindow.h"
#include "Math/IntRect.h"
#include "Misc/Optional.h"
#include "AcChat.generated.h"

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcChatDomain;
class UAcChatRetailSurface;
class UAcRetailUiDomain;
class UAcRetailWindowSurface;
class UAcSocialModel;
class UPanelWidget;
class UAcChatLineText;
class UAcUiButton;
class UAcUiCheckBox;
class UAcUiContextMenu;
class UAcUiTabStrip;
class UAcUiTextField;
class UBorder;
class UButton;
class UEditableTextBox;
class UHorizontalBox;
class UScrollBox;
class UTextBlock;
class USizeBox;
class UVerticalBox;
class UWidget;
struct FAcUiPayload;
struct FAcUiSelection;
namespace AcChatNameHit { struct FExtent; }

/**
 * Chat (ADR 0046 P3): a view of the chat domain's tabs and log. The Chat window shows the strip of
 * attached tabs (the kit tab strip ChatTabs), the selected tab's lines and the entry; a tab dragged
 * out of a strip is its own window, and a detached window shows the strip of its tabs (its main tab and
 * the tabs docked to it, P3-27c) and its shown tab's lines (while a drag runs, the dragged tab's window
 * follows the pointer: BeginDragPreview, or a main tab's own window: BeginWindowDrag; the domain runs the
 * drag). A right-click on a tab opens its menu
 * (ChatTabMenu), which leads to its filters (ChatFilterMenu), a rename (ChatRenameMenu) and Chat Settings;
 * a right-click on the log opens the log's menu (ChatLogMenu): Copy selection (while text is selected), Copy
 * line (on a line), Copy all lines and Chat Settings. A left drag on the log selects text across its lines
 * (AcChatSelection.cpp), each line drawing its part (UAcChatLineText).
 */
UCLASS(Blueprintable)
class ACBRIDGE_API UAcChatWidget : public UAcHudPanel, public IAcEscapeDismissable, public IAcUiTabGroupWindow
{
	GENERATED_BODY()

public:
	/**
	 * Called by the owning domain before the widget enters the viewport: the Chat window (Primary),
	 * or the window of the detached tab TabId (panel id Chat.<TabId>).
	 */
	void ConfigureChatWindow(UAcChatDomain* InOwner, FName InPanelId, EAcChatWindowRole InRole, const FString& InTabId);
	/**
	 * Original View's native UI preview (#5142): with an appearance that draws retail windows, the Chat window
	 * shows retail's main chat (AcChatRetail.cpp) in place of its own tree; null returns the native window.
	 */
	void SetOriginalViewAppearance(TSharedPtr<const IAcOriginalViewUiAppearance> Appearance);
	/** #5387: while set, retail's window stands on Original View's retail UI host instead of this window's frame. */
	void SetRetailUiHost(UAcRetailUiDomain* InHost) { RetailUiHost = InHost; }
	/** Retail's Send button: the entry's line goes as Enter sends it. */
	void SubmitRetailEntry();
	/** Prefill a tell in the main entry and focus it. A retail log link uses stock's @tell draft. */
	bool BeginTellRecipient(const FString& Recipient, bool bFromRetailLog = false);
	/** Empties the entry if it still holds just what BeginTellRecipient put there: the tell was called off. */
	void DropUntouchedTell();
	/**
	 * ADR 0046 tooling (ac_ui focus id=Chat): move keyboard focus into the chat entry, where the
	 * Focus Chat key moves it (text entry, cursor shown), but without the key's input mode change,
	 * which releases the mouse lock and with it any cursor clip. False when the entry is hidden,
	 * or another text field has the keyboard.
	 */
	bool FocusEntry();
	/**
	 * "/" or "@" was pressed over the world (review C9-3; the chat domain's start-key watcher): the Chat
	 * window's entry takes the keyboard, its draft kept and the caret at its end, so the character the
	 * key types lands there. #8569: a key the player bound to a start action types no character of its own
	 * there, so Character (when not 0) is added after the draft instead. False (nothing changes) when the
	 * entry is hidden or another text field has the keyboard.
	 */
	bool OpenEntryForStartKey(TCHAR Character = 0);
	/** Whether OpenEntryForStartKey would open the entry now. */
	bool CanOpenEntryForStartKey() const;
	/** Read-only ADR 0024 fixture: visible chat-entry center in desktop coordinates. */
	bool GetCursorCertTextFixture(FVector2D& OutScreenPosition,
		bool& bOutHovered, bool& bOutLeaseActive) const;
	virtual bool DismissForEscape() override;
	/** The entry shows the line sent before this one, or after; false with none. */
	bool RecallLine(bool bOlder);
	/** What the entry sends goes to the next channel that can be spoken in now. */
	void StepTalkFocus();
	/** The log, by this many of its views; down positive. */
	void ScrollLog(float Views);

	/** The window's tab (a detached one), or the Chat window's selected tab. */
	FString GetShownTabId() const;
	/** ScreenPosition (absolute) is on this window's tab strip. */
	bool IsPointOnTabStrip(const FVector2D& ScreenPosition) const;
	/** In Classic, the clear room above the log beside the tabs (no tab, no return control) is the world's (#7687). */
	bool IsWorldRoomAt(const FVector2D& ScreenPosition) const override;
	/** The frame's top-left and size in absolute (screen) space (its ChatFrame); false before its first layout. */
	bool GetFrameScreenRect(FVector2D& OutOrigin, FVector2D& OutSize) const override;
	/** Open TabId's menu at ScreenPosition (a right press on its tab does this). */
	void OpenTabMenu(const FString& TabId, const FVector2D& ScreenPosition);
	/** Open the add button's menu (New Tab, New Window) at ScreenPosition; the Chat window only. */
	void OpenAddMenu(const FVector2D& ScreenPosition);

	//~ IAcUiTabGroupWindow (a tab group's window, #2590)
	/** The Chat window (its strip holds the attached tabs), not a tab's own window. */
	bool IsPrimaryWindow() const override { return Role == EAcChatWindowRole::Primary; }
	/** The chat domain's key for this window: empty for the Chat window, else its main tab's id. */
	FString GetWindowKey() const override { return Role == EAcChatWindowRole::Primary ? FString() : TabId; }
	/** The tabs on this window's strip, in strip order. */
	const TArray<FString>& GetStripTabIds() const override { return StripTabIds; }

	//~ The log (AcChatLines.cpp; tests and tooling read it here)
	/** How many lines the log shows (0 while it shows its empty state). */
	int32 GetShownLineCount() const;
	/** The Index'th line shown, oldest first: its text and the colour it is drawn in; false past the end. */
	bool GetShownLine(int32 Index, FString& OutText, FLinearColor& OutColor) const;
	/**
	 * #10364: Line, the newest of the domain's log, is on the screen here: the window shows, its tab on view takes the
	 * line, and the log is at its end. Retail's own window (Original View) always has it, as retail's does.
	 */
	bool IsNewestLineInView(const FAcChatLogLine& Line) const;
	/** The log as shown: its lines joined by newlines, or its empty state's words. */
	FString GetShownLogText() const;
	/** TabId's tab's top-left on this window's strip (absolute); false before its first layout. */
	bool GetTabScreenOrigin(const FString& TabId, FVector2D& OutOrigin) const override;

	//~ A tab's drag (ADR 0046 P3-27c; the chat domain runs it through FAcUiTabGroupDrag; the window follows it
	//~ through UAcHudPanel's window follow)
	/** The gap on this window's strip a tab dropped at ScreenPosition lands in, or INDEX_NONE off it. */
	int32 FindTabInsertIndex(const FVector2D& ScreenPosition) const override;
	/** Show the strip's insert bar at ScreenPosition's gap and return it (INDEX_NONE off the strip: no bar). */
	int32 UpdateTabInsertMarker(const FVector2D& ScreenPosition) override;
	void ClearTabInsertMarker() override;
	/** Dim TabId's tab on this window's strip while it is dragged. */
	void BeginTabDragFeedback(const FString& TabId) override;
	/** Drop the strip's dragged-tab dim and insert bar (the domain ended the drag its own way). */
	void EndTabDragFeedback() override;

	/**
	 * A detached window's return control fades to ReturnFadedOpacity unless Pointer (absolute) is over the
	 * window, easing over ReturnFadeSeconds (review C9-1). Render opacity only: it stays hit-testable, and
	 * its tooltip and accessible label are unchanged. NativeTick feeds the cursor; tests feed a point.
	 */
	void UpdateReturnFade(const FVector2D& Pointer, float DeltaSeconds);
	static constexpr float ReturnFadedOpacity = 0.35f;
	static constexpr float ReturnFadeSeconds = 0.15f;

	/**
	 * Open the log's menu at ScreenPosition (a right-click on the log does this): "Copy line" when a shown
	 * line is under it, "Copy all lines" and "Chat Settings...".
	 */
	void OpenLogMenu(const FVector2D& ScreenPosition);
	/** ScreenPosition (absolute) is on the log (the scrolling lines). */
	bool IsPointOnLog(const FVector2D& ScreenPosition) const;
	/** The shown line under ScreenPosition (absolute), anywhere on it, or INDEX_NONE. */
	int32 FindLineAt(const FVector2D& ScreenPosition) const;
	//~ A selection in the log (AcChatSelection.cpp): a left drag across the lines selects their text, from one
	//~ character to another, across lines; the log scrolls when the drag runs past its top or bottom
	/** Some text in the log is selected. */
	bool HasLogSelection() const;
	/** The selected text, its lines joined by newlines (empty with no selection). */
	FString GetLogSelectionText() const;
	/** The selection goes (a new press on the log, a tab change, another window's selection). */
	void ClearLogSelection();
	/** Copy the selection to the clipboard (Ctrl+C, the menus' Copy selection); false with no selection. */
	bool CopyLogSelection() const;
	/** Tests: where a copy goes in place of the system clipboard (unset: the clipboard). */
	void SetClipboardForTesting(TFunction<void(const FString&)> InClipboard) { ClipboardForTesting = MoveTemp(InClipboard); }

	//~ A speaker's name (ADR 0046 P4-8; AcChatLines.cpp): a left click starts a tell, a right click opens its menu
	/** The shown line whose speaker's name is under ScreenPosition (absolute), or INDEX_NONE. */
	int32 FindSpeakerAt(const FVector2D& ScreenPosition) const;
	/** The shown line with a link (#5489) under ScreenPosition (absolute), its link in OutLink; INDEX_NONE off every link. */
	int32 FindLinkAt(const FVector2D& ScreenPosition, int32& OutLink) const;
	/**
	 * The shown line Index's place now, arranged from the log's own geometry (a line the scroll box culls
	 * keeps the geometry it was last painted at); false before a layout.
	 */
	bool GetLineGeometry(int32 Index, FGeometry& OutGeometry) const;
	/** Tooling: the log's line block WidgetName (ChatLogLine<n>; ChatLogLineLast is the newest shown), or null. */
	UWidget* FindLogLine(const FString& WidgetName) const;
	/**
	 * The centre of the speaker's name on Line, one of the log's line blocks (absolute), where a press
	 * acts on it; false when the line shows no actionable name or the name is out of view.
	 */
	bool GetSpeakerPressPoint(const UWidget& Line, FVector2D& OutPoint) const;
	/** The centre of Line's first link (#5489; absolute), where a left press clicks it; false with no link in view. */
	bool GetLinkPressPoint(const UWidget& Line, FVector2D& OutPoint) const;
	/** Where a selection drag of Line, one of the log's line blocks, presses: its text start (tooling: ac_ui drag). */
	bool GetLogSelectPressPoint(const UWidget& Line, FVector2D& OutPoint) const;
	/**
	 * A name may act: the HUD layout is locked (unlocked, a press is the panel's drag) and a tell can start
	 * (a tab on the Chat window shows chat; else the name's menu says why Tell is off).
	 */
	bool AreNamesActionable() const;
	/** Open the speaker menu (ChatNameMenu: Tell, Select, Copy line) for the shown line LineIndex at ScreenPosition. */
	void OpenNameMenu(int32 LineIndex, const FVector2D& ScreenPosition);

	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	/** A right press on the log is the window's (never the game's mouse-look); its release opens the log's menu. */
	virtual FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	void NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;
	/** A left drag on the log selects text (BeginLogSelectionPress). */
	FReply NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	/** A right press the pointer carries off the window is abandoned (its release elsewhere never comes here). */
	void NativeOnMouseLeave(const FPointerEvent& InMouseEvent) override;
	/** The hand over a speaker's name. */
	FCursorReply NativeOnCursorQuery(const FGeometry& InGeometry, const FPointerEvent& InCursorEvent) override;
	/** Up and Down while the entry has the keyboard walk the command history (review C9-5). */
	virtual FReply NativeOnPreviewKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;

protected:
	virtual bool PaintsFromCache() const override { return true; }
	virtual TSharedRef<SWidget> RebuildWidget() override;
	/** The window follows a drag with its first tab under the pointer. */
	bool GetFollowGrabOrigin(FVector2D& OutOrigin) const override;
	/**
	 * #2475 S3: the log's column width, from this paint, for its line blocks (each wraps at it from its first paint;
	 * a new line takes the last width measured: GiveLogLinesColumnWidth).
	 */
	bool NativeSettleMeasure() override;

private:
	friend class FAcRetailUiCrawl;
	friend class FAcRetailUiCrawlCustomSurfacesTest;
	friend class FAcChatEntryToggleTest;
	friend class FAcChatStartKeyActionsTest;
	friend class FAcChatHiddenComposeTest;
	friend struct FAcUiModelTestAccess;
	/** Build the window's tree (AcChatLayout.cpp). */
	void BuildChatTree();
	/** The return control's drawn glyph: a tray with an arrow down into it (AcChatLayout.cpp). */
	UWidget* BuildReturnGlyph();
	/** Build the tab, filter and rename menus as zero-size anchors on Canvas (AcChatLayout.cpp). */
	void BuildChatMenus(class UCanvasPanel& Canvas);
	/** A line reached the owning domain's chat log: refresh the view if it shows it; counts follow. */
	void HandleChatLogLine(const FAcChatLogLine& Line);
	/** Refresh the strip, the view and the menus from the domain. */
	void SyncFromDomain();
	UFUNCTION() void HandleTextCommitted(const FText& Text, ETextCommit::Type CommitMethod);
	/** Keeps the entry within the chat channel's cap (#2096): an edit or paste that would take the
	 * command past it is refused whole, and the last draft that fit comes back. */
	UFUNCTION() void HandleEntryTextChanged(const FText& Text);
	UFUNCTION() void HandleTabSelected(int32 TabIndex);
	UFUNCTION() void HandleDetachedCloseClicked();
	UFUNCTION() void HandleRenameTextChanged(const FText& Text);
	UFUNCTION() void HandleRenameTextCommitted(const FText& Text, ETextCommit::Type CommitMethod);
	void HandleTabContextRequested(int32 TabIndex, const FVector2D& ScreenPosition);
	void HandleTabDragStarted(int32 TabIndex, const FVector2D& ScreenPosition);
	void HandleTabDragMoved(int32 TabIndex, const FVector2D& ScreenPosition);
	void HandleTabDragReleased(int32 TabIndex, const FVector2D& ScreenPosition, int32 InsertIndex);
	void HandleTabDragCancelled(int32 TabIndex);
	void HandleTabMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload);
	void HandleAddClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleAddMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload);
	/** Make a tab and name it at once: its rename opens at MenuPoint. */
	void AddNamedTab();
	void HandleLogMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload);
	void HandleNameMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload);
	/** The shown line under ScreenPosition and its place now (GetLineGeometry's rule), or INDEX_NONE. */
	int32 FindLineGeometryAt(const FVector2D& ScreenPosition, FGeometry& OutGeometry) const;
	/** The log's lines as shown, joined by newlines (a skin's joined log; empty with no line). */
	FString GetCopyableLogText() const;
	/** Text to the system clipboard (or the test's, SetClipboardForTesting). */
	void CopyToClipboard(const FString& Text) const;
	/** A place in the log's text: a shown line (by its serial, so it survives the log moving) and a character. */
	struct FLogTextPoint
	{
		uint64 Serial = 0;
		int32 Offset = 0;
	};
	/** The log text point nearest ScreenPosition: above a line, its start; past the last, its end; false with no line. */
	bool FindLogTextPointAt(const FVector2D& ScreenPosition, FLogTextPoint& OutPoint) const;
	/** The shown line whose serial is Serial, or INDEX_NONE. */
	int32 FindShownLineBySerial(uint64 Serial) const;
	/** A left press at ScreenPosition on the log may start a selection (its drag) once it moves past the drag distance. */
	void BeginLogSelectionPress(const FVector2D& ScreenPosition);
	/** The selection's moving end to ScreenPosition (the drag); the first move past the drag distance starts it. */
	void UpdateLogSelectionDrag(const FVector2D& ScreenPosition);
	/** The press or drag ends (a release, or the mouse capture lost); true when it was a drag. */
	bool EndLogSelectionDrag();
	/** While a drag runs past the log's top or bottom, scroll toward it (NativeTick). */
	void TickLogSelectionScroll(float DeltaSeconds);
	/** Each shown line block shows its part of the selection (after any refresh: lines gone end it). */
	void ApplyLogSelection();
	void ClearRemasteredLogSelection();
	/** The selection's ends in shown order (line index, offset); false with none, or with an end's line gone. */
	bool GetOrderedLogSelection(int32& OutFirstLine, int32& OutFirstOffset, int32& OutLastLine, int32& OutLastOffset) const;
	/** The shown line Index's speaker name extent on a line LineWidth wide, measured now in its block's font (AcChatNameHit). */
	bool MeasureSpeaker(int32 Index, float LineWidth, AcChatNameHit::FExtent& OutExtent) const;
	/** A kind's colour changed (Chat Settings): repaint the lines. */
	void HandleChatColorsChanged();
	void HandleFilterChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload);
	void HandleRenameConfirmed(UAcUiButton& Button, const FAcUiPayload& Payload);
	void OpenFilterMenu();
	void OpenRenameMenu();
	void CommitRename();
	/** Every menu of this window closes. */
	void CloseMenus();
	/** Show the shown tab's lines (AcChatLines.cpp): each in its kind's colour, or the empty state. */
	void RefreshText(bool bScrollToEnd = false);
	/** The pooled block for the Index'th shown line, created on first use (AcChatLines.cpp). */
	UAcChatLineText* EnsureLogLine(int32 Index);
	/** Paint each shown line in its token's colour for the contrast in effect (a toggle or reload repaints). */
	void PaintLogLines();
	/** The panel's inset, its top less in Classic, whose outlined tabs stand at the window's top edge. */
	void ApplyPanelInset();
	/** #8714: apply the skin's chain scroll bar to ChatScroll (or restore defaults when leaving a skin). */
	bool ApplyScrollBarTheme();
	/** Each shown line block wraps at the log's known column width (LogColumnWidth); true when one changed. */
	bool GiveLogLinesColumnWidth();
	/** While the log follows its end, keep it there as new lines wrap to their height (AcChatLines.cpp). */
	void FollowLogEnd();
	void SetLogFollowsEnd(bool bFollows);
	/** #10364: the sign over the log's bottom edge says how many lines came below the view, and goes with the last. */
	void UpdateNewLinesSign();
	void HandleNewLinesClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	/** The player scrolled the log: it follows its end again once they reach it. */
	UFUNCTION() void HandleLogScrolled(float CurrentOffset);
	void UpdateChrome();
	bool IsOtherTextEntryFocused() const;
	bool IsChatEntryFocused() const;
	/** Input mode, then keyboard focus, to the chat entry; the caller has checked it may. */
	void FocusEntryUnchecked();
	bool ToggleEntryForKey();
	void TickChatKeyActions();
	/**
	 * #8565: Chat hidden in Edit HUD still takes a line: the entry taking the keyboard shows the window for now
	 * (UAcHudPanel::SetElementRevealed), and once the entry has let the keyboard go it hides again
	 * (TickComposeReveal). The saved entry stays hidden throughout.
	 */
	void RevealForCompose();
	/** After the entry was handed the keyboard: a reveal ends as soon as the entry lets it go. */
	void NoteComposeFocus();
	void TickComposeReveal();
	void UpdateCursorVisibilityLease(bool bVisible);
	/** The shown tab's filters (empty without an owner or a tab). */
	TArray<FString> GetShownFilters() const;

	/** A skin's log: every line joined, in one colour. The native tree has none: it shows ChatLogLines. */
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UTextBlock> ChatLogText;
	/** The native log (P3-27c): one pooled text block per shown line, in its kind's colour, under ChatScroll. */
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> ChatLogLines = nullptr;
	/** The native log's empty state (muted). */
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ChatLogEmpty = nullptr;
	/** The line pool, at most FAcChatLog::MaxViewLines; blocks past the shown lines are collapsed. */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcChatLineText>> LogLineBlocks;
	/**
	 * Each shown line, oldest first: its kind and retail chat type (its colour: UAcChatDomain::GetLineColor)
	 * and its speaker (P4-8).
	 */
	TArray<FAcChatLogLine> ShownLines;
	/**
	 * The log shows its newest line and keeps doing so as lines arrive, until the player scrolls up. A new
	 * line's block wraps to its height a frame late, so "at the end" cannot be read from the offsets alone.
	 */
	bool bLogFollowsEnd = true;
	/**
	 * The shown lines that came while the player had scrolled up (NewLinesSign counts them), the first serial that
	 * is one of them, and since when: for the log.
	 */
	int32 LinesBelowView = 0;
	uint64 ScrolledUpSerial = 0;
	double ScrolledUpSeconds = 0.0;
	/** The log's column width the last settle pass laid it out at, in layout units (0: not measured yet). */
	float LogColumnWidth = 0.0f;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UEditableTextBox> ChatEntry;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> ChatEntryRow = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> TalkFocusWidth = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> TalkFocusButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiContextMenu> TalkFocusMenu = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiButton>> TalkFocusRows;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UScrollBox> ChatScroll;
	/** #10364: "3 New Lines" over the log's bottom edge while it is scrolled up; a click goes to the newest line. */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> NewLinesSign = nullptr;
	/** The tabs (ADR 0046 P3; replaces the ChatTab and CombatTab buttons). */
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UAcUiTabStrip> ChatTabs;
	/** The window's panel, around the tabs, the log and the entry (its inset follows the theme). */
	UPROPERTY(Transient) TObjectPtr<UBorder> ChatPanel = nullptr;
	/** The log and the entry under the tabs; in Classic it carries the window's ground instead of the panel. */
	UPROPERTY(Transient) TObjectPtr<UBorder> ChatBody = nullptr;
	/** Classic: the tabs stand clear of any ground, so the room beside them is the world's (ApplyPanelInset). */
	bool bClassicTabRoom = false;
	/** #8714: true while ChatScroll carries the skin's scroll bar, so leaving a skin restores its defaults. */
	bool bScrollBarSkinned = false;
	/** A detached tab's window: return its tab to Chat. */
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UButton> DetachedCloseButton;
	/** The Chat window: opens AddMenu (#10035), so making a tab or a window needs no right-click to find. */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> AddButton = nullptr;
	/** The add button's menu: New Tab, New Window. */
	UPROPERTY(Transient) TObjectPtr<UAcUiContextMenu> AddMenu = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiContextMenu> TabMenu = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiContextMenu> FilterMenu = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiContextMenu> RenameMenu = nullptr;
	/** The log's right-click menu (P3-27c): "Chat Settings...". */
	UPROPERTY(Transient) TObjectPtr<UAcUiContextMenu> LogMenu = nullptr;
	/** A speaker name's right-click menu (P4-8): Tell, Select. */
	UPROPERTY(Transient) TObjectPtr<UAcUiContextMenu> NameMenu = nullptr;
	/** The filter menu's check boxes, one per EAcChatKind in its order. */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiCheckBox>> FilterBoxes;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> RenameField = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> RenameConfirm = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcChatDomain> OwnerDomain;
	UPROPERTY(Transient) TObjectPtr<UAcUiModel> BoundModel;
	EAcChatWindowRole Role = EAcChatWindowRole::Primary;
	/** A detached window's main tab (or, for a drag's window, the dragged tab). */
	FString TabId;
	/** The tabs on this window's strip, in strip order. */
	TArray<FString> StripTabIds;
	/** The tab the open menus are for, and where its menu opened. */
	FString MenuTabId;
	FVector2D MenuPoint = FVector2D::ZeroVector;
	/** The tab the view showed at its last refresh (a change scrolls to the end). */
	FString LastShownTabId;
	/** The rename field wants the keyboard once the open menu has built it. */
	bool bFocusRenameField = false;
	bool bAwaitEnterRelease = false;
	/** A right press landed on the log: its release there opens the log's menu (or, on the name it pressed, the name's). */
	bool bLogRightPressed = false;
	int32 RightPressedSpeaker = INDEX_NONE;
	FString RightPressedName;
	uint32 RightPressedIid = 0;
	/** A left press on a speaker's name (the window holds the mouse): its release on the same name starts a tell. */
	int32 NamePressedLine = INDEX_NONE;
	FString NamePressedName;
	/** A left press on a link (#5489): its release on the same link of the same line (by serial) clicks it. */
	uint64 LinkPressedSerial = 0;
	int32 LinkPressedIndex = INDEX_NONE;
	/** The speaker the name menu is open for. */
	FString MenuSpeakerName;
	uint32 MenuSpeakerIid = 0;
	/** The line the open log or name menu was opened on, as shown then (empty: none; Copy line copies it). */
	FString MenuLineText;
	/** Tests: SetClipboardForTesting. */
	TFunction<void(const FString&)> ClipboardForTesting;
	/** The selection's fixed end (where its drag started) and moving end; equal: no selection. */
	FLogTextPoint SelectionAnchor;
	FLogTextPoint SelectionFocus;
	bool bHasLogSelection = false;
	/** A left press on the log may become a selection drag (bLogSelecting once it moves past the drag distance). */
	bool bLogSelectPressed = false;
	bool bLogSelecting = false;
	FVector2D LogSelectPressPoint = FVector2D::ZeroVector;
	/** The drag's pointer, for the scroll past the log's ends. */
	FVector2D LogSelectPointer = FVector2D::ZeroVector;
	bool bCursorVisibilityLeaseActive = false;
	/** #8565: when RevealForCompose showed the hidden window, and whether the entry has held the keyboard since. */
	double ComposeRevealSeconds = 0.0;
	bool bComposeRevealHeldKeyboard = false;
	/** The return control's render opacity now (UpdateReturnFade). */
	float ReturnOpacity = ReturnFadedOpacity;
	/** The entry's last draft whose command fit the chat channel (#2096); an over-long edit restores it. */
	FText LastFittingEntry;
	/** What BeginTellRecipient put in the entry last. */
	FString TellPrefill;

	// Original View's retail main chat (AcChatRetail.cpp).
	friend struct FAcChatRetailTestAccess;
	friend class UAcChatDomain;
	friend class UAcChatRetailSurface;
	void ShowRetailWindow();
	void RefreshRetailLogFont();
	void RefreshRetailHistory(bool bPreserveSelection);
	void RebuildRetailLog(IAcOriginalViewRetailWindow& Window, int32 FloatingIndex);
	void HideRetailWindow();
	void SyncRetailFloatingWindows();
	void HideRetailFloatingWindows();
	void ToggleRetailFloatingWindow(int32 Index);
	void SetRetailFloatingWindowVisible(int32 Index, bool bVisible);
	/** The player showed or hid a floating chat window: as SetRetailFloatingWindowVisible, then told to the host. */
	void ShowRetailFloatingWindowByPlayer(int32 Index, bool bVisible);
	/** Each retail chat window's resting and active opacities, as the host gives them. */
	void SyncRetailChatOpacities();
	void SyncRetailChatTitles();
	void AppendRetailFloatingLine(const FAcChatLogLine& Line);
	bool SubmitChatEntry(UEditableTextBox& Entry, const FText& Text);
	/** Stay in Chat Mode (player option 11) in Original View: Enter leaves the keyboard with the entry. */
	bool IsStayInChatModeOn() const;
	bool HandleLocalChatCommand(UEditableTextBox& Entry, const FString& Draft);
	bool HandleModChatCommand(const FString& Draft) const;
	void RestoreChatEntryFocusToGameplay();
	void BuildTalkFocusControls(UHorizontalBox& EntryRow);
	/** What the empty entry says: the key that opens it, but none with a gamepad. */
	void ApplyEntryPlaceholder();
	void ToggleTalkFocusMenu(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleTalkFocusChosen(UAcUiButton& Button, const FAcUiPayload& Payload);
	UFUNCTION() void HandleTalkSelectionChanged(const FAcUiSelection& Selection);
	void RefreshTalkFocusButton();
	void RefreshTalkFocusMenu();
	bool ChooseTalkFocus(int32 Index, UAcSocialModel* Social);
	bool IsTalkFocusEnabled(int32 Index, const UAcSocialModel* Social) const;
	static constexpr float MaximumTalkFocusWidth = 184.0f;
	FString MakeTalkCommand(const FString& Text, uint32& OutRecipientId) const;
	FString MakeChatSubmission(const FString& Draft, uint32& OutRecipientId) const;
	int32 TalkFocusChoice = INDEX_NONE;
	/** TalkFocusChoice, or All when the server the player is on does not have it. */
	int32 GetTalkFocusChoice() const;
	void ToggleRetailMaximize();
	void ToggleRetailTalkFocus();
	void CloseRetailTalkFocus();
	void DismissRetailTalkFocusOutside(const FVector2D& ScreenPosition);
	void ChooseRetailTalkFocus(int32 Index);
	/** The talk entry behind each row of the retail menu, which leaves out what the server does not support. */
	TArray<int32> RetailTalkEntries;
	void RefreshRetailTalkFocus();
	/** Adds a log line to retail's log in retail's words and colour; a Mattekar line retail never prints is left out. */
	void AppendRetailLine(const FAcChatLogLine& Line);
	TSharedPtr<const IAcOriginalViewUiAppearance> OriginalViewAppearance;
	TArray<FString> RetailFloatingTitles;
	TSharedPtr<IAcOriginalViewRetailWindow> RetailWindow;
	uint32 RetailLogFontId = 0;
	TSharedPtr<IAcOriginalViewRetailWindow> RetailTalkPopup;
	UPROPERTY(Transient) TObjectPtr<UAcRetailWindowSurface> RetailTalkPopupSurface = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcChatRetailSurface> RetailSurface = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcChatRetailSurface>> RetailFloatingSurfaces;
	TArray<uint32> RetailFloatingSeenLoads;
	TArray<TOptional<int32>> RetailFloatingScroll;
	TArray<FAcChatHistory> RetailFloatingHistories;
	uint8 RetailFloatingOpen = 0;
	/** Where the native entry lives while retail's window has it: its box and its place there. */
	UPROPERTY(Transient) TObjectPtr<UPanelWidget> EntryHome = nullptr;
	int32 EntryHomeIndex = INDEX_NONE;
	/** The frame's own content and size before retail's window took it. */
	UPROPERTY(Transient) TObjectPtr<UWidget> NativeFrameContent = nullptr;
	FVector2D NativeFrameSize = FVector2D::ZeroVector;
	/** The retail UI host the window shows on, when Original View hosts retail's UI (#5387). */
	UPROPERTY(Transient) TObjectPtr<UAcRetailUiDomain> RetailUiHost = nullptr;
	/** The host retail's window stands on now (not this window's frame), released when the window hides. */
	UPROPERTY(Transient) TObjectPtr<UAcRetailUiDomain> RetailHostedOn = nullptr;
	bool IsRetailWindowHosted() const { return RetailHostedOn != nullptr; }
	/** `ui.floating_chat.<Index + 1>`: Original View's floating window, or Remastered's numbered one (#10035). */
	bool ToggleFloatingWindow(int32 Index);
};
