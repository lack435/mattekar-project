#include "AcCore/AcUiArt.h"
#include "AcCore/AcUiDialog.h"
#include "AcCore/AcUiLayoutDat.h"
#include "AcCore/AcUiPanel.h"

#include <cassert>
#include <cstdint>
#include <vector>

using AcCore::EUiPropertyType;
using AcCore::EUiSurfaceKind;
using AcCore::FUiFont;
using AcCore::FUiFontAtlases;
using AcCore::FUiLayoutElement;
using AcCore::FUiLayoutProperty;
using AcCore::FUiPanel;
using AcCore::FUiPanelResources;
using AcCore::FUiRect;
using AcCore::FUiSurface;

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

// A font of a 2 x 2 'A' and a 2 x 2 space, 4 high (as ui_panel_test's chat log font).
static void MakeFont(FUiFont& Font, FUiSurface& Atlas)
{
	std::vector<uint8_t> Record;
	const auto Put = [&](uint32_t Value, unsigned Bytes)
	{
		for (unsigned Index = 0; Index < Bytes; ++Index)
		{
			Record.push_back(static_cast<uint8_t>(Value >> (8 * Index)));
		}
	};
	Put(0x40000002u, 4);
	Put(4, 4);
	Put(2, 4);
	Put(2, 4);
	Put(' ', 2);
	Put(2, 2);
	Put(0, 2);
	Put(2, 1);
	Put(2, 1);
	Put(0, 3);
	Put('A', 2);
	Put(0, 2);
	Put(0, 2);
	Put(2, 1);
	Put(2, 1);
	Put(0, 3);
	Put(0, 4);
	Put(0, 4);
	Put(0, 4);
	Put(0x06000010u, 4);
	Put(0, 4);
	assert(AcCore::DecodeUiFont(Record.data(), Record.size(), Font));
	Atlas.Kind = EUiSurfaceKind::Alpha;
	Atlas.Width = 4;
	Atlas.Height = 2;
	Atlas.Alpha = {0xFF, 0xFF, 0, 0, 0xFF, 0xFF, 0, 0};
}

// A dialog as the templates are built (re/wire/ui-dialogs.md), scaled down: an 80 x 60 root, a 20 x 12 box (at most 30
// high) and an 18 x 4 text that stretches with the box.
static bool BuildDialog(FUiPanel& Panel)
{
	FUiLayoutElement Root = MakeElement(AcCore::UiConfirmationDialogRoot, 0x13, 0, 0, 80, 60);
	FUiLayoutElement Box = MakeElement(AcCore::UiDialogBox, 3, 0, 0, 20, 12);
	Box.Edges = {0, 0, 0, 0};
	Box.BaseState.Properties = {Word(0x3C, 30)};
	FUiLayoutElement Text = MakeElement(AcCore::UiDialogText, 0x0C, 1, 1, 18, 4);
	Box.Children = {Text};
	Root.Children = {Box};
	return Panel.Build(Root, 80, 60, 80, 60);
}

static void SizesAndCentresDialogsLikeRetail()
{
	FUiFont Font;
	FUiSurface Atlas;
	MakeFont(Font, Atlas);
	FUiPanelResources Resources;
	Resources.FindFont = [&Font](uint32_t) -> const FUiFont* { return &Font; };
	Resources.FindAtlases = [&Atlas](const FUiFont&) { return FUiFontAtlases{&Atlas, nullptr}; };

	// Text that fits on the text element's one line: the box keeps its size and stands at the root's centre.
	FUiPanel Short;
	assert(BuildDialog(Short));
	assert(AcCore::SetUiDialogText(Short, u"AA AA", Resources));
	FUiRect Box;
	assert(Short.FindElementRect(AcCore::UiDialogBox, Box));
	assert(Box.Left == 30 && Box.Top == 24 && Box.Right == 50 && Box.Bottom == 36);

	// Two lines (three words of 4 to an 18-pixel line): the box grows by the 4 pixels the text exceeds its element,
	// then centres again; the text stretches with it.
	FUiPanel TwoLines;
	assert(BuildDialog(TwoLines));
	assert(AcCore::SetUiDialogText(TwoLines, u"AA AA AA AA AA AA", Resources));
	assert(TwoLines.GetTextScrollHeight(AcCore::UiDialogText) == 8);
	assert(TwoLines.FindElementRect(AcCore::UiDialogBox, Box));
	assert(Box.Left == 30 && Box.Top == 22 && Box.Right == 50 && Box.Bottom == 38);
	FUiRect Text;
	assert(TwoLines.FindElementRect(AcCore::UiDialogText, Text) && Text.Bottom - Text.Top == 8);

	// Six lines would make it 32 high: the box's own limit holds it to 30.
	FUiPanel Long;
	assert(BuildDialog(Long));
	assert(AcCore::SetUiDialogText(Long, u"AA AA AA AA AA AA AA AA AA AA AA AA AA AA AA AA AA AA", Resources));
	assert(Long.FindElementRect(AcCore::UiDialogBox, Box) && Box.Bottom - Box.Top == 30 && Box.Top == 15);

	// A panel without a dialog's box is not a dialog.
	FUiPanel Plain;
	FUiLayoutElement Lone = MakeElement(1, 3, 0, 0, 10, 10);
	assert(Plain.Build(Lone, 10, 10, 10, 10));
	assert(!AcCore::SetUiDialogText(Plain, u"AA", Resources));
}

int main()
{
	SizesAndCentresDialogsLikeRetail();
	return 0;
}
