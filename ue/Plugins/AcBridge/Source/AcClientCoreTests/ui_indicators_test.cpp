#include "AcCore/AcUiPanel.h"

#include <cassert>
#include <cstdint>
#include <cstdio>

static AcCore::FUiLayoutElement Element(uint32_t Id, uint32_t Type, int32_t Width)
{
	AcCore::FUiLayoutElement Result;
	Result.Key = Result.Id = Id;
	Result.Type = Type;
	Result.Width = Width;
	Result.Height = 1;
	Result.Edges = {1, 1, 1, 1};
	Result.BaseState.IncorporationFlags = 0x1E;
	return Result;
}

static AcCore::FUiLayoutState State(uint32_t Id, uint32_t Image)
{
	AcCore::FUiLayoutState Result;
	Result.Id = Id;
	Result.bPassToChildren = true;
	if (Image)
	{
		Result.Images.push_back({Image, 1});
	}
	return Result;
}

static void IndicatorTakesPointer(uint32_t Type)
{
	// The live status is a two-pixel image; the pressed child covers its first pixel. Empty pointer states retain
	// status media, as retail's descriptors do. A status refresh during a press must keep that child pressed.
	AcCore::FUiLayoutElement Root = Element(1, Type, 2);
	Root.DefaultState = 1;
	Root.BaseState.bPassToChildren = true;
	Root.States = {State(1, 1), State(3, 0), State(0x0D, 3), State(0x11, 1), State(0x12, 2)};
	AcCore::FUiLayoutElement Overlay = Element(2, 3, 1);
	Overlay.BaseState.Images.push_back({0, 1});
	Overlay.States = {State(3, 4)};
	Root.Children = {Overlay};
	AcCore::FUiSurface Images[4];
	const uint32_t Colors[] = {0xFF00FF00, 0xFFFFFF00, 0xFF555555, 0xFFFFFFFF};
	for (size_t Index = 0; Index < 4; ++Index)
	{
		Images[Index].Width = Images[Index].Height = 1;
		Images[Index].Format = 21;
		Images[Index].Pixels = {Colors[Index]};
	}
	AcCore::FUiPanelResources Resources;
	Resources.FindImage = [&](uint32_t Id) { return Id >= 1 && Id <= 4 ? &Images[Id - 1] : nullptr; };
	AcCore::FUiPanel Panel;
	assert(Panel.Build(Root, 2, 1, 2, 1));
	const auto Draw = [&]()
	{
		AcCore::FUiCanvas Canvas;
		Canvas.Width = 2;
		Canvas.Height = 1;
		Canvas.Pixels.assign(2, 0);
		Panel.Draw(Canvas, 0, 0, Resources);
		return Canvas.Pixels;
	};
	Panel.SetState(1, 0x11);
	Panel.MovePointer(0, 0);
	assert(Draw()[0] == Colors[0]); // No rollover art in the stock indicator descriptors.
	assert(Panel.PressPointer(0.0) == 1);
	assert(Draw()[0] == Colors[3] && Draw()[1] == Colors[0]);
	Panel.SetState(1, 0x12);
	assert(Draw()[0] == Colors[3] && Draw()[1] == Colors[1]);
	assert(Panel.ReleasePointer() == 1);
	assert(Draw()[0] == Colors[1]);
	Panel.SetGhosted(1, true);
	Panel.MovePointer(0, 0);
	Panel.PressPointer(1.0);
	assert(Panel.ReleasePointer() == 0);
	assert(Draw()[0] == Colors[2]);
	Panel.SetGhosted(1, false);
	Panel.MovePointer(0, 0);
	Panel.PressPointer(2.0);
	Panel.MovePointer(3, 0);
	assert(Panel.ReleasePointer() == 0); // Release outside cancels the click.
	assert(Draw()[0] == Colors[1]);
}

int main()
{
	for (uint32_t Type : {0x10000001u, 0x10000002u, 0x10000003u, 0x10000004u, 0x10000006u})
	{
		IndicatorTakesPointer(Type);
	}
	std::puts("indicator buttons retain status art and obey pointer and ghost gates");
}
