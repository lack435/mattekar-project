#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

#include "AcOriginalViewTextRun.h"
#include "AcOriginalViewWindowPlacement.h"

struct FSlateBrush;
class UTexture2D;

namespace AcCore
{
	struct FUiCanvas;
	struct FUiPanelInspection;
}

/**
 * One slot of a retail item list (re/wire/ui-items.md): the item's public icon data, or nothing for an
 * empty slot, and the marks retail draws over it.
 */
struct FAcOriginalViewItemSlot
{
	bool bHasItem = false;
	uint32 Icon = 0;
	uint32 Underlay = 0;
	uint32 Overlay = 0;
	uint32 ItemType = 0;
	uint32 Effects = 0;
	/** The player's own object: its slot is the main pack. */
	bool bIsPlayer = false;
	/** A spell (the spell bar's): Icon is the spell's icon, composed with its power level and bitfield. */
	bool bSpell = false;
	uint32 SpellPowerLevel = 0;
	uint32 SpellBitfield = 0;
	/** The name a slot with a name element shows (the spellbook's rows). */
	FString Name;
	bool bSelected = false;
	/** The container whose contents the window shows. */
	bool bOpenContainer = false;
	/** A container's held items over its capacity, shown when set and nonzero. */
	TOptional<float> CapacityFill;
	/** Structure over maximum structure, shown when set and not one. */
	TOptional<float> StructureFill;
	/**
	 * The toolbar's shortcut slot (0 to 17) drawn as the slot's number badge, on an empty slot too; negative for none.
	 * Ghosted shows the badge's ghosted art (the shortcuts while the player is in magic mode).
	 */
	int32 ShortcutNumber = -1;
	bool bShortcutGhosted = false;
	/** The slot's tooltip (UIElement_UIItem::UpdateTooltip, re/wire/ui-tooltips.md); empty for none. */
	FString Tooltip;
	/**
	 * The cooldown overlay's stage (UIElement_UIItem::UpdateCooldownDisplay): 0 none, 1 to 9 for 10% to 90%, 10 or more
	 * for 100% (11 at a cooldown's first instant).
	 */
	int32 CooldownStage = 0;

	bool operator==(const FAcOriginalViewItemSlot& Other) const = default;
};

/**
 * The tooltip under a retail window's pointer (re/wire/ui-tooltips.md): its text, the template element and layout it
 * shows in, and the element that owns it with that element's box in window pixels; the rest before it shows when the
 * element sets its own (seconds).
 */
struct FAcRetailTooltip
{
	FString Text;
	uint32 TemplateLayoutId = 0;
	uint32 TemplateElementId = 0;
	uint32 OwnerElementId = 0;
	FIntRect OwnerBox;
	TOptional<float> HoverDelay;
};

/**
 * One radar contact as the client resolved it (re/wire/ui-radar.md): its offset in the player's frame (AC metres: +X
 * right, +Y forward, +Z up), its retail blip shape, its colour and whether it is selected.
 */
struct FAcOriginalViewRadarContact
{
	FVector3f Relative{FVector3f::ZeroVector};
	uint32 Shape = 0;
	FLinearColor Color{FLinearColor::White};
	bool bSelected = false;

	bool operator==(const FAcOriginalViewRadarContact& Other) const = default;
};

/** What retail's radar shows: its range in metres, the player's compass heading, and the contacts. */
struct FAcOriginalViewRadarView
{
	float RangeMeters = 75.0f;
	float HeadingDegrees = 0.0f;
	bool bBlankBlips = false;
	TArray<FAcOriginalViewRadarContact> Contacts;

	bool operator==(const FAcOriginalViewRadarView& Other) const = default;
};

/**
 * One of a retail window's own controls (re/wire/ui-layout-state.md, "Window controls"): a drag bar (Edge 0), which
 * moves the window, or a resize bar (Edge 1 to 8, UIElement::StartResizing's codes from top-left clockwise), its box in
 * window pixels and whether it shows.
 */
struct FAcRetailWindowBar
{
	uint32 ElementId = 0;
	FIntRect Box;
	uint32 Edge = 0;
	bool bVisible = false;
};

/**
 * A whole retail window drawn with retail's own art and arithmetic (re/wire/ui-panels.md), for a
 * native panel to show at one texel per screen pixel. Edits address the layout's element ids.
 */
enum class EAcRetailImageColor : uint8
{
	Original,
	ReplaceOpaqueBlack,
	Multiply,
};

struct FAcRetailListField
{
	uint32 ElementId = 0;
	TOptional<FString> Text;
	TOptional<uint32> TextColor;
	TOptional<uint32> SurfaceId;
	TOptional<FAcOriginalViewItemSlot> ItemIcon;
	/** Shows or hides the row's element (its hidden property), as a list row's own child is shown per row. */
	TOptional<bool> bVisible;
	TOptional<uint32> DefaultState;
	TOptional<float> MeterValue;
	TOptional<bool> bHighlighted;
	TOptional<bool> bGhosted;
	TOptional<float> SliderPosition;
	TOptional<FString> Tooltip;
	/** Keeps this image across named states. Zero restores the template's own images. */
	TOptional<uint32> OverrideSurfaceId;
	bool operator==(const FAcRetailListField&) const = default;
};

struct FAcRetailListRow
{
	uint32 TemplateKey = 0;
	TArray<FAcRetailListField> Fields;
	TOptional<uint32> State;
	bool bFitText = false;
	bool operator==(const FAcRetailListRow&) const = default;
};

class ACBRIDGE_API IAcOriginalViewRetailWindow
{
public:
	virtual ~IAcOriginalViewRetailWindow() = default;
	/** Optional read-only observation for the background retail UI crawler. */
	virtual bool InspectPanel(AcCore::FUiPanelInspection& OutInspection) const { return false; }

	virtual void SetMeterValue(uint32 ElementId, float Value) = 0;
	virtual void SetText(uint32 ElementId, const FString& Text) = 0;
	/** Wraps static text inside its element using the installed font and margins. */
	virtual void SetWrappedText(uint32 ElementId, const FString& Text) {}
	virtual void SetChildText(uint32 ParentId, uint32 ChildId, const FString& Text) {}
	/** Color ranges are independent of text replacement; an empty array restores the layout color. */
	virtual void SetChildTextColors(uint32 ParentId, uint32 ChildId,
		const TArray<FAcRetailTextColorRange>& Colors) {}
	/** Takes a dynamic label from the installed string table. */
	virtual FString ResolveTableText(uint32 TableId, uint32 StringId) const { return {}; }
	virtual void SetTableText(uint32 ElementId, uint32 TableId, uint32 StringId) {}
	virtual void SetState(uint32 ElementId, uint32 State) = 0;
	virtual void SetVisible(uint32 ElementId, bool bVisible) = 0;
	virtual void SetChildVisible(uint32 ParentId, uint32 ChildId, bool bVisible) {}
	/** SetState on one compound's child, where each instance of the compound shares the child's id. */
	virtual void SetChildState(uint32 ParentId, uint32 ChildId, uint32 State) {}
	/** Lower Z levels draw later, as in the retail region tree. */
	virtual void SetChildZLevel(uint32 ParentId, uint32 ChildId, int32 ZLevel) {}
	/** Draws text from these subtrees on an overlay above the window's live viewport. */
	virtual void SetViewportForeground(TConstArrayView<uint32> TextRoots) {}
	virtual const FSlateBrush* GetViewportForeground() const { return nullptr; }
	/** Updates an element's corner in its parent's pixels. */
	virtual void MoveElementTo(uint32 ElementId, const FIntPoint& Position) {}
	/** Resizes an element as retail's ResizeTo does (within its limits, its children re-anchored), keeping its corner. */
	virtual void ResizeElement(uint32 ElementId, const FIntPoint& Size) {}
	/**
	 * Creates a child of ParentId from element TemplateKey of layout TemplateLayoutId, as retail's CreateChildElement
	 * then MoveTo and ResizeTo do: addressed as ElementId, standing at Box in the parent's pixels, drawn, hit-tested and
	 * tooltipped as a layout element, and created again by a rebuild. Once per ElementId (move or resize it after).
	 */
	virtual void AddTemplateChild(uint32 ParentId, uint32 TemplateLayoutId, uint32 TemplateKey, uint32 ElementId,
		const FIntRect& Box) {}
	/** Replaces an element's image with a RenderSurface from the installed DATs, optionally recoloured. */
	virtual void SetImage(uint32 ElementId, uint32 SurfaceId, EAcRetailImageColor Mode, uint32 Color = 0) {}
	/**
	 * Resizes the window as its ResizeTo does, within its own size limits, and keeps that size over a rebuild; a zero
	 * size returns it to its layout's own. True when the size it asked for changed.
	 */
	virtual bool ResizeRoot(const FIntPoint& Size) { return false; }
	/**
	 * A dialog's text (re/wire/ui-dialogs.md): wrapped in the dialog's text element, the box grown to hold it and centred
	 * on the window. False when the window is not a dialog.
	 */
	virtual bool SetDialogText(const FString& Text) { return false; }
	/**
	 * Wrap the tooltip's text and fit its authored frame around it. ElementId 0 is the text element the template's root
	 * names (its property 0x4A), else the standard template's (0x10000396).
	 */
	virtual bool SetTooltipText(uint32 ElementId, const FString& Text) { return false; }
	/** Sets the tooltip owned by an element. Empty text restores its layout tooltip, if any. */
	virtual void SetElementTooltip(uint32 ElementId, const FString& Text) {}
	/** The tooltip under the pointer as MovePointer last placed it; false for none. */
	virtual bool FindPointerTooltip(FAcRetailTooltip& OutTooltip) const { return false; }
	/** A tooltip template (element RootKey of layout LayoutId) drawn from the same art as this window; null for none. */
	virtual TSharedPtr<IAcOriginalViewRetailWindow> CreateTooltipWindow(uint32 LayoutId, uint32 RootKey) const
	{
		return nullptr;
	}
	/** Fills an item list with one slot per entry, replacing what it held. */
	virtual void SetItemList(uint32 ListElementId, const TArray<FAcOriginalViewItemSlot>& Slots) {}
	/** Blit a composed inventory or spell icon into an element using retail 3Alpha. */
	virtual void SetElementItemIcon(uint32 ElementId, const FAcOriginalViewItemSlot& Slot) {}
	/** Scroll until the row is fully visible, keeping the current offset if it already fits. */
	virtual void RevealItemListRow(uint32 ListElementId, int32 Index) {}
	virtual bool FindListRowFieldRect(uint32 ListElementId, int32 Index, uint32 FieldId, FIntRect& Out) const { return false; }
	/**
	 * An item list's place count (retail's ItemList::UpdateContainerListSize): the shown container's capacity, whose
	 * empty places follow its items, or -1 for a container without one (a strip then fills its view).
	 */
	virtual void SetItemListPlaces(uint32 ListElementId, int32 Places) {}
	/**
	 * Fills a list box with one text entry per string, each from the element EntryKey of layout EntryLayoutId, Selected
	 * in the list's selected state (a menu's pop-up; re/wire/ui-panels.md, "Menus"). FindItemSlotAt finds the entries.
	 */
	virtual void SetTextList(uint32 ListElementId, uint32 EntryLayoutId, uint32 EntryKey, const TArray<FString>& Texts,
		int32 Selected) {}
	/** Fills a list box from mixed row templates in one layout. Field edits apply to their row only. */
	virtual void SetLayoutList(uint32 ListElementId, uint32 EntryLayoutId, const TArray<FAcRetailListRow>& Rows,
		int32 Selected) {}
	/** A text tab captures the press and clicks on release over the same tab. */
	virtual void RegisterTabButton(uint32 ElementId) {}
	/**
	 * Retail's pointer over the window (re/wire/ui-input.md), in window pixels: hover and press states, the
	 * scrollbars' arrows, track and thumb, and the wheel. PressPointer returns the element it captured and
	 * ReleasePointer the button or tab it clicked (0 for none); UpdatePointer, called every tick, runs held buttons'
	 * repeats and the elements' media (a paused sequence, such as the toolbar's selection flash, plays on).
	 */
	virtual void MovePointer(const FIntPoint& Pixel) {}
	virtual void LeavePointer() {}
	virtual uint32 PressPointer(double Now) { return 0; }
	/** Whether the capture is a press on an enabled button. */
	virtual bool HasEnabledButtonPress() const { return false; }
	virtual uint32 ReleasePointer() { return 0; }
	virtual void UpdatePointer(double Now) {}
	virtual bool WheelPointer(int32 Notches) { return false; }
	/**
	 * Whether an element of the window takes the pointer at a window pixel (re/wire/ui-input.md, The entered element).
	 * Where none does, retail's hit test goes on to the window beneath.
	 */
	virtual bool TakesPointerAt(const FIntPoint& Pixel) const { return true; }
	/** A toggle button's on state, as code sets it. */
	virtual void SetHighlighted(uint32 ElementId, bool bHighlighted) {}
	/** A button in a compound control, identified within that control's children. */
	virtual void SetChildGhosted(uint32 ParentId, uint32 ChildId, bool bGhosted) {}
	/** A slider's thumb (a scrollbar with no list behind it) at Position, 0 to 1 along its track. */
	virtual void SetSliderPosition(uint32 ElementId, float Position) {}
	/** A button's ghosted property: state 0x0D, and no click. */
	virtual void SetGhosted(uint32 ElementId, bool bGhosted) {}
	/** A slot's drag-over mark (0x1000003F none, 0x10000040 accept, 0x10000041 reject, 0x10000046 drop in). */
	virtual void SetItemSlotDragState(uint32 ListElementId, int32 Index, uint32 State) {}
	/** A slot's ghosted mark (the item being dragged from it). */
	virtual void SetItemSlotGhosted(uint32 ListElementId, int32 Index, bool bGhosted) {}
	/** The item list slot under a window pixel (from the window's top-left corner); false elsewhere. */
	virtual bool FindItemSlotAt(const FIntPoint& Pixel, uint32& OutListId, int32& OutIndex) const { return false; }
	/** A shown element's rectangle in window pixels; false when none has the id. */
	virtual bool FindElementRect(uint32 ElementId, FIntRect& OutRect) const { return false; }
	/** The window's own drag and resize bars. */
	virtual TArray<FAcRetailWindowBar> GetWindowBars() const { return {}; }
	virtual FAcRetailWindowLimits GetWindowLimits() const { return {}; }
	/** Retail's UI lock as the window shows it: its bars hidden and its locked frame shown, or the reverse. */
	virtual void SetWindowLocked(bool bLocked) {}
	/**
	 * A text log (retail's chat log, re/wire/ui-chat.md): appends a line of runs; false when the window has no such
	 * log. bOutPinned says whether the view followed it to the newest line (else it stays where the reader scrolled it).
	 */
	virtual bool AppendLogLine(uint32 ElementId, const TArray<FAcOriginalViewTextRun>& Runs, bool& bOutPinned)
	{
		bOutPinned = false;
		return false;
	}
	virtual void SetLogFont(uint32 ElementId, uint32 FontId) {}
	virtual void ClearLog(uint32 ElementId) {}
	virtual void RebuildLogPreservingSelection(uint32 ElementId, TFunctionRef<void()> Rebuild) { Rebuild(); }
	virtual bool SelectLogAt(uint32 ElementId, const FIntPoint& Pixel, bool bExtend) { return false; }
	virtual void ClearLogSelection(uint32 ElementId) {}
	virtual FString GetLogSelectionText(uint32 ElementId) const { return {}; }
	virtual FAcOriginalViewTextTag FindLogTagAt(uint32 ElementId, const FIntPoint& Pixel) const { return {}; }
	virtual void ScrollLogToEnd(uint32 ElementId) {}
	/** A reader's offset in pixels, or unset while the log follows new lines. */
	virtual TOptional<int32> GetUnpinnedLogScroll(uint32 ElementId) const { return {}; }
	virtual void ScrollLogToOffset(uint32 ElementId, int32 Offset) {}
	/** Replaces a fixed text document while keeping its current scroll position. */
	virtual void SetTextDocument(uint32 ElementId, const TArray<FString>& Lines) {}
	/** An editable text element's caret at a character index (unset: none, as while it has no focus or blinks off). */
	virtual void SetTextCaret(uint32 ElementId, TOptional<int32> CaretIndex) {}
	virtual TOptional<int32> FindWrappedTextCaretAt(uint32 ElementId, const FIntPoint& Pixel) const { return {}; }
	/** A wrapped text's caret moved Lines drawn lines up (negative) or down, at its place; unset past either end. */
	virtual TOptional<int32> MoveWrappedTextCaret(uint32 ElementId, int32 CaretIndex, int32 Lines) const { return {}; }
	/** A radar element's view (gmRadarUI): its blips, the player's mark and its turning compass tokens. */
	virtual void SetRadarView(uint32 ElementId, const FAcOriginalViewRadarView& View) {}
	/** The contact (its index in the view) whose blip is nearest a window pixel within six pixels; false for none. */
	virtual bool FindRadarContactAt(const FIntPoint& Pixel, int32& OutIndex) const { return false; }
	/**
	 * Another window (Over, drawn at an element's corner; null or zero for none) draws inside this one, as retail draws a
	 * panels page into its frame's page container: where Over's drawing covers a pixel, it replaces this window's
	 * there rather than adding its alpha over it (#7399). Over's latest GetBrush is the drawing used.
	 */
	virtual void SetReplacedElement(uint32 ElementId, const IAcOriginalViewRetailWindow* Over) {}
	/** Redraws after any edit and returns the window's brush, sized to the window in pixels. */
	virtual const FSlateBrush& GetBrush() = 0;
	/** The window's drawing after the last GetBrush, one texel per window pixel; null before the first. */
	virtual UTexture2D* GetTexture() const { return nullptr; }
	/**
	 * Where that drawing replaces what lies under it (opaque there: what it draws, and where it copies an image's
	 * transparent pixels), and how many times it has been drawn; null and zero when not drawn on the CPU.
	 */
	virtual const AcCore::FUiCanvas* GetCoverage() const { return nullptr; }
	virtual uint32 GetDrawCount() const { return 0; }
};
