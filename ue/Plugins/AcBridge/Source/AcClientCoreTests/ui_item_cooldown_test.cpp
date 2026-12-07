#include "AcCore/AcUiArt.h"
#include "AcCore/AcUiLayoutDat.h"
#include "AcCore/AcUiPanel.h"

#include <cassert>
#include <cstdint>

// An item slot's cooldown overlay (UIElement_UIItem::UpdateCooldownDisplay, re/wire/ui-item-cooldowns.md): one of ten
// overlays for the slot's stage, 10% to 90% for stages 1 to 9 and 100% for 10 and up, only in a slot with a
// structure bar and only while it holds an item.

using AcCore::EUiPropertyType;
using AcCore::FUiLayoutElement;
using AcCore::FUiLayoutProperty;
using AcCore::FUiPanel;
using AcCore::FUiRect;

static constexpr uint32_t FirstOverlay = 0x1000054F;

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

// The slot template: its icon, and (when asked) its structure bar and the ten overlays.
static FUiLayoutElement MakeSlot(bool bStructureBar)
{
	FUiLayoutElement Slot = MakeElement(0x1000033A, 0x10000032, 0, 0, 4, 4);
	Slot.Children.push_back(MakeElement(0x1000033B, 3, 0, 0, 4, 4));
	if (bStructureBar)
	{
		Slot.Children.push_back(MakeElement(0x10000348, 3, 0, 3, 4, 1));
		for (uint32_t Index = 0; Index < 10; ++Index)
		{
			Slot.Children.push_back(MakeElement(FirstOverlay + Index, 3, 0, 0, 4, 4));
		}
	}
	return Slot;
}

// The one overlay shown, as its stage (1 to 10), or 0 for none.
static int32_t ShownOverlay(const FUiPanel& Panel)
{
	int32_t Shown = 0;
	for (uint32_t Index = 0; Index < 10; ++Index)
	{
		FUiRect Rect;
		if (Panel.FindElementRect(FirstOverlay + Index, Rect))
		{
			assert(Shown == 0);
			Shown = static_cast<int32_t>(Index) + 1;
		}
	}
	return Shown;
}

static void ShowsTheStagesOverlay()
{
	FUiLayoutElement Window = MakeElement(1, 3, 0, 0, 8, 8);
	FUiLayoutElement List = MakeElement(0x500, 0x10000031, 0, 0, 4, 4);
	List.BaseState.Properties = {Word(0x5F, 1), Word(0x5C, 1)};
	Window.Children = {List};
	const FUiLayoutElement Slot = MakeSlot(true);
	const AcCore::FUiSurface Icon;
	// A window filled once per case, as each new set of slots builds the window again.
	const auto Fill = [&](const AcCore::FUiItemSlot& Item)
	{
		FUiPanel Panel;
		assert(Panel.Build(Window, 8, 8, 8, 8));
		assert(Panel.SetItemList(0x500, Slot, {Item}));
		return ShownOverlay(Panel);
	};
	const auto Stage = [&](int32_t CooldownStage)
	{
		AcCore::FUiItemSlot Item;
		Item.Icon = &Icon;
		Item.CooldownStage = CooldownStage;
		return Fill(Item);
	};
	assert(Stage(0) == 0);
	assert(Stage(1) == 1);
	assert(Stage(5) == 5);
	assert(Stage(9) == 9);
	// Stage 10 and the 11 a cooldown's first instant gives both show the 100% overlay.
	assert(Stage(10) == 10);
	assert(Stage(11) == 10);
	// An empty place shows none, whatever its stage.
	AcCore::FUiItemSlot Empty;
	Empty.CooldownStage = 4;
	assert(Fill(Empty) == 0);
}

static void NeedsAStructureBar()
{
	FUiLayoutElement Window = MakeElement(1, 3, 0, 0, 8, 8);
	FUiLayoutElement List = MakeElement(0x500, 0x10000031, 0, 0, 4, 4);
	List.BaseState.Properties = {Word(0x5F, 1), Word(0x5C, 1)};
	Window.Children = {List};
	// Overlays without a structure bar: retail's UpdateCooldownDisplay returns before touching them.
	FUiLayoutElement Slot = MakeSlot(false);
	for (uint32_t Index = 0; Index < 10; ++Index)
	{
		FUiLayoutElement Overlay = MakeElement(FirstOverlay + Index, 3, 0, 0, 4, 4);
		Overlay.BaseState.IncorporationFlags = 0x1E;
		Slot.Children.push_back(Overlay);
	}
	FUiPanel Panel;
	assert(Panel.Build(Window, 8, 8, 8, 8));
	const AcCore::FUiSurface Icon;
	AcCore::FUiItemSlot Item;
	Item.Icon = &Icon;
	Item.CooldownStage = 4;
	assert(Panel.SetItemList(0x500, Slot, {Item}));
	FUiRect Rect;
	// The template's own visibility stands: here every overlay was laid out shown and stays so.
	assert(Panel.FindElementRect(FirstOverlay + 3, Rect) && Panel.FindElementRect(FirstOverlay, Rect));
}

int main()
{
	ShowsTheStagesOverlay();
	NeedsAStructureBar();
	return 0;
}
