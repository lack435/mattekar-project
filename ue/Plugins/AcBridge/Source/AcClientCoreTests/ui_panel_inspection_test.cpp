#include "AcCore/AcUiPanel.h"

#include <algorithm>
#include <cassert>
#include <vector>

static AcCore::FUiLayoutElement Element(uint32_t Id, uint32_t Type, int32_t X, int32_t Y, int32_t Width, int32_t Height)
{
	AcCore::FUiLayoutElement Result;
	Result.Key = Id;
	Result.Id = Id;
	Result.Type = Type;
	Result.X = X;
	Result.Y = Y;
	Result.Width = Width;
	Result.Height = Height;
	Result.Edges = {1, 1, 1, 1};
	return Result;
}

static void TextTabsClickOnRelease()
{
	AcCore::FUiPanel Panel;
	AcCore::FUiLayoutElement Root = Element(1, 8, 0, 0, 30, 10);
	Root.Children = {Element(2, 0x0C, 0, 0, 10, 10), Element(3, 0x0C, 10, 0, 10, 10),
		Element(4, 0x0C, 20, 0, 10, 10)};
	Panel.RegisterTabButton(2);
	Panel.RegisterTabButton(3);
	assert(Panel.Build(Root, 30, 10, 30, 10));
	assert(Panel.TakesPointerAt(5, 5));
	assert(!Panel.TakesPointerAt(25, 5));

	Panel.MovePointer(5, 5);
	assert(Panel.PressPointer(1.0) == 2);
	Panel.MovePointer(15, 5);
	assert(Panel.ReleasePointer() == 0);

	assert(Panel.PressPointer(2.0) == 3);
	assert(Panel.ReleasePointer() == 3);
	assert(Panel.ReleasePointer() == 0);

	Panel.MovePointer(5, 5);
	assert(Panel.PressPointer(3.0) == 2);
	Panel.LeavePointer();
	assert(Panel.ReleasePointer() == 0);
}

static void ClearsAnElementBox()
{
	// #7399: a frame clears its page container where the page's own drawing stands, at the offset it drew with.
	AcCore::FUiPanel Panel;
	AcCore::FUiLayoutElement Root = Element(1, 3, 0, 0, 10, 8);
	Root.Children = {Element(2, 3, 2, 1, 4, 3)};
	assert(Panel.Build(Root, 10, 8, 10, 8));
	AcCore::FUiCanvas Canvas{10, 8, std::vector<uint32_t>(80, 0xFF102030u)};
	const auto Cleared = [&Canvas] { return std::count(Canvas.Pixels.begin(), Canvas.Pixels.end(), 0u); };
	Panel.ClearElement(Canvas, 2, -1, 0);
	assert(Cleared() == 12 && Canvas.Pixels[1 * 10 + 1] == 0 && Canvas.Pixels[3 * 10 + 4] == 0);
	assert(Canvas.Pixels[1 * 10 + 0] && Canvas.Pixels[1 * 10 + 5] && Canvas.Pixels[4 * 10 + 1]);
	Panel.ClearElement(Canvas, 9, 0, 0);
	Panel.ClearElement(Canvas, 2, 8, 6);
	assert(Cleared() == 12);
	// With the page's drawing, only the pixels it covers clear: a notch it leaves transparent keeps the frame's.
	Canvas.Pixels.assign(80, 0xFF102030u);
	AcCore::FUiCanvas Page{4, 3, std::vector<uint32_t>(12, 0x80000000u)};
	Page.Pixels[0] = 0x00FFFFFFu;
	Panel.ClearElement(Canvas, 2, 0, 0, &Page);
	assert(Cleared() == 11 && Canvas.Pixels[1 * 10 + 2] != 0 && Canvas.Pixels[1 * 10 + 3] == 0);
}

static void CoversWhereItReplaces()
{
	// #7410: a copied image replaces the pixels under it, transparent ones too; a blended one only where it draws.
	AcCore::FUiPanel Panel;
	AcCore::FUiLayoutElement Root = Element(1, 3, 0, 0, 10, 8);
	Root.Children = {Element(2, 3, 1, 1, 3, 2), Element(3, 3, 5, 1, 3, 2), Element(4, 3, 1, 5, 2, 2)};
	assert(Panel.Build(Root, 10, 8, 10, 8));
	AcCore::FUiSurface Clear;
	Clear.Width = 1;
	Clear.Height = 1;
	Clear.Pixels = {0x00000000u};
	AcCore::FUiSurface Solid = Clear;
	Solid.Pixels = {0xFF405060u};
	assert(Panel.SetImageOverride(2, &Clear, AcCore::EUiBlitMode::Normal));
	assert(Panel.SetImageOverride(3, &Clear, AcCore::EUiBlitMode::BlendAll));
	assert(Panel.SetImageOverride(4, &Solid, AcCore::EUiBlitMode::BlendAll));
	AcCore::FUiCanvas Canvas{10, 8, std::vector<uint32_t>(80, 0u)};
	AcCore::FUiCanvas Covered;
	Panel.Draw(Canvas, 0, 0, {}, {}, &Covered);
	assert(Covered.Width == 10 && Covered.Height == 8 && Covered.Pixels.size() == 80);
	assert(std::count(Covered.Pixels.begin(), Covered.Pixels.end(), 0xFF000000u) == 10);
	assert(Covered.Pixels[1 * 10 + 1] && Covered.Pixels[2 * 10 + 3] && Canvas.Pixels[1 * 10 + 1] == 0);
	assert(!Covered.Pixels[1 * 10 + 5] && Covered.Pixels[5 * 10 + 1] && Covered.Pixels[6 * 10 + 2]);
}

int main()
{
	TextTabsClickOnRelease();
	ClearsAnElementBox();
	CoversWhereItReplaces();
	AcCore::FUiPanel Panel;
	assert(Panel.InspectElements().Elements.empty());
	AcCore::FUiLayoutElement Root = Element(100, 3, 10, 20, 30, 30);
	AcCore::FUiLayoutElement Button = Element(200, 1, 20, 5, 20, 10);
	for (uint32_t StateId : {1u, 2u, 3u, 13u})
	{
		AcCore::FUiLayoutState State;
		State.Id = StateId;
		State.Images.push_back({0x06000000u + StateId, 1});
		Button.States.push_back(State);
	}
	AcCore::FUiLayoutProperty Rollover;
	Rollover.Name = 0x13;
	Rollover.Type = AcCore::EUiPropertyType::Bool;
	Rollover.Word = 1;
	Button.BaseState.Properties.push_back(Rollover);
	Root.Children.push_back(Button);
	AcCore::FUiLayoutElement Group = Element(300, 3, 0, 20, 10, 10);
	Group.Children.push_back(Element(200, 1, 0, 0, 5, 5));
	Root.Children.push_back(Group);
	assert(Panel.Build(Root, 100, 100, 100, 100));
	const auto Before = Panel.InspectElements();
	assert(Before.Elements.size() == 4);
	assert(Before.Elements[1].Parent == 0);
	assert(Before.Elements[3].Parent == 2);
	assert(Before.Elements[1].Id == Before.Elements[3].Id);
	assert(Before.Elements[1].bButton && !Before.Elements[1].bGhosted);
	assert(Before.Elements[1].bShown && Before.Elements[1].Box.Right == 40);
	assert(Before.Elements[1].Clip.Right == 30);
	assert(Before.Elements[1].State == 1 && Before.Elements[1].Image == 0x06000001u);
	// Inspection is read-only: it does not enter, press, or advance the media machine.
	assert(Panel.InspectElements().Elements[1].State == 1);
	Panel.MovePointer(22, 7);
	assert(Panel.InspectElements().Elements[1].State == 2);
	assert(Panel.PressPointer(1.0) == 200);
	const auto Pressed = Panel.InspectElements();
	assert(Pressed.Elements[1].State == 3 && Pressed.Elements[1].Image == 0x06000003u);
	assert(Panel.ReleasePointer() == 200);
	assert(Panel.InspectElements().Elements[1].State == 1);
	// The next press still hits the button without another pointer move.
	assert(Panel.PressPointer(1.1) == 200);
	assert(Panel.InspectElements().Elements[1].State == 3);
	assert(Panel.ReleasePointer() == 200);
	Panel.SetGhosted(200, true);
	assert(Panel.InspectElements().Elements[1].bGhosted);
	Panel.SetVisible(300, false);
	const auto Hidden = Panel.InspectElements();
	assert(!Hidden.Elements[2].bVisible && !Hidden.Elements[2].bShown);
	assert(Hidden.Elements[3].bVisible && !Hidden.Elements[3].bShown);
	assert(Hidden.Elements[3].Clip.Right == 0);
	AcCore::FUiSurface Override;
	Panel.SetImageOverride(200, &Override);
	assert(Panel.InspectElements().Elements[1].bImageOverride);
	assert(!Panel.InspectElements().Elements[1].Label && !Panel.InspectElements().Elements[1].Checked);

	// An option check box reports its own label and checked value, so a crawler can tell repeated IDs apart.
	AcCore::FUiPanel Options;
	AcCore::FUiLayoutElement Page = Element(400, 3, 0, 0, 100, 100);
	AcCore::FUiLayoutElement Box = Element(500, 0x10000035u, 0, 0, 50, 10);
	AcCore::FUiLayoutProperty Toggle;
	Toggle.Name = 0x0B;
	Toggle.Type = AcCore::EUiPropertyType::Bool;
	Toggle.Word = 1;
	Box.BaseState.Properties.push_back(Toggle);
	AcCore::FUiLayoutProperty LayoutLabel;
	LayoutLabel.Name = 0x17;
	LayoutLabel.Type = AcCore::EUiPropertyType::String;
	LayoutLabel.InlineText = u"Display Spell Durations";
	Box.BaseState.Properties.push_back(LayoutLabel);
	Page.Children.push_back(Box);
	assert(Options.Build(Page, 100, 100, 100, 100));
	assert(Options.InspectElements().Elements[1].Checked == false);
	// A list row's label is built into its layout as the inline text property.
	assert(*Options.InspectElements().Elements[1].Label == u"Display Spell Durations");
	assert(Options.SetText(500, std::u16string(1100, u'a')));
	const auto Labelled = Options.InspectElements().Elements[1];
	assert(Labelled.Label && Labelled.Label->size() == 1024 && Labelled.bLabelTruncated);
	std::u16string Split(1023, u'a');
	Split += u"\U0001F600";
	assert(Options.SetText(500, Split));
	assert(Options.InspectElements().Elements[1].Label->size() == 1023);
	assert(Options.SetText(500, u"Auto Repeat Attacks"));
	assert(*Options.InspectElements().Elements[1].Label == u"Auto Repeat Attacks");
	assert(!Options.InspectElements().Elements[1].bLabelTruncated);
	Options.MovePointer(5, 5);
	assert(Options.PressPointer(1.0) == 500);
	assert(Options.ReleasePointer() == 500);
	assert(Options.InspectElements().Elements[1].Checked == true);
	return 0;
}
