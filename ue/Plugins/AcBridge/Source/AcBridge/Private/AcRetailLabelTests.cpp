#include "AcOriginalViewRetailArt.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailLabelColorsTest, "Mattekar.UI.OriginalView.RetailArt.LabelColorRanges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailLabelColorsTest::RunTest(const FString& Parameters)
{
	std::vector<uint8_t> Bytes;
	const auto Put = [&](uint32 Value, uint32 Count)
	{
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			Bytes.push_back(static_cast<uint8>(Value >> (8 * Index)));
		}
	};
	Put(0x40000002, 4);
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
	Put(0x06000010, 4);
	Put(0, 4);
	const TSharedRef<AcCore::FUiFont> Font = MakeShared<AcCore::FUiFont>();
	if (!TestTrue(TEXT("fixture font decodes"), AcCore::DecodeUiFont(Bytes.data(), Bytes.size(), *Font)))
	{
		return false;
	}
	const TSharedRef<AcCore::FUiSurface> Atlas = MakeShared<AcCore::FUiSurface>();
	Atlas->Kind = AcCore::EUiSurfaceKind::Alpha;
	Atlas->Width = Atlas->Height = 2;
	Atlas->Alpha.assign(4, 0xFF);
	AcCore::FUiPanelResources Resources;
	Resources.FindFont = [Font](uint32_t) { return &Font.Get(); };
	Resources.FindAtlases = [Atlas](const AcCore::FUiFont&)
	{
		return AcCore::FUiFontAtlases{&Atlas.Get(), nullptr};
	};
	const auto Element = [](uint32 Id, uint32 Type, int32 X, int32 Width)
	{
		AcCore::FUiLayoutElement Result;
		Result.Key = Result.Id = Id;
		Result.Type = Type;
		Result.X = X;
		Result.Y = 0;
		Result.Width = Width;
		Result.Height = 4;
		Result.Edges = {1, 1, 1, 1};
		return Result;
	};
	FAcRetailWindowSource Source;
	Source.LayoutWidth = 12;
	Source.LayoutHeight = 4;
	Source.Root = Element(1, 3, 0, 12);
	AcCore::FUiLayoutElement First = Element(2, 3, 0, 6);
	AcCore::FUiLayoutElement Second = Element(3, 3, 6, 6);
	First.Children.push_back(Element(4, 0x0C, 0, 6));
	Second.Children = First.Children;
	Source.Root.Children = {First, Second};
	FAcRetailWindow Window(MoveTemp(Source), MoveTemp(Resources), nullptr);
	Window.SetChildText(2, 4, TEXT("AA"));
	Window.SetChildText(3, 4, TEXT("AA"));
	const TArray<FAcRetailTextColorRange> Colors({{1, 1, 0xFF00FF00u}});
	Window.SetChildTextColors(2, 4, Colors);
	Window.GetBrush();
	TestEqual(TEXT("prefix keeps the authored color"), Window.GetCanvas().Pixels[0], 0xFFFFFFFFu);
	TestEqual(TEXT("suffix is colored"), Window.GetCanvas().Pixels[2], 0xFF00FF00u);
	TestEqual(TEXT("repeated field id in other footer is untouched"), Window.GetCanvas().Pixels[6], 0xFFFFFFFFu);
	Window.SetText(4, TEXT("AA"));
	Window.SetText(4, TEXT("AA"));
	Window.GetBrush();
	TestEqual(TEXT("unscoped text and its cache hit preserve the independent color"),
		Window.GetCanvas().Pixels[2], 0xFF00FF00u);
	Window.SetChildText(2, 4, TEXT("AAA"));
	Window.SetChildText(2, 4, TEXT("AAA"));
	Window.SetChildVisible(3, 4, false);
	Window.GetBrush();
	TestEqual(TEXT("scoped text and its cache hit preserve the independent color"), Window.GetCanvas().Pixels[2], 0xFF00FF00u);
	TestEqual(TEXT("only the selected child hides"), Window.GetCanvas().Pixels[6], 0u);
	TestTrue(TEXT("the window resizes and rebuilds"), Window.ResizeRoot(FIntPoint(14, 4)));
	Window.GetBrush();
	TestEqual(TEXT("rebuild retains color edits"), Window.GetCanvas().Pixels[2], 0xFF00FF00u);
	Window.SetChildTextColors(2, 4, {});
	Window.SetChildText(2, 4, TEXT("AAA"));
	TestTrue(TEXT("the cleared range survives another rebuild"), Window.ResizeRoot(FIntPoint(16, 4)));
	Window.GetBrush();
	TestEqual(TEXT("clearing unchanged text ranges stays clear after rebuild"), Window.GetCanvas().Pixels[2], 0xFFFFFFFFu);
	return true;
}

#endif
