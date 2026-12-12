#include "AcCore/AcUiArt.h"
#include "AcCore/AcUiCanvas.h"
#include "AcCore/AcUiLayoutDat.h"
#include "AcCore/AcUiPanel.h"

#include <cassert>
#include <cstdint>
#include <limits>
#include <map>
#include <vector>

#include "UiPanelListTests.h"
#include "UiPanelTestSupport.h"

static void ResolvesTypeZeroElementsOntoTheirBases()
{
	// Base: a type 3 element 4 x 4 with an image, a property and two children.
	FUiLayoutElement Base = MakeElement(7, 3, 0, 0, 4, 4);
	Base.BaseState.Images.push_back({0x06000001u, 1});
	Base.BaseState.Properties.push_back(Word(0x14, 1));
	Base.BaseState.Properties.push_back(Word(0x15, 4));
	FUiLayoutElement Kept = MakeElement(70, 3, 3, 3, 1, 1);
	Kept.Edges = {2, 2, 1, 1};
	Base.Children.push_back(Kept);
	Base.Children.push_back(MakeElement(71, 3, 0, 0, 1, 1));
	FUiLayoutDat BaseLayout;
	BaseLayout.Id = 0x21000099u;
	BaseLayout.Elements.push_back(Base);

	// Derived: type zero, larger, overrides one property, appends an image, merges child 71
	// and adds child 72.
	FUiLayoutElement Derived = MakeElement(1, 0, 5, 6, 8, 8);
	Derived.Id = 0x100000AAu;
	Derived.BaseLayout = BaseLayout.Id;
	Derived.BaseElement = 7;
	Derived.ReadOrder = 9;
	Derived.BaseState.Images.push_back({0x06000002u, 1});
	Derived.BaseState.Properties.push_back(Word(0x14, 3));
	FUiLayoutElement Merged = MakeElement(71, 0, 0, 0, 2, 2);
	Merged.BaseState.IncorporationFlags = 0x18;
	Derived.Children.push_back(Merged);
	Derived.Children.push_back(MakeElement(72, 3, 1, 1, 1, 1));
	FUiLayoutState Named;
	Named.Id = 0x10000006u;
	Derived.States.push_back(Named);

	const FUiLayoutLookup Lookup = [&](uint32_t Id) { return Id == BaseLayout.Id ? &BaseLayout : nullptr; };
	FUiLayoutElement Resolved;
	assert(AcCore::ResolveUiLayoutTree(Derived, Lookup, Resolved));
	assert(Resolved.Type == 3 && Resolved.Id == 0x100000AAu && Resolved.ReadOrder == 9);
	assert(*Resolved.X == 5 && *Resolved.Y == 6 && *Resolved.Width == 8 && *Resolved.Height == 8);
	// Media append (the derived image runs last), properties replace by name.
	assert(Resolved.BaseState.Images.size() == 2 && Resolved.BaseState.Images[1].File == 0x06000002u);
	assert(Resolved.BaseState.Properties.size() == 2 && Resolved.BaseState.Properties[0].Word == 3);
	assert(Resolved.States.size() == 1 && Resolved.States[0].Id == 0x10000006u);
	// Child 70 is base-only: re-anchored to the new 8 x 8 size by its right/bottom-relative
	// left and top edges. Child 71 keeps its base placement and takes the derived size.
	// Child 72 is derived-only: its read order moves past the one base-only child.
	assert(Resolved.Children.size() == 3);
	assert(Resolved.Children[0].Key == 70 && *Resolved.Children[0].X == 7 && *Resolved.Children[0].Y == 7);
	assert(*Resolved.Children[0].Width == 1);
	assert(Resolved.Children[1].Key == 71 && *Resolved.Children[1].X == 0 && *Resolved.Children[1].Width == 2);
	assert(Resolved.Children[2].Key == 72 && Resolved.Children[2].ReadOrder == 1);

	// A placement beyond what anchoring can represent is refused, not wrapped.
	FUiLayoutElement Huge = MakeElement(9, 3, 0x7FFFFFFF, 0, 2, 2);
	assert(!AcCore::ResolveUiLayoutTree(Huge, Lookup, Resolved));
	FUiPanel Refused;
	assert(!Refused.Build(Huge, 10, 10, 10, 10));
	assert(!Refused.Build(MakeElement(9, 3, 0, 0, 2, 2), 0, 10, 10, 10));
	// Proportional edges scaled from a 1-pixel layout to a 2^24 screen leave the range: refused.
	FUiLayoutElement Scaled = MakeElement(9, 3, 1, 0, 128, 1);
	Scaled.Edges = {4, 1, 4, 1};
	assert(!Refused.Build(Scaled, 1, 1, 1 << 24, 1));

	// A missing base and a cycle both fail.
	Derived.BaseLayout = 0x21000098u;
	assert(!AcCore::ResolveUiLayoutTree(Derived, Lookup, Resolved));
	FUiLayoutDat Loop;
	Loop.Id = 0x21000097u;
	FUiLayoutElement Self = MakeElement(5, 0, 0, 0, 1, 1);
	Self.BaseLayout = Loop.Id;
	Self.BaseElement = 5;
	Loop.Elements.push_back(Self);
	const FUiLayoutLookup LoopLookup = [&](uint32_t) { return &Loop; };
	assert(!AcCore::ResolveUiLayoutTree(Self, LoopLookup, Resolved));
}

// UICore_Element_DrawAfterChildren (0x53): the element's own image goes over its children (a button's label over its
// frame's pieces), not under them.
static void DrawsAfterChildrenWhenAsked()
{
	FUiLayoutElement Root = MakeElement(1, 3, 0, 0, 2, 1);
	Root.BaseState.Images.push_back({0x06000001u, 1});
	FUiLayoutElement Piece = MakeElement(2, 3, 0, 0, 1, 1);
	Piece.BaseState.Images.push_back({0x06000002u, 1});
	Root.Children = {Piece};
	FResources Data;
	FUiPanel Under;
	assert(Under.Build(Root, 2, 1, 2, 1));
	FUiCanvas Target = Canvas(2, 1);
	Under.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 0) == Green && At(Target, 1, 0) == Red);
	Root.BaseState.Properties = {Word(0x53, 1)};
	FUiPanel Over;
	assert(Over.Build(Root, 2, 1, 2, 1));
	Target = Canvas(2, 1);
	Over.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 0) == Red && At(Target, 1, 0) == Red);
}

static void DrawsChildrenInRetailOrderWithStateMedia()
{
	// A 4 x 2 root with two overlapping full-size children: z 1 (green) and z 0 (blue), so
	// blue, the lower Z, is drawn last. The root's own image is red.
	FUiLayoutElement Root = MakeElement(1, 3, 0, 0, 4, 2);
	Root.BaseState.Images.push_back({0x06000001u, 1});
	FUiLayoutElement Back = MakeElement(2, 3, 0, 0, 4, 1);
	Back.ZLevel = 0;
	Back.BaseState.Images.push_back({0x06000003u, 1});
	FUiLayoutElement Front = MakeElement(3, 3, 0, 0, 4, 1);
	Front.ZLevel = 1;
	Front.BaseState.Images.push_back({0x06000002u, 1});
	// A named state with an explicit zero image clears the child; one with no media keeps it.
	FUiLayoutState Hidden;
	Hidden.Id = 0x10000007u;
	Hidden.Images.push_back({0, 1});
	FUiLayoutState Empty;
	Empty.Id = 0x10000008u;
	Back.States = {Hidden, Empty};
	Root.Children = {Front, Back};
	// The root's own state passes itself to its children and has no media of its own.
	FUiLayoutState Passed;
	Passed.Id = 0x10000007u;
	Passed.bPassToChildren = true;
	Root.States = {Passed};

	FResources Data;
	FUiPanel Panel;
	assert(Panel.Build(Root, 4, 2, 4, 2));
	FUiCanvas Target = Canvas(4, 2);
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 0) == Blue && At(Target, 3, 0) == Blue && At(Target, 0, 1) == Red);

	// The root passes the state to its children; Back's zero image clears it.
	assert(Panel.SetState(1, 0x10000007u));
	Target = Canvas(4, 2);
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 0) == Green);
	assert(Panel.SetState(2, 0x10000008u));
	Target = Canvas(4, 2);
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 0) == Green);

	assert(Panel.SetVisible(3, false) && !Panel.SetVisible(99, false));
	Target = Canvas(4, 2);
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 0) == Red);
}

static void ClipsMeterFillsLikeRetail()
{
	// A 10 x 1 meter with its fill child (element id 2) in red over a blue background child.
	FUiLayoutElement Meter = MakeElement(1, 7, 0, 0, 10, 1);
	FUiLayoutElement Fill = MakeElement(2, 3, 0, 0, 10, 1);
	Fill.ZLevel = 0;
	Fill.BaseState.Images.push_back({0x06000001u, 1});
	FUiLayoutElement Back = MakeElement(3, 3, 0, 0, 10, 1);
	Back.ZLevel = 1;
	Back.BaseState.Images.push_back({0x06000003u, 1});
	Meter.Children = {Fill, Back};
	FResources Data;
	const auto Filled = [&](uint32_t Direction, float Value)
	{
		FUiLayoutElement Copy = Meter;
		Copy.BaseState.Properties.push_back(Word(0x6F, Direction));
		FUiPanel Panel;
		Panel.Build(Copy, 10, 1, 10, 1);
		Panel.SetMeterValue(1, Value);
		FUiCanvas Target = Canvas(10, 1);
		Panel.Draw(Target, 0, 0, Data.Get());
		std::vector<bool> Red10;
		for (uint32_t X = 0; X < 10; ++X)
		{
			Red10.push_back(At(Target, X, 0) == Red);
		}
		return Red10;
	};
	// Left fill truncates: 0.55 of 10 shows 5 columns.
	assert(Filled(1, 0.55f) == (std::vector<bool>{1, 1, 1, 1, 1, 0, 0, 0, 0, 0}));
	// Right fill starts at trunc(10 * (1 - v)) and spans trunc(10 * v): at 0.33 that is
	// columns 6..8, leaving the far column empty as retail does.
	assert(Filled(3, 0.33f) == (std::vector<bool>{0, 0, 0, 0, 0, 0, 1, 1, 1, 0}));
	// Values are not clamped: past one fills, below zero shows nothing.
	assert(Filled(1, 1.5f) == std::vector<bool>(10, true));
	assert(Filled(1, -0.5f) == std::vector<bool>(10, false));
	// A zero maximum gives NaN, which retail's conversion turns into an empty fill.
	assert(Filled(1, std::numeric_limits<float>::quiet_NaN()) == std::vector<bool>(10, false));

	// A frame meter, or a slide meter, draws its fill child whole.
	for (uint32_t Switch : {0x67u, 0x68u})
	{
		FUiLayoutElement Copy = Meter;
		FUiLayoutProperty On = Word(Switch, 1);
		On.Type = EUiPropertyType::Bool;
		Copy.BaseState.Properties.push_back(On);
		FUiPanel Panel;
		Panel.Build(Copy, 10, 1, 10, 1);
		Panel.SetMeterValue(1, 0.2f);
		FUiCanvas Target = Canvas(10, 1);
		Panel.Draw(Target, 0, 0, Data.Get());
		assert(At(Target, 9, 0) == Red);
	}
	// The direction is the default state's, read once when the meter is initialized.
	FUiLayoutElement Stated = Meter;
	FUiLayoutState Right;
	Right.Id = 0x10000006u;
	Right.Properties.push_back(Word(0x6F, 3));
	Stated.States.push_back(Right);
	Stated.DefaultState = Right.Id;
	FUiPanel StatedPanel;
	StatedPanel.Build(Stated, 10, 1, 10, 1);
	StatedPanel.SetMeterValue(1, 0.5f);
	FUiCanvas StatedTarget = Canvas(10, 1);
	StatedPanel.Draw(StatedTarget, 0, 0, Data.Get());
	assert(At(StatedTarget, 0, 0) == Blue && At(StatedTarget, 5, 0) == Red);
}

static void PlacesTextByRetailJustification()
{
	// A font of one 2 x 2 glyph 'A' at atlas (0, 0) and a 'B' with a negative leading
	// bearing that lays out unsigned.
	FResources Data;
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
	assert(AcCore::DecodeUiFont(Record.data(), Record.size(), Data.Font));
	Data.Atlas.Kind = EUiSurfaceKind::Alpha;
	Data.Atlas.Width = 2;
	Data.Atlas.Height = 2;
	Data.Atlas.Alpha.assign(4, 0xFF);

	// A 10 x 8 text element; "AA" is 4 wide and the font 4 high.
	FUiLayoutElement Text = MakeElement(1, 0x0C, 0, 0, 10, 8);
	FUiLayoutProperty Colors;
	Colors.Name = 0x1B;
	Colors.Type = EUiPropertyType::Array;
	Colors.Words = {White};
	Text.BaseState.Properties = {Colors};
	const auto Draw = [&](uint32_t Horizontal, uint32_t Vertical, uint32_t LeftMargin)
	{
		FUiLayoutElement Copy = Text;
		Copy.BaseState.Properties.push_back(Word(0x14, Horizontal));
		Copy.BaseState.Properties.push_back(Word(0x15, Vertical));
		Copy.BaseState.Properties.push_back(Word(0x23, LeftMargin));
		FUiPanel Panel;
		Panel.Build(Copy, 10, 8, 10, 8);
		Panel.SetText(1, u"AA");
		FUiCanvas Target = Canvas(10, 8);
		Panel.Draw(Target, 0, 0, Data.Get());
		return Target;
	};
	// Left/Top: the pen starts at the element's corner.
	FUiCanvas Target = Draw(2, 4, 0);
	assert(At(Target, 0, 0) == White && At(Target, 3, 1) == White && At(Target, 4, 0) == 0);
	// Center/Center: x = (10 >> 1) - (4 >> 1) = 3, y = (8 >> 1) - (4 >> 1) = 2.
	Target = Draw(1, 1, 0);
	assert(At(Target, 3, 2) == White && At(Target, 2, 2) == 0 && At(Target, 6, 3) == White && At(Target, 7, 2) == 0);
	// Right/Bottom with a left margin: x = 1 + (10 - 1) - 4 = 6, y = 8 - 4 = 4.
	Target = Draw(3, 5, 1);
	assert(At(Target, 6, 4) == White && At(Target, 9, 5) == White && At(Target, 5, 4) == 0);
	// A margin too large for the box clamps to it: the text starts at the right edge.
	Target = Draw(2, 4, 0x80000000u);
	assert(At(Target, 0, 0) == 0 && At(Target, 9, 0) == 0);

	// A newline starts a line a font height (4) below, each line justified on its own: the map's two-line
	// "Date: ...\nTime: ..." label. Left/Top: "A" at (0, 0), "AA" at (0, 4).
	const auto DrawLines = [&](uint32_t Horizontal, uint32_t Vertical)
	{
		FUiLayoutElement Copy = Text;
		Copy.BaseState.Properties.push_back(Word(0x14, Horizontal));
		Copy.BaseState.Properties.push_back(Word(0x15, Vertical));
		FUiPanel Panel;
		Panel.Build(Copy, 10, 8, 10, 8);
		Panel.SetText(1, u"A\nAA");
		FUiCanvas Lines = Canvas(10, 8);
		Panel.Draw(Lines, 0, 0, Data.Get());
		return Lines;
	};
	Target = DrawLines(2, 4);
	assert(At(Target, 0, 0) == White && At(Target, 2, 0) == 0 && At(Target, 0, 4) == White && At(Target, 3, 4) == White);
	// Center/Center: the two lines' 8 rows centre at y 0; "A" at x = 5 - 1 = 4, "AA" at x = 5 - 2 = 3.
	Target = DrawLines(1, 1);
	assert(At(Target, 4, 0) == White && At(Target, 3, 0) == 0 && At(Target, 3, 4) == White && At(Target, 2, 4) == 0);

	// A label with a truncation trailer (0xC7) and the truncation tooltip flag (0xD0) shows its whole text as a
	// tooltip only when a line does not fit: lines that each fit (4 of 10) are not truncated, however long together.
	const auto TruncationTooltip = [&](const std::u16string& Words)
	{
		FUiLayoutElement Copy = Text;
		FUiLayoutProperty Trailer;
		Trailer.Name = 0xC7;
		Trailer.Type = EUiPropertyType::StringInfo;
		Trailer.InlineText = u"A";
		Copy.BaseState.Properties.push_back(Trailer);
		Copy.BaseState.Properties.push_back(Word(0xD0, 1));
		FUiPanel Panel;
		Panel.Build(Copy, 10, 8, 10, 8);
		Panel.SetText(1, Words);
		Panel.MovePointer(1, 1);
		AcCore::FUiTooltip Tooltip;
		return Panel.FindPointerTooltip(Data.Get(), Tooltip) ? Tooltip.Text : std::u16string();
	};
	assert(TruncationTooltip(u"AA\nAA\nAA").empty());
	assert(TruncationTooltip(u"AAAAAA") == u"AAAAAA");

	// Without SetText the element draws its own string-table text (property 0x17).
	FUiLayoutElement Own = Text;
	FUiLayoutProperty Entry;
	Entry.Name = 0x17;
	Entry.Type = EUiPropertyType::StringInfo;
	Entry.StringId = 0x059385ACu;
	Entry.TableId = 0x10000001u;
	Own.BaseState.Properties.push_back(Entry);
	FUiPanel OwnPanel;
	OwnPanel.Build(Own, 10, 8, 10, 8);
	FUiPanelResources Resources = Data.Get();
	Resources.FindString = [](uint32_t StringId, uint32_t TableEnum)
	{
		return StringId == 0x059385ACu && TableEnum == 0x10000001u ? std::u16string(u"A") : std::u16string();
	};
	FUiCanvas OwnTarget = Canvas(10, 8);
	OwnPanel.Draw(OwnTarget, 0, 0, Resources);
	assert(At(OwnTarget, 0, 0) == White && At(OwnTarget, 2, 0) == 0);
	// An inline StringInfo draws its own text with no table lookup.
	FUiLayoutElement Inline = Text;
	FUiLayoutProperty Literal;
	Literal.Name = 0x17;
	Literal.Type = EUiPropertyType::StringInfo;
	Literal.InlineText = u"AA";
	Inline.BaseState.Properties.push_back(Literal);
	FUiPanel InlinePanel;
	InlinePanel.Build(Inline, 10, 8, 10, 8);
	FUiCanvas InlineTarget = Canvas(10, 8);
	InlinePanel.Draw(InlineTarget, 0, 0, Data.Get());
	assert(At(InlineTarget, 2, 0) == White);
	// A button draws its text as a text element does.
	FUiLayoutElement Labelled = Text;
	Labelled.Type = 1;
	FUiPanel LabelledPanel;
	LabelledPanel.Build(Labelled, 10, 8, 10, 8);
	LabelledPanel.SetText(1, u"A");
	FUiCanvas LabelledTarget = Canvas(10, 8);
	LabelledPanel.Draw(LabelledTarget, 0, 0, Data.Get());
	assert(At(LabelledTarget, 0, 0) == White);
	// SetText replaces it.
	OwnPanel.SetText(1, u"AA");
	OwnTarget = Canvas(10, 8);
	OwnPanel.Draw(OwnTarget, 0, 0, Resources);
	assert(At(OwnTarget, 2, 0) == White);

	// Two groups reuse the same frame and text IDs, as the monarch and patron do.
	FUiLayoutElement RepeatedText = Text;
	RepeatedText.Key = RepeatedText.Id = 5;
	RepeatedText.BaseState.Properties.push_back(Word(0x14, 2));
	RepeatedText.BaseState.Properties.push_back(Word(0x15, 4));
	FUiLayoutElement Frame = MakeElement(4, 3, 0, 0, 10, 8);
	Frame.Children = {RepeatedText};
	FUiLayoutElement LeftGroup = MakeElement(2, 3, 0, 0, 10, 8);
	FUiLayoutElement RightGroup = MakeElement(3, 3, 10, 0, 10, 8);
	LeftGroup.Children = RightGroup.Children = {Frame};
	FUiLayoutElement Root = MakeElement(1, 3, 0, 0, 20, 8);
	Root.Children = {LeftGroup, RightGroup};
	FUiPanel ScopedPanel;
	assert(ScopedPanel.Build(Root, 20, 8, 20, 8));
	assert(ScopedPanel.SetChildText(3, 5, u"AA"));
	assert(!ScopedPanel.SetChildText(99, 5, u"A"));
	FUiCanvas ScopedTarget = Canvas(20, 8);
	ScopedPanel.Draw(ScopedTarget, 0, 0, Data.Get());
	assert(At(ScopedTarget, 0, 0) == 0 && At(ScopedTarget, 13, 0) == White);
	assert(ScopedPanel.SetChildText(2, 5, u"A"));
	ScopedTarget = Canvas(20, 8);
	ScopedPanel.Draw(ScopedTarget, 0, 0, Data.Get());
	assert(At(ScopedTarget, 0, 0) == White && At(ScopedTarget, 2, 0) == 0 && At(ScopedTarget, 13, 0) == White);
}

static FUiLayoutProperty Images(uint32_t Name, std::vector<uint32_t> Files)
{
	FUiLayoutProperty Property;
	Property.Name = Name;
	Property.Type = EUiPropertyType::Array;
	Property.Words = std::move(Files);
	return Property;
}

static AcCore::FUiLayoutMedia Pause(float Seconds)
{
	AcCore::FUiLayoutMedia Media;
	Media.Kind = AcCore::EUiMediaKind::Pause;
	Media.MinimumSeconds = Seconds;
	Media.MaximumSeconds = Seconds;
	return Media;
}

static AcCore::FUiLayoutMedia StateChange(uint32_t State)
{
	AcCore::FUiLayoutMedia Media;
	Media.Kind = AcCore::EUiMediaKind::State;
	Media.StateId = State;
	Media.Probability = 1.0f;
	return Media;
}

static AcCore::FUiLayoutMedia Image(uint32_t File)
{
	AcCore::FUiLayoutMedia Media;
	Media.File = File;
	Media.DrawMode = 1;
	return Media;
}

static void DrawsToolbarPartsLikeRetail()
{
	FResources Data;
	Data.Images[0x06000004u] = Solid(White);

	// A 10 x 1 horizontal slider: its thumb (id 1, red) over the fill parts, id 4 (green) before the thumb's centre
	// and id 6 (blue) after it.
	FUiLayoutElement Slider = MakeElement(1, 0x0B, 0, 0, 10, 1);
	Slider.BaseState.Properties = {Word(0x7B, 1)};
	FUiLayoutElement Thumb = MakeElement(1, 3, 0, 0, 2, 1);
	Thumb.Key = 10;
	Thumb.ReadOrder = 3;
	Thumb.BaseState.Images.push_back({0x06000001u, 1});
	FUiLayoutElement Leading = MakeElement(4, 3, 0, 0, 10, 1);
	Leading.ReadOrder = 1;
	Leading.BaseState.Images.push_back({0x06000002u, 1});
	FUiLayoutElement Trailing = MakeElement(6, 3, 0, 0, 10, 1);
	Trailing.ReadOrder = 2;
	Trailing.BaseState.Images.push_back({0x06000003u, 1});
	Slider.Children = {Leading, Trailing, Thumb};
	const auto DrawSlider = [&](int32_t View, int32_t Content, float Position)
	{
		FUiPanel Panel;
		Panel.Build(Slider, 10, 1, 10, 1);
		assert(Panel.SetScrollRange(1, View, Content, Position));
		FUiCanvas Target = Canvas(10, 1);
		Panel.Draw(Target, 0, 0, Data.Get());
		return Target;
	};
	// Halfway: the thumb at trunc(8 * 0.5) = 4, its centre at 5; green up to it, blue after.
	FUiCanvas Target = DrawSlider(1, 2, 0.5f);
	assert(At(Target, 0, 0) == Green && At(Target, 3, 0) == Green && At(Target, 4, 0) == Red && At(Target, 5, 0) == Red);
	assert(At(Target, 6, 0) == Blue && At(Target, 9, 0) == Blue);
	// At the end the green runs to the thumb's centre and no blue is left past it.
	Target = DrawSlider(1, 2, 1.0f);
	assert(At(Target, 7, 0) == Green && At(Target, 8, 0) == Red && At(Target, 9, 0) == Red);
	// A disabled bar hides both parts; the thumb still draws.
	Target = DrawSlider(2, 2, 0.5f);
	assert(At(Target, 0, 0) == Red && At(Target, 2, 0) == 0 && At(Target, 9, 0) == 0);

	// A 1 x 1 slot whose overlays hold the shortcut badge: number images red then green, ghosted blue, empty white.
	FUiLayoutElement Window = MakeElement(1, 3, 0, 0, 1, 1);
	FUiLayoutElement List = MakeElement(0x500, 0x10000031, 0, 0, 1, 1);
	Window.Children = {List};
	FUiLayoutElement Slot = MakeElement(0x1000043B, 0x10000032, 0, 0, 1, 1);
	FUiLayoutElement Icon = MakeElement(0x1000033B, 3, 0, 0, 1, 1);
	FUiLayoutState EmptyIcon;
	EmptyIcon.Id = 0x1000001C;
	FUiLayoutState FilledIcon;
	FilledIcon.Id = 0x1000001D;
	Icon.States = {EmptyIcon, FilledIcon};
	FUiLayoutElement Overlays = MakeElement(0x1000033C, 3, 0, 0, 1, 1);
	Overlays.ReadOrder = 1;
	FUiLayoutElement Badge = MakeElement(0x1000034A, 3, 0, 0, 1, 1);
	Badge.BaseState.Properties = {Word(0x3B, 1), Images(0x10000042, {0x06000001u, 0x06000002u}),
		Images(0x10000043, {0x06000003u, 0x06000003u}), Images(0x1000005E, {0x06000004u, 0x06000004u})};
	Overlays.Children = {Badge};
	Slot.Children = {Icon, Overlays};
	const FUiSurface Item = Solid(0xFF808080u);
	const auto DrawSlot = [&](int32_t Number, bool bGhosted, bool bFilled)
	{
		AcCore::FUiItemSlot Entry;
		Entry.Icon = bFilled ? &Item : nullptr;
		Entry.ShortcutNumber = Number;
		Entry.bShortcutGhosted = bGhosted;
		FUiPanel Panel;
		Panel.Build(Window, 1, 1, 1, 1);
		assert(Panel.SetItemList(0x500, Slot, {Entry}));
		FUiCanvas Target = Canvas(1, 1);
		Panel.Draw(Target, 0, 0, Data.Get());
		return At(Target, 0, 0);
	};
	assert(DrawSlot(-1, false, true) == 0xFF808080u);
	assert(DrawSlot(0, false, true) == Red);
	assert(DrawSlot(1, false, true) == Green);
	assert(DrawSlot(1, true, true) == Blue);
	// A number past the array keeps the badge's own image (none here), shown over the icon.
	assert(DrawSlot(5, false, true) == 0xFF808080u);
	// While the icon is in its empty state the badge takes the empty-slot art.
	assert(DrawSlot(0, false, false) == White);

	// A window 4 wide, 2 to 4 tall, whose second pair of rows (red) shows only once it is resized taller.
	FUiLayoutElement Root = MakeElement(1, 3, 0, 0, 4, 2);
	Root.BaseState.Properties = {Word(0x3C, 4), Word(0x3E, 2)};
	FUiLayoutElement Lower = MakeElement(2, 3, 0, 2, 4, 2);
	Lower.BaseState.Images.push_back({0x06000001u, 1});
	Root.Children = {Lower};
	FUiPanel Panel;
	assert(!Panel.ResizeRoot(4, 4));
	Panel.Build(Root, 4, 2, 4, 2);
	assert(Panel.GetScreenRect().Bottom == 2);
	assert(Panel.ResizeRoot(4, 10) && Panel.GetScreenRect().Bottom == 4);
	Target = Canvas(4, 4);
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 3) == Red);
	assert(Panel.ResizeRoot(4, 1) && Panel.GetScreenRect().Bottom == 2);
	assert(!Panel.ResizeRoot(0, 4));
}

static void PlaysStateMediaOverTime()
{
	FResources Data;
	// A field whose state 0x1000000B passes to its child, waits a quarter second and then asks for state 1, which it
	// lacks (so the embedded state): the child's green overlay is a flash.
	FUiLayoutElement Field = MakeElement(1, 3, 0, 0, 1, 1);
	Field.BaseState.bPassToChildren = true;
	FUiLayoutState Selected;
	Selected.Id = 0x1000000B;
	Selected.bPassToChildren = true;
	Selected.Media = {Pause(0.25f), StateChange(1)};
	Field.States = {Selected};
	FUiLayoutElement Overlay = MakeElement(2, 3, 0, 0, 1, 1);
	Overlay.BaseState.Images.push_back({0, 1});
	FUiLayoutState Flash;
	Flash.Id = 0x1000000B;
	Flash.Images.push_back({0x06000002u, 1});
	Overlay.States = {Flash};
	Field.Children = {Overlay};

	const auto Pixel = [&](const FUiPanel& Panel)
	{
		FUiCanvas Target = Canvas(1, 1);
		Panel.Draw(Target, 0, 0, Data.Get());
		return At(Target, 0, 0);
	};
	FUiPanel Panel;
	Panel.Build(Field, 1, 1, 1, 1);
	assert(!Panel.IsMediaWaiting());
	assert(Panel.AdvanceMedia(10.0) == false);
	assert(Panel.SetState(1, 0x1000000B) && Pixel(Panel) == Green && Panel.IsMediaWaiting());
	// The pause runs from the clock the last advance gave.
	assert(!Panel.AdvanceMedia(10.2) && Pixel(Panel) == Green);
	assert(Panel.AdvanceMedia(10.25) && Pixel(Panel) == 0 && !Panel.IsMediaWaiting());
	// A clock that goes back is held.
	assert(!Panel.AdvanceMedia(1.0));

	// An image sequence with a pause shows its first image until the pause ends, then the next.
	FUiLayoutElement Blink = MakeElement(1, 3, 0, 0, 1, 1);
	Blink.BaseState.Media = {Image(0x06000001u), Pause(0.5f), Image(0x06000003u)};
	FUiPanel Blinking;
	Blinking.Build(Blink, 1, 1, 1, 1);
	assert(Pixel(Blinking) == Red);
	assert(Blinking.AdvanceMedia(0.5) && Pixel(Blinking) == Blue);
}

static void KeepsWindowControlsLikeRetail()
{
	// A 20 x 10 window framed as the gameplay windows are: a drag bar along the top, resize bars down the right side
	// and at the bottom-right corner, a resize bar naming no edge, and a locked frame under the top and right bars.
	FUiLayoutElement Root = MakeElement(1, 3, 0, 0, 20, 10);
	FUiLayoutElement Top = MakeElement(2, 2, 0, 0, 20, 2);
	FUiLayoutElement Right = MakeElement(3, 9, 18, 2, 2, 6);
	Right.BaseState.Properties = {Word(0x2C, 1)};
	FUiLayoutElement Corner = MakeElement(4, 9, 18, 8, 2, 2);
	Corner.BaseState.Properties = {Word(0x2C, 1), Word(0x2A, 1)};
	FUiLayoutElement Inert = MakeElement(5, 9, 0, 8, 2, 2);
	FUiLayoutElement TopFrame = MakeElement(6, 3, 0, 0, 20, 2);
	TopFrame.BaseState.Properties = {Word(0x3B, 1)};
	FUiLayoutElement RightFrame = MakeElement(7, 3, 18, 2, 2, 6);
	RightFrame.BaseState.Properties = {Word(0x3B, 1)};
	// A hidden image elsewhere (no bar under it) is not the frame.
	FUiLayoutElement Other = MakeElement(8, 3, 5, 5, 2, 2);
	Other.BaseState.Properties = {Word(0x3B, 1)};
	Root.Children = {TopFrame, RightFrame, Top, Right, Corner, Inert, Other};
	FUiPanel Panel;
	Panel.Build(Root, 20, 10, 20, 10);

	const std::vector<AcCore::FUiWindowBar> Bars = Panel.GetWindowBars();
	assert(Bars.size() == 3);
	assert(Bars[0].ElementId == 2 && Bars[0].Edge == AcCore::EUiWindowEdge::Move && Bars[0].bVisible);
	assert(Bars[0].Box.Left == 0 && Bars[0].Box.Right == 20 && Bars[0].Box.Bottom == 2);
	assert(Bars[1].ElementId == 3 && Bars[1].Edge == AcCore::EUiWindowEdge::Right);
	assert(Bars[2].ElementId == 4 && Bars[2].Edge == AcCore::EUiWindowEdge::BottomRight);

	// Locked: the bars hide and the frame under them shows; unlocked again, the reverse.
	const auto Shown = [&Panel](uint32_t Id)
	{
		for (const FUiPanel::FChild& Child : Panel.GetChildren(1))
		{
			if (Child.ElementId == Id)
			{
				return Child.bVisible;
			}
		}
		return false;
	};
	assert(!Shown(6) && !Shown(7) && Shown(2));
	assert(Panel.SetWindowLocked(true));
	assert(Shown(6) && Shown(7) && !Shown(2) && !Shown(3) && !Shown(5) && !Shown(8));
	assert(!Panel.GetWindowBars()[0].bVisible);
	assert(!Panel.SetWindowLocked(true));
	assert(Panel.SetWindowLocked(false) && !Shown(6) && Shown(2) && Shown(5));

	// A drag: the corner follows the pointer, held inside the parent.
	using AcCore::FUiWindowCorner;
	const auto Drag = [](int32_t TravelX, int32_t TravelY, bool bShift)
	{
		return AcCore::DragUiWindow({100, 50}, TravelX, TravelY, 20, 10, 800, 600, bShift);
	};
	FUiWindowCorner Moved = Drag(37, 14, false);
	assert(Moved.X == 137 && Moved.Y == 64);
	Moved = Drag(-500, -500, false);
	assert(Moved.X == 0 && Moved.Y == 0);
	Moved = Drag(5000, 5000, false);
	assert(Moved.X == 780 && Moved.Y == 590);
	// Shift rounds toward zero to tens; Y only while the window stands above the bottom of its room.
	Moved = Drag(37, 14, true);
	assert(Moved.X == 130 && Moved.Y == 60);
	Moved = AcCore::DragUiWindow({0, 0}, 787, 595, 20, 10, 800, 600, true);
	assert(Moved.X == 780 && Moved.Y == 590);
	Moved = AcCore::DragUiWindow({0, 0}, 13, 585, 20, 10, 800, 600, true);
	assert(Moved.X == 10 && Moved.Y == 580);

	// A resize: the named edges follow the pointer, held by the window's limits through the edge that moved.
	using AcCore::EUiWindowEdge;
	AcCore::FUiWindowLimits Limits;
	Limits.MinWidth = 300;
	Limits.MaxWidth = 2000;
	Limits.MinHeight = 100;
	Limits.MaxHeight = 2000;
	const FUiRect Chat{0, 500, 410, 600};
	const auto Resize = [&](EUiWindowEdge Edge, int32_t TravelX, int32_t TravelY, bool bShift = false)
	{
		return AcCore::ResizeUiWindow(Chat, Edge, TravelX, TravelY, Limits, 800, 600, bShift);
	};
	FUiRect Sized = Resize(EUiWindowEdge::Top, 50, -120);
	assert(Sized.Left == 0 && Sized.Top == 380 && Sized.Right == 410 && Sized.Bottom == 600);
	Sized = Resize(EUiWindowEdge::Right, -200, 0);
	assert(Sized.Right == 300 && Sized.Left == 0);
	Sized = Resize(EUiWindowEdge::TopRight, 47, 30);
	assert(Sized.Right == 457 && Sized.Top == 500);
	// The far edges stay inside the parent; with Shift every edge rounds toward zero to tens.
	Sized = Resize(EUiWindowEdge::BottomRight, 500, 300);
	assert(Sized.Right == 800 && Sized.Bottom == 600);
	Sized = Resize(EUiWindowEdge::TopLeft, 37, -123, true);
	assert(Sized.Left == 30 && Sized.Top == 370 && Sized.Right == 410 && Sized.Bottom == 600);
	Sized = Resize(EUiWindowEdge::Left, -40, 0);
	assert(Sized.Left == 0);
	assert(Resize(EUiWindowEdge::Move, 9, 9).Left == 0);
	// A limit the window lacks holds nothing.
	Limits = {};
	Sized = Resize(EUiWindowEdge::Bottom, 0, -95);
	assert(Sized.Bottom == 505);

	FUiLayoutElement Limited = MakeElement(1, 3, 0, 0, 20, 10);
	Limited.BaseState.Properties = {Word(0x3F, 15), Word(0x3C, 40)};
	FUiPanel Sizable;
	Sizable.Build(Limited, 20, 10, 20, 10);
	const AcCore::FUiWindowLimits Read = Sizable.GetWindowLimits();
	assert(Read.MinWidth && *Read.MinWidth == 15 && Read.MaxHeight && *Read.MaxHeight == 40);
	assert(!Read.MaxWidth && !Read.MinHeight);
}

static void RepeatedButtonsKeepTheirOwnState()
{
	FUiLayoutElement Window = MakeElement(1, 3, 0, 0, 12, 8);
	FUiLayoutElement First = MakeElement(2, 3, 0, 0, 4, 4);
	FUiLayoutElement Second = MakeElement(3, 3, 4, 0, 4, 4);
	FUiLayoutElement Button = MakeElement(4, 1, 0, 0, 4, 4);
	Button.DefaultState = 1;
	FUiLayoutState Up;
	Up.Id = 1;
	Up.Images.push_back({0x06000002u, 1});
	FUiLayoutState Ghosted;
	Ghosted.Id = 13;
	Ghosted.Images.push_back({0x06000003u, 1});
	Button.States = {Up, Ghosted};
	First.Children.push_back(Button);
	Second.Children.push_back(Button);
	Window.Children = {First, Second};
	FUiPanel Panel;
	assert(Panel.Build(Window, 12, 8, 12, 8));
	assert(Panel.SetChildGhosted(3, 4, true));
	assert(Panel.MoveElementTo(3, 8, 4));
	const FResources Data;
	FUiCanvas Target = Canvas(12, 8);
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 1, 1) == Green);
	assert(At(Target, 5, 1) == 0);
	assert(At(Target, 9, 5) == Blue);
	Panel.MovePointer(1, 1);
	assert(Panel.PressPointer(0) == 4 && Panel.ReleasePointer() == 4);
	Panel.MovePointer(9, 5);
	assert(Panel.PressPointer(1) == 4 && Panel.ReleasePointer() == 0);
	assert(Panel.SetChildGhosted(3, 4, false));
	Panel.MovePointer(9, 5);
	assert(Panel.PressPointer(2) == 4 && Panel.ReleasePointer() == 4);
	Target = Canvas(12, 8);
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 9, 5) == Green);
}

static void UpdatesOneListRowControlInPlace()
{
	FResources Data;
	FUiLayoutElement List = MakeElement(1, 5, 0, 0, 8, 4);
	FUiLayoutElement SameIdButton = MakeElement(4, 1, 8, 0, 1, 1);
	SameIdButton.Id = List.Id;
	FUiLayoutElement Page = MakeElement(5, 3, 0, 0, 9, 4);
	Page.Children = {SameIdButton, List};
	FUiLayoutElement Row = MakeElement(2, 3, 0, 0, 8, 2);
	FUiLayoutElement Button = MakeElement(3, 1, 0, 0, 4, 2);
	FUiLayoutProperty Toggle = Word(0x0B, 1);
	Toggle.Type = EUiPropertyType::Bool;
	Button.BaseState.Properties = {Toggle};
	for (const uint32_t State : {1u, 6u, 0x0Du})
	{
		FUiLayoutState Appearance;
		Appearance.Id = State;
		Appearance.Images.push_back({State == 1 ? 0x06000001u : State == 6 ? 0x06000002u : 0x06000003u, 1});
		Button.States.push_back(Appearance);
	}
	Row.Children = {Button};
	FUiPanel Panel;
	assert(Panel.Build(Page, 9, 4, 9, 4));
	assert(Panel.SetLayoutList(1, {Row, Row, Row}, -1));
	assert(Panel.ScrollItemList(1, 2));
	assert(Panel.GetItemListScroll(1) == 2);
	AcCore::FUiListRowControl Checked;
	Checked.Highlighted = true;
	AcCore::FUiListRowControl Ghosted;
	Ghosted.Ghosted = true;
	assert(Panel.SetListRowControl(1, 1, 3, Checked));
	assert(Panel.SetListRowControl(1, 2, 3, Ghosted));
	assert(!Panel.SetListRowControl(1, 3, 3, Checked));
	FUiCanvas Target = Canvas(8, 4);
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 0) == Green && At(Target, 0, 2) == Blue);
	Panel.MovePointer(1, 3);
	Panel.PressPointer(1);
	assert(Panel.ReleasePointer() == 0);
	assert(Panel.ScrollItemList(1, -2));
	Target = Canvas(8, 4);
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 0) == Red && At(Target, 0, 2) == Green);
	const FUiSurface PartialMark = Solid(White);
	AcCore::FUiListRowControl Mark;
	Mark.ImageOverride = &PartialMark;
	assert(Panel.SetListRowControl(1, 1, 3, Mark));
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 0) == Red && At(Target, 0, 2) == White);
	Mark.ImageOverride = nullptr;
	assert(Panel.SetListRowControl(1, 1, 3, Mark));
	Panel.Draw(Target, 0, 0, Data.Get());
	assert(At(Target, 0, 2) == Green);
	// A slider position only goes to a slider: a button refuses it.
	AcCore::FUiListRowControl Slide;
	Slide.SliderPosition = 1.0f;
	assert(!Panel.SetListRowControl(1, 1, 3, Slide));
}

static void PositionsAnOptionSliderInAListRow()
{
	// The options page's slider row: its slider is retail's option-slider class (0x10000037), a scrollbar.
	FUiLayoutElement List = MakeElement(1, 5, 0, 0, 20, 4);
	FUiLayoutElement Page = MakeElement(5, 3, 0, 0, 20, 4);
	Page.Children = {List};
	FUiLayoutElement Row = MakeElement(2, 3, 0, 0, 20, 2);
	FUiLayoutElement Slider = MakeElement(3, 0x10000037, 0, 0, 20, 2);
	Slider.Children = {MakeElement(4, 1, 0, 0, 2, 2)};
	Row.Children = {Slider};
	FUiPanel Panel;
	assert(Panel.Build(Page, 20, 4, 20, 4));
	assert(Panel.SetLayoutList(1, {Row}, -1));
	AcCore::FUiListRowControl Slide;
	Slide.SliderPosition = 0.5f;
	assert(Panel.SetListRowControl(1, 0, 3, Slide));
}

int main()
{
	KeepsWindowControlsLikeRetail();
	UpdatesOneListRowControlInPlace();
	PositionsAnOptionSliderInAListRow();
	ResolvesTypeZeroElementsOntoTheirBases();
	DrawsChildrenInRetailOrderWithStateMedia();
	DrawsAfterChildrenWhenAsked();
	ClipsMeterFillsLikeRetail();
	PlacesTextByRetailJustification();
	RestsButtonsAndLaysOutScrollbars();
	FillsItemListsLikeRetail();
	PointerDrivesButtonsAndScrollbars();
	RepeatedButtonsKeepTheirOwnState();
	ScrollsStripListsAcross();
	FillsTextListsLikeRetail();
	FillsLayoutListsWithMixedEntries();
	GhostsButtonsByTheirDefaultState();
	TilesImagesFromTheirOffset();
	DrawsRadarsLikeRetail();
	DrawsToolbarPartsLikeRetail();
	PlaysStateMediaOverTime();
	return 0;
}
