#include "AcCore/AcUiArt.h"
#include "AcCore/AcUiCanvas.h"
#include "AcCore/AcUiLayoutDat.h"
#include "AcCore/AcUiPanel.h"

#include <cassert>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

using AcCore::EUiPropertyType;
using AcCore::EUiSurfaceKind;
using AcCore::FUiCanvas;
using AcCore::FUiFont;
using AcCore::FUiFontAtlases;
using AcCore::FUiLayoutElement;
using AcCore::FUiLayoutProperty;
using AcCore::FUiLayoutState;
using AcCore::FUiPanel;
using AcCore::FUiPanelResources;
using AcCore::FUiTextTag;
using AcCore::FUiRect;
using AcCore::FUiSurface;

static constexpr uint32_t Red = 0xFFFF0000u;
static constexpr uint32_t Green = 0xFF00FF00u;
static constexpr uint32_t Blue = 0xFF0000FFu;
static constexpr uint32_t White = 0xFFFFFFFFu;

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

static FUiSurface Solid(uint32_t Color, uint32_t Width = 1, uint32_t Height = 1)
{
	FUiSurface Surface;
	Surface.Width = Width;
	Surface.Height = Height;
	Surface.Format = 21;
	Surface.Pixels.assign(size_t{Width} * Height, Color);
	return Surface;
}

static FUiLayoutProperty Word(uint32_t Name, uint32_t Value)
{
	FUiLayoutProperty Property;
	Property.Name = Name;
	Property.Type = EUiPropertyType::Integer;
	Property.Word = Value;
	return Property;
}

struct FResources
{
	std::map<uint32_t, FUiSurface> Images{{0x06000001u, Solid(Red)}, {0x06000002u, Solid(Green)},
		{0x06000003u, Solid(Blue)}};
	FUiFont Font;
	FUiSurface Atlas;
	FUiPanelResources Get() const
	{
		FUiPanelResources Resources;
		Resources.FindImage = [this](uint32_t Id) -> const FUiSurface*
		{
			const auto Found = Images.find(Id);
			return Found == Images.end() ? nullptr : &Found->second;
		};
		Resources.FindFont = [this](uint32_t Id) -> const FUiFont*
		{
			return Id == 0x40000002u && !Font.GetGlyphs().empty() ? &Font : nullptr;
		};
		Resources.FindAtlases = [this](const FUiFont&) { return FUiFontAtlases{&Atlas, nullptr}; };
		return Resources;
	}
};

static FUiCanvas Canvas(uint32_t Width, uint32_t Height)
{
	FUiCanvas Result;
	Result.Width = Width;
	Result.Height = Height;
	Result.Pixels.assign(size_t{Width} * Height, 0);
	return Result;
}

static uint32_t At(const FUiCanvas& Target, uint32_t X, uint32_t Y)
{
	return Target.Pixels[size_t{Y} * Target.Width + X];
}

// A font of a 2 x 2 'A' (opaque) and a 2 x 2 space (clear), 4 high: the chat log's tests lay out in these.
static void MakeLogFont(FResources& Data)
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
	assert(AcCore::DecodeUiFont(Record.data(), Record.size(), Data.Font));
	Data.Atlas.Kind = EUiSurfaceKind::Alpha;
	Data.Atlas.Width = 4;
	Data.Atlas.Height = 2;
	Data.Atlas.Alpha = {0xFF, 0xFF, 0, 0, 0xFF, 0xFF, 0, 0};
}

static void FitsAndUpdatesLayoutListLabels()
{
	FResources Data;
	MakeLogFont(Data);
	const FUiLayoutElement List = MakeElement(1, 5, 0, 0, 8, 4);
	FUiLayoutElement Row = MakeElement(2, 3, 0, 0, 8, 4);
	FUiLayoutElement Label = MakeElement(3, 0x0C, 0, 0, 8, 4);
	FUiLayoutProperty Trailer;
	Trailer.Name = 0xC7;
	Trailer.Type = EUiPropertyType::String;
	Trailer.InlineText = u" A";
	Label.BaseState.Properties = {Trailer, Word(0xD0, 1)};
	Row.Children = {Label};

	FUiPanel Panel;
	assert(Panel.Build(List, 8, 4, 8, 4));
	assert(Panel.SetLayoutList(1, {Row, Row}, -1));
	assert(!Panel.SetListRowText(1, 2, 3, u"A"));
	assert(Panel.SetListRowText(1, 1, 3, u"AAAAAAAA"));
	FUiCanvas Target = Canvas(8, 4);
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 0) == 0);
	assert(Panel.ScrollItemList(1, 4));
	Target = Canvas(8, 4);
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 0) == White && At(Target, 3, 0) == White);
	assert(At(Target, 4, 0) == 0 && At(Target, 6, 0) == White);
	Panel.MovePointer(1, 1);
	AcCore::FUiTooltip Tooltip;
	assert(Panel.FindPointerTooltip(Data.Get(), Tooltip) && Tooltip.Text == u"AAAAAAAA");
	assert(Panel.SetListRowText(1, 1, 3, u"A"));
	assert(!Panel.FindPointerTooltip(Data.Get(), Tooltip));
	Target = Canvas(8, 4);
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(Panel.GetItemListScroll(1) == 4);
	assert(At(Target, 0, 0) == White && At(Target, 2, 0) == 0);
}

static void ScrollsOptionsPagesIndependently()
{
	// Chat and Config have separate lists beside scrollbars with the same element id.
	FUiLayoutElement Root = MakeElement(1, 3, 0, 0, 16, 24);
	FUiLayoutElement List = MakeElement(10, 5, 0, 0, 8, 8);
	List.BaseState.Properties = {Word(0x5F, 1), Word(0x72, 20)};
	FUiLayoutElement Bar = MakeElement(20, 0x0B, 10, 0, 4, 24);
	Bar.BaseState.Properties = {Word(0x77, 21), Word(0x78, 22)};
	FUiLayoutElement Thumb = MakeElement(1, 1, 0, 0, 4, 4);
	Thumb.BaseState.Images.push_back({0x06000003u, 1});
	Bar.Children = {MakeElement(21, 1, 0, 0, 4, 4), MakeElement(22, 1, 0, 0, 4, 4), Thumb};
	FUiLayoutElement Config = MakeElement(2, 3, 0, 0, 16, 24);
	Config.Children = {List, Bar};
	FUiLayoutElement Chat = MakeElement(3, 3, 0, 0, 16, 24);
	List.Key = List.Id = 11;
	Chat.Children = {List, Bar};
	Root.Children = {Config, Chat};

	FUiPanel Panel;
	assert(Panel.Build(Root, 16, 24, 16, 24));
	const FUiLayoutElement Row = MakeElement(30, 3, 0, 0, 8, 4);
	assert(Panel.SetLayoutList(10, {Row, Row, Row}, -1));
	assert(Panel.SetVisible(2, false));
	assert(Panel.SetLayoutList(11, {Row, Row, Row, Row, Row}, -1));
	const FResources Data;
	const auto Paint = [&](uint32_t Y)
	{
		FUiCanvas Target = Canvas(16, 24);
		Panel.Draw(Target, 0, 0, Data.Get());
		return At(Target, 11, Y);
	};
	assert(Paint(4) == Blue);
	Panel.MovePointer(1, 1);
	assert(Panel.WheelPointer(-1) && Panel.GetItemListScroll(11) == 4 && Paint(8) == Blue);
	Panel.MovePointer(11, 17);
	Panel.PressPointer(0.0);
	Panel.ReleasePointer();
	assert(Panel.GetItemListScroll(11) == 12 && Paint(16) == Blue);
	Panel.MovePointer(11, 17);
	Panel.PressPointer(1.0);
	Panel.MovePointer(11, 5);
	Panel.ReleasePointer();
	assert(Panel.GetItemListScroll(11) == 0 && Paint(4) == Blue);
	assert(Panel.GetItemListScroll(10) == 0);
}

static void KeepsChatLogsLikeRetail()
{
	FResources Data;
	MakeLogFont(Data);
	const FUiPanelResources Resources = Data.Get();
	// A 10 x 8 log with one-pixel side margins: 8 pixels (four A's) to a line, two 4-pixel lines in view.
	FUiLayoutElement Log = MakeElement(1, 0x0C, 0, 0, 10, 8);
	Log.BaseState.Properties = {Word(0x23, 1), Word(0x24, 1), Word(0x72, 99)};
	FUiPanel Panel;
	Panel.Build(Log, 10, 8, 10, 8);
	const auto Draw = [&]()
	{
		FUiCanvas Target = Canvas(10, 8);
		Panel.Draw(Target, 0, 0, Resources);
		return Target;
	};
	bool bPinned = false;
	// Words wrap after the space, the trailing one staying on its line: "AA ", "AA ", "AA". The log was empty, so the
	// view follows to the newest line's bottom: the first line scrolls out.
	assert(Panel.AppendLogLine(1, {{u"AA AA AA", White, false}}, Resources, bPinned) && bPinned);
	assert(Panel.GetItemListScroll(1) == 4);
	FUiCanvas Target = Draw();
	assert(At(Target, 1, 0) == White && At(Target, 4, 1) == White && At(Target, 5, 0) == 0 && At(Target, 0, 0) == 0);
	assert(At(Target, 1, 4) == White && At(Target, 4, 5) == White && At(Target, 5, 4) == 0);
	// Scrolled up a line by the wheel, a new line does not move the view.
	Panel.MovePointer(2, 2);
	assert(Panel.WheelPointer(1) && Panel.GetItemListScroll(1) == 0);
	assert(Panel.AppendLogLine(1, {{u"A", Red, false}, {u"A", Blue, true}}, Resources, bPinned) && !bPinned);
	assert(Panel.GetItemListScroll(1) == 0);
	// At the end again, its runs keep their colours; a tag run takes the log's tag colour.
	assert(Panel.ScrollLogToEnd(1) && Panel.GetItemListScroll(1) == 8);
	Target = Draw();
	assert(At(Target, 1, 4) == Red && At(Target, 3, 4) == 0xFF00B200u && At(Target, 5, 4) == 0);
	// Widening fits the lines, then shrinking rewraps and keeps the log at its end.
	assert(Panel.ResizeRoot(30, 8) && Panel.GetItemListScroll(1) == 0);
	assert(Panel.ResizeRoot(10, 8) && Panel.GetItemListScroll(1) == 8);
	assert(Draw().Pixels == Target.Pixels);
	assert(Panel.SelectLogAt(1, 3, 4, false) && Panel.SelectLogAt(1, 3, 0, true));
	assert(Panel.GetLogSelectionText(1) == u"A\nA");
	const FUiCanvas Selected = Draw();
	assert(At(Selected, 3, 0) == 0xFF000000u && At(Selected, 1, 4) == 0xFF00FFFFu);
	assert(At(Selected, 3, 4) == 0xFF00B200u && (At(Selected, 1, 7) >> 24) == 0u);
	assert(Panel.ClearLogSelection(1) && Draw().Pixels == Target.Pixels);
	const FUiTextTag Speaker = Panel.FindLogTagAt(1, 3, 4);
	assert(Speaker.Text == u"A" && !Speaker.PluginId && Panel.FindLogTagAt(1, 1, 4).Text.empty());
	assert(Panel.SelectLogAt(1, 1, -10, true) && Panel.GetItemListScroll(1) == 0);
	// A word wider than the line splits where it overflows; an empty message still separates a line.
	assert(Panel.ClearLog(1) && Panel.GetItemListScroll(1) == 0);
	assert(Panel.AppendLogLine(1, {{u"AAAAAA", White, false}}, Resources, bPinned) && bPinned);
	Target = Draw();
	assert(At(Target, 7, 0) == White && At(Target, 9, 0) == 0 && At(Target, 3, 4) == White && At(Target, 5, 4) == 0);
	assert(Panel.AppendLogLine(1, {{u"", White, false}}, Resources, bPinned) && bPinned && Panel.GetItemListScroll(1) == 4);

	assert(Panel.ClearLog(1));
	const auto FirstLink = std::make_shared<const FUiTextTag>(FUiTextTag{u"first", 0u});
	const auto SecondLink = std::make_shared<const FUiTextTag>(FUiTextTag{u"second", 5u});
	assert(Panel.AppendLogLine(1, {{u"A", White, false, FirstLink}, {u"AAAAAA", White, false, SecondLink}}, Resources, bPinned));
	const FUiTextTag LastPixel = Panel.FindLogTagAt(1, 2, 1);
	assert(LastPixel.PluginId == 0u && LastPixel.Text == u"first");
	assert(Panel.FindLogTagAt(1, 3, 1).PluginId == 5u && Panel.FindLogTagAt(1, 1, 5).Text == u"second");
	assert(Panel.FindLogTagAt(1, 0, 1).Text.empty() && Panel.FindLogTagAt(1, 8, 5).Text.empty());
	assert(At(Draw(), 1, 0) == 0xFF00B200u);

	// An entry's caret is a one-pixel bar in the text colour after the characters before it.
	FUiLayoutElement Entry = MakeElement(2, 0x0C, 0, 0, 10, 8);
	FUiPanel EntryPanel;
	EntryPanel.Build(Entry, 10, 8, 10, 8);
	EntryPanel.SetText(2, u"AA");
	EntryPanel.SetTextCaret(2, 2);
	FUiCanvas EntryTarget = Canvas(10, 8);
	EntryPanel.Draw(EntryTarget, 0, 0, Resources);
	assert(At(EntryTarget, 4, 0) == White && At(EntryTarget, 4, 3) == White && At(EntryTarget, 4, 4) == 0);
	assert(At(EntryTarget, 5, 1) == 0 && At(EntryTarget, 3, 1) == White);
	assert(AcCore::GetChatTextColor(2) == White && AcCore::GetChatTextColor(0) == 0xFF80FF7Fu);

	// Past retail's 10000 characters the oldest lines go; a reader scrolled up keeps seeing the same lines while the
	// new one arrives below. Each line is one row in a colour of its own.
	FUiPanel Long;
	Long.Build(Log, 10, 8, 10, 8);
	for (uint32_t Line = 0; Line < 2000; ++Line)
	{
		assert(Long.AppendLogLine(1, {{u"AAAA", 0xFF000000u | (Line + 1), false}}, Resources, bPinned));
	}
	assert(Long.ScrollItemList(1, -200));
	const auto DrawLong = [&]()
	{
		FUiCanvas Shown = Canvas(10, 8);
		Long.Draw(Shown, 0, 0, Resources);
		return Shown.Pixels;
	};
	const std::vector<uint32_t> Before = DrawLong();
	assert(Long.AppendLogLine(1, {{u"AAAA", Red, false}}, Resources, bPinned) && !bPinned);
	assert(DrawLong() == Before);
}

static void CompositesChatLogOverItsWindowChrome()
{
	FResources Data;
	MakeLogFont(Data);
	const FUiPanelResources Resources = Data.Get();
	FUiLayoutElement Root = MakeElement(1, 3, 0, 0, 10, 8);
	FUiLayoutElement Content = MakeElement(2, 3, 1, 1, 6, 4);
	FUiLayoutElement Log = MakeElement(3, 0x0C, 1, 0, 6, 4);
	Log.BaseState.Properties.push_back(Word(0xCD, 3));
	Content.Children.push_back(Log);
	FUiLayoutElement Button = MakeElement(4, 3, 3, 1, 6, 3);
	Button.ReadOrder = 1;
	Button.BaseState.Images.push_back({0x06000002u, 1});
	Root.Children = {Content, Button};

	FUiPanel Panel;
	Panel.Build(Root, 10, 8, 10, 8);
	bool bPinned = false;
	assert(Panel.AppendLogLine(3, {{u"AAA", White, false}}, Resources, bPinned) && bPinned);
	FUiCanvas Target = Canvas(12, 9);
	Panel.Draw(Target, 2, 1, Resources);
	assert(At(Target, 6, 2) == White && At(Target, 8, 2) == White);
	assert(At(Target, 9, 2) == Green && At(Target, 6, 4) == Green);
}

static void FitsTooltipToText()
{
	FResources Data;
	MakeLogFont(Data);
	FUiLayoutElement Frame = MakeElement(1, 3, 0, 0, 14, 10);
	FUiLayoutElement Label = MakeElement(2, 0x0C, 2, 1, 10, 8);
	Label.BaseState.Properties = {Word(0x3D, 10), Word(0x23, 1), Word(0x24, 1)};
	Frame.Children.push_back(Label);
	FUiPanel Panel;
	assert(Panel.Build(Frame, 14, 10, 14, 10));
	const FUiPanelResources Resources = Data.Get();
	assert(Panel.SetFittedTooltipText(2, u"A", Resources));
	const FUiRect Short = Panel.GetScreenRect();
	assert(Short.Right - Short.Left == 8 && Short.Bottom - Short.Top == 6);
	FUiCanvas Drawn = Canvas(8, 6);
	Panel.Draw(Drawn, 0, 0, Resources);
	assert(At(Drawn, 3, 1) == White && At(Drawn, 0, 0) == 0);
	assert(Panel.SetFittedTooltipText(2, u"AA AA AA", Resources));
	const FUiRect Wrapped = Panel.GetScreenRect();
	assert(Wrapped.Right - Wrapped.Left <= 14 && Wrapped.Right - Wrapped.Left > 8);
	assert(Wrapped.Bottom - Wrapped.Top > 6);
	assert(Panel.SetFittedTooltipText(2, u"A", Resources));
	const FUiRect Fitted = Panel.GetScreenRect();
	assert(Fitted.Right == Short.Right && Fitted.Bottom == Short.Bottom);
}

static void DrawsAndPicksAWrappedTextCaret()
{
	FResources Data;
	MakeLogFont(Data);
	FUiLayoutElement Root = MakeElement(1, 3, 0, 0, 14, 12);
	Root.Children.push_back(MakeElement(2, 0x0C, 2, 1, 10, 10));
	Root.Children.back().BaseState.Properties = {Word(0x24, 1)};
	FUiPanel Panel;
	assert(Panel.Build(Root, 14, 12, 14, 12));
	const FUiPanelResources Resources = Data.Get();
	assert(Panel.SetWrappedText(2, u"A\nAA", Resources));
	assert(Panel.FindWrappedTextCaretAt(2, 2, 1) == size_t{0});
	assert(Panel.FindWrappedTextCaretAt(2, 11, 1) == size_t{1});
	assert(Panel.FindWrappedTextCaretAt(2, 8, 5) == size_t{4});
	assert(!Panel.FindWrappedTextCaretAt(2, 1, 5));
	assert(Panel.SetTextCaret(2, 4));
	FUiCanvas Drawn = Canvas(14, 12);
	Panel.Draw(Drawn, 0, 0, Resources);
	assert(At(Drawn, 6, 5) == White && At(Drawn, 6, 8) == White);
	assert(Panel.SetWrappedText(2, u"", Resources));
	assert(Panel.SetTextCaret(2, 0));
	Drawn = Canvas(14, 12);
	Panel.Draw(Drawn, 0, 0, Resources);
	assert(At(Drawn, 2, 1) == White);
	assert(Panel.SetWrappedText(2, u"AAAAAA", Resources));
	assert(Panel.FindWrappedTextCaretAt(2, 11, 1) == size_t{4});
}

static void MovesAWrappedTextCaretByLines()
{
	FResources Data;
	MakeLogFont(Data);
	FUiLayoutElement Root = MakeElement(1, 3, 0, 0, 14, 12);
	Root.Children.push_back(MakeElement(2, 0x0C, 2, 1, 10, 10));
	Root.Children.back().BaseState.Properties = {Word(0x24, 1)};
	FUiPanel Panel;
	assert(Panel.Build(Root, 14, 12, 14, 12));
	const FUiPanelResources Resources = Data.Get();
	// One paragraph soft-wrapped after four: up and down move across the drawn lines, keeping the caret's place.
	assert(Panel.SetWrappedText(2, u"AAAAAA", Resources));
	assert(Panel.MoveWrappedTextCaret(2, 1, 1) == size_t{5});
	assert(Panel.MoveWrappedTextCaret(2, 5, -1) == size_t{1});
	assert(!Panel.MoveWrappedTextCaret(2, 1, -1));
	assert(!Panel.MoveWrappedTextCaret(2, 5, 1));
	// Across a line break; past a shorter line's end the caret stops before the break.
	assert(Panel.SetWrappedText(2, u"A\nAA", Resources));
	assert(Panel.MoveWrappedTextCaret(2, 1, 1) == size_t{3});
	assert(Panel.MoveWrappedTextCaret(2, 4, -1) == size_t{1});
	assert(!Panel.MoveWrappedTextCaret(9, 0, 1));
}

int main()
{
	FitsAndUpdatesLayoutListLabels();
	ScrollsOptionsPagesIndependently();
	KeepsChatLogsLikeRetail();
	CompositesChatLogOverItsWindowChrome();
	FitsTooltipToText();
	DrawsAndPicksAWrappedTextCaret();
	MovesAWrappedTextCaretByLines();
	return 0;
}
