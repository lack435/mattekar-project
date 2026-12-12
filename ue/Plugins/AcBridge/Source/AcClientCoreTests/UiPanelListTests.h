#pragma once

// Buttons, scrollbars, item/text/layout lists, strip lists, ghosting, tiling and radars for ui_panel_test.cpp.

#include "UiPanelTestSupport.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

inline void RestsButtonsAndLaysOutScrollbars()
{
	FResources Data;
	// A button whose default state is the embedded one rests in state 1; highlighted, in 6.
	FUiLayoutElement Button = MakeElement(1, 1, 0, 0, 2, 1);
	Button.BaseState.Images.push_back({0x06000001u, 1});
	FUiLayoutState Normal;
	Normal.Id = 1;
	Normal.Images.push_back({0x06000002u, 1});
	FUiLayoutState Highlit;
	Highlit.Id = 6;
	Highlit.Images.push_back({0x06000003u, 1});
	Button.States = {Normal, Highlit};
	for (bool bHighlighted : {false, true})
	{
		FUiLayoutElement Copy = Button;
		if (bHighlighted)
		{
			Copy.BaseState.Properties.push_back(Word(0x0E, 1));
		}
		FUiPanel Panel;
		Panel.Build(Copy, 2, 1, 2, 1);
		FUiCanvas Target = Canvas(2, 1);
		Panel.Draw(Target, 0, 0, Data.Get());
		assert(At(Target, 0, 0) == (bHighlighted ? Blue : Green));
	}

	// A 16 x 96 vertical scrollbar: increment arrow (red), decrement arrow (blue) and a
	// proportional thumb (green) with a 16-pixel minimum, hidden when the content fits.
	FUiLayoutElement Bar = MakeElement(1, 0x0B, 0, 0, 16, 96);
	Bar.BaseState.Properties = {Word(0x77, 10), Word(0x78, 11), Word(0x82, 1), Word(0x89, 16), Word(0x79, 1)};
	FUiLayoutElement Increment = MakeElement(10, 1, 0, 32, 16, 16);
	Increment.BaseState.Images.push_back({0x06000001u, 1});
	FUiLayoutElement Decrement = MakeElement(11, 1, 0, 0, 16, 16);
	Decrement.BaseState.Images.push_back({0x06000003u, 1});
	FUiLayoutElement Thumb = MakeElement(1, 1, 0, 0, 16, 16);
	Thumb.Key = 12;
	Thumb.Id = 1;
	FUiLayoutElement Middle = MakeElement(13, 3, 0, 3, 16, 10);
	Middle.BaseState.Images.push_back({0x06000002u, 1});
	Thumb.Children.push_back(Middle);
	Bar.Children = {Increment, Decrement, Thumb};
	const auto Draw = [&](int32_t View, int32_t Content, float Position)
	{
		FUiPanel Panel;
		Panel.Build(Bar, 16, 96, 16, 96);
		assert(Panel.SetScrollRange(1, View, Content, Position));
		FUiCanvas Target = Canvas(16, 96);
		Panel.Draw(Target, 0, 0, Data.Get());
		return Target;
	};
	// 96 of 544: the thumb is max(trunc(64 * 96 / 544 + 0.5), 16) = 16 long, under the top arrow,
	// its middle stretched from rows 19 to 28; the arrows sit at the two ends.
	FUiCanvas Target = Draw(96, 544, 0.0f);
	assert(At(Target, 0, 0) == Red && At(Target, 0, 15) == Red);
	assert(At(Target, 0, 19) == Green && At(Target, 0, 28) == Green && At(Target, 0, 29) == 0);
	assert(At(Target, 0, 80) == Blue && At(Target, 0, 95) == Blue);
	// Scrolled to the end, the thumb sits on the bottom arrow.
	Target = Draw(96, 544, 1.0f);
	assert(At(Target, 0, 67) == Green && At(Target, 0, 66) == 0);
	// Content that fits disables the bar, which hides.
	Target = Draw(96, 96, 0.5f);
	assert(At(Target, 0, 0) == 0 && At(Target, 0, 90) == 0);
}

inline void FillsItemListsLikeRetail()
{
	FResources Data;
	// A 4 x 4 list in two columns filled across rows, its scrollbar beside it, hidden when the
	// slots fit.
	FUiLayoutElement Window = MakeElement(1, 3, 0, 0, 5, 6);
	FUiLayoutElement List = MakeElement(0x500, 0x10000031, 0, 0, 4, 4);
	List.BaseState.Properties = {Word(0x5F, 2), Word(0x5C, 1), Word(0x72, 0x501)};
	FUiLayoutElement Bar = MakeElement(0x501, 0x0B, 4, 0, 1, 4);
	Bar.BaseState.Images.push_back({0x06000003u, 1});
	Bar.BaseState.Properties = {Word(0x79, 1)};
	Window.Children = {List, Bar};

	// A 2 x 2 slot: the icon (red when empty), then the overlays, hidden while empty, holding a
	// capacity meter down its right column (green fill) and the selection in its top-left pixel.
	FUiLayoutElement Slot = MakeElement(0x1000033A, 0x10000032, 0, 0, 2, 2);
	FUiLayoutElement Icon = MakeElement(0x1000033B, 3, 0, 0, 2, 2);
	Icon.ReadOrder = 1;
	FUiLayoutState Empty;
	Empty.Id = 0x1000001C;
	Empty.Images.push_back({0x06000001u, 1});
	FUiLayoutState Filled;
	Filled.Id = 0x1000001D;
	Icon.States = {Empty, Filled};
	FUiLayoutElement Overlays = MakeElement(0x1000033C, 3, 0, 0, 2, 2);
	Overlays.ReadOrder = 2;
	Empty.Images.clear();
	Empty.Properties = {Word(0x3B, 1)};
	Filled.Properties = {Word(0x3B, 0)};
	Overlays.States = {Empty, Filled};
	FUiLayoutElement Meter = MakeElement(0x10000347, 7, 1, 0, 1, 2);
	Meter.ReadOrder = 1;
	Meter.BaseState.Properties = {Word(0x6F, 4)};
	FUiLayoutElement Fill = MakeElement(2, 3, 0, 0, 1, 2);
	Fill.BaseState.Images.push_back({0x06000002u, 1});
	Meter.Children.push_back(Fill);
	FUiLayoutElement Selected = MakeElement(0x10000342, 3, 0, 0, 1, 1);
	Selected.ReadOrder = 2;
	Selected.BaseState.Images.push_back({0x06000003u, 1});
	Overlays.Children = {Meter, Selected};
	Slot.Children = {Icon, Overlays};

	const FUiSurface Item = Solid(White, 2, 2);
	AcCore::FUiItemSlot Chosen;
	Chosen.Icon = &Item;
	Chosen.bSelected = true;
	AcCore::FUiItemSlot Pack;
	Pack.Icon = &Item;
	Pack.CapacityFill = 0.5f;
	FUiPanel Panel;
	Panel.Build(Window, 5, 6, 5, 6);
	assert(Panel.SetItemList(0x500, Slot, {Chosen, {}, Pack, {}, {}}));
	assert(!Panel.SetItemList(0x500, Slot, {}));
	FUiCanvas Target = Canvas(5, 6);
	Panel.Draw(Target, 0, 0, Data.Get());
	// Row 1: the selected item (selection over its icon, no meter), then an empty slot.
	assert(At(Target, 0, 0) == Blue && At(Target, 1, 0) == White && At(Target, 1, 1) == White);
	assert(At(Target, 2, 0) == Red && At(Target, 3, 1) == Red);
	// Row 2: a half-full container, its meter filling from the bottom, then an empty slot.
	assert(At(Target, 0, 2) == White && At(Target, 1, 2) == White && At(Target, 1, 3) == Green);
	assert(At(Target, 2, 2) == Red);
	// Row 3 lies below the list and is clipped; three rows overflow it, so the bar shows.
	assert(At(Target, 0, 4) == 0 && At(Target, 4, 0) == Blue);
	// Slots answer a pixel down and right of their box as retail list boxes do (#7039); the clipped row and bar are none.
	uint32_t ListId = 0;
	size_t Index = 99;
	const auto SlotAt = [&](int32_t X, int32_t Y) { return Panel.FindItemSlotAt(X, Y, ListId, Index) ? Index : 99; };
	assert(SlotAt(3, 3) == 3 && ListId == 0x500 && SlotAt(0, 0) == 0 && SlotAt(2, 1) == 0 && SlotAt(1, 2) == 0);
	assert(SlotAt(3, 2) == 1 && !Panel.FindItemSlotAt(0, 4, ListId, Index) && !Panel.FindItemSlotAt(4, 0, ListId, Index));
	AcCore::FUiRect Rect;
	assert(Panel.FindElementRect(0x501, Rect) && Rect.Left == 4 && Rect.Top == 0 && Rect.Right == 5 && Rect.Bottom == 4);
	assert(!Panel.FindElementRect(0x999, Rect));
	// Scrolling moves the grid up within its content, and the slots are found where they now draw.
	assert(Panel.ScrollItemList(0x500, 10) && Panel.GetItemListScroll(0x500) == 2 && !Panel.ScrollItemList(0x500, 1));
	assert(Panel.FindItemSlotAt(0, 3, ListId, Index) && Index == 4);
	Target = Canvas(5, 6);
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 0) == White && At(Target, 0, 2) == Red);
	assert(Panel.ScrollItemList(0x500, -100) && Panel.GetItemListScroll(0x500) == 0);

	// One row fits, and the bar hides.
	FUiPanel Short;
	Short.Build(Window, 5, 6, 5, 6);
	assert(Short.SetItemList(0x500, Slot, {{}, {}}));
	Target = Canvas(5, 6);
	Short.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 0) == Red && At(Target, 4, 0) == 0);
}

inline void PointerDrivesButtonsAndScrollbars()
{
	FResources Data;
	const auto Button = [](uint32_t Key, int32_t X, int32_t Y, std::vector<std::pair<uint32_t, uint32_t>> StateImages)
	{
		FUiLayoutElement Element = MakeElement(Key, 1, X, Y, 4, 4);
		for (const auto& [Id, Image] : StateImages)
		{
			FUiLayoutState State;
			State.Id = Id;
			State.Images.push_back({Image, 1});
			Element.States.push_back(State);
		}
		return Element;
	};
	// A one-column list of five 4 x 4 slots in a 4 x 4 view, so a line is 4 px and the content 20 px; its
	// 4 x 24 scrollbar with arrows at the ends and a 4 px thumb that rolls over (green at rest, blue
	// hovered, red pressed); a plain button (green, red pressed) and a toggle (green off, blue on).
	FUiLayoutElement Window = MakeElement(1, 3, 0, 0, 24, 24);
	FUiLayoutElement List = MakeElement(0x500, 0x10000031, 0, 0, 4, 4);
	List.BaseState.Properties = {Word(0x5F, 1), Word(0x72, 0x501)};
	FUiLayoutElement Bar = MakeElement(0x501, 0x0B, 10, 0, 4, 24);
	Bar.BaseState.Properties = {Word(0x77, 0x601), Word(0x78, 0x602)};
	FUiLayoutElement Thumb = Button(0x603, 0, 0, {{1, 0x06000002u}, {2, 0x06000003u}, {3, 0x06000001u}});
	Thumb.Id = 1;
	Thumb.BaseState.Properties = {Word(0x13, 1)};
	Bar.Children = {MakeElement(0x601, 1, 0, 0, 4, 4), MakeElement(0x602, 1, 0, 0, 4, 4), Thumb};
	FUiLayoutElement Plain = Button(0x700, 16, 0, {{1, 0x06000002u}, {3, 0x06000001u}});
	FUiLayoutElement Toggle = Button(0x701, 16, 8, {{1, 0x06000002u}, {6, 0x06000003u}});
	Toggle.BaseState.Properties = {Word(0x0B, 1)};
	Window.Children = {List, Bar, Plain, Toggle};
	FUiPanel Panel;
	Panel.Build(Window, 24, 24, 24, 24);
	assert(Panel.SetItemList(0x500, MakeElement(0x1000033A, 0x10000032, 0, 0, 4, 4), {{}, {}, {}, {}, {}}));
	const auto Color = [&](uint32_t X, uint32_t Y)
	{
		FUiCanvas Target = Canvas(24, 24);
		Panel.Draw(Target, 0, 0, Data.Get());
		return At(Target, X, Y);
	};

	// Holding the bottom arrow steps a line at once, again after 0.5 s, then every 0.125 s.
	Panel.MovePointer(11, 21);
	assert(Panel.PressPointer(0.0) == 0x602 && Panel.GetItemListScroll(0x500) == 4);
	Panel.UpdatePointer(0.4);
	assert(Panel.GetItemListScroll(0x500) == 4);
	Panel.UpdatePointer(0.5);
	assert(Panel.GetItemListScroll(0x500) == 8);
	Panel.UpdatePointer(0.6);
	Panel.UpdatePointer(0.625);
	assert(Panel.GetItemListScroll(0x500) == 12);
	assert(Panel.ReleasePointer() == 0x602);

	// At 12 of 16 the thumb sits 4 + trunc(12 * 0.75) = 13 down: hovered blue, and still blue while held
	// (a thumb never shows pressed); dragged up 6 of its 12 px of travel, the list follows to
	// trunc(16 * 0.25) = 4; far beside the bar it snaps back; released, it rests until the pointer moves.
	assert(Color(11, 14) == Green);
	Panel.MovePointer(11, 14);
	assert(Color(11, 14) == Blue);
	Panel.PressPointer(1.0);
	assert(Color(11, 14) == Blue && !Panel.HasEnabledButtonPress());
	Panel.MovePointer(11, 8);
	assert(Panel.GetItemListScroll(0x500) == 4);
	Panel.MovePointer(11 + 150, 8);
	assert(Panel.GetItemListScroll(0x500) == 12);
	Panel.MovePointer(11, 14);
	Panel.ReleasePointer();
	assert(Color(11, 14) == Green);
	Panel.MovePointer(11, 15);
	assert(Color(11, 14) == Blue);

	// The track above the thumb pages up a view; the wheel scrolls a line toward the top.
	Panel.MovePointer(11, 6);
	Panel.PressPointer(2.0);
	assert(Panel.GetItemListScroll(0x500) == 8);
	Panel.ReleasePointer();
	Panel.MovePointer(1, 1);
	assert(Panel.WheelPointer(1) && Panel.GetItemListScroll(0x500) == 4);

	// A plain button shows pressed only while pressed over it, and clicks only when released over it.
	Panel.MovePointer(17, 1);
	assert(Color(17, 1) == Green);
	Panel.PressPointer(3.0);
	assert(Color(17, 1) == Red && Panel.HasEnabledButtonPress());
	Panel.MovePointer(5, 20);
	assert(Panel.ReleasePointer() == 0 && !Panel.HasEnabledButtonPress() && Color(17, 1) == Green);
	Panel.MovePointer(17, 1);
	Panel.PressPointer(4.0);
	assert(Panel.ReleasePointer() == 0x700);
	// Ghosted by code (property 0x0D), it takes no click; cleared, it clicks again.
	assert(Panel.SetGhosted(0x700, true));
	Panel.MovePointer(17, 1);
	Panel.PressPointer(4.5);
	assert(!Panel.HasEnabledButtonPress() && Panel.ReleasePointer() == 0);
	assert(Panel.SetGhosted(0x700, false));
	Panel.MovePointer(17, 2);
	Panel.PressPointer(4.6);
	assert(Panel.ReleasePointer() == 0x700);

	// A toggle's click turns it on.
	Panel.MovePointer(17, 9);
	Panel.PressPointer(5.0);
	assert(Panel.ReleasePointer() == 0x701 && Color(17, 9) == Blue);
}

inline void ScrollsStripListsAcross()
{
	// A strip (one row, retail's max columns -1) of five 4 x 4 slots in an 8 x 4 view whose only scrollbar is
	// horizontal, as the loot window's lists: a line is a column (4 px), the content 20 px, 12 px of room. The
	// 24 x 4 bar has its arrows at the ends and a 4 px thumb, so the thumb travels 12 px.
	FUiLayoutElement Window = MakeElement(1, 3, 0, 0, 24, 24);
	FUiLayoutElement List = MakeElement(0x500, 0x10000031, 0, 0, 8, 4);
	List.BaseState.Properties = {Word(0x5F, 0xFFFFFFFFu), Word(0x71, 0x501)};
	FUiLayoutElement Bar = MakeElement(0x501, 0x0B, 0, 10, 24, 4);
	Bar.BaseState.Properties = {Word(0x7B, 1), Word(0x77, 0x601), Word(0x78, 0x602)};
	FUiLayoutElement Thumb = MakeElement(0x603, 1, 0, 0, 4, 4);
	Thumb.Id = 1;
	Thumb.BaseState.Properties = {Word(0x13, 1)};
	Bar.Children = {MakeElement(0x601, 1, 0, 0, 4, 4), MakeElement(0x602, 1, 0, 0, 4, 4), Thumb};
	Window.Children = {List, Bar};
	FUiPanel Panel;
	Panel.Build(Window, 24, 24, 24, 24);
	assert(Panel.SetItemList(0x500, MakeElement(0x1000033A, 0x10000032, 0, 0, 4, 4), {{}, {}, {}, {}, {}}));
	uint32_t ListId = 0;
	size_t Index = 99;
	assert(Panel.FindItemSlotAt(5, 1, ListId, Index) && ListId == 0x500 && Index == 1);
	assert(!Panel.FindItemSlotAt(9, 1, ListId, Index));

	// The far arrow steps a column across; the slots are found where they now draw.
	Panel.MovePointer(21, 11);
	assert(Panel.PressPointer(0.0) == 0x602 && Panel.GetItemListScroll(0x500) == 4);
	Panel.ReleasePointer();
	assert(Panel.FindItemSlotAt(1, 1, ListId, Index) && Index == 1);
	assert(Panel.ScrollItemList(0x500, 100) && Panel.GetItemListScroll(0x500) == 12);
	assert(Panel.FindItemSlotAt(5, 1, ListId, Index) && Index == 4);

	// The track before the thumb (now at the end, 16 across) pages back a view; the wheel scrolls only a list
	// with a vertical scrollbar.
	Panel.MovePointer(6, 11);
	Panel.PressPointer(1.0);
	assert(Panel.GetItemListScroll(0x500) == 4);
	Panel.ReleasePointer();
	Panel.MovePointer(1, 1);
	assert(!Panel.WheelPointer(1) && Panel.GetItemListScroll(0x500) == 4);

	// The thumb, a third along its travel, dragged 4 px across follows the pointer: trunc((4 / 12 + 4 / 12) * 12).
	Panel.MovePointer(9, 11);
	Panel.PressPointer(2.0);
	Panel.MovePointer(13, 11);
	assert(Panel.GetItemListScroll(0x500) == 8);
	Panel.ReleasePointer();

	// A strip that counts its own places (0x10000015 = -1) gets retail's empty places: to the view's width (two
	// 4 px places in 8), or, once its items overflow, one after them when it asks for that (0x10000017).
	FUiLayoutElement Counted = Window;
	Counted.Children[0].BaseState.Properties.push_back(Word(0x10000015, 0xFFFFFFFFu));
	Counted.Children[0].BaseState.Properties.push_back(Word(0x10000017, 1));
	const FUiSurface Item = Solid(White, 4, 4);
	AcCore::FUiItemSlot Held;
	Held.Icon = &Item;
	const auto Places = [&](std::vector<AcCore::FUiItemSlot> Items, std::optional<int32_t> SetPlaces = std::nullopt)
	{
		FUiPanel Strip;
		Strip.Build(Counted, 24, 24, 24, 24);
		if (SetPlaces)
		{
			assert(Strip.SetItemListPlaces(0x500, *SetPlaces));
		}
		assert(Strip.SetItemList(0x500, MakeElement(0x1000033A, 0x10000032, 0, 0, 4, 4), Items));
		Strip.ScrollItemList(0x500, 1000);
		size_t Last = 0;
		for (int32_t X = 0; X < 8; ++X)
		{
			uint32_t Found = 0;
			size_t At = 0;
			if (Strip.FindItemSlotAt(X, 1, Found, At))
			{
				Last = std::max(Last, At);
			}
		}
		return Last + 1;
	};
	assert(Places({}) == 2);
	assert(Places({Held}) == 2);
	assert(Places({Held, Held}) == 3);
	assert(Places({Held, Held, Held}) == 4);
	// A place count set at run time (a container's capacity) pads to it, past the view; 0 keeps only the items;
	// -1 is the strip's own rule again.
	assert(Places({Held}, 5) == 5);
	assert(Places({Held}, 0) == 1);
	assert(Places({Held}, -1) == 2);
}

inline void GhostsButtonsByTheirDefaultState()
{
	// Button::SetState on creation: a button's ghosting at rest follows whether its default state is 0x0D, over a ghosted
	// property (0x0D) its template carries, as the Quest Journal's buttons inherit one from their green template.
	FUiLayoutElement Template = MakeElement(7, 1, 0, 0, 0, 0);
	Template.BaseState.Properties = {Word(0x0D, 1)};
	FUiLayoutDat Templates;
	Templates.Id = 0x21000099u;
	Templates.Elements.push_back(Template);
	const FUiLayoutLookup Lookup = [&](uint32_t Id) { return Id == Templates.Id ? &Templates : nullptr; };
	FUiLayoutElement Window = MakeElement(1, 3, 0, 0, 8, 8);
	FUiLayoutElement Inherits = MakeElement(0x700, 0, 0, 0, 4, 4);
	Inherits.BaseLayout = Templates.Id;
	Inherits.BaseElement = 7;
	Inherits.DefaultState = 1;
	FUiLayoutElement InheritsGhosted = Inherits;
	InheritsGhosted.Key = InheritsGhosted.Id = 0x701;
	InheritsGhosted.X = 4;
	InheritsGhosted.DefaultState = 0x0D;
	// A button ghosted by its default state alone, as the social pages' and the Raise buttons are.
	FUiLayoutElement Ghosted = MakeElement(0x702, 1, 0, 4, 4, 4);
	Ghosted.DefaultState = 0x0D;
	Window.Children = {Inherits, InheritsGhosted, Ghosted};
	FUiLayoutElement Resolved;
	assert(AcCore::ResolveUiLayoutTree(Window, Lookup, Resolved));
	FUiPanel Panel;
	assert(Panel.Build(Resolved, 8, 8, 8, 8));
	double Time = 0.0;
	const auto Click = [&](int32_t X, int32_t Y)
	{
		Panel.MovePointer(7, 7);
		Panel.MovePointer(X, Y);
		Panel.PressPointer(Time += 1.0);
		return Panel.ReleasePointer();
	};
	assert(Click(1, 1) == 0x700);
	assert(Click(5, 1) == 0);
	assert(Click(1, 5) == 0);

	// A compound control's child ghosting writes the attribute both ways; code's SetGhosted wins over it.
	assert(Panel.SetChildGhosted(1, 0x701, false));
	assert(!Panel.SetChildGhosted(1, 0x701, false));
	assert(Click(5, 1) == 0x701);
	assert(Panel.SetChildGhosted(1, 0x700, true));
	assert(Click(1, 1) == 0);
	assert(Panel.SetGhosted(0x700, false));
	assert(Click(1, 1) == 0x700);
	assert(Panel.SetGhosted(0x702, false));
	assert(Click(1, 5) == 0x702);
}

inline void FillsTextListsLikeRetail()
{
	FResources Data;
	// A menu's pop-up list box (type 5): entries 4 x 2 stacked in one column in a 4 x 4 view, the normal entry red (state
	// 1) and the selected one green (state 6), as the list's 0x5D and 0x5E say.
	FUiLayoutElement Window = MakeElement(1, 3, 0, 0, 8, 8);
	FUiLayoutElement List = MakeElement(0x500, 5, 0, 0, 4, 4);
	List.BaseState.Properties = {Word(0x5D, 1), Word(0x5E, 6)};
	Window.Children = {List};
	FUiLayoutElement Entry = MakeElement(0x600, 3, 0, 0, 4, 2);
	FUiLayoutState Normal;
	Normal.Id = 1;
	Normal.Images.push_back({0x06000001u, 1});
	FUiLayoutState Chosen;
	Chosen.Id = 6;
	Chosen.Images.push_back({0x06000002u, 1});
	Entry.States = {Normal, Chosen};
	FUiPanel Panel;
	Panel.Build(Window, 8, 8, 8, 8);
	assert(Panel.SetTextList(0x500, Entry, {u"Armor", u"Food", u"Gems"}, 1));
	assert(!Panel.SetTextList(0x500, Entry, {}, -1));
	FUiCanvas Target = Canvas(8, 8);
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 0) == Red && At(Target, 0, 2) == Green && At(Target, 0, 4) == 0);
	// The entries are found where they draw, the third below the view only once it scrolls.
	uint32_t ListId = 0;
	size_t Index = 99;
	assert(Panel.FindItemSlotAt(1, 3, ListId, Index) && ListId == 0x500 && Index == 1);
	assert(Panel.ScrollItemList(0x500, 2) && Panel.FindItemSlotAt(1, 3, ListId, Index) && Index == 2);

	// Talk focus fills across two columns with per-entry states and no list-level row states.
	Window.Children.front().Width = 8;
	Window.Children.front().BaseState.Properties = {Word(0x5F, 2)};
	FUiLayoutState Ghosted;
	Ghosted.Id = 0x0D;
	Ghosted.Images.push_back({0x06000003u, 1});
	Entry.States.push_back(Ghosted);
	Entry.DefaultState = 1;
	FUiLayoutElement CheckedEntry = Entry;
	CheckedEntry.DefaultState = 6;
	FUiLayoutElement GhostedEntry = Entry;
	GhostedEntry.DefaultState = 0x0D;
	Panel.Build(Window, 8, 8, 8, 8);
	assert(Panel.SetLayoutList(0x500, {Entry, CheckedEntry, GhostedEntry}, -1));
	Target = Canvas(8, 8);
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 0) == Red && At(Target, 4, 0) == Green && At(Target, 0, 2) == Blue && At(Target, 4, 2) == 0);
	assert(Panel.FindItemSlotAt(5, 1, ListId, Index) && ListId == 0x500 && Index == 1);
	assert(Panel.FindItemSlotAt(1, 3, ListId, Index) && Index == 2);
}

inline void FillsLayoutListsWithMixedEntries()
{
	FResources Data;
	FUiLayoutElement Window = MakeElement(1, 3, 0, 0, 8, 8);
	Window.Children = {MakeElement(0x500, 5, 0, 0, 4, 4)};
	FUiLayoutElement Heading = MakeElement(0x600, 3, 0, 0, 4, 1);
	Heading.BaseState.Images.push_back({0x06000001u, 1});
	FUiLayoutElement Stat = MakeElement(0x601, 3, 0, 0, 4, 3);
	FUiLayoutState Chosen;
	Chosen.Id = 6;
	Chosen.Images.push_back({0x06000001u, 1});
	Stat.States = {Chosen};
	FUiLayoutElement Icon = MakeElement(0x602, 3, 1, 1, 2, 2);
	Icon.BaseState.Images.push_back({0x06000002u, 1});
	Stat.Children = {Icon};

	FUiPanel Panel;
	Panel.Build(Window, 8, 8, 8, 8);
	assert(Panel.SetLayoutList(0x500, {Heading, Stat, Heading}, -1));
	FUiCanvas Target = Canvas(8, 8);
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 0) == Red && At(Target, 0, 1) == 0 && At(Target, 1, 2) == Green);
	assert(At(Target, 0, 4) == 0);
	uint32_t ListId = 0;
	size_t Index = 99;
	assert(Panel.FindItemSlotAt(1, 3, ListId, Index) && ListId == 0x500 && Index == 1);
	assert(Panel.ScrollItemList(0x500, 1) && Panel.FindItemSlotAt(1, 0, ListId, Index) && Index == 1);

	// The stat list layout has no list-level row states. It paints the state supplied by each row.
	Stat.DefaultState = 6;
	Panel.Build(Window, 8, 8, 8, 8);
	assert(Panel.SetLayoutList(0x500, {Heading, Stat, Heading}, -1));
	FUiSurface CustomIcon = Solid(Blue, 2, 2);
	CustomIcon.Pixels[0] = 0;
	assert(!Panel.SetListRowImage(0x500, 0, 0x602, CustomIcon));
	assert(Panel.SetListRowImage(0x500, 1, 0x602, CustomIcon));
	Target = Canvas(8, 8);
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 1) == Red && At(Target, 1, 2) == Red && At(Target, 2, 2) == Blue);
	FUiRect Field{};
	assert(Panel.FindListRowFieldRect(0x500, 1, 0x602, Field) && Field.Left == 1 && Field.Top == 2);
	assert(!Panel.FindListRowFieldRect(0x500, 0, 0x602, Field));
	assert(!Panel.RevealItemListRow(0x500, 1));
	assert(Panel.RevealItemListRow(0x500, 2) && Panel.GetItemListScroll(0x500) == 1);
	assert(!Panel.RevealItemListRow(0x500, 2) && !Panel.RevealItemListRow(0x500, 3));
	assert(Panel.RevealItemListRow(0x500, 0) && Panel.GetItemListScroll(0x500) == 0);
}

inline void TilesImagesFromTheirOffset()
{
	// A red-then-green 2 x 1 image across a 4 x 1 element whose image starts one column in (offset -1): the box's
	// first column shows the image's last texel.
	FResources Data;
	FUiSurface Stripes = Solid(Red, 2, 1);
	Stripes.Pixels[1] = Green;
	Data.Images[0x06000004u] = Stripes;
	FUiLayoutElement Strip = MakeElement(1, 3, 0, 0, 4, 1);
	Strip.BaseState.Images.push_back({0x06000004u, 1});
	FUiPanel Panel;
	Panel.Build(Strip, 4, 1, 4, 1);
	FUiCanvas Target = Canvas(4, 1);
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 0) == Red && At(Target, 1, 0) == Green);
	Strip.BaseState.Properties = {Word(0x54, static_cast<uint32_t>(-1))};
	FUiPanel Shifted;
	Shifted.Build(Strip, 4, 1, 4, 1);
	Target = Canvas(4, 1);
	Shifted.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 0) == Green && At(Target, 1, 0) == Red && At(Target, 3, 0) == Red);
}

inline void DrawsRadarsLikeRetail()
{
	// A 40 x 40 radar: centre (20, 20) from its struct property, 10 pixels for a 20-metre range (half a pixel a metre),
	// a 4 x 3 north token at (18, 0).
	FResources Data;
	FUiLayoutElement Radar = MakeElement(1, 0x10000010u, 0, 0, 40, 40);
	FUiLayoutProperty Center;
	Center.Name = 0x1000002E;
	Center.Type = EUiPropertyType::Struct;
	Center.Members = {{0x1000002F, 20}, {0x10000030, 20}};
	Radar.BaseState.Properties = {Word(0x1000002D, 10), Center, Word(0x10000031, 2)};
	FUiLayoutElement North = MakeElement(2, 3, 18, 0, 4, 3);
	North.BaseState.Images.push_back({0x06000003u, 1});
	Radar.Children.push_back(North);
	FUiPanel Panel;
	Panel.Build(Radar, 40, 40, 40, 40);
	AcCore::FUiRadarView View;
	View.RangeMeters = 20.0f;
	View.HeadingDegrees = 90.0f;
	// Ahead and right: a plus at (20 + 4, 20 - 6); 5 m below: darker; out of range (past 19 m): left out; selected; an
	// unknown shape at (14, 14) draws as the plus.
	View.Contacts = {{8.0f, 12.0f, 0.0f, 4, 1.0f, 0.0f, 0.0f, false}, {-8.0f, 0.0f, -5.0f, 1, 1.0f, 1.0f, 1.0f, false},
		{0.0f, 19.5f, 0.0f, 4, 1.0f, 1.0f, 1.0f, false}, {0.0f, -10.0f, 0.0f, 1, 0.0f, 0.0f, 1.0f, true},
		{-12.0f, 12.0f, 0.0f, 99, 1.0f, 1.0f, 1.0f, false}};
	assert(Panel.SetRadarView(1, View));
	FUiCanvas Target = Canvas(40, 40);
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 24, 14) == Red && At(Target, 23, 14) == Red && At(Target, 24, 13) == Red && At(Target, 23, 13) == 0);
	assert(At(Target, 16, 20) == 0xFFA5A5A5u);
	assert(At(Target, 20, 10) == 0);
	assert(At(Target, 14, 14) == 0xFFFFFFFFu && At(Target, 13, 14) == 0xFFFFFFFFu && At(Target, 14, 15) == 0xFFFFFFFFu &&
		At(Target, 13, 13) == 0);
	// The selected blip at (20, 25) carries a cornerless 7 x 7 outline in its own colour.
	assert(At(Target, 20, 25) == Blue && At(Target, 18, 28) == Blue && At(Target, 23, 25) == Blue && At(Target, 23, 28) == 0);
	// The player: a green plus five across at the centre.
	assert(At(Target, 20, 20) == Green && At(Target, 18, 20) == Green && At(Target, 20, 22) == Green && At(Target, 21, 21) == 0);
	// Facing east, north lies to the left: the token's box centre (19.5, 1) is 19.0066 out, so its corner moves to
	// (trunc(-19.0066 + 20 - 2), trunc(20 - 1.5)) = (-1, 18), clipped at the radar's edge.
	assert(At(Target, 0, 18) == Blue && At(Target, 2, 20) == Blue && At(Target, 3, 19) == 0 && At(Target, 19, 0) == 0);
	// The pointer finds the nearest blip within six pixels.
	size_t Found = 99;
	assert(Panel.FindRadarContactAt(25, 15, Found) && Found == 0);
	assert(!Panel.FindRadarContactAt(30, 30, Found));

	View.bBlank = true;
	assert(Panel.SetRadarView(1, View));
	FUiCanvas Blanked = Canvas(40, 40);
	Panel.Draw(Blanked, 0, 0, Data.Get());
	assert(At(Blanked, 24, 14) == 0 && At(Blanked, 20, 25) == 0 && At(Blanked, 20, 20) == Green);
	assert(!Panel.FindRadarContactAt(25, 15, Found));
	View.bBlank = false;
	assert(Panel.SetRadarView(1, View));
	assert(Panel.FindRadarContactAt(25, 15, Found) && Found == 0);
}
