#include "AcCore/AcUiPanel.h"

#include <cassert>
#include <cstdint>
#include <vector>

static AcCore::FUiLayoutElement Element(uint32_t Id, uint32_t Type, int32_t X, int32_t Width)
{
	AcCore::FUiLayoutElement Out;
	Out.Key = Id;
	Out.Id = Id;
	Out.Type = Type;
	Out.X = X;
	Out.Y = 0;
	Out.Width = Width;
	Out.Height = 4;
	Out.BaseState.IncorporationFlags = 0x1E;
	Out.Edges = {1, 1, 1, 1};
	return Out;
}

int main()
{
	using namespace AcCore;
	// One opaque two-pixel glyph, with a four-pixel line height.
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
	Put(1, 4);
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
	FUiFont Font;
	assert(DecodeUiFont(Record.data(), Record.size(), Font));
	FUiSurface Atlas;
	Atlas.Kind = EUiSurfaceKind::Alpha;
	Atlas.Width = Atlas.Height = 2;
	Atlas.Alpha.assign(4, 0xFF);
	FUiPanelResources Resources;
	Resources.FindFont = [&](uint32_t) { return &Font; };
	Resources.FindAtlases = [&](const FUiFont&) { return FUiFontAtlases{&Atlas, nullptr}; };

	FUiLayoutElement Root = Element(1, 3, 0, 12);
	FUiLayoutElement First = Element(2, 3, 0, 6);
	FUiLayoutElement Second = Element(3, 3, 6, 6);
	First.Children.push_back(Element(4, 0x0C, 0, 6));
	Second.Children = First.Children;
	Root.Children = {First, Second};
	FUiPanel Panel;
	assert(Panel.Build(Root, 12, 4, 12, 4));
	assert(Panel.SetChildText(2, 4, u"A?AA"));
	assert(Panel.SetChildTextColors(2, 4, {{2, 1, 0xFFFF0000u}}));
	assert(Panel.SetChildText(3, 4, u"AA"));
	assert(Panel.SetChildTextColors(3, 4, {{0, 2, 0xFF00FF00u}}));
	const auto Draw = [&]()
	{
		FUiCanvas Canvas{12, 4, std::vector<uint32_t>(48, 0)};
		Panel.Draw(Canvas, 0, 0, Resources);
		return Canvas;
	};
	FUiCanvas Canvas = Draw();
	assert(Canvas.Pixels[0] == 0xFFFFFFFFu && Canvas.Pixels[2] == 0xFFFF0000u);
	assert(Canvas.Pixels[4] == 0xFFFFFFFFu && Canvas.Pixels[6] == 0xFF00FF00u);
	assert(Panel.SetText(4, u"A?AA"));
	Canvas = Draw();
	assert(Canvas.Pixels[2] == 0xFFFF0000u);
	// Repeated child ids are scoped to their own footer, for color and visibility.
	assert(Panel.SetChildVisible(3, 4, false));
	Canvas = Draw();
	assert(Canvas.Pixels[2] == 0xFFFF0000u && Canvas.Pixels[6] == 0);
	assert(Panel.SetChildVisible(3, 4, true));
	assert(Panel.SetChildText(3, 4, u"AA"));
	Canvas = Draw();
	assert(Canvas.Pixels[6] == 0xFF00FF00u);
	// Text and ranges are independent. Clearing a range is explicit, even for unchanged text.
	assert(Panel.SetChildText(2, 4, u"A?AA"));
	assert(Panel.SetChildTextColors(2, 4, {}));
	Canvas = Draw();
	assert(Canvas.Pixels[2] == 0xFFFFFFFFu && Canvas.Pixels[6] == 0xFF00FF00u);
	assert(!Panel.SetChildTextColors(99, 4, {}));
	assert(!Panel.SetChildVisible(2, 99, true));
	// The trained-skill footer and its meter share an id; a meter edit must choose type 7.
	FUiLayoutElement Group = Element(9, 3, 0, 4);
	FUiLayoutElement Meter = Element(9, 7, 0, 4);
	FUiLayoutElement Fill = Element(2, 3, 0, 4);
	Fill.BaseState.Images.push_back({0x06000001u, 1});
	Meter.Children.push_back(Fill);
	Group.Children.push_back(Meter);
	FUiSurface Green;
	Green.Kind = EUiSurfaceKind::Pixels;
	Green.Width = Green.Height = 1;
	Green.Pixels.assign(1, 0xFF00FF00u);
	Resources.FindImage = [&](uint32_t) { return &Green; };
	assert(Panel.Build(Group, 4, 4, 4, 4));
	assert(Panel.SetMeterValue(9, 0.5f));
	Canvas = Draw();
	assert(Canvas.Pixels[0] == 0xFF00FF00u && Canvas.Pixels[2] == 0);
	// A progress meter may overlap a sibling label inherited from the plain footer.
	Group.Children.insert(Group.Children.begin(), Element(4, 0x0C, 0, 4));
	assert(Panel.Build(Group, 4, 4, 4, 4));
	assert(Panel.SetChildText(9, 4, u"AA"));
	assert(Panel.SetMeterValue(9, 1.0f));
	Canvas = Draw();
	assert(Canvas.Pixels[0] == 0xFF00FF00u);
	assert(Panel.SetChildZLevel(9, 9, 1));
	Canvas = Draw();
	assert(Canvas.Pixels[0] == 0xFFFFFFFFu && Canvas.Pixels[2] == 0xFFFFFFFFu);
	assert(!Panel.SetChildZLevel(9, 99, 1));
}
