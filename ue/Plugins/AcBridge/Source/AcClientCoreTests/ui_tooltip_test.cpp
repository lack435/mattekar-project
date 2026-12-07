#include "AcCore/AcUiArt.h"
#include "AcCore/AcUiCanvas.h"
#include "AcCore/AcUiLayoutDat.h"
#include "AcCore/AcUiPanel.h"

#include <cassert>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// Retail's tooltip under the pointer (re/wire/ui-tooltips.md): code's text over the layout's StringInfo 0x49, the
// template an element names (0x47 / 0x48) or the standard one, its hover delay (0x50), and an item slot's own text;
// a button inside another button, and children created from a template (gmMapUI's markers and town notes).

using AcCore::EUiPropertyType;
using AcCore::FUiLayoutElement;
using AcCore::FUiLayoutProperty;
using AcCore::FUiLayoutState;
using AcCore::FUiPanel;
using AcCore::FUiPanelResources;

static FUiLayoutElement MakeElement(uint32_t Key, uint32_t Type, int32_t X, int32_t Y, int32_t Width, int32_t Height)
{
	FUiLayoutElement Element;
	Element.Key = Key;
	Element.Id = Key;
	Element.Type = Type;
	Element.X = X;
	Element.Y = Y;
	Element.Width = Width;
	Element.Height = Height;
	Element.BaseState.IncorporationFlags = 0x1E;
	Element.Edges = {1, 1, 1, 1};
	return Element;
}

static FUiLayoutProperty Word(uint32_t Name, uint32_t Value)
{
	FUiLayoutProperty Property;
	Property.Name = Name;
	Property.Type = EUiPropertyType::Integer;
	Property.Word = Value;
	return Property;
}

static FUiLayoutProperty TooltipText(uint32_t StringId, uint32_t Table, const std::u16string& Inline = {})
{
	FUiLayoutProperty Property;
	Property.Name = 0x49;
	Property.Type = EUiPropertyType::StringInfo;
	Property.StringId = StringId;
	Property.TableId = Table;
	Property.InlineText = Inline;
	return Property;
}

static void FindsTooltipsUnderThePointer()
{
	FUiPanelResources Resources;
	Resources.FindString = [](uint32_t StringId, uint32_t Table)
	{
		return StringId == 5 && Table == 0x23000001u ? std::u16string(u"Use") : std::u16string();
	};
	// A button naming its own template and a table string, a label with inline text and a hover delay, an item list
	// with its own text, and a hidden element with text, side by side in a 20 x 10 window with no text of its own.
	FUiLayoutElement Window = MakeElement(1, 3, 0, 0, 20, 10);
	FUiLayoutElement Button = MakeElement(0x10, 1, 0, 0, 4, 4);
	Button.BaseState.Properties = {TooltipText(5, 0x23000001u), Word(0x47, 0x10000400u), Word(0x48, 0x21000099u)};
	FUiLayoutElement Label = MakeElement(0x11, 0x0C, 5, 0, 4, 4);
	FUiLayoutProperty Delay;
	Delay.Name = 0x50;
	Delay.Type = EUiPropertyType::Float;
	Delay.Float = 0.5f;
	Label.BaseState.Properties = {TooltipText(0, 0, u"Health"), Delay};
	FUiLayoutElement List = MakeElement(0x500, 0x10000031, 10, 0, 4, 2);
	List.BaseState.Properties = {Word(0x5F, 2), Word(0x5C, 1), TooltipText(0, 0, u"List")};
	FUiLayoutElement Hidden = MakeElement(0x12, 3, 15, 0, 4, 4);
	Hidden.BaseState.Properties = {TooltipText(0, 0, u"Hidden")};
	Window.Children = {Button, Label, List, Hidden};
	const FUiLayoutElement Slot = MakeElement(0x1000033A, 0x10000032, 0, 0, 2, 2);
	FUiPanel Panel;
	assert(Panel.Build(Window, 20, 10, 20, 10));
	AcCore::FUiItemSlot Stack;
	Stack.Tooltip = u"5 Pyreals";
	assert(Panel.SetItemList(0x500, Slot, {Stack, {}}));
	assert(Panel.SetVisible(0x12, false));

	AcCore::FUiTooltip Tooltip;
	assert(!Panel.FindPointerTooltip(Resources, Tooltip));
	// The button's table text in the template it names.
	Panel.MovePointer(1, 1);
	assert(Panel.FindPointerTooltip(Resources, Tooltip));
	assert(Tooltip.Text == u"Use" && Tooltip.TemplateLayoutId == 0x21000099u && Tooltip.TemplateElementId == 0x10000400u);
	assert(Tooltip.OwnerElementId == 0x10 && Tooltip.OwnerBox.Left == 0 && Tooltip.OwnerBox.Right == 4);
	assert(!Tooltip.HoverDelay);
	// Code's text wins over the layout's, and clearing it brings the layout's back.
	assert(Panel.SetTooltip(0x10, u"Use the selected item"));
	assert(Panel.FindPointerTooltip(Resources, Tooltip) && Tooltip.Text == u"Use the selected item");
	assert(Panel.SetTooltip(0x10, u"") && Panel.FindPointerTooltip(Resources, Tooltip) && Tooltip.Text == u"Use");
	assert(!Panel.SetTooltip(0x999, u"None"));
	// The label's inline text in the standard template, with its own delay.
	Panel.MovePointer(6, 1);
	assert(Panel.FindPointerTooltip(Resources, Tooltip) && Tooltip.Text == u"Health");
	assert(Tooltip.TemplateLayoutId == AcCore::UiTooltipLayoutId && Tooltip.TemplateElementId == AcCore::UiTooltipRootId);
	assert(Tooltip.HoverDelay && *Tooltip.HoverDelay == 0.5f);
	// A slot's own text over its list's; an empty slot shows the list's.
	Panel.MovePointer(11, 1);
	assert(Panel.FindPointerTooltip(Resources, Tooltip) && Tooltip.Text == u"5 Pyreals");
	assert(Tooltip.OwnerElementId == 0x1000033A && Tooltip.OwnerBox.Left == 10 && Tooltip.OwnerBox.Right == 12);
	Panel.MovePointer(13, 1);
	assert(Panel.FindPointerTooltip(Resources, Tooltip) && Tooltip.Text == u"List" && Tooltip.OwnerElementId == 0x500);
	// Nothing with text under the pointer (the window itself, a hidden element), or the pointer gone: none.
	Panel.MovePointer(6, 8);
	assert(!Panel.FindPointerTooltip(Resources, Tooltip));
	Panel.MovePointer(16, 1);
	assert(!Panel.FindPointerTooltip(Resources, Tooltip));
	Panel.MovePointer(1, 1);
	Panel.LeavePointer();
	assert(!Panel.FindPointerTooltip(Resources, Tooltip));
}

static FUiLayoutState MakeState(uint32_t Id, bool bPassToChildren, std::vector<FUiLayoutProperty> Properties)
{
	FUiLayoutState State;
	State.Id = Id;
	State.bPassToChildren = bPassToChildren;
	State.Properties = std::move(Properties);
	return State;
}

// gmMapUI's markers and notes: a rollover button, hidden by its base, with an outline child that its hover state (2,
// passed to children) shows and its rest state (1) hides.
static FUiLayoutElement MakeHotSpot(uint32_t Key, int32_t Width, int32_t Height, bool bHiddenByBase)
{
	FUiLayoutElement Spot = MakeElement(Key, 1, 0, 0, Width, Height);
	Spot.Edges = {0, 0, 0, 0};
	Spot.BaseState.Properties = {Word(0x13, 1)};
	if (bHiddenByBase)
	{
		Spot.BaseState.Properties.push_back(Word(0x3B, 1));
	}
	Spot.States = {MakeState(1, true, {}), MakeState(2, true, {})};
	FUiLayoutElement Outline = MakeElement(0x40, 3, 0, 0, Width, Height);
	Outline.States = {MakeState(1, false, {Word(0x3B, 1)}), MakeState(2, false, {Word(0x3B, 0)})};
	FUiLayoutElement RightEdge = MakeElement(0x41, 3, Width - 1, 0, 1, Height);
	RightEdge.Edges = {2, 1, 1, 1};
	RightEdge.BaseState.Images.push_back({0x06000001u, 1});
	Outline.Children = {RightEdge};
	Spot.Children = {Outline};
	return Spot;
}

static void FindsNestedButtonsUnderThePointer()
{
	// The map's house marker: a button inside the map's button, hidden by its layout and shown by code. Hovering it
	// takes its hover state, which must leave it shown (UIElement::SetState applies only the properties that change).
	FUiLayoutElement Window = MakeElement(1, 3, 0, 0, 24, 24);
	FUiLayoutElement Map = MakeElement(0x10, 1, 2, 2, 20, 20);
	FUiLayoutElement House = MakeHotSpot(0x11, 4, 4, true);
	House.BaseState.Properties.push_back(TooltipText(0, 0, u"Your House"));
	Map.Children = {House};
	Window.Children = {Map};
	FUiPanel Panel;
	assert(Panel.Build(Window, 24, 24, 24, 24));
	AcCore::FUiRect Rect;
	assert(!Panel.FindElementRect(0x11, Rect));
	assert(Panel.SetVisible(0x11, true) && Panel.MoveElementTo(0x11, 8, 8));
	assert(!Panel.FindElementRect(0x40, Rect));

	const FUiPanelResources Resources;
	AcCore::FUiTooltip Tooltip;
	Panel.MovePointer(11, 11);
	assert(Panel.FindElementRect(0x11, Rect) && Rect.Left == 10 && Rect.Top == 10);
	assert(Panel.FindElementRect(0x40, Rect) && Rect.Left == 10 && Rect.Right == 14);
	assert(Panel.FindPointerTooltip(Resources, Tooltip) && Tooltip.Text == u"Your House" && Tooltip.OwnerElementId == 0x11);
	// A second move over it still finds it (the hover hid it once, and the map took the pointer).
	Panel.MovePointer(12, 11);
	assert(Panel.FindPointerTooltip(Resources, Tooltip) && Tooltip.OwnerElementId == 0x11);
	assert(Panel.PressPointer(0.0) == 0x11 && Panel.ReleasePointer() == 0x11);
	// Beside it the outer button takes the press, and the marker's outline hides as it is left.
	Panel.MovePointer(4, 4);
	assert(!Panel.FindElementRect(0x40, Rect) && Panel.FindElementRect(0x11, Rect));
	assert(!Panel.FindPointerTooltip(Resources, Tooltip));
	assert(Panel.PressPointer(1.0) == 0x10 && Panel.ReleasePointer() == 0x10);
	// A state whose own hidden property differs still shows or hides the element.
	assert(Panel.SetState(0x40, 2) && Panel.FindElementRect(0x40, Rect));
	assert(Panel.SetState(0x40, 1) && !Panel.FindElementRect(0x40, Rect));
}

static void CreatesChildrenFromTemplates()
{
	// gmMapUI's town notes: one 10 x 10 template, created under the map's button at each town's box, each with its own
	// name as its tooltip.
	FUiLayoutElement Window = MakeElement(1, 3, 0, 0, 24, 24);
	FUiLayoutElement Map = MakeElement(0x10, 1, 2, 2, 20, 20);
	Window.Children = {Map};
	const FUiLayoutElement Note = MakeHotSpot(0x20, 10, 10, false);
	FUiPanel Panel;
	assert(Panel.Build(Window, 24, 24, 24, 24));
	assert(Panel.AddTemplateChild(0x10, Note, 0x30, 1, 1, 6, 5));
	assert(Panel.AddTemplateChild(0x10, Note, 0x31, 12, 12, 4, 4));
	assert(!Panel.AddTemplateChild(0x10, Note, 0x31, 0, 0, 4, 4));
	assert(!Panel.AddTemplateChild(0x999, Note, 0x32, 0, 0, 4, 4));
	assert(!Panel.AddTemplateChild(0x10, Note, 0x32, 0, 0, 0, 4));
	assert(Panel.SetTooltip(0x30, u"Holtburg") && Panel.SetTooltip(0x31, u"Yaraq"));
	AcCore::FUiRect Rect;
	assert(Panel.FindElementRect(0x30, Rect) && Rect.Left == 3 && Rect.Top == 3 && Rect.Right == 9 && Rect.Bottom == 8);

	FUiPanelResources Resources;
	AcCore::FUiSurface Red;
	Red.Width = 1;
	Red.Height = 1;
	Red.Format = 21;
	Red.Pixels = {0xFFFF0000u};
	Resources.FindImage = [&Red](uint32_t Id) { return Id == 0x06000001u ? &Red : nullptr; };
	const auto Draw = [&]()
	{
		AcCore::FUiCanvas Canvas;
		Canvas.Width = 24;
		Canvas.Height = 24;
		Canvas.Pixels.assign(24 * 24, 0u);
		Panel.Draw(Canvas, 0, 0, Resources);
		return Canvas;
	};
	// At rest a note shows nothing; hovered, its outline (re-anchored to its size) and its name.
	assert(Draw().Pixels[4 * 24 + 8] == 0u);
	AcCore::FUiTooltip Tooltip;
	Panel.MovePointer(4, 4);
	assert(Panel.FindPointerTooltip(Resources, Tooltip) && Tooltip.Text == u"Holtburg" && Tooltip.OwnerElementId == 0x30);
	assert(Tooltip.OwnerBox.Left == 3 && Tooltip.OwnerBox.Right == 9);
	assert(Panel.FindElementRect(0x41, Rect) && Rect.Left == 8 && Rect.Top == 3 && Rect.Bottom == 8);
	assert(Draw().Pixels[4 * 24 + 8] == 0xFFFF0000u);
	assert(Panel.PressPointer(0.0) == 0x30 && Panel.ReleasePointer() == 0x30);
	Panel.MovePointer(15, 15);
	assert(Panel.FindPointerTooltip(Resources, Tooltip) && Tooltip.Text == u"Yaraq");
	assert(Draw().Pixels[4 * 24 + 8] == 0u);
	// The parent re-anchoring (a window resize) keeps a created child where it was created.
	assert(Panel.ResizeRoot(30, 30));
	assert(Panel.FindElementRect(0x30, Rect) && Rect.Left == 3 && Rect.Top == 3 && Rect.Right == 9 && Rect.Bottom == 8);
}

int main()
{
	FindsTooltipsUnderThePointer();
	FindsNestedButtonsUnderThePointer();
	CreatesChildrenFromTemplates();
	return 0;
}
