#include "AcUiSkin.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Layout/Geometry.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SVirtualWindow.h"

static const TCHAR* const GAcUiSkinSetTestJson = TEXT(R"({
	"schema": "mattekar.ui.skin", "version": 1, "name": "test",
	"assetRoot": "/Game/Test", "texturePrefix": "T_Test_", "texelsPerUnit": 1.6,
	"sets": [
		{"set": 80, "texelsPerUnit": 0.8, "assetRoot": "/Game/Test/Set80"},
		{"set": 100, "texelsPerUnit": 1.0, "assetRoot": "/Game/Test/Set100"}
	],
	"pieces": [
		{"name": "frame_thin", "draw": "nine-slice", "size": [358, 358], "pad": 8, "margins": [70, 70, 70, 70],
			"sets": {"80": {"size": [179, 179], "margins": [35, 35, 35, 35]}, "100": {"size": [224, 224], "margins": [44, 44, 44, 44]},
				"120": {"size": [269, 269], "margins": [53, 53, 53, 53]}}},
		{"name": "gem", "draw": "whole", "size": [106, 106], "pad": 14}
	]
})");

// #8689: ACUI ships its art at five densities (sets 80 to 160). The skin keeps the base set's sizes as the layout and
// draws each piece from the set matching the screen scale it lands at, the least dense at or above it, so the art only
// ever scales down a little; a whole picture drawn larger than its box (one sized by text) asks for more.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSkinSetsTest, "Mattekar.UI.Theme.Skin.Sets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSkinSetsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiSkin;
	FSkinSpec Skin;
	FString Error;
	if (!TestTrue(TEXT("the document parses"), Parse(GAcUiSkinSetTestJson, Skin, Error)))
	{
		AddError(Error);
		return false;
	}
	if (TestEqual(TEXT("two other sets"), Skin.Sets.Num(), 2))
	{
		TestEqual(TEXT("set 80's density"), Skin.Sets[0].TexelsPerUnit, 0.8);
		TestEqual(TEXT("set 100's folder"), Skin.Sets[1].AssetRoot, FString(TEXT("/Game/Test/Set100")));
	}
	const FPieceSpec* Frame = Resolve(Skin, TEXT("frame_thin"), NAME_None);
	if (TestNotNull(TEXT("frame_thin"), Frame) && TestEqual(TEXT("a set the skin lacks (120) is ignored"),
		Frame->Sets.Num(), 2))
	{
		TestEqual(TEXT("frame_thin at set 80 points at it"), Frame->Sets[0].SetIndex, 0);
		TestEqual(TEXT("frame_thin's set 100 size"), Frame->Sets[1].SizeTexels, FVector2D(224.0, 224.0));
		TestEqual(TEXT("frame_thin's set 100 margin"), Frame->Sets[1].MarginTexels.Left, 44.0f);
		TestEqual(TEXT("the layout stays the base set's"), Frame->Display, FVector2D(358.0 / 1.6, 358.0 / 1.6));
	}

	// The pick: base 160 plus 80, 100, 120 and 140, given in no order.
	FPiece Piece;
	Piece.Brush = *FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"));
	Piece.Brush.ImageSize = FVector2D(20.0, 20.0);
	Piece.TexelsPerUnit = 1.6f;
	for (const float Density : {1.2f, 0.8f, 1.4f, 1.0f})
	{
		FPieceSet& Set = Piece.Sets.AddDefaulted_GetRef();
		Set.Brush = Piece.Brush;
		Set.TexelsPerUnit = Density;
	}
	const auto PickedAt = [&Piece](float PixelsPerUnit) { return Piece.PickSet(PixelsPerUnit).TexelsPerUnit; };
	TestEqual(TEXT("UI 1.0 draws set 100"), PickedAt(1.0f), 1.0f);
	TestEqual(TEXT("a hair over 1.0 still draws set 100"), PickedAt(1.005f), 1.0f);
	TestEqual(TEXT("UI 1.25 draws set 140 (the nearest at or above)"), PickedAt(1.25f), 1.4f);
	TestEqual(TEXT("UI 1.5 draws set 160"), PickedAt(1.5f), 1.6f);
	TestEqual(TEXT("past the densest set, the densest"), PickedAt(2.0f), 1.6f);
	TestEqual(TEXT("below the least dense set, the least dense"), PickedAt(0.5f), 0.8f);
	FPiece Lone;
	Lone.TexelsPerUnit = 1.6f;
	TestTrue(TEXT("a piece with one set always draws it"), Lone.PickSet(1.0f).Brush == &Lone.Brush);

	// The scale a draw lands at: the geometry's (UI scale times DPI); a whole picture stretched past its box asks more.
	const FGeometry AtOne = FGeometry::MakeRoot(FVector2D(128.0, 128.0), FSlateLayoutTransform(1.0f));
	const FGeometry AtOneQuarter = FGeometry::MakeRoot(FVector2D(128.0, 128.0), FSlateLayoutTransform(1.25f));
	TestEqual(TEXT("the geometry's scale"), GetPixelsPerUnit(Piece, AtOneQuarter, FVector2f(20.0f, 20.0f)), 1.25f,
		0.001f);
	TestEqual(TEXT("a whole picture at twice its box"), GetPixelsPerUnit(Piece, AtOne, FVector2f(40.0f, 30.0f)), 2.0f,
		0.001f);
	TestEqual(TEXT("a whole picture drawn smaller asks no fewer"), GetPixelsPerUnit(Piece, AtOne, FVector2f(10.0f, 10.0f)),
		1.0f, 0.001f);
	FPiece Box = Piece;
	Box.Brush.DrawAs = ESlateBrushDrawType::Box;
	TestEqual(TEXT("a nine-slice's edges keep their size at any box"),
		GetPixelsPerUnit(Box, AtOne, FVector2f(80.0f, 80.0f)), 1.0f, 0.001f);

	// Draw renders the picked set in its own texel space: a 20-unit box is 20 * density texels, scaled back to 20.
	if (FApp::CanEverRender())
	{
		const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(128.0, 128.0));
		const auto DrawnTexels = [&](const FGeometry& Geometry)
		{
			FSlateWindowElementList Elements(Window);
			Draw(Box, Elements, 0, Geometry, FVector2f::ZeroVector, FVector2f(20.0f, 20.0f), ESlateDrawEffect::None,
				FLinearColor::White);
			const auto& Boxes = Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>();
			return Boxes.Num() == 1 ? Boxes[0].GetLocalSize().X : -1.0f;
		};
		TestEqual(TEXT("UI 1.0 draws set 100's texels"), DrawnTexels(AtOne), 20.0f, 0.01f);
		TestEqual(TEXT("UI 1.25 draws set 140's texels"), DrawnTexels(AtOneQuarter), 28.0f, 0.01f);
		TestEqual(TEXT("UI 1.5 draws set 160's texels"),
			DrawnTexels(FGeometry::MakeRoot(FVector2D(128.0, 128.0), FSlateLayoutTransform(1.5f))), 32.0f, 0.01f);
	}

	// The shipped ACUI skin: every set's texture loads, and its margins keep their layout size in every set.
	const FSkinSpec* ShippedSkin = FindSkin(TEXT("acui"));
	const FPieceSpec* ShippedSpec = ShippedSkin ? Resolve(*ShippedSkin, TEXT("frame_thin"), NAME_None) : nullptr;
	if (const FPiece* Shipped = ShippedSpec ? FindIn(TEXT("acui"), TEXT("frame_thin")) : nullptr)
	{
		TestEqual(TEXT("ACUI frame_thin loads all four other sets"), Shipped->Sets.Num(), 4);
		// Slate sizes a nine-slice's edge as its margin share of the texture's own width; drawn in the set's texel
		// space and scaled by 1 / its density, that is the edge in layout units.
		const float BaseMargin = Shipped->Brush.Margin.Left * static_cast<float>(Shipped->Brush.ImageSize.X);
		for (const FPieceSetSpec& SetSpec : ShippedSpec->Sets)
		{
			const float Density = static_cast<float>(ShippedSkin->Sets[SetSpec.SetIndex].TexelsPerUnit);
			const FPieceSet* Set = Shipped->Sets.FindByPredicate([Density](const FPieceSet& Each)
				{ return FMath::IsNearlyEqual(Each.TexelsPerUnit, Density); });
			if (TestNotNull(FString::Printf(TEXT("ACUI frame_thin's set %.0f loaded"), Density * 100.0f), Set))
			{
				TestEqual(FString::Printf(TEXT("ACUI frame_thin's margin at set %.0f, in layout units"), Density * 100.0f),
					Set->Brush.Margin.Left * static_cast<float>(SetSpec.SizeTexels.X) / Density, BaseMargin,
					1.0f / Density);
			}
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
