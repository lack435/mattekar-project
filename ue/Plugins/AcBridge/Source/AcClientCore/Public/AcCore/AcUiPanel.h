#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcUiArt.h"
#include "AcCore/AcUiCanvas.h"
#include "AcCore/AcUiLayoutDat.h"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Retail's UI element tree for one window, drawn through the software canvas
// (re/wire/ui-panels.md): descriptor resolution, anchoring, states, meters and text labels.
namespace AcCore
{
	using FUiLayoutLookup = std::function<const FUiLayoutDat*(uint32_t LayoutId)>;

	// Resolves a type-zero element onto its base chain, and then every descendant the same
	// way, as retail resolves each element when it creates it. Fails on a missing or
	// circular base.
	AC_CORE_API bool ResolveUiLayoutTree(const FUiLayoutElement& Element, const FUiLayoutLookup& Lookup,
		FUiLayoutElement& OutElement);

	struct FUiPanelResources
	{
		// A RenderSurface by id; null when it does not load (retail draws its placeholder).
		std::function<const FUiSurface*(uint32_t SurfaceId)> FindImage;
		// A font by id with its atlases; null when it does not load.
		std::function<const FUiFont*(uint32_t FontId)> FindFont;
		std::function<FUiFontAtlases(const FUiFont& Font)> FindAtlases;
		// A text element's own string-table text (its StringInfo property) by row id and table
		// reference, a string table's data id or a table enum (re/wire/ui-strings.md); empty
		// when it does not resolve.
		std::function<std::u16string(uint32_t StringId, uint32_t TableReference)> FindString;
	};

	// A window with a live viewport can draw selected text over it in a separate pass.
	struct FUiPanelTextLayer
	{
		const uint32_t* ForegroundRoots = nullptr;
		size_t ForegroundRootCount = 0;
		bool bDrawForeground = false;
	};

	// One slot of an item list (re/wire/ui-items.md).
	struct FUiItemSlot
	{
		// The item's composed icon; null leaves the slot empty. The panel keeps the pointer.
		const FUiSurface* Icon = nullptr;
		bool bSelected = false;
		// The container whose contents the window shows.
		bool bOpenContainer = false;
		// A container's contained items over its capacity, shown when set and nonzero.
		std::optional<float> CapacityFill;
		// Structure over maximum structure, shown when set and not one.
		std::optional<float> StructureFill;
		// The item's shortcut slot (0 to 17), drawn as the slot's number badge; negative for none. Ghosted shows
		// the badge's ghosted art (the toolbar's shortcuts while the player is in magic mode).
		int32_t ShortcutNumber = -1;
		bool bShortcutGhosted = false;
		// The name a slot with a name element shows (the spellbook's rows).
		std::u16string Name;
		// The slot's tooltip text (UIElement_UIItem::UpdateTooltip, re/wire/ui-tooltips.md); empty for none.
		std::u16string Tooltip;
		// The item's cooldown overlay stage (UIElement_UIItem::UpdateCooldownDisplay, re/wire/ui-item-cooldowns.md): 0 for
		// none, 1 to 9 for the 10% to 90% overlay, 10 or more for the 100% one.
		int32_t CooldownStage = 0;
	};

	// Retail's standard tooltip template (re/wire/ui-tooltips.md): ToolTip_ObjectName in layout 0x21000041, and its text.
	inline constexpr uint32_t UiTooltipLayoutId = 0x21000041u;
	inline constexpr uint32_t UiTooltipRootId = 0x10000395u;
	inline constexpr uint32_t UiTooltipTextId = 0x10000396u;

	// The tooltip an element shows (UIElement::StartTooltipAtMouse): its text, the template it shows in (element
	// property 0x47 of layout property 0x48, the standard template where the element names none), the element that owns
	// it with its box as it shows in window pixels (the pointer leaving it ends the tooltip), and the rest before it
	// shows when the element sets one (property 0x50, seconds).
	struct FUiTooltip
	{
		std::u16string Text;
		uint32_t TemplateLayoutId = UiTooltipLayoutId;
		uint32_t TemplateElementId = UiTooltipRootId;
		uint32_t OwnerElementId = 0;
		FUiRect OwnerBox;
		std::optional<float> HoverDelay;
	};

	// A speaker tag returns its displayed name. A plugin tag returns the payload and its Decal ID.
	struct FUiTextTag
	{
		std::u16string Text;
		std::optional<uint32_t> PluginId;
	};

	// One run of a text log line (re/wire/ui-chat.md): its text and colour (A8R8G8B8).
	// Tags take the log's tag colour (property 0x1D).
	struct FUiTextRun
	{
		std::u16string Text;
		uint32_t Color = 0xFFFFFFFFu;
		bool bTag = false;
		std::shared_ptr<const FUiTextTag> PluginTag = nullptr;
	};

	// A static label's foreground override over a half-open UTF-16 code-unit range.
	struct FUiTextColorRange
	{
		size_t Start = 0;
		size_t Count = 0;
		uint32_t Color = 0xFFFFFFFFu;
	};

	// Retail chat's colour for a text type (ChatInterface's table, re/wire/ui-chat.md), A8R8G8B8.
	AC_CORE_API uint32_t GetChatTextColor(uint32_t TextType);

	// One contact on a radar (re/wire/ui-radar.md) as the client resolved it: its offset in the player's frame (AC
	// metres: +X right, +Y forward, +Z up), its blip shape, its colour (channels 0 to 1) and whether it is selected.
	struct FUiRadarContact
	{
		float X = 0.0f;
		float Y = 0.0f;
		float Z = 0.0f;
		uint32_t Shape = 0;
		float Red = 1.0f;
		float Green = 1.0f;
		float Blue = 1.0f;
		bool bSelected = false;
	};

	// What a radar shows: its range in metres, the player's heading (compass degrees), blanked blips (an admin's
	// black fog), and the contacts.
	struct FUiRadarView
	{
		float RangeMeters = 75.0f;
		float HeadingDegrees = 0.0f;
		bool bBlank = false;
		std::vector<FUiRadarContact> Contacts;
	};

	// The edges a floating window's resize bar moves, as UIElement::StartResizing numbers them; a drag bar moves the
	// whole window (re/wire/ui-layout-state.md, "Window controls").
	enum class EUiWindowEdge : uint32_t
	{
		Move = 0,
		TopLeft = 1,
		Top = 2,
		TopRight = 3,
		Right = 4,
		BottomRight = 5,
		Bottom = 6,
		BottomLeft = 7,
		Left = 8,
	};

	// One of a floating window's own controls: a drag bar (element type 2) or a resize bar (type 9), its box in
	// window pixels, and whether it shows (the UI lock hides them).
	struct FUiWindowBar
	{
		uint32_t ElementId = 0;
		FUiRect Box;
		EUiWindowEdge Edge = EUiWindowEdge::Move;
		bool bVisible = false;
	};

	struct FUiWindowCorner
	{
		int32_t X = 0;
		int32_t Y = 0;
	};

	// Where a drag bar puts its window (UIElement::MouseMoveElement): the corner it had when the drag began plus the
	// pointer's travel since; with Shift held, X rounded toward zero to a multiple of 10, and Y too while the window
	// stands above the bottom of its parent's room; then held inside the parent. Width and Height are the window's.
	AC_CORE_API FUiWindowCorner DragUiWindow(const FUiWindowCorner& Start, int32_t TravelX, int32_t TravelY,
		int32_t Width, int32_t Height, int32_t ParentWidth, int32_t ParentHeight, bool bShift);

	// A window's size limits (Int properties 0x3F, 0x3D, 0x3E, 0x3C), each only when the window has it.
	struct FUiWindowLimits
	{
		std::optional<int32_t> MinWidth;
		std::optional<int32_t> MaxWidth;
		std::optional<int32_t> MinHeight;
		std::optional<int32_t> MaxHeight;
	};

	// Where a resize bar puts its window (UIElement::MouseResizeElement): from the box it had when the resize began
	// (Right and Bottom exclusive), the edges Edge names follow the pointer's travel, each held by the limits through the
	// edge that moved; with Shift held all four are rounded toward zero to a multiple of 10; then the box is held inside
	// the parent (left and top not below 0, right and bottom not past the parent's size). Move gives the box back.
	AC_CORE_API FUiRect ResizeUiWindow(const FUiRect& Start, EUiWindowEdge Edge, int32_t TravelX, int32_t TravelY,
		const FUiWindowLimits& Limits, int32_t ParentWidth, int32_t ParentHeight, bool bShift);

	struct FUiListRowControl
	{
		std::optional<bool> Highlighted;
		std::optional<bool> Ghosted;
		std::optional<float> SliderPosition;
		std::optional<std::u16string> Tooltip;
		std::optional<const FUiSurface*> ImageOverride;
	};

	// A read-only runtime observation for the optional UI crawler. Indices identify repeated
	// child IDs within this snapshot only; boxes are window-local and half-open.
	struct FUiElementInspection
	{
		size_t Parent = static_cast<size_t>(-1);
		uint32_t Key = 0;
		uint32_t Id = 0;
		uint32_t Type = 0;
		uint32_t State = 0;
		uint32_t Image = 0;
		uint32_t DrawMode = 0;
		std::optional<std::u16string> Label;
		std::optional<bool> Checked;
		bool bLabelTruncated = false;
		bool bButton = false;
		bool bGhosted = false;
		bool bVisible = false;
		bool bShown = false;
		bool bImageOverride = false;
		FUiRect Box;
		FUiRect Clip;
	};

	struct FUiPanelInspection
	{
		std::vector<FUiElementInspection> Elements;
	};

	class FUiPanel final
	{
	public:
		FUiPanel() = default;
		FUiPanel(const FUiPanel&) = delete;
		FUiPanel& operator=(const FUiPanel&) = delete;
		FUiPanel(FUiPanel&&) = default;
		FUiPanel& operator=(FUiPanel&&) = default;

		// Builds the tree of a resolved root element and places the root as retail anchors a
		// window designed for a LayoutWidth x LayoutHeight display on a ScreenWidth x
		// ScreenHeight one. Every element is in its default state.
		AC_CORE_API bool Build(const FUiLayoutElement& ResolvedRoot, uint32_t LayoutWidth,
			uint32_t LayoutHeight, int32_t ScreenWidth, int32_t ScreenHeight);

		// The root's screen rectangle from the anchoring.
		AC_CORE_API FUiRect GetScreenRect() const;
		// Resizes the root as retail's ResizeTo does: the size is held to the root's limits (properties 0x3C to
		// 0x3F) and every child re-anchors to it. A floating window's height picks how much of it shows (the
		// toolbar's second shortcut row). False before a build or for a size that is not positive.
		AC_CORE_API bool ResizeRoot(int32_t Width, int32_t Height);
		// Resizes an element as retail's ResizeTo does (held to its limits, its children re-anchored), keeping its
		// corner; and moves an element so its centre stands at X, Y of its parent (UIElement::CenterAt: half its
		// size, rounded toward zero, back from the point).
		AC_CORE_API bool ResizeElement(uint32_t ElementId, int32_t Width, int32_t Height);
		AC_CORE_API bool CenterElementAt(uint32_t ElementId, int32_t X, int32_t Y);
		// Creates a child of an element from a resolved layout template, as retail's CreateChildElement then MoveTo and
		// ResizeTo do (gmMapUI's town notes): the template's tree with its root's id set to ElementId, at X, Y of the
		// parent's pixels with the given size (its children re-anchored to it), in the parent's sibling order by Z level
		// and read order. It then draws, takes the pointer and shows tooltips as a layout element does. False when no
		// element has ParentId, one already has ElementId, or the box does not place.
		AC_CORE_API bool AddTemplateChild(uint32_t ParentId, const FUiLayoutElement& ResolvedTemplate, uint32_t ElementId,
			int32_t X, int32_t Y, int32_t Width, int32_t Height);
		// Moves an element to a point in its parent's pixels.
		AC_CORE_API bool MoveElementTo(uint32_t ElementId, int32_t X, int32_t Y);

		// Element edits by element id; each returns false when no element has the id.
		// SetState follows retail's state change, passing it to children when the state asks.
		AC_CORE_API bool SetState(uint32_t ElementId, uint32_t State);
		AC_CORE_API bool SetVisible(uint32_t ElementId, bool bVisible);
		AC_CORE_API bool SetChildVisible(uint32_t ParentId, uint32_t ChildId, bool bVisible);
		// SetState on one compound's child, for a template child whose id each instance shares.
		AC_CORE_API bool SetChildState(uint32_t ParentId, uint32_t ChildId, uint32_t State);
		AC_CORE_API bool SetChildZLevel(uint32_t ParentId, uint32_t ChildId, int32_t ZLevel);
		// A meter's fill fraction (retail property 0x69); not clamped, as in retail.
		AC_CORE_API bool SetMeterValue(uint32_t ElementId, float Value);
		// A text element's text, replacing its own string-table text.
		AC_CORE_API bool SetText(uint32_t ElementId, const std::u16string& Text);
		// Prefer a direct child, then search nested elements within the same parent scope.
		AC_CORE_API bool SetChildText(uint32_t ParentId, uint32_t ChildId, const std::u16string& Text);
		// Ranges persist independently of text; an empty vector restores the authored color.
		AC_CORE_API bool SetChildTextColors(uint32_t ParentId, uint32_t ChildId,
			const std::vector<FUiTextColorRange>& Colors);
		// Replaces the element's image with a caller-owned surface, using its usual blit mode by default.
		AC_CORE_API bool SetImageOverride(uint32_t ElementId, const FUiSurface* Image,
			std::optional<EUiBlitMode> Mode = std::nullopt);
		// Lays out a scrollbar for a list whose view spans View pixels of Content, scrolled to
		// Position (0 to 1), as the owning list does: arrows at the ends, the thumb sized and
		// placed on the track, the bar hidden when the content fits and it hides when disabled.
		AC_CORE_API bool SetScrollRange(uint32_t ElementId, int32_t View, int32_t Content, float Position);
		// Fills an item list with one slot per entry, each created from the resolved slot template,
		// laid out in the list's grid from the top, with the list's scrollbars set. Once per list. Empty places
		// follow the entries as the list's place count says (property 0x10000015, or SetItemListPlaces): a count
		// set at run time pads to it; -1 on a strip (one row) gives ItemList::UpdateEmptySlots' places, to the
		// view's width or one after a full strip that asks for it.
		AC_CORE_API bool SetItemList(uint32_t ElementId, const FUiLayoutElement& ResolvedSlot,
			const std::vector<FUiItemSlot>& Slots);
		// An item list's place count, as retail's ItemList::UpdateContainerListSize sets it from the container it
		// shows (its capacity, -1 for none); for the list's next SetItemList. False when no element has the id.
		AC_CORE_API bool SetItemListPlaces(uint32_t ElementId, int32_t Places);
		// Fills a list box across its authored columns, with one text entry from the template per string.
		// The normal (0x5D) or selected (0x5E) state applies when present. Once per list;
		// FindItemSlotAt finds the entries (re/wire/ui-panels.md, "Menus").
		AC_CORE_API bool SetTextList(uint32_t ElementId, const FUiLayoutElement& ResolvedEntry,
			const std::vector<std::u16string>& Texts, int32_t Selected);
		// The same list box with a resolved layout per entry, including its bound child fields. Text rows with
		// the fit-to-text property size to their wrapped text when font resources are supplied.
		AC_CORE_API bool SetLayoutList(uint32_t ElementId, const std::vector<FUiLayoutElement>& ResolvedEntries,
			int32_t Selected, const FUiPanelResources* FitTextResources = nullptr);
		// Draw a composed surface in this row's field (the row itself when FieldId is its own id). The caller keeps it
		// alive with the panel resources.
		AC_CORE_API bool SetListRowImage(uint32_t ListId, size_t RowIndex, uint32_t FieldId, const FUiSurface& Surface);
		// Updates dynamic labels without rebuilding the list or interrupting a held scrollbar.
		AC_CORE_API bool SetListRowText(uint32_t ListId, size_t RowIndex, uint32_t FieldId,
			const std::u16string& Text);
		// Updates controls on one template instance, leaving the row and scroll position in place.
		AC_CORE_API bool SetListRowControl(uint32_t ListId, size_t RowIndex, uint32_t FieldId,
			const FUiListRowControl& Control);
		// Scrolls a filled item list down by Pixels (up when negative), within its content, and moves its
		// vertical scrollbar to match; false when nothing moved. A list whose only scrollbar is horizontal
		// scrolls across instead (right when positive), its horizontal scrollbar following.
		AC_CORE_API bool ScrollItemList(uint32_t ElementId, int32_t Pixels);
		AC_CORE_API bool RevealItemListRow(uint32_t ElementId, size_t Index);
		// An item list's or text log's scroll offset in pixels (across for a list that scrolls across; 0 for any
		// other element).
		AC_CORE_API int32_t GetItemListScroll(uint32_t ElementId) const;
		// Appends a line to a text element's log as retail's chat does: a line break in the first run's colour when
		// the log holds text, then the runs, wrapped to the element (the oldest text trimmed past retail's cap).
		// The view follows to the newest line when it showed the last character before; OutPinned says whether it
		// did. The element's font comes from Resources, which must outlive the panel. False when no text element
		// has the id or its font does not load.
		AC_CORE_API bool AppendLogLine(uint32_t ElementId, const std::vector<FUiTextRun>& Runs,
			const FUiPanelResources& Resources, bool& OutPinned);
		// Changes the font for retained and future text, keeping the selection and clamping the scroll offset.
		AC_CORE_API bool SetLogFont(uint32_t ElementId, uint32_t FontId, const FUiPanelResources& Resources);
		AC_CORE_API bool ClearLog(uint32_t ElementId);
		// A text element's text laid out over several lines with retail's word wrap (RecalculateGlyphList), in the
		// element's own colour; and the height of all its lines with its margins (its scrollable height), none for
		// a text not laid out so.
		AC_CORE_API bool SetWrappedText(uint32_t ElementId, const std::u16string& Text,
			const FUiPanelResources& Resources);
		// Fit a tooltip root to its wrapped text child, keeping the template's surrounding padding.
		AC_CORE_API bool SetFittedTooltipText(uint32_t ElementId, const std::u16string& Text,
			const FUiPanelResources& Resources);
		AC_CORE_API std::optional<int32_t> GetTextScrollHeight(uint32_t ElementId) const;
		// Scrolls a text log to its newest line.
		AC_CORE_API bool ScrollLogToEnd(uint32_t ElementId);
		AC_CORE_API bool IsLogFollowingEnd(uint32_t ElementId) const;
		// Starts at the nearest visible glyph boundary, or extends from the existing anchor during a drag.
		AC_CORE_API bool SelectLogAt(uint32_t ElementId, int32_t X, int32_t Y, bool bExtend);
		AC_CORE_API bool ClearLogSelection(uint32_t ElementId);
		// Replay the log and relocate its selected glyph range if that text survives.
		AC_CORE_API void RebuildLogPreservingSelection(uint32_t ElementId, const std::function<void()>& Rebuild);
		AC_CORE_API std::u16string GetLogSelectionText(uint32_t ElementId) const;
		AC_CORE_API FUiTextTag FindLogTagAt(uint32_t ElementId, int32_t X, int32_t Y) const;
		// The nearest glyph boundary in a wrapped text field at a window point.
		AC_CORE_API std::optional<size_t> FindWrappedTextCaretAt(uint32_t ElementId, int32_t X, int32_t Y) const;
		// The caret Lines wrapped lines above (negative) or below a wrapped text field's caret at CaretIndex, nearest
		// its horizontal place there; none past the first or the last line.
		AC_CORE_API std::optional<size_t> MoveWrappedTextCaret(uint32_t ElementId, size_t CaretIndex, int32_t Lines) const;
		// An editable text element's caret, drawn at a character index of its text (none: no caret, as while the
		// element has no focus or its blink is off); the text scrolls to keep the caret in view.
		AC_CORE_API bool SetTextCaret(uint32_t ElementId, std::optional<size_t> CaretIndex);
		// A radar element's view (gmRadarUI, re/wire/ui-radar.md): its compass tokens follow the heading, and its
		// blips and the player's mark draw over its children. False when the element has no radar properties.
		AC_CORE_API bool SetRadarView(uint32_t ElementId, const FUiRadarView& View);
		// The contact (its index in the view) whose blip is nearest a window point within six pixels; false for none.
		AC_CORE_API bool FindRadarContactAt(int32_t X, int32_t Y, size_t& OutIndex) const;

		// Draws the window with its root's top-left corner at (X, Y). OutCovered, when given (the canvas's size), is
		// made opaque wherever the drawing replaced what lay under it: where it left a pixel that is not transparent,
		// and across an image it copied, transparent pixels included (#7410).
		AC_CORE_API void Draw(FUiCanvas& Canvas, int32_t X, int32_t Y, const FUiPanelResources& Resources,
			const FUiPanelTextLayer& TextLayer = {}, FUiCanvas* OutCovered = nullptr) const;

		// Where things are, in pixels from the root's top-left corner, as the window draws them.
		// The item list slot under a point: the list's element id and the slot's index; false
		// over anything else, a hidden element or a part a list clips away.
		AC_CORE_API bool FindItemSlotAt(int32_t X, int32_t Y, uint32_t& OutListId, size_t& OutIndex) const;
		// An element's rectangle; false when no shown element has the id.
		AC_CORE_API bool FindElementRect(uint32_t ElementId, FUiRect& OutRect) const;
		// Clears a shown element's box on a canvas Draw drew at the same offset where Over (another window's drawing,
		// its corner at the box's; null for all of the box) covers a pixel: that drawing replaces this one there, as
		// retail draws a panels page into its frame (#7399). Nothing when no shown element has the id.
		AC_CORE_API void ClearElement(FUiCanvas& Canvas, uint32_t ElementId, int32_t OffsetX, int32_t OffsetY,
			const FUiCanvas* Over = nullptr) const;
		AC_CORE_API bool FindListRowFieldRect(uint32_t ListId, size_t RowIndex, uint32_t FieldId, FUiRect& OutRect) const;
		// An element's children in drawing order, shown or not: each one's element id, its box in its parent's pixels
		// and whether it is shown. Empty when no element has the id.
		struct FChild
		{
			uint32_t ElementId = 0;
			FUiRect Box;
			bool bVisible = false;
		};
		AC_CORE_API std::vector<FChild> GetChildren(uint32_t ElementId) const;
		// A word property of an element in its current state; none when the element or the property is missing.
		AC_CORE_API std::optional<uint32_t> FindElementWord(uint32_t ElementId, uint32_t Property) const;
		// Includes hidden elements; bShown and Clip use the drawing traversal's ancestor clipping.
		AC_CORE_API FUiPanelInspection InspectElements() const;
		// The root's own drag and resize bars, in drawing order (a resize bar that names no edge does nothing and is
		// left out).
		AC_CORE_API std::vector<FUiWindowBar> GetWindowBars() const;
		// The UI lock, as the windows' UpdateLockedStatus shows it: locked hides the root's bars and shows its locked
		// frame (the images hidden by default whose boxes are the bars'), unlocked the reverse. True when anything
		// changed.
		AC_CORE_API bool SetWindowLocked(bool bLocked);
		// Size limits for the root (zero) or the named window element.
		AC_CORE_API FUiWindowLimits GetWindowLimits(uint32_t ElementId = 0) const;

		// Retail's pointer over the window (re/wire/ui-input.md), in the same pixels. The topmost element
		// that takes the pointer is entered; a press captures it, and while captured only it can be
		// entered. Buttons show hover and press states, scrollbar arrows and tracks scroll their list
		// (repeating while held, by UpdatePointer's clock in seconds), and a thumb drags.
		// Each returns whether anything the window draws may have changed (the entered element, or a
		// thumb drag moved its list).
		AC_CORE_API bool MovePointer(int32_t X, int32_t Y);
		AC_CORE_API bool LeavePointer();
		// A text tab participates in press capture and click delivery while its owner controls its selected state.
		AC_CORE_API void RegisterTabButton(uint32_t ElementId);
		// Whether an element of the window takes a pointer at X, Y (MouseHitTester::MouseOverCriteria_Recurse): a shown
		// button, tab or item slot, or one with tooltip text. Where none does, the hit test goes to the window beneath.
		AC_CORE_API bool TakesPointerAt(int32_t X, int32_t Y) const;
		// The element the press captured (0 for none).
		AC_CORE_API uint32_t PressPointer(double Now);
	// Whether the captured press is on an enabled button, before deciding whether release clicks it.
	AC_CORE_API bool HasEnabledButtonPress() const;
		// The button or tab the release clicks (released over the same element, not ghosted), else 0.
		AC_CORE_API uint32_t ReleasePointer();
		AC_CORE_API void UpdatePointer(double Now);
		// Mouse wheel notches over a list (forward, positive, toward its top); false when nothing scrolled.
		AC_CORE_API bool WheelPointer(int32_t Notches);
		// Runs the elements' media machines up to Now (seconds, a clock that only grows): sequences paused until
		// then play on, which can change states (a selection flash ending). True when anything played. A state set
		// between two calls starts its pauses from the clock the last call gave.
		AC_CORE_API bool AdvanceMedia(double Now);
		// Whether any element's media waits on a pause, so the caller keeps advancing the clock.
		AC_CORE_API bool IsMediaWaiting() const;
		// A toggle button's on state (property 0x0E), as code sets it.
		AC_CORE_API bool SetHighlighted(uint32_t ElementId, bool bHighlighted);
		// A button's ghosted property (0x0D) set by code: it shows state 0x0D and takes no click (UpdateState).
		AC_CORE_API bool SetGhosted(uint32_t ElementId, bool bGhosted);
		// Disables a button in a compound control whose children may reuse the same ids in other controls.
		AC_CORE_API bool SetChildGhosted(uint32_t ParentId, uint32_t ChildId, bool bGhosted);
		// A slot's drag-over mark (its drag-accept part's state; 0x1000003F shows none) and its ghosted mark.
		AC_CORE_API bool SetItemSlotDragState(uint32_t ListId, size_t Index, uint32_t State);
		AC_CORE_API bool SetItemSlotGhosted(uint32_t ListId, size_t Index, bool bGhosted);
		// An element's tooltip text as code sets it (UIElement::SetTooltip), over its layout's own (property 0x49); empty
		// clears it. False when no element has the id.
		AC_CORE_API bool SetTooltip(uint32_t ElementId, const std::u16string& Text);
		// The tooltip under the pointer (re/wire/ui-tooltips.md): the topmost shown element there with tooltip text, code's
		// (an item slot's FUiItemSlot::Tooltip) over its layout's, so a slot's own wins over its list's. False with the
		// pointer outside or no such element.
		AC_CORE_API bool FindPointerTooltip(const FUiPanelResources& Resources, FUiTooltip& OutTooltip) const;

	private:
		struct FBox
		{
			int32_t X0 = 0;
			int32_t Y0 = 0;
			int32_t X1 = -1;
			int32_t Y1 = -1;
		};

		struct FLogGlyph
		{
			char16_t CodeUnit = 0;
			uint32_t Color = 0;
			bool bTag = false;
			std::shared_ptr<const FUiTextTag> PluginTag = nullptr;
		};

		// A wrapped line: its first character, its width and height in pixels, and its top.
		struct FLogLine
		{
			size_t Start = 0;
			int32_t Width = 0;
			int32_t Height = 0;
			int32_t Top = 0;
		};

		struct FLogPlacement
		{
			int32_t Left = 0;
			int32_t Top = 0;
			int64_t Width = 0;
			int64_t ScrollWidth = 0;
			uint32_t MarginLeft = 0;
			uint32_t MarginRight = 0;
			uint32_t HorizontalMode = 0;
			int32_t GetLineLeft(int32_t LineWidth) const;
		};

		struct FRadarBlip
		{
			int32_t X = 0;
			int32_t Y = 0;
			uint32_t Shape = 0;
			uint32_t Color = 0;
			bool bSelected = false;
			size_t Contact = 0;
		};

		struct FNode
		{
			const FUiLayoutElement* Element = nullptr;
			// The descriptor's box, which every re-anchoring starts from, and the current one.
			FBox Original;
			FBox Box;
			int32_t ZLevel = 0;
			uint32_t State = 0;
			bool bHasImage = false;
			FUiLayoutImage Image;
			// An image set by code (an item's icon), drawn with the normal blit; media clears it.
			const FUiSurface* Surface = nullptr;
			const FUiSurface* ImageOverride = nullptr;
			std::optional<EUiBlitMode> ImageOverrideMode;
			// The media sequence playing (a state of the element's descriptor), the next entry, and the media
			// clock a pause resumes at.
			const FUiLayoutState* MediaSource = nullptr;
			size_t MediaNext = 0;
			double MediaResumeAt = 0.0;
			bool bMediaWaiting = false;
			bool bHasItems = false;
			// An item list's slots, in list order, each slot's place in the unscrolled grid, the grid's
			// size and how far it is scrolled: down, or across for a list whose only scrollbar is horizontal.
			std::vector<size_t> Slots;
			std::vector<std::pair<int32_t, int32_t>> SlotOrigins;
			int32_t ContentWidth = 0;
			int32_t ContentHeight = 0;
			int32_t ColumnCount = 0;
			int32_t RowCount = 0;
			int32_t ScrollOffset = 0;
			bool bScrollsAcross = false;
			// The place count set at run time (SetItemListPlaces), over the layout's.
			std::optional<int32_t> ItemPlaces;
			// The scrolling scrollbar's position (0 to 1): the offset's share of its room, or a thumb drag's.
			float ScrollPosition = 0.0f;
			bool bVisible = true;
			size_t Parent = static_cast<size_t>(-1);
			// A button's pointer inputs: pressed (the press went down on it), its hot-click repeat clock,
			// and a toggle state set by code.
			bool bPressed = false;
			bool bHot = false;
			// The button's own ghosted attribute (0x0D), over the layout's property: written on creation when the
			// default state disagrees with it, and by a compound control's child ghosting.
			std::optional<bool> GhostAttribute;
			// SetGhosted's value, over GhostAttribute and the layout's property.
			std::optional<bool> GhostOverride;
			double NextRepeat = 0.0;
			std::optional<bool> Highlighted;
			// An indicator's live status, restored after its pointer press overlay.
			std::optional<uint32_t> IndicatorState;
			// A meter's fill clipping and direction, fixed when it is initialized.
			bool bMeterClipsFill = false;
			uint32_t MeterDirection = 1;
			bool bHasMeterValue = false;
			float MeterValue = 0.0f;
			std::u16string Text;
			bool bHasText = false;
			std::vector<FUiTextColorRange> TextColors;
			// Code's tooltip text (SetTooltip, an item slot's), over the layout's property 0x49; empty for none.
			std::u16string Tooltip;
			// A text log's characters with their colours, its wrapped lines, and an editable element's caret.
			bool bHasLog = false;
			bool bIsStreamingLog = false;
			const FUiFont* LogFont = nullptr;
			std::vector<FLogGlyph> LogGlyphs;
			std::vector<FLogLine> LogLines;
			size_t SelectionAnchor = 0;
			size_t SelectionEnd = 0;
			std::optional<size_t> Caret;
			// A radar's blips in radar pixels, its centre, and the heading its compass tokens were last placed for.
			bool bHasRadar = false;
			bool bRadarBlank = false;
			std::vector<FRadarBlip> RadarBlips;
			int32_t RadarCenterX = 0;
			int32_t RadarCenterY = 0;
			float RadarHeading = 0.0f;
			// Indices into Nodes in drawing order (retail's sibling list, head to tail).
			std::vector<size_t> Children;
		};

		size_t Create(const FUiLayoutElement& Element, const FBox& ParentOriginal, const FBox& ParentCurrent);
		void Initialize(size_t Node);
		void SortChildren(size_t Node);
		void ChangeState(size_t Node, uint32_t State);
		// The media machine (re/wire/ui-panels.md): a state's media from the start, and the rest after a pause.
		static size_t CountMedia(const FUiLayoutState& Source);
		static FUiLayoutMedia GetMedia(const FUiLayoutState& Source, size_t Index);
		void RunMedia(size_t Node, const FUiLayoutState& Source);
		void PlayMedia(size_t Node);
		void Resize(size_t Node, int32_t Width, int32_t Height);
		void MoveTo(size_t Node, int32_t X, int32_t Y);
		size_t FindChild(size_t Node, uint32_t ElementId) const;
		size_t FindDescendant(size_t Node, uint32_t ElementId) const;
		// A list row's field: the row itself when it has the id, else its descendant; Unplaceable for none.
		size_t FindRowField(size_t Row, uint32_t FieldId) const;
		void ApplyVisibility(size_t Node);
		void FillSlot(size_t Slot, const FUiItemSlot& Item);
		void ShowShortcutNumber(size_t Slot, int32_t Number, bool bGhosted, bool bEmpty);
		bool LayoutListSlots(size_t List, bool bFillRows);
		void PlaceSlots(size_t List);
		const FUiLayoutProperty* FindProperty(const FNode& Node, uint32_t Name) const;
		FNode* FindNode(uint32_t ElementId, uint32_t ElementType = 0);
		FNode* FindListBox(uint32_t ElementId);
		bool DrawsOnOwnSurface(const FNode& Node) const;
		bool IsForegroundText(size_t Node, const FUiPanelTextLayer& TextLayer) const;
		void DrawNode(FUiCanvas& Canvas, size_t Node, int32_t OriginX, int32_t OriginY, const FUiRect& Clip,
			const FUiPanelResources& Resources, const FUiPanelTextLayer& TextLayer, FUiCanvas* Copied = nullptr) const;
		void DrawText(FUiCanvas& Canvas, const FNode& Node, const FUiRect& Box, const FUiRect& Clip,
			const FUiPanelResources& Resources) const;
		// Walks the shown elements in drawing order with each one's window rectangle and the clip
		// its ancestors leave, as DrawNode does, from the root at the window's top-left corner.
		using FShownVisitor = std::function<void(size_t Node, const FUiRect& Box, const FUiRect& Clip)>;
		void VisitShown(const FShownVisitor& Visitor) const;
		void VisitShownFrom(size_t Node, int32_t OriginX, int32_t OriginY, const FUiRect& Clip,
			const FShownVisitor& Visitor) const;
		void SetListScroll(size_t List, int32_t Offset, float Position);
		void SetNodeScrollRange(size_t Node, int32_t View, int32_t Content, float Position);
		bool FillListBox(uint32_t ElementId, const std::vector<const FUiLayoutElement*>& Entries,
			const std::vector<std::u16string>* Texts, int32_t Selected, const FUiPanelResources* FitTextResources = nullptr);

		// Text logs (AcUiPanelText.cpp).
		const FUiFont* FindNodeFont(const FNode& Node, const FUiPanelResources& Resources) const;
		bool SetWrappedTextAt(size_t Node, std::u16string_view Text, const FUiPanelResources& Resources);
		void FitListText(size_t Node, const FUiPanelResources& Resources);
		std::u16string FindTruncationTooltip(const FNode& Node, const FUiPanelResources& Resources) const;
		void WrapLog(size_t Node);
		bool IsLogAtEnd(size_t Node) const;
		void PinLog(size_t Node);
		void SetClampedLogScroll(size_t Node, int32_t Offset);
		int32_t GetLogViewHeight(const FNode& Log) const;
		int32_t GetLogLineAt(size_t Node, int32_t Y) const;
		FLogPlacement PlaceLog(const FNode& Node, const FUiRect& Box) const;
		size_t FindVisibleLog(uint32_t ElementId, int32_t X, int32_t Y, bool bAllowOutside, FUiRect& OutBox,
			bool bStreaming = true) const;
		size_t FindLogPosition(size_t Node, const FUiRect& Box, int32_t X, int32_t Y, bool bCaret = true) const;
		static std::u16string GetLogText(const FNode& Log, size_t Start, size_t End);
		void DrawLog(FUiCanvas& Canvas, const FNode& Node, const FUiRect& Box, const FUiRect& Clip,
			const FUiPanelResources& Resources) const;
		static void DrawCaret(FUiCanvas& Canvas, const FUiFont& Font, int32_t PenX, int32_t PenY, const FUiRect& Clip,
			uint32_t Color);

		// Radars (AcUiPanelRadar.cpp).
		void PlaceRadarTokens(size_t Node, float HeadingDegrees);
		void DrawRadar(FUiCanvas& Canvas, const FNode& Node, const FUiRect& Box, const FUiRect& Clip) const;

		// Pointer input (AcUiPanelInput.cpp).
		bool IsButton(size_t Node) const;
		bool IsTabButton(size_t Node) const;
		bool IsIndicatorButton(size_t Node) const;
		bool IsGhosted(size_t Node) const;
		bool IsGhostedByAttribute(size_t Node) const;
		size_t HitPointer() const;
		bool Enter(size_t Node);
		void UpdateButton(size_t Node);
		void Fire(size_t Node);
		size_t FindListScrollbar(size_t List, bool bHorizontal) const;
		size_t FindScrolledList(size_t Scrollbar) const;
		// A scrolled list's view and content along the way it scrolls (across or down).
		int32_t GetScrollView(size_t List) const;
		int32_t GetScrollContent(size_t List) const;
		int32_t GetLineStep(size_t List) const;
		bool GetScrollbarThumb(size_t Scrollbar, FUiRect& OutThumb) const;
		bool DragThumb();
		size_t FindListSlotPart(uint32_t ListId, size_t Index, uint32_t PartId);

		// Seconds on the caller's clock as AdvanceMedia last gave it; a pause started by a state change resumes
		// this long after it.
		double MediaClock = 0.0;
		int32_t PointerX = 0;
		int32_t PointerY = 0;
		bool bPointerInside = false;
		size_t EnteredNode = static_cast<size_t>(-1);
		size_t CapturedNode = static_cast<size_t>(-1);
		std::vector<uint32_t> TabButtons;
		// A thumb drag: its scrollbar, where along the track it began, the position then, and whether the
		// pointer is near enough the bar for it to follow.
		size_t DragScrollbar = static_cast<size_t>(-1);
		int32_t DragStart = 0;
		float DragReset = 0.0f;
		bool bDragActive = false;

		// Owned on the heap so the nodes' element pointers survive a move.
		std::unique_ptr<FUiLayoutElement> Root;
		// The list entry templates and the children created from templates, whose nodes point into them.
		std::vector<std::unique_ptr<FUiLayoutElement>> SlotTemplates;
		std::vector<FNode> Nodes;
	};
}
