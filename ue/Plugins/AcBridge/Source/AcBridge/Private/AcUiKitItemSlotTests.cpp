#include "Kit/AcUiItemSlot.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInventoryHelpers.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/SAcUiItemSlot.h"
#include "Materials/MaterialInstanceDynamic.h"

#include "Blueprint/DragDropOperation.h"
#include "Blueprint/WidgetTree.h"
#include "Engine/Texture2D.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/HittestGrid.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Types/PaintArgs.h"
#include "UObject/Package.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SVirtualWindow.h"

#include "AcHudLayoutTestViewport.h"

// ADR 0046 P3-20b kit: UAcUiItemSlot, one tile that paints every state inside itself. Its paint is
// resolved from the theme (AcUiKitStyle::ResolveItemSlotPaint), which the first test holds to the
// tokens in both contrasts; the rest build real slots and drive their Slate events.

struct FAcUiItemSlotTestAccess
{
	static TSharedPtr<SAcUiItemSlot> Slate(const UAcUiItemSlot& ItemSlot) { return ItemSlot.MySlot; }
	static bool Drop(UAcUiItemSlot& ItemSlot, UDragDropOperation* Operation, const FVector2D& ScreenPosition)
	{
		return ItemSlot.DeliverDrop(Operation, ScreenPosition);
	}
};

namespace AcUiKitItemSlotTests
{
	UAcUiItemSlot* MakeSlot(UWidgetTree& Tree, const TCHAR* Name, bool bFilled)
	{
		UAcUiItemSlot* ItemSlot = Tree.ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(), FName(Name));
		if (bFilled)
		{
			FAcUiItemArt Art;
			Art.Base = NewObject<UTexture2D>(GetTransientPackage());
			ItemSlot->SetArt(Art);
		}
		return ItemSlot;
	}

	FPointerEvent Pointer(const FKey& Button, const FVector2D& ScreenPosition = FVector2D(10.0, 10.0))
	{
		return FPointerEvent(0, ScreenPosition, ScreenPosition, TSet<FKey>({Button}), Button, 0.0f, FModifierKeysState());
	}
}

// Each state paints what its tokens say, in both contrasts: a filled slot at rest paints nothing but
// its art; an empty one is a well in its edge; the pointer lays a wash over art (never over an empty
// or pending slot); a selected slot is ringed in gold with a keyline, an open container in gold alone;
// a drag's verdict is the strongest state (a refusal's red ring and scrim over the selection); an
// insertion is a bar; a pending item's art fades; selection mode marks a corner, hollow or checked.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitItemSlotPaintTest,
	"Mattekar.UI.Kit.ItemSlot.PaintFollowsState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitItemSlotPaintTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiKitStyle::FItemSlotPaint;
	using AcUiKitStyle::FItemSlotState;
	const FLinearColor Clear = FLinearColor::Transparent;
	for (const bool bHighContrast : {false, true})
	{
		const TCHAR* Variant = bHighContrast ? TEXT("high contrast") : TEXT("normal");
		const auto Token = [bHighContrast](const TCHAR* Name) { return AcUiTheme::Get().Get(Name, bHighContrast); };
		const auto Paint = [bHighContrast](FItemSlotState State) { return AcUiKitStyle::ResolveItemSlotPaint(State, bHighContrast); };
		const FLinearColor Gold = Token(TEXT("color.selectionEdge"));
		const FLinearColor Keyline = Token(TEXT("slot.keyline"));

		const FItemSlotPaint Rest = Paint(FItemSlotState());
		TestTrue(FString::Printf(TEXT("%s: a filled slot at rest is its art alone"), Variant), Rest.Wash == Clear &&
			Rest.RingWidth == 0.0f && Rest.Well == Clear && Rest.InsertBar == Clear && Rest.CheckFill == Clear &&
			Rest.ArtAlpha == 1.0f);
		FItemSlotState Empty;
		Empty.bEmpty = true;
		Empty.bHovered = true;
		const FItemSlotPaint EmptyPaint = Paint(Empty);
		TestTrue(FString::Printf(TEXT("%s: an empty slot is a color.panelInset well in a slot.emptyEdge, lifted by nothing"),
			Variant), EmptyPaint.Well == Token(TEXT("color.panelInset")) && EmptyPaint.WellEdge == Token(TEXT("slot.emptyEdge")) &&
			EmptyPaint.Wash == Clear);

		FItemSlotState Hovered;
		Hovered.bHovered = true;
		TestTrue(FString::Printf(TEXT("%s: the pointer lays slot.hoverWash over the art"), Variant),
			Paint(Hovered).Wash == Token(TEXT("slot.hoverWash")) && Paint(Hovered).RingWidth == 0.0f);
		FItemSlotState Pending = Hovered;
		Pending.bPending = true;
		TestTrue(FString::Printf(TEXT("%s: a pending item's art fades, and the pointer does not lift it"), Variant),
			Paint(Pending).ArtAlpha == AcUiKitMetrics::ItemSlotPendingArtAlpha && Paint(Pending).Wash == Clear);
		FItemSlotState Dimmed = Hovered;
		Dimmed.bDimmed = true;
		TestTrue(FString::Printf(TEXT("%s: a dimmed item's art fades, and the pointer still lifts it"), Variant),
			Paint(Dimmed).ArtAlpha == AcUiKitMetrics::ItemSlotDimmedArtAlpha && Paint(Dimmed).Wash == Token(TEXT("slot.hoverWash")));
		FItemSlotState DimmedEmpty = Empty;
		DimmedEmpty.bDimmed = true;
		TestEqual(FString::Printf(TEXT("%s: an empty slot has no art to dim"), Variant), Paint(DimmedEmpty).ArtAlpha, 1.0f);

		FItemSlotState Selected;
		Selected.bSelected = true;
		const FItemSlotPaint SelectedPaint = Paint(Selected);
		TestTrue(FString::Printf(TEXT("%s: selected is a 2 px gold ring with a keyline inside it, and no wash"), Variant),
			SelectedPaint.Ring == Gold && SelectedPaint.RingWidth == AcUiKitMetrics::SelectedEdgeWidth &&
			SelectedPaint.RingKeyline == Keyline && SelectedPaint.Wash == Clear);
		FItemSlotState Open;
		Open.bOpen = true;
		TestTrue(FString::Printf(TEXT("%s: an open container is ringed in gold alone"), Variant),
			Paint(Open).Ring == Gold && Paint(Open).RingKeyline == Clear);

		FItemSlotState Accept;
		Accept.Drop = EAcUiItemSlotDrop::Accept;
		TestTrue(FString::Printf(TEXT("%s: a drop it takes is the gold ring over slot.acceptWash"), Variant),
			Paint(Accept).Ring == Gold && Paint(Accept).Wash == Token(TEXT("slot.acceptWash")) && !Paint(Accept).bIntoArrow);
		FItemSlotState Into;
		Into.Drop = EAcUiItemSlotDrop::Into;
		TestTrue(FString::Printf(TEXT("%s: into a container adds its arrow"), Variant), Paint(Into).bIntoArrow &&
			Paint(Into).Ring == Gold);
		FItemSlotState Reject = Selected;
		Reject.Drop = EAcUiItemSlotDrop::Reject;
		const FItemSlotPaint RejectPaint = Paint(Reject);
		TestTrue(FString::Printf(TEXT("%s: a refusal is a color.negative ring and slot.rejectScrim, over the selection"), Variant),
			RejectPaint.Ring == Token(TEXT("color.negative")) && RejectPaint.RingKeyline == Keyline &&
			RejectPaint.Wash == Token(TEXT("slot.rejectScrim")));
		// Retail's verdict art is the verdict: no wash or arrow; its ring only in High Contrast (under the
		// art), else the selection's ring shows as with no verdict.
		FItemSlotState ArtReject = Reject;
		ArtReject.bDropArt = true;
		const FItemSlotPaint ArtRejectPaint = Paint(ArtReject);
		TestTrue(FString::Printf(TEXT("%s: a refusal's art takes the scrim away, and keeps its ring only in high contrast"), Variant),
			ArtRejectPaint.Wash == Clear && ArtRejectPaint.Ring == (bHighContrast ? Token(TEXT("color.negative")) : Gold));
		FItemSlotState ArtInto = Into;
		ArtInto.bDropArt = true;
		ArtInto.bHovered = true;
		TestTrue(FString::Printf(TEXT("%s: into's art takes the wash (the hover's too) and the arrow away"), Variant),
			Paint(ArtInto).Wash == Clear &&
			!Paint(ArtInto).bIntoArrow && Paint(ArtInto).RingWidth == (bHighContrast ? AcUiKitMetrics::SelectedEdgeWidth : 0.0f));
		FItemSlotState ArtLegal;
		ArtLegal.Drop = EAcUiItemSlotDrop::Legal;
		ArtLegal.bDropArt = true;
		TestTrue(FString::Printf(TEXT("%s: a legal place ignores art: its thin ring"), Variant),
			Paint(ArtLegal).RingWidth == AcUiKitMetrics::ItemSlotLegalRingWidth);
		FItemSlotState Legal;
		Legal.Drop = EAcUiItemSlotDrop::Legal;
		TestTrue(FString::Printf(TEXT("%s: a legal place is a gold ring alone, no keyline or wash"), Variant), Paint(Legal).Ring == Gold &&
			Paint(Legal).RingWidth == AcUiKitMetrics::ItemSlotLegalRingWidth && Paint(Legal).RingKeyline == Clear);
		FItemSlotState LockedEmpty;
		LockedEmpty.bEmpty = true;
		LockedEmpty.bLocked = true;
		const FItemSlotPaint LockedEmptyPaint = Paint(LockedEmpty);
		TestTrue(FString::Printf(TEXT("%s: a locked empty place is a dimmed well under a color.textMuted padlock"), Variant),
			LockedEmptyPaint.Well.A < EmptyPaint.Well.A && LockedEmptyPaint.WellEdge.A < EmptyPaint.WellEdge.A &&
			LockedEmptyPaint.LockGlyph == Token(TEXT("color.textMuted")) && EmptyPaint.LockGlyph == Clear);
		FItemSlotState LockedFilled;
		LockedFilled.bLocked = true;
		TestTrue(FString::Printf(TEXT("%s: an item in a locked place wears a color.warning ring, and no padlock"), Variant),
			Paint(LockedFilled).Ring == Token(TEXT("color.warning")) && Paint(LockedFilled).RingKeyline == Keyline &&
			Paint(LockedFilled).LockGlyph == Clear);
		FItemSlotState LockedRejected = LockedEmpty;
		LockedRejected.Drop = EAcUiItemSlotDrop::Reject;
		TestTrue(FString::Printf(TEXT("%s: a drag over a locked place is refused"), Variant),
			Paint(LockedRejected).Ring == Token(TEXT("color.negative")));
		FItemSlotState After;
		After.Drop = EAcUiItemSlotDrop::InsertAfter;
		TestTrue(FString::Printf(TEXT("%s: an insertion is a color.accent bar on the trailing edge"), Variant),
			Paint(After).InsertBar == Token(TEXT("color.accent")) && Paint(After).bInsertAfter && Paint(After).RingWidth == 0.0f);

		FItemSlotState Hollow;
		Hollow.Check = EAcUiItemSlotCheck::Hollow;
		TestTrue(FString::Printf(TEXT("%s: selection mode's mark is hollow: a dark square in a gold rim"), Variant),
			Paint(Hollow).CheckRim == Gold && Paint(Hollow).CheckFill.A > 0.0f && Paint(Hollow).CheckFill.A < 1.0f &&
			Paint(Hollow).CheckTick == Clear);
		FItemSlotState Checked;
		Checked.Check = EAcUiItemSlotCheck::Checked;
		TestTrue(FString::Printf(TEXT("%s: checked is gold with a keyline tick and rim"), Variant),
			Paint(Checked).CheckFill == Gold && Paint(Checked).CheckTick == Keyline && Paint(Checked).CheckRim == Keyline);
		TestTrue(FString::Printf(TEXT("%s: the count and marks read over their keyline"), Variant),
			Rest.Keyline == Keyline && Rest.Count == Token(TEXT("color.text")) && Rest.Star == Token(TEXT("color.accent")));
	}
	return true;
}

// A filled slot at rest is its art alone: no plate, frame or padding, as big as its tile at each
// size, so tiles abut. A label makes it a row, wider than its tile. A stack's count shortens to fit
// its tile; an empty slot shows none.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitItemSlotNoRestingFrameTest,
	"Mattekar.UI.Kit.ItemSlot.NoRestingFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitItemSlotNoRestingFrameTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitItemSlotTests;
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UAcUiItemSlot* ItemSlot = MakeSlot(*Tree, TEXT("KitTestItemSlot"), true);
	const FButtonStyle& Style = ItemSlot->GetStyle();
	TestTrue(TEXT("no plate at rest, under the pointer or pressed"), Style.Normal.DrawAs == ESlateBrushDrawType::NoDrawType &&
		Style.Hovered.DrawAs == ESlateBrushDrawType::NoDrawType && Style.Pressed.DrawAs == ESlateBrushDrawType::NoDrawType);
	TestTrue(TEXT("and no padding"), Style.NormalPadding == FMargin(0.0f) && Style.PressedPadding == FMargin(0.0f));
	const TSharedRef<SWidget> Slate = ItemSlot->TakeWidget();
	ON_SCOPE_EXIT { ItemSlot->ReleaseSlateResources(true); };
	for (const int32 Tile : {32, 48, 64})
	{
		ItemSlot->SetTileSize(Tile);
		Slate->SlatePrepass(1.0f);
		const FVector2D Desired = FVector2D(Slate->GetDesiredSize());
		TestTrue(FString::Printf(TEXT("a %d px slot is %d px square (%.1f x %.1f)"), Tile, Tile, Desired.X, Desired.Y),
			Desired.Equals(FVector2D(Tile, Tile), 0.01));
	}
	const AcUiKitStyle::FItemSlotPaint Paint = AcUiKitStyle::ResolveItemSlotPaint(AcUiKitStyle::FItemSlotState(), false);
	TestTrue(TEXT("its paint at rest has no ring, wash or well"), Paint.RingWidth == 0.0f && Paint.Wash.A == 0.0f &&
		Paint.Well.A == 0.0f);
	ItemSlot->SetLabel(FText::FromString(TEXT("Synthetic Pyreal")));
	Slate->SlatePrepass(1.0f);
	TestTrue(TEXT("a label makes it a row, wider than its tile"), Slate->GetDesiredSize().X > 64.0);
	ItemSlot->SetLabel(FText::GetEmpty());
	ItemSlot->SetTileSize(48);
	ItemSlot->SetCount(7);
	TestEqual(TEXT("a small stack's whole count"), ItemSlot->GetCountText().ToString(), FString(TEXT("7")));
	if (FApp::CanEverRender())
	{
		ItemSlot->SetCount(2500000);
		TestTrue(FString::Printf(TEXT("a large one shortened to fit ('%s')"), *ItemSlot->GetCountText().ToString()),
			ItemSlot->GetCountText().ToString().EndsWith(TEXT("M")));
	}
	TestEqual(TEXT("shortened, rounded down"), UAcUiItemSlot::ShortCountText(25999, [](const FText& Text)
	{
		return Text.ToString().Len() <= 3;
	}).ToString(), FString(TEXT("25k")));
	ItemSlot->ClearArt();
	TestTrue(TEXT("an empty slot shows no count"), ItemSlot->IsEmpty() && ItemSlot->GetCountText().IsEmpty());
	return true;
}

// Inspect the real Slate paint output: the count stays on one line inside the allotted tile,
// including the outline and font rasterization at fractional layout scales.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitItemSlotCountPaintTest,
	"Mattekar.UI.Kit.ItemSlot.CountPaintFits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitItemSlotCountPaintTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("Count paint requires a Slate renderer."));
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UAcUiItemSlot* ItemSlot = AcUiKitItemSlotTests::MakeSlot(*Tree, TEXT("KitTestCountSlot"), true);
	ItemSlot->SetTileSize(48);
	ItemSlot->TakeWidget();
	ON_SCOPE_EXIT { ItemSlot->ReleaseSlateResources(true); };
	const TSharedPtr<SAcUiItemSlot> Slate = FAcUiItemSlotTestAccess::Slate(*ItemSlot);
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(128.0, 128.0));
	FHittestGrid Grid;
	const FPaintArgs Args(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f);
	for (const float TextScale : {1.0f, 1.5f})
	{
		AcUiPresentation::SetTextScaleOverride(TextScale);
		for (const float LayoutScale : {0.625f, 1.0f, 1.25f})
		{
			for (const float Tile : {48.0f, 36.0f})
			{
				const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(Tile, Tile), FSlateLayoutTransform(LayoutScale));
				Slate->SlatePrepass(LayoutScale);
				for (const int32 Count : {999, 1000, 1016, 1999, 9999, 25000})
				{
					ItemSlot->SetCount(Count);
					FSlateWindowElementList Elements(Window);
					Slate->OnPaint(Args, Geometry, FSlateRect(0.0f, 0.0f, 128.0f, 128.0f), Elements, 0, FWidgetStyle(), true);
					const FSlateDrawElementArray<FSlateTextElement>& TextElements =
						Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Text)>();
					if (!TestEqual(TEXT("one count text element"), TextElements.Num(), 1))
					{
						return false;
					}
					const FSlateTextElement& Element = TextElements[0];
					const FString Painted(Element.GetText());
					const FSlateFontInfo& Font = Element.GetFontInfo();
					const FVector2D Extent = Measure->Measure(FText::FromString(Painted), Font, LayoutScale) / LayoutScale;
					const float Outline = FMath::RoundToFloat(Font.OutlineSettings.OutlineSize * LayoutScale) / LayoutScale;
					const float Left = Element.GetPosition().X / LayoutScale;
					const float Top = Element.GetPosition().Y / LayoutScale;
					const FString Context = FString::Printf(TEXT("%d ('%s'), tile %.0f, text %.1f, layout %.3f"),
						Count, *Painted, Tile, TextScale, LayoutScale);
					TestFalse(Context + TEXT(": no line break"), Painted.Contains(TEXT("\n")));
					const float LineHeight = Measure->Measure(FText::FromString(TEXT("0")), Font, LayoutScale).Y / LayoutScale;
					TestTrue(Context + TEXT(": one line high"), FMath::IsNearlyEqual(Extent.Y, LineHeight, 0.01));
					TestTrue(Context + FString::Printf(TEXT(": horizontal bounds %.2f..%.2f"), Left - Outline, Left + Extent.X + Outline),
						Left - Outline >= 0.0f && Left + Extent.X + Outline <= Tile);
					TestTrue(Context + TEXT(": inside tile vertically"), Top >= 0.0f && Top + Extent.Y <= Tile + 0.01f);
				}
			}
		}
	}
	return true;
}

// An empty slot's edge is the same whole number of pixels on every side and at every place, at any
// layout scale (the user's review: at a fractional UI Scale some edges came out a pixel wider), and its
// well fills exactly the edge's outer rectangle. The state ring and its keyline sit on whole pixels too.
// Measured as the batcher draws: each box's corners through its render transform, rounded to pixels.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitItemSlotEmptyEdgeSnapsTest,
	"Mattekar.UI.Kit.ItemSlot.EmptyEdgeSnaps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitItemSlotEmptyEdgeSnapsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("Slot paint requires a Slate renderer."));
		return true;
	}
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UAcUiItemSlot* ItemSlot = AcUiKitItemSlotTests::MakeSlot(*Tree, TEXT("KitTestEmptyEdgeSlot"), false);
	ItemSlot->SetTileSize(36);
	ItemSlot->TakeWidget();
	ON_SCOPE_EXIT { ItemSlot->ReleaseSlateResources(true); };
	const TSharedPtr<SAcUiItemSlot> Slate = FAcUiItemSlotTestAccess::Slate(*ItemSlot);
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(256.0, 256.0));
	FHittestGrid Grid;
	const FPaintArgs Args(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f);
	struct FPixelRect
	{
		FVector2f Min = FVector2f::ZeroVector;
		FVector2f Max = FVector2f::ZeroVector;
		FVector2f Size() const { return Max - Min; }
	};
	const auto Pixels = [](const FSlateBoxElement& Box)
	{
		const FSlateRenderTransform& Render = Box.GetRenderTransform();
		const FVector2f Local(Box.GetLocalSize());
		const FVector2f A = Render.TransformPoint(FVector2f::ZeroVector);
		const FVector2f B = Render.TransformPoint(Local);
		FPixelRect Rect;
		Rect.Min = FVector2f(FMath::RoundToFloat(A.X), FMath::RoundToFloat(A.Y));
		Rect.Max = FVector2f(FMath::RoundToFloat(B.X), FMath::RoundToFloat(B.Y));
		return Rect;
	};
	const auto Paint = [&](float LayoutScale, float Offset, TArray<FSlateBoxElement>& OutBoxes)
	{
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(36.0, 36.0),
			FSlateLayoutTransform(LayoutScale, FVector2D(Offset, Offset) * LayoutScale));
		Slate->SlatePrepass(LayoutScale);
		FSlateWindowElementList Elements(Window);
		Slate->OnPaint(Args, Geometry, FSlateRect(0.0f, 0.0f, 256.0f, 256.0f), Elements, 0, FWidgetStyle(), true);
		OutBoxes = Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>();
	};
	const AcUiKitStyle::FItemSlotPaint Colors = [] {
		AcUiKitStyle::FItemSlotState State;
		State.bEmpty = true;
		return AcUiKitStyle::ResolveItemSlotPaint(State, AcUiPresentation::IsHighContrast());
	}();
	for (const float LayoutScale : {1.0f, 1.25f, 1.333f, 1.5f})
	{
		const float Expected = FMath::Max(1.0f, FMath::RoundToFloat(AcUiKitMetrics::ItemSlotEmptyEdgeWidth * LayoutScale));
		for (const float Offset : {0.0f, 0.3f, 0.5f, 0.7f, 10.4f})
		{
			const FString Context = FString::Printf(TEXT("layout %.3f, offset %.1f"), LayoutScale, Offset);
			TArray<FSlateBoxElement> Boxes;
			Paint(LayoutScale, Offset, Boxes);
			TArray<FPixelRect> Edges;
			FPixelRect Well;
			bool bWell = false;
			for (const FSlateBoxElement& Box : Boxes)
			{
				if (Box.GetTint().Equals(Colors.WellEdge))
				{
					Edges.Add(Pixels(Box));
				}
				else if (Box.GetTint().Equals(Colors.Well))
				{
					Well = Pixels(Box);
					bWell = true;
				}
			}
			if (!TestEqual(Context + TEXT(": four edges"), Edges.Num(), 4) || !TestTrue(Context + TEXT(": a well"), bWell))
			{
				return false;
			}
			FPixelRect Outer = Edges[0];
			for (const FPixelRect& Edge : Edges)
			{
				const float Thickness = FMath::Min(Edge.Size().X, Edge.Size().Y);
				TestEqual(Context + FString::Printf(TEXT(": an edge at (%.0f, %.0f) is %.0f px"), Edge.Min.X, Edge.Min.Y, Expected),
					Thickness, Expected);
				Outer.Min = FVector2f(FMath::Min(Outer.Min.X, Edge.Min.X), FMath::Min(Outer.Min.Y, Edge.Min.Y));
				Outer.Max = FVector2f(FMath::Max(Outer.Max.X, Edge.Max.X), FMath::Max(Outer.Max.Y, Edge.Max.Y));
			}
			TestTrue(Context + TEXT(": the well fills the edge's outer rectangle"), Well.Min == Outer.Min && Well.Max == Outer.Max);
		}
	}

	// Selected: the gold ring is its width in whole pixels, the keyline one pixel against it, no gap.
	ItemSlot->SetArt([] {
		FAcUiItemArt Art;
		Art.Base = NewObject<UTexture2D>(GetTransientPackage());
		return Art;
	}());
	ItemSlot->SetSelected(true);
	const AcUiKitStyle::FItemSlotPaint Selected = [] {
		AcUiKitStyle::FItemSlotState State;
		State.bSelected = true;
		return AcUiKitStyle::ResolveItemSlotPaint(State, AcUiPresentation::IsHighContrast());
	}();
	for (const float LayoutScale : {1.25f, 1.333f})
	{
		const FString Context = FString::Printf(TEXT("selected, layout %.3f"), LayoutScale);
		TArray<FSlateBoxElement> Boxes;
		Paint(LayoutScale, 0.3f, Boxes);
		const float RingPx = FMath::Max(1.0f, FMath::RoundToFloat(Selected.RingWidth * LayoutScale));
		float RingLeft = -1.0f;
		float KeylineLeft = -1.0f;
		for (const FSlateBoxElement& Box : Boxes)
		{
			const FPixelRect Rect = Pixels(Box);
			const bool bRing = Box.GetTint().Equals(Selected.Ring);
			const bool bKeyline = Box.GetTint().Equals(Selected.RingKeyline);
			if (!bRing && !bKeyline)
			{
				continue;
			}
			TestEqual(Context + TEXT(": a side's thickness"), FMath::Min(Rect.Size().X, Rect.Size().Y), bRing ? RingPx : 1.0f);
			if (Rect.Size().X < Rect.Size().Y)
			{
				// A left or right side: keep the leftmost of each.
				float& Left = bRing ? RingLeft : KeylineLeft;
				Left = Left < 0.0f ? Rect.Min.X : FMath::Min(Left, Rect.Min.X);
			}
		}
		TestEqual(Context + TEXT(": the keyline sits against the ring"), KeylineLeft - RingLeft, RingPx);
	}
	return true;
}

// F3b: the fullness meter (a pack's capacity, an item's units) is retail's StructureBar in proportion:
// 5 x 30 at (26, 1) on 32 px of art (layout 0x21000037), so it keeps its shape at every tile size (the
// user's review: thin on a Large tile, thick on a Small one), on whole pixels, filled from the bottom.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitItemSlotFullnessScalesTest,
	"Mattekar.UI.Kit.ItemSlot.FullnessScales",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitItemSlotFullnessScalesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("Slot paint requires a Slate renderer."));
		return true;
	}
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UAcUiItemSlot* ItemSlot = AcUiKitItemSlotTests::MakeSlot(*Tree, TEXT("KitTestFullnessSlot"), true);
	ItemSlot->SetFullness(0.5f, EAcUiTone::Positive);
	ItemSlot->TakeWidget();
	ON_SCOPE_EXIT { ItemSlot->ReleaseSlateResources(true); };
	const TSharedPtr<SAcUiItemSlot> Slate = FAcUiItemSlotTestAccess::Slate(*ItemSlot);
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(256.0, 256.0));
	FHittestGrid Grid;
	const FPaintArgs Args(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f);
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	const FLinearColor Track = AcUiTheme::Get().Get(TEXT("control.trackFill"), bHighContrast);
	const FLinearColor Fill = AcUiKitStyle::ToneColor(EAcUiTone::Positive, bHighContrast);
	struct FCase
	{
		int32 Tile;
		int32 Inset;
	};
	// The grid's three icon sizes (art fills the tile), and a pack's 32 px of art in its 36 cell.
	for (const FCase Case : {FCase{32, 0}, FCase{48, 0}, FCase{64, 0}, FCase{36, 2}})
	{
		ItemSlot->SetTileSize(Case.Tile);
		ItemSlot->SetArtInset(Case.Inset);
		const float Art = static_cast<float>(Case.Tile - 2 * Case.Inset);
		const float Scale = Art / 32.0f;
		const FString Context = FString::Printf(TEXT("tile %d, art %.0f"), Case.Tile, Art);
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(Case.Tile, Case.Tile), FSlateLayoutTransform(1.0f));
		Slate->SlatePrepass(1.0f);
		FSlateWindowElementList Elements(Window);
		Slate->OnPaint(Args, Geometry, FSlateRect(0.0f, 0.0f, 256.0f, 256.0f), Elements, 0, FWidgetStyle(), true);
		bool bTrack = false;
		bool bFill = false;
		FVector2f TrackMin = FVector2f::ZeroVector;
		FVector2f TrackMax = FVector2f::ZeroVector;
		FVector2f FillMin = FVector2f::ZeroVector;
		FVector2f FillMax = FVector2f::ZeroVector;
		for (const FSlateBoxElement& Box : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
		{
			const FSlateRenderTransform& Render = Box.GetRenderTransform();
			const FVector2f Min = Render.TransformPoint(FVector2f::ZeroVector);
			const FVector2f Max = Render.TransformPoint(FVector2f(Box.GetLocalSize()));
			if (Box.GetTint().Equals(Track))
			{
				bTrack = true;
				TrackMin = Min;
				TrackMax = Max;
			}
			else if (Box.GetTint().Equals(Fill))
			{
				bFill = true;
				FillMin = Min;
				FillMax = Max;
			}
		}
		if (!TestTrue(Context + TEXT(": the meter paints its track and its fill"), bTrack && bFill))
		{
			return false;
		}
		// The meter's box is its track and a 1 px keyline round it: 5 x 30 of every 32 px of art.
		const FVector2f Outer = TrackMax - TrackMin + FVector2f(2.0f, 2.0f);
		TestTrue(Context + FString::Printf(TEXT(": %.0f x %.0f is 5 x 30 in proportion"), Outer.X, Outer.Y),
			FMath::Abs(Outer.X - 5.0f * Scale) <= 1.0f && FMath::Abs(Outer.Y - 30.0f * Scale) <= 1.0f);
		TestTrue(Context + TEXT(": at retail's place, (26, 1) on the art"),
			FMath::Abs(TrackMin.X - 1.0f - (Case.Inset + 26.0f * Scale)) <= 1.0f &&
			FMath::Abs(TrackMin.Y - 1.0f - (Case.Inset + 1.0f * Scale)) <= 1.0f);
		const auto Whole = [](const FVector2f& Point)
		{
			return FMath::IsNearlyEqual(Point.X, FMath::RoundToFloat(Point.X), 0.01f) &&
				FMath::IsNearlyEqual(Point.Y, FMath::RoundToFloat(Point.Y), 0.01f);
		};
		TestTrue(Context + TEXT(": on whole pixels"), Whole(TrackMin) && Whole(TrackMax) && Whole(FillMin) && Whole(FillMax));
		TestTrue(Context + TEXT(": half full fills half the track from the bottom"),
			FMath::IsNearlyEqual(FillMax.Y, TrackMax.Y, 0.01f) &&
			FMath::Abs((FillMax.Y - FillMin.Y) - 0.5f * (TrackMax.Y - TrackMin.Y)) <= 1.0f &&
			FMath::IsNearlyEqual(FillMax.X - FillMin.X, TrackMax.X - TrackMin.X, 0.01f));
	}
	return true;
}

// A slot carries its payload to its window: a click, a double-click and a right-button press (at the
// pointer) each reach their event once, and a drop reaches its handler (unhandled without one). An
// empty slot takes no press, so it makes no sound and starts nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitItemSlotEventsTest,
	"Mattekar.UI.Kit.ItemSlot.EventsCarryPayload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitItemSlotEventsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitItemSlotTests;
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UAcUiItemSlot* ItemSlot = MakeSlot(*Tree, TEXT("KitTestEventSlot"), true);
	FAcUiPayload Payload;
	Payload.Key = TEXT("Item");
	Payload.Id = 0x80000042;
	ItemSlot->SetPayload(Payload);
	ItemSlot->TakeWidget();
	ItemSlot->ReleaseSlateResources(true);
	ItemSlot->TakeWidget();
	ON_SCOPE_EXIT { ItemSlot->ReleaseSlateResources(true); };
	const TSharedPtr<SAcUiItemSlot> Slate = FAcUiItemSlotTestAccess::Slate(*ItemSlot);
	if (!TestTrue(TEXT("the slot is built"), Slate.IsValid()))
	{
		return false;
	}
	int32 Clicks = 0;
	int32 DoubleClicks = 0;
	int32 RightPresses = 0;
	FAcUiPayload Delivered;
	FVector2D PressedAt = FVector2D::ZeroVector;
	ItemSlot->OnSlotClicked().AddLambda([&](UAcUiItemSlot&, const FAcUiPayload& Carried) { ++Clicks; Delivered = Carried; });
	ItemSlot->OnSlotDoubleClicked().AddLambda([&](UAcUiItemSlot&, const FAcUiPayload&) { ++DoubleClicks; });
	ItemSlot->OnSlotRightPressed().AddLambda([&](UAcUiItemSlot&, const FAcUiPayload& Carried, const FVector2D& At)
	{
		++RightPresses;
		Delivered = Carried;
		PressedAt = At;
	});
	ItemSlot->OnClicked.Broadcast();
	TestTrue(TEXT("a click delivers the payload once, however often the slot was built"), Clicks == 1 &&
		Delivered.Id == Payload.Id && Delivered.Key == Payload.Key);
	const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(48.0, 48.0), FSlateLayoutTransform());
	TestTrue(TEXT("a double-click is taken"), Slate->OnMouseButtonDoubleClick(Geometry, Pointer(EKeys::LeftMouseButton)).IsEventHandled());
	TestEqual(TEXT("and reaches its event"), DoubleClicks, 1);
	const FVector2D At(21.0, 30.0);
	TestTrue(TEXT("a right-button press is taken"), Slate->OnMouseButtonDown(Geometry, Pointer(EKeys::RightMouseButton, At)).IsEventHandled());
	TestTrue(TEXT("with the payload and where it was"), RightPresses == 1 && Delivered.Id == Payload.Id && PressedAt == At);

	UDragDropOperation* Operation = NewObject<UDragDropOperation>(GetTransientPackage());
	TestFalse(TEXT("with no handler a drop is its parents'"), FAcUiItemSlotTestAccess::Drop(*ItemSlot, Operation, At));
	UDragDropOperation* Dropped = nullptr;
	ItemSlot->SetDropHandler(FAcUiItemSlotDropHandler::CreateLambda(
		[&Dropped](UAcUiItemSlot& DropSlot, UDragDropOperation* Carried, const FVector2D&)
		{
			Dropped = Carried;
			return DropSlot.GetPayload().Id != 0;
		}));
	TestTrue(TEXT("a drop reaches its handler"), FAcUiItemSlotTestAccess::Drop(*ItemSlot, Operation, At) && Dropped == Operation);

	ItemSlot->ClearArt();
	const FReply Press = Slate->OnMouseButtonDown(Geometry, Pointer(EKeys::LeftMouseButton));
	TestTrue(TEXT("an empty slot takes no press"), !Press.IsEventHandled() && !ItemSlot->IsPressed());
	TestFalse(TEXT("nor a double-click"), Slate->OnMouseButtonDoubleClick(Geometry, Pointer(EKeys::LeftMouseButton)).IsEventHandled());
	TestFalse(TEXT("nor a right-button press"), Slate->OnMouseButtonDown(Geometry, Pointer(EKeys::RightMouseButton)).IsEventHandled());
	TestTrue(TEXT("nothing more reached its events"), DoubleClicks == 1 && RightPresses == 1);
	TestTrue(TEXT("but it still takes a drop"), FAcUiItemSlotTestAccess::Drop(*ItemSlot, Operation, At));
	return true;
}

// A slot never takes the keyboard. Under the pointer a filled slot asks for the action cursor (ADR
// 0023), and lets it go when the pointer leaves or the slot empties; an empty slot never asks.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitItemSlotKeyboardAndCursorTest,
	"Mattekar.UI.Kit.ItemSlot.KeyboardAndCursor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitItemSlotKeyboardAndCursorTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitItemSlotTests;
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UAcUiItemSlot* ItemSlot = MakeSlot(*Tree, TEXT("KitTestCursorSlot"), true);
	TestFalse(TEXT("a slot is not focusable"), ItemSlot->GetIsFocusable());
	const TSharedRef<SWidget> Built = ItemSlot->TakeWidget();
	ON_SCOPE_EXIT { ItemSlot->ReleaseSlateResources(true); };
	TestFalse(TEXT("nor is its Slate button"), Built->SupportsKeyboardFocus());
	const TSharedPtr<SAcUiItemSlot> Slate = FAcUiItemSlotTestAccess::Slate(*ItemSlot);
	int32 Hovers = 0;
	int32 Leaves = 0;
	ItemSlot->OnSlotHovered().AddLambda([&Hovers](UAcUiItemSlot&, const FAcUiPayload&) { ++Hovers; });
	ItemSlot->OnSlotUnhovered().AddLambda([&Leaves](UAcUiItemSlot&, const FAcUiPayload&) { ++Leaves; });
	const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(48.0, 48.0), FSlateLayoutTransform());
	Slate->OnMouseEnter(Geometry, Pointer(EKeys::LeftMouseButton));
	TestTrue(TEXT("the pointer over a filled slot asks for the action cursor"), ItemSlot->IsPointerOver() &&
		ItemSlot->WantsActionCursor() && Hovers == 1);
	ItemSlot->ClearArt();
	TestFalse(TEXT("an emptied slot lets it go"), ItemSlot->WantsActionCursor());
	FAcUiItemArt Art;
	Art.Base = NewObject<UTexture2D>(GetTransientPackage());
	ItemSlot->SetArt(Art);
	TestTrue(TEXT("and asks again once filled"), ItemSlot->WantsActionCursor());
	Slate->OnMouseLeave(Pointer(EKeys::LeftMouseButton));
	TestTrue(TEXT("the pointer leaving lets it go"), !ItemSlot->IsPointerOver() && !ItemSlot->WantsActionCursor() && Leaves == 1);
	ItemSlot->ClearArt();
	Slate->OnMouseEnter(Geometry, Pointer(EKeys::LeftMouseButton));
	TestFalse(TEXT("an empty slot never asks"), ItemSlot->WantsActionCursor());
	return true;
}

// An empty slot with empty art (a paper doll place's slot-type underlay) paints that art in the item's
// place, on whole pixels, instead of the well and its edge; an item's art replaces it and emptying the
// slot brings it back; a locked place keeps its padlocked well; no empty art is the kit's well.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitItemSlotEmptyArtTest,
	"Mattekar.UI.Kit.ItemSlot.EmptyArt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitItemSlotEmptyArtTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("Slot paint requires a Slate renderer."));
		return true;
	}
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UAcUiItemSlot* ItemSlot = AcUiKitItemSlotTests::MakeSlot(*Tree, TEXT("KitTestEmptyArtSlot"), false);
	ItemSlot->SetTileSize(36);
	ItemSlot->SetArtInset(2);
	ItemSlot->TakeWidget();
	ON_SCOPE_EXIT { ItemSlot->ReleaseSlateResources(true); };
	const TSharedPtr<SAcUiItemSlot> Slate = FAcUiItemSlotTestAccess::Slate(*ItemSlot);
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(128.0, 128.0));
	FHittestGrid Grid;
	const FPaintArgs Args(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f);
	const AcUiKitStyle::FItemSlotPaint Colors = [] {
		AcUiKitStyle::FItemSlotState State;
		State.bEmpty = true;
		return AcUiKitStyle::ResolveItemSlotPaint(State, AcUiPresentation::IsHighContrast());
	}();
	struct FCounts
	{
		/** Untinted boxes the size of the 32 px art, and those of them on whole pixels. */
		int32 ArtBoxes = 0;
		int32 WholePixelArtBoxes = 0;
		int32 WellBoxes = 0;
		int32 EdgeBoxes = 0;
	};
	const auto PaintCounts = [&](float LayoutScale)
	{
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(36.0, 36.0),
			FSlateLayoutTransform(LayoutScale, FVector2D(0.3, 0.3) * LayoutScale));
		Slate->SlatePrepass(LayoutScale);
		FSlateWindowElementList Elements(Window);
		Slate->OnPaint(Args, Geometry, FSlateRect(0.0f, 0.0f, 128.0f, 128.0f), Elements, 0, FWidgetStyle(), true);
		FCounts Counts;
		for (const FSlateBoxElement& Box : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
		{
			const FSlateRenderTransform& Render = Box.GetRenderTransform();
			const FVector2f Min = Render.TransformPoint(FVector2f::ZeroVector);
			const FVector2f Max = Render.TransformPoint(FVector2f(Box.GetLocalSize()));
			const auto Whole = [](float Value) { return FMath::IsNearlyEqual(Value, FMath::RoundToFloat(Value), 0.01f); };
			const bool bWholePixels = Whole(Min.X) && Whole(Min.Y) && Whole(Max.X) && Whole(Max.Y);
			const FVector2f Expected = FVector2f(32.0f, 32.0f) * LayoutScale;
			if (Box.GetTint().Equals(FLinearColor::White) && (Max - Min).Equals(Expected, 1.01f))
			{
				++Counts.ArtBoxes;
				Counts.WholePixelArtBoxes += bWholePixels ? 1 : 0;
			}
			else if (Box.GetTint().Equals(Colors.Well))
			{
				++Counts.WellBoxes;
			}
			else if (Box.GetTint().Equals(Colors.WellEdge))
			{
				++Counts.EdgeBoxes;
			}
		}
		return Counts;
	};
	UTexture2D* Underlay = NewObject<UTexture2D>(GetTransientPackage());
	TestTrue(TEXT("no empty art: the kit's well"), PaintCounts(1.0f).WellBoxes == 1 && PaintCounts(1.0f).EdgeBoxes == 4 &&
		PaintCounts(1.0f).ArtBoxes == 0);
	ItemSlot->SetEmptyArt(Underlay);
	TestTrue(TEXT("the slot keeps its empty art"), ItemSlot->GetEmptyArt() == Underlay);
	for (const float LayoutScale : {1.0f, 1.25f, 1.333f})
	{
		const FCounts Counts = PaintCounts(LayoutScale);
		TestTrue(FString::Printf(TEXT("layout %.3f: the empty art in the art's place on whole pixels, no well or edge"), LayoutScale),
			Counts.ArtBoxes == 1 && Counts.WholePixelArtBoxes == 1 && Counts.WellBoxes == 0 && Counts.EdgeBoxes == 0);
	}
	FAcUiItemArt Art;
	Art.Base = NewObject<UTexture2D>(GetTransientPackage());
	ItemSlot->SetArt(Art);
	TestEqual(TEXT("filled: the item's base alone, not the empty art under it"), PaintCounts(1.0f).ArtBoxes, 1);
	ItemSlot->SetArt(FAcUiItemArt());
	TestEqual(TEXT("filled with no layers: nothing in the art's place (the empty art is not drawn)"), PaintCounts(1.0f).ArtBoxes, 0);
	ItemSlot->ClearArt();
	TestTrue(TEXT("emptied: the empty art comes back"), ItemSlot->GetEmptyArt() == Underlay && PaintCounts(1.0f).ArtBoxes == 1);
	ItemSlot->SetLocked(true);
	TestTrue(TEXT("locked: the padlocked well, not the empty art"), PaintCounts(1.0f).ArtBoxes == 0);
	ItemSlot->SetLocked(false);
	ItemSlot->SetEmptyArt(nullptr);
	TestTrue(TEXT("cleared: the kit's well again"), PaintCounts(1.0f).WellBoxes == 1 && PaintCounts(1.0f).ArtBoxes == 0);
	return true;
}

// Review F5: a verdict's art (retail's accept ring, drop-in arrow, reject slash) is drawn over the item,
// the art's size and on whole pixels; only Accept, Into and Reject take it; None removes it; no art is
// the kit's own ring.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitItemSlotDropArtTest,
	"Mattekar.UI.Kit.ItemSlot.DropArt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitItemSlotDropArtTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("Slot paint requires a Slate renderer."));
		return true;
	}
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UAcUiItemSlot* ItemSlot = AcUiKitItemSlotTests::MakeSlot(*Tree, TEXT("KitTestDropArtSlot"), true);
	ItemSlot->SetTileSize(48);
	ItemSlot->TakeWidget();
	ON_SCOPE_EXIT { ItemSlot->ReleaseSlateResources(true); };
	const TSharedPtr<SAcUiItemSlot> Slate = FAcUiItemSlotTestAccess::Slate(*ItemSlot);
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(128.0, 128.0));
	FHittestGrid Grid;
	const FPaintArgs Args(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f);
	struct FCounts
	{
		/** Untinted boxes the size of the art, and those on whole pixels. */
		int32 ArtBoxes = 0;
		int32 WholePixelArtBoxes = 0;
		/** Boxes in some other colour: a wash or a ring. */
		int32 Tinted = 0;
	};
	const auto PaintCounts = [&](float LayoutScale)
	{
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(48.0, 48.0),
			FSlateLayoutTransform(LayoutScale, FVector2D(0.3, 0.3) * LayoutScale));
		Slate->SlatePrepass(LayoutScale);
		FSlateWindowElementList Elements(Window);
		Slate->OnPaint(Args, Geometry, FSlateRect(0.0f, 0.0f, 128.0f, 128.0f), Elements, 0, FWidgetStyle(), true);
		FCounts Counts;
		for (const FSlateBoxElement& Box : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
		{
			const FSlateRenderTransform& Render = Box.GetRenderTransform();
			const FVector2f Min = Render.TransformPoint(FVector2f::ZeroVector);
			const FVector2f Max = Render.TransformPoint(FVector2f(Box.GetLocalSize()));
			const auto Whole = [](float Value) { return FMath::IsNearlyEqual(Value, FMath::RoundToFloat(Value), 0.01f); };
			if (Box.GetTint().Equals(FLinearColor::White) && (Max - Min).Equals(FVector2f(48.0f, 48.0f) * LayoutScale, 1.01f))
			{
				++Counts.ArtBoxes;
				Counts.WholePixelArtBoxes += Whole(Min.X) && Whole(Min.Y) && Whole(Max.X) && Whole(Max.Y) ? 1 : 0;
			}
			else
			{
				++Counts.Tinted;
			}
		}
		return Counts;
	};
	UTexture2D* Ring = NewObject<UTexture2D>(GetTransientPackage());
	TestEqual(TEXT("at rest: the item's art alone"), PaintCounts(1.0f).ArtBoxes, 1);
	ItemSlot->SetDropFeedback(EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("accept with no art: the kit's wash and ring"), PaintCounts(1.0f).ArtBoxes == 1 && PaintCounts(1.0f).Tinted > 0);
	for (const EAcUiItemSlotDrop Verdict : {EAcUiItemSlotDrop::Accept, EAcUiItemSlotDrop::Into, EAcUiItemSlotDrop::Reject})
	{
		ItemSlot->SetDropFeedback(Verdict, Ring);
		TestTrue(TEXT("the slot keeps the verdict's art"), ItemSlot->GetDropArt() == Ring);
		for (const float LayoutScale : {1.0f, 1.25f, 1.333f})
		{
			const FCounts Counts = PaintCounts(LayoutScale);
			TestTrue(FString::Printf(TEXT("verdict %d, layout %.3f: its art over the item's, on whole pixels"),
				static_cast<int32>(Verdict), LayoutScale), Counts.ArtBoxes == 2 && Counts.WholePixelArtBoxes >= 1);
			if (!AcUiPresentation::IsHighContrast())
			{
				TestEqual(TEXT("and no wash or ring of the kit's"), Counts.Tinted, 0);
			}
		}
	}
	for (const EAcUiItemSlotDrop Verdict : {EAcUiItemSlotDrop::Legal, EAcUiItemSlotDrop::InsertBefore})
	{
		ItemSlot->SetDropFeedback(Verdict, Ring);
		TestTrue(TEXT("a legal place or an insertion takes no art"), ItemSlot->GetDropArt() == nullptr &&
			PaintCounts(1.0f).ArtBoxes == 1);
	}
	ItemSlot->SetDropFeedback(EAcUiItemSlotDrop::Reject, Ring);
	ItemSlot->SetDropFeedback(EAcUiItemSlotDrop::None);
	TestTrue(TEXT("none removes it"), ItemSlot->GetDropArt() == nullptr && PaintCounts(1.0f).ArtBoxes == 1 &&
		PaintCounts(1.0f).Tinted == 0);
	return true;
}

// #2682: an item on the vendor's sell list carries a mark: retail's sell-state art over the item's (at full strength
// even while the item is dimmed), else the kit's color.positive corner wedge; never on an empty slot; ClearArt and
// unmarking take it away.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitItemSlotStagedMarkTest,
	"Mattekar.UI.Kit.ItemSlot.StagedMark",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitItemSlotStagedMarkTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("Slot paint requires a Slate renderer."));
		return true;
	}
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UAcUiItemSlot* ItemSlot = AcUiKitItemSlotTests::MakeSlot(*Tree, TEXT("KitTestStagedSlot"), true);
	ItemSlot->SetTileSize(48);
	ItemSlot->TakeWidget();
	ON_SCOPE_EXIT { ItemSlot->ReleaseSlateResources(true); };
	const TSharedPtr<SAcUiItemSlot> Slate = FAcUiItemSlotTestAccess::Slate(*ItemSlot);
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(128.0, 128.0));
	FHittestGrid Grid;
	const FPaintArgs Args(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f);
	const FLinearColor Positive = AcUiTheme::Get().Get(TEXT("color.positive"), AcUiPresentation::IsHighContrast());
	struct FCounts
	{
		/** Untinted boxes the art's size: the item's art (unless faded), and a mark's art. */
		int32 FullArt = 0;
		/** Boxes in color.positive: the kit's wedge. */
		int32 Wedge = 0;
	};
	const auto PaintCounts = [&]()
	{
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(48.0, 48.0), FSlateLayoutTransform());
		Slate->SlatePrepass(1.0f);
		FSlateWindowElementList Elements(Window);
		Slate->OnPaint(Args, Geometry, FSlateRect(0.0f, 0.0f, 128.0f, 128.0f), Elements, 0, FWidgetStyle(), true);
		FCounts Counts;
		for (const FSlateBoxElement& Box : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
		{
			if (Box.GetTint().Equals(FLinearColor::White) && FVector2f(Box.GetLocalSize()).Equals(FVector2f(48.0f, 48.0f), 0.01f))
			{
				++Counts.FullArt;
			}
			else if (Box.GetTint().Equals(Positive))
			{
				++Counts.Wedge;
			}
		}
		return Counts;
	};
	TestTrue(TEXT("at rest: the item's art alone, no mark"), !ItemSlot->IsStagedMarked() && PaintCounts().FullArt == 1 &&
		PaintCounts().Wedge == 0);
	ItemSlot->SetStagedMark(true);
	TestTrue(TEXT("staged with no art: the kit's wedge"), ItemSlot->IsStagedMarked() && PaintCounts().Wedge > 0 &&
		PaintCounts().FullArt == 1);
	UTexture2D* SellState = NewObject<UTexture2D>(GetTransientPackage());
	ItemSlot->SetStagedMark(true, SellState);
	TestTrue(TEXT("retail's art: over the item's, in the wedge's place"), ItemSlot->GetStagedMarkArt() == SellState &&
		PaintCounts().FullArt == 2 && PaintCounts().Wedge == 0);
	ItemSlot->SetDimmed(true);
	TestTrue(TEXT("dimmed too (another window's rule): the item fades, the mark does not"), ItemSlot->IsDimmed() &&
		ItemSlot->IsStagedMarked() && PaintCounts().FullArt == 1);
	ItemSlot->SetDimmed(false);
	ItemSlot->SetStagedMark(false, SellState);
	TestTrue(TEXT("unstaged: no mark, and no art kept"), !ItemSlot->IsStagedMarked() && ItemSlot->GetStagedMarkArt() == nullptr &&
		PaintCounts().FullArt == 1 && PaintCounts().Wedge == 0);
	ItemSlot->SetStagedMark(true, SellState);
	ItemSlot->ClearArt();
	TestTrue(TEXT("an emptied slot drops it"), !ItemSlot->IsStagedMarked() && PaintCounts().FullArt == 0);
	ItemSlot->SetStagedMark(true);
	TestEqual(TEXT("an empty slot never shows it"), PaintCounts().Wedge, 0);
	return true;
}

// P4-3 (#2216): the key that uses a slot is a label in its top-left corner, whole on one line inside the
// tile (its face shrinks for a long chord), and stays when the slot empties; a cooldown is a scrim over its
// share of the art from the bottom (from the top once its edge is Top, #2408) with the seconds left, and none at a
// ratio of 0 or less; an art's flat backdrop colour fills in only where it has no backdrop texture.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitItemSlotKeyLabelAndCooldownTest,
	"Mattekar.UI.Kit.ItemSlot.KeyLabelAndCooldown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitItemSlotKeyLabelAndCooldownTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("Slot paint requires a Slate renderer."));
		return true;
	}
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UAcUiItemSlot* ItemSlot = AcUiKitItemSlotTests::MakeSlot(*Tree, TEXT("KitTestKeyLabelSlot"), true);
	ItemSlot->SetTileSize(54);
	ItemSlot->SetArtInset(4);
	ItemSlot->TakeWidget();
	ON_SCOPE_EXIT { ItemSlot->ReleaseSlateResources(true); };
	const TSharedPtr<SAcUiItemSlot> Slate = FAcUiItemSlotTestAccess::Slate(*ItemSlot);
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(128.0, 128.0));
	FHittestGrid Grid;
	const FPaintArgs Args(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f);
	struct FPainted
	{
		/** Each text element's string, left and right edge (local units). */
		TArray<FString> Texts;
		TArray<FVector2f> Spans;
		TArray<FVector2f> TextTops;
		TArray<FLinearColor> Tints;
		TArray<FVector2f> BoxSizes;
		TArray<float> BoxTops;
	};
	const auto Paint = [&](float Tile)
	{
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(Tile, Tile), FSlateLayoutTransform(1.0f));
		Slate->SlatePrepass(1.0f);
		FSlateWindowElementList Elements(Window);
		Slate->OnPaint(Args, Geometry, FSlateRect(0.0f, 0.0f, 128.0f, 128.0f), Elements, 0, FWidgetStyle(), true);
		FPainted Painted;
		for (const FSlateTextElement& Text : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Text)>())
		{
			const FString String(Text.GetText());
			const float Width = static_cast<float>(Measure->Measure(FText::FromString(String), Text.GetFontInfo()).X);
			Painted.Texts.Add(String);
			Painted.Spans.Add(FVector2f(Text.GetPosition().X, Text.GetPosition().X + Width));
			Painted.TextTops.Add(FVector2f(Text.GetPosition().Y, 0.0f));
		}
		for (const FSlateBoxElement& Box : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
		{
			Painted.Tints.Add(Box.GetTint());
			Painted.BoxSizes.Add(FVector2f(Box.GetLocalSize()));
			Painted.BoxTops.Add(Box.GetRenderTransform().TransformPoint(FVector2f::ZeroVector).Y);
		}
		return Painted;
	};
	const AcUiKitStyle::FItemSlotPaint Colors =
		AcUiKitStyle::ResolveItemSlotPaint(AcUiKitStyle::FItemSlotState(), AcUiPresentation::IsHighContrast());

	TestTrue(TEXT("no key label by default"), ItemSlot->GetKeyLabel().IsEmpty() && Paint(54.0f).Texts.Num() == 0);
	ItemSlot->SetKeyLabel(FText::FromString(TEXT("Ctrl+1")));
	FPainted Labelled = Paint(54.0f);
	if (!TestEqual(TEXT("the key label paints"), Labelled.Texts.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("the whole chord"), Labelled.Texts[0], FString(TEXT("Ctrl+1")));
	TestTrue(TEXT("in the top-left corner, inside the tile"), Labelled.Spans[0].X >= 0.0f &&
		Labelled.Spans[0].X < 8.0f && Labelled.Spans[0].Y <= 54.0f && Labelled.TextTops[0].X < 10.0f);
	ItemSlot->SetTileSize(32);
	ItemSlot->SetArtInset(0);
	ItemSlot->SetKeyLabel(FText::FromString(TEXT("Ctrl+Shift+Alt+9")));
	const FPainted Long = Paint(32.0f);
	TestTrue(FString::Printf(TEXT("a long chord shrinks to fit a small tile (%.1f..%.1f)"),
		Long.Spans.IsEmpty() ? -1.0f : Long.Spans[0].X, Long.Spans.IsEmpty() ? -1.0f : Long.Spans[0].Y),
		Long.Texts.Num() == 1 && Long.Spans[0].X >= 0.0f && Long.Spans[0].Y <= 32.0f);
	ItemSlot->SetTileSize(54);
	ItemSlot->SetArtInset(4);
	ItemSlot->SetKeyLabel(FText::GetEmpty());
	TestEqual(TEXT("an empty label shows none"), Paint(54.0f).Texts.Num(), 0);
	ItemSlot->SetKeyLabel(FText::FromString(TEXT("1")));
	ItemSlot->ClearArt();
	const FPainted Emptied = Paint(54.0f);
	TestTrue(TEXT("an emptied slot keeps its key label, and paints it"), ItemSlot->GetKeyLabel().ToString() == TEXT("1") &&
		Emptied.Texts.Num() == 1 && Emptied.Texts[0] == TEXT("1"));
	ItemSlot->SetKeyLabel(FText::GetEmpty());

	FAcUiItemArt Art;
	Art.Base = NewObject<UTexture2D>(GetTransientPackage());
	ItemSlot->SetArt(Art);
	const auto CountTint = [](const FPainted& Painted, const FLinearColor& Tint)
	{
		int32 Found = 0;
		for (const FLinearColor& Each : Painted.Tints)
		{
			Found += Each.Equals(Tint) ? 1 : 0;
		}
		return Found;
	};
	ItemSlot->SetCooldown(0.5f, 12.2f);
	const FPainted Cooling = Paint(54.0f);
	TestEqual(TEXT("the cooldown's ratio"), ItemSlot->GetCooldownRatio(), 0.5f);
	int32 ScrimIndex = INDEX_NONE;
	for (int32 Index = 0; Index < Cooling.Tints.Num(); ++Index)
	{
		ScrimIndex = Cooling.Tints[Index].Equals(Colors.CooldownScrim) ? Index : ScrimIndex;
	}
	TestTrue(TEXT("a scrim over half the 46 units of art"), ScrimIndex != INDEX_NONE &&
		FMath::IsNearlyEqual(Cooling.BoxSizes[ScrimIndex].Y, 23.0f, 0.5f) &&
		FMath::IsNearlyEqual(Cooling.BoxSizes[ScrimIndex].X, 46.0f, 0.5f));
	TestTrue(TEXT("and the seconds left, rounded up"), Cooling.Texts.Contains(TEXT("13")));
	TestTrue(FString::Printf(TEXT("by default it rises from the bottom (top at %.1f)"),
		ScrimIndex != INDEX_NONE ? Cooling.BoxTops[ScrimIndex] : -1.0f), ItemSlot->GetCooldownEdge() ==
		EAcUiItemSlotCooldownEdge::Bottom && ScrimIndex != INDEX_NONE && FMath::IsNearlyEqual(Cooling.BoxTops[ScrimIndex], 27.0f, 0.5f));
	ItemSlot->SetCooldownEdge(EAcUiItemSlotCooldownEdge::Top);
	const FPainted Draining = Paint(54.0f);
	int32 TopScrimIndex = INDEX_NONE;
	for (int32 Index = 0; Index < Draining.Tints.Num(); ++Index)
	{
		TopScrimIndex = Draining.Tints[Index].Equals(Colors.CooldownScrim) ? Index : TopScrimIndex;
	}
	TestTrue(TEXT("from the top edge it comes down over the same half, from the art's top"), TopScrimIndex != INDEX_NONE &&
		FMath::IsNearlyEqual(Draining.BoxTops[TopScrimIndex], 4.0f, 0.5f) &&
		FMath::IsNearlyEqual(Draining.BoxSizes[TopScrimIndex].Y, 23.0f, 0.5f));
	ItemSlot->ClearArt();
	ItemSlot->SetArt(Art);
	TestEqual(TEXT("emptying the slot keeps its edge"), ItemSlot->GetCooldownEdge(), EAcUiItemSlotCooldownEdge::Top);
	ItemSlot->SetCooldownEdge(EAcUiItemSlotCooldownEdge::Bottom);
	for (const float Ratio : {0.0f, -1.0f})
	{
		ItemSlot->SetCooldown(Ratio, 5.0f);
		const FPainted Done = Paint(54.0f);
		TestTrue(FString::Printf(TEXT("a ratio of %.0f hides it"), Ratio), ItemSlot->GetCooldownRatio() == 0.0f &&
			CountTint(Done, Colors.CooldownScrim) == 0 && !Done.Texts.Contains(TEXT("5")));
	}
	ItemSlot->SetCooldown(0.25f, 3.0f);
	ItemSlot->ClearArt();
	TestEqual(TEXT("emptying the slot ends its cooldown"), ItemSlot->GetCooldownRatio(), 0.0f);

	const FLinearColor Level(0.40f, 0.33f, 0.08f, 1.0f);
	Art.BackdropColor = Level;
	ItemSlot->SetArt(Art);
	TestEqual(TEXT("without a backdrop texture, the flat colour fills the art"), CountTint(Paint(54.0f), Level), 1);
	Art.Backdrop = NewObject<UTexture2D>(GetTransientPackage());
	ItemSlot->SetArt(Art);
	TestEqual(TEXT("a backdrop texture wins"), CountTint(Paint(54.0f), Level), 0);
	return true;
}

// #2408 (review 25): a desaturated slot (an inactive effect pin) draws each art texture through the kit's
// desaturate material, mixed toward grey and lightly shaded, at full opacity (not the dimmed fade), its flat
// backdrop colour greyed the same way; turning it off draws the textures themselves again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitItemSlotDesaturatedTest,
	"Mattekar.UI.Kit.ItemSlot.Desaturated",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitItemSlotDesaturatedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UAcUiItemSlot* ItemSlot = Tree->ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(), TEXT("KitTestDesaturatedSlot"));
	ItemSlot->TakeWidget();
	ON_SCOPE_EXIT { ItemSlot->ReleaseSlateResources(true); };
	const TSharedPtr<SAcUiItemSlot> Slate = FAcUiItemSlotTestAccess::Slate(*ItemSlot);
	FAcUiItemArt Art;
	Art.Base = NewObject<UTexture2D>(GetTransientPackage());
	Art.Underlay = NewObject<UTexture2D>(GetTransientPackage());
	Art.BackdropColor = FLinearColor(0.6f, 0.1f, 0.1f, 1.0f);
	ItemSlot->SetArt(Art);
	const auto BaseResource = [&Slate]() { return Slate->GetPaint().Layers[3].GetResourceObject(); };
	TestTrue(TEXT("in colour by default: the base texture itself"), !ItemSlot->IsDesaturated() && BaseResource() == Art.Base);

	ItemSlot->SetDesaturated(true);
	const FAcUiItemSlotSlatePaint& Greyed = Slate->GetPaint();
	TestTrue(TEXT("desaturated, not dimmed"), ItemSlot->IsDesaturated() && !ItemSlot->IsDimmed());
	TestEqual(TEXT("at full opacity, not the dimmed fade"), Greyed.Colors.ArtAlpha, 1.0f);
	const UMaterialInstanceDynamic* Base = Cast<UMaterialInstanceDynamic>(BaseResource());
	const UMaterialInstanceDynamic* Underlay = Cast<UMaterialInstanceDynamic>(Greyed.Layers[2].GetResourceObject());
	if (!TestTrue(TEXT("each art texture draws through the desaturate material"), Base && Underlay && Base != Underlay))
	{
		return false;
	}
	UTexture* BaseTexture = nullptr;
	float Desaturation = 0.0f;
	float Shade = 0.0f;
	TestTrue(TEXT("the base layer's own texture"), Base->GetTextureParameterValue(FMaterialParameterInfo(FName(TEXT("Art"))), BaseTexture) &&
		BaseTexture == Art.Base);
	const bool bScalars = Base->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("Desaturation"))), Desaturation) &&
		Base->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("Shade"))), Shade);
	TestTrue(FString::Printf(TEXT("mostly grey and lightly darkened (%.2f, %.2f)"), Desaturation, Shade), bScalars &&
		FMath::IsNearlyEqual(Desaturation, AcUiKitMetrics::ItemSlotDesaturation) &&
		FMath::IsNearlyEqual(Shade, AcUiKitMetrics::ItemSlotDesaturatedShade) && Desaturation >= 0.75f && Shade >= 0.7f);
	const FLinearColor Backdrop = Greyed.BackdropColor;
	TestTrue(FString::Printf(TEXT("the flat backdrop is greyed and a little darker (%s)"), *Backdrop.ToString()),
		FMath::Abs(Backdrop.R - Backdrop.G) < 0.1f && Backdrop.R < 0.6f && Backdrop.A == 1.0f);
	TestTrue(TEXT("a missing layer stays missing"), Greyed.Layers[4].DrawAs == ESlateBrushDrawType::NoDrawType);

	ItemSlot->SetDesaturated(false);
	TestTrue(TEXT("back in colour: the texture itself, its own backdrop colour"), BaseResource() == Art.Base &&
		Slate->GetPaint().BackdropColor.Equals(Art.BackdropColor));
	return true;
}

// #2486 (review 27): a greyed cooldown (an effect pin's drain) draws its spent band from the art in greys and
// lightly darkened, through the desaturate material, with no scrim, and the rest in colour; a full share is
// exactly the desaturated slot (an expired pin); a slot that does not grey keeps the scrim (the action bar).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitItemSlotCooldownGreyedTest,
	"Mattekar.UI.Kit.ItemSlot.CooldownGreyed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitItemSlotCooldownGreyedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("Slot paint requires a Slate renderer."));
		return true;
	}
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UAcUiItemSlot* ItemSlot = Tree->ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(), TEXT("KitTestGreyedSlot"));
	ItemSlot->SetTileSize(50);
	ItemSlot->TakeWidget();
	ON_SCOPE_EXIT { ItemSlot->ReleaseSlateResources(true); };
	const TSharedPtr<SAcUiItemSlot> Slate = FAcUiItemSlotTestAccess::Slate(*ItemSlot);
	FAcUiItemArt Art;
	Art.Base = NewObject<UTexture2D>(GetTransientPackage());
	Art.Underlay = NewObject<UTexture2D>(GetTransientPackage());
	Art.BackdropColor = FLinearColor(0.6f, 0.1f, 0.1f, 1.0f);
	ItemSlot->SetArt(Art);
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(128.0, 128.0));
	FHittestGrid Grid;
	const FPaintArgs Args(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f);
	const AcUiKitStyle::FItemSlotPaint Colors =
		AcUiKitStyle::ResolveItemSlotPaint(AcUiKitStyle::FItemSlotState(), AcUiPresentation::IsHighContrast());
	struct FPainted
	{
		/** The vertical span (top, bottom) of the clip each whole-art box was drawn under; (0, 0): none. */
		TArray<FVector2f> ArtClips;
		int32 Scrims = 0;
	};
	const auto Paint = [&]()
	{
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(50.0, 50.0), FSlateLayoutTransform(1.0f));
		Slate->SlatePrepass(1.0f);
		FSlateWindowElementList Elements(Window);
		Slate->OnPaint(Args, Geometry, FSlateRect(0.0f, 0.0f, 128.0f, 128.0f), Elements, 0, FWidgetStyle(), true);
		const TArray<FSlateClippingState>& Clips = Elements.GetClippingManager().GetClippingStates();
		FPainted Painted;
		for (const FSlateBoxElement& Box : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
		{
			if (Box.GetTint().Equals(Colors.CooldownScrim))
			{
				++Painted.Scrims;
			}
			if (!FVector2f(Box.GetLocalSize()).Equals(FVector2f(50.0f, 50.0f), 0.5f))
			{
				continue;
			}
			const int32 ClipIndex = Box.GetClippingHandle().GetPrecachedClipIndex();
			FVector2f Span(0.0f, 0.0f);
			if (Clips.IsValidIndex(ClipIndex) && Clips[ClipIndex].ScissorRect.IsSet())
			{
				const FSlateRect Bounds = Clips[ClipIndex].ScissorRect->GetBoundingBox();
				Span = FVector2f(Bounds.Top, Bounds.Bottom);
			}
			Painted.ArtClips.Add(Span);
		}
		return Painted;
	};
	const auto CountSpan = [](const FPainted& Painted, const FVector2f& Span)
	{
		int32 Found = 0;
		for (const FVector2f& Each : Painted.ArtClips)
		{
			Found += Each.Equals(Span, 0.5f) ? 1 : 0;
		}
		return Found;
	};
	const auto Scalars = [this](const UObject* Resource, const TCHAR* What)
	{
		const UMaterialInstanceDynamic* Instance = Cast<UMaterialInstanceDynamic>(Resource);
		float Desaturation = -1.0f;
		float Shade = -1.0f;
		const bool bRead = Instance &&
			Instance->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("Desaturation"))), Desaturation) &&
			Instance->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("Shade"))), Shade);
		TestTrue(FString::Printf(TEXT("%s: through the desaturate material at the kit's amounts (%.2f, %.2f)"), What,
			Desaturation, Shade), bRead && FMath::IsNearlyEqual(Desaturation, AcUiKitMetrics::ItemSlotDesaturation) &&
			FMath::IsNearlyEqual(Shade, AcUiKitMetrics::ItemSlotDesaturatedShade));
	};

	// Whole-tile draws at rest: the three art draws, and whatever the contrast adds over the tile.
	const int32 AtRest = CountSpan(Paint(), FVector2f(0.0f, 0.0f));
	ItemSlot->SetCooldownEdge(EAcUiItemSlotCooldownEdge::Top);
	ItemSlot->SetCooldown(0.4f, 0.0f);
	TestTrue(TEXT("not greyed by default: the scrim"), !ItemSlot->IsCooldownGreyed() && Paint().Scrims == 1);

	ItemSlot->SetCooldownGreyed(true);
	const FAcUiItemSlotSlatePaint& Draining = Slate->GetPaint();
	if (!TestTrue(TEXT("greyed: the band draws from the greyed art"), ItemSlot->IsCooldownGreyed() && Draining.bCooldownGreyed))
	{
		return false;
	}
	TestTrue(TEXT("the remaining art stays the textures themselves, in colour"), Draining.Layers[3].GetResourceObject() == Art.Base &&
		Draining.Layers[2].GetResourceObject() == Art.Underlay && Draining.BackdropColor.Equals(Art.BackdropColor));
	Scalars(Draining.GreyLayers[3].GetResourceObject(), TEXT("the band's base"));
	Scalars(Draining.GreyLayers[2].GetResourceObject(), TEXT("the band's underlay"));
	UTexture* BandTexture = nullptr;
	const UMaterialInstanceDynamic* BandBase = Cast<UMaterialInstanceDynamic>(Draining.GreyLayers[3].GetResourceObject());
	TestTrue(TEXT("the band's base is the base texture greyed"), BandBase &&
		BandBase->GetTextureParameterValue(FMaterialParameterInfo(FName(TEXT("Art"))), BandTexture) && BandTexture == Art.Base);
	const FLinearColor BandBackdrop = Draining.GreyBackdropColor;
	TestTrue(FString::Printf(TEXT("the band's flat backdrop is greyed and lightly darkened (%s)"), *BandBackdrop.ToString()),
		FMath::Abs(BandBackdrop.R - BandBackdrop.G) < 0.1f && BandBackdrop.R < 0.6f && BandBackdrop.R > 0.1f);
	const FPainted Drained = Paint();
	TestEqual(TEXT("no scrim over the band"), Drained.Scrims, 0);
	// Two textures and the flat backdrop: three whole-art draws in each band.
	TestEqual(TEXT("the spent 40% at the top: the greyed art clipped to it"), CountSpan(Drained, FVector2f(0.0f, 20.0f)), 3);
	TestEqual(TEXT("the remaining 60% below: the art in colour clipped to it"), CountSpan(Drained, FVector2f(20.0f, 50.0f)), 3);
	ItemSlot->SetCooldownEdge(EAcUiItemSlotCooldownEdge::Bottom);
	TestEqual(TEXT("from the bottom edge the greyed band is at the bottom"), CountSpan(Paint(), FVector2f(30.0f, 50.0f)), 3);
	ItemSlot->SetCooldownEdge(EAcUiItemSlotCooldownEdge::Top);

	// Fully spent: only the greyed art, the whole tile, as SetDesaturated draws it.
	ItemSlot->SetCooldown(1.0f, 0.0f);
	const FPainted Spent = Paint();
	const FAcUiItemSlotSlatePaint SpentPaint = Slate->GetPaint();
	TestTrue(TEXT("fully spent: only the greyed art, over the whole art"), CountSpan(Spent, FVector2f(0.0f, 50.0f)) == 3 &&
		CountSpan(Spent, FVector2f(0.0f, 0.0f)) == AtRest - 3 && Spent.Scrims == 0);
	ItemSlot->SetCooldown(0.0f, 0.0f);
	ItemSlot->SetDesaturated(true);
	const FPainted Expired = Paint();
	const FAcUiItemSlotSlatePaint& ExpiredPaint = Slate->GetPaint();
	TestEqual(TEXT("desaturated (expired): the same three draws, unclipped"), CountSpan(Expired, FVector2f(0.0f, 0.0f)), AtRest);
	TestTrue(TEXT("the same greyed backdrop as a fully spent drain"), ExpiredPaint.BackdropColor.Equals(SpentPaint.GreyBackdropColor));
	Scalars(ExpiredPaint.Layers[3].GetResourceObject(), TEXT("expired base"));
	TestTrue(TEXT("at the same opacity"), ExpiredPaint.Colors.ArtAlpha == SpentPaint.Colors.ArtAlpha);
	ItemSlot->SetDesaturated(false);

	ItemSlot->SetCooldownGreyed(false);
	ItemSlot->SetCooldown(0.4f, 0.0f);
	const FPainted Scrimmed = Paint();
	TestTrue(TEXT("not greyed again: the scrim and the art unclipped"), Scrimmed.Scrims == 1 &&
		!Slate->GetPaint().bCooldownGreyed && CountSpan(Scrimmed, FVector2f(0.0f, 20.0f)) == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitItemSlotCooldownEffectRimTest,
	"Mattekar.UI.Kit.ItemSlot.CooldownEffectRim",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitItemSlotCooldownEffectRimTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UMaterialInterface* const RimMaster = AcInventoryHelpers::EffectRimMaterial();
	if (!FApp::CanEverRender() || !RimMaster)
	{
		AddWarning(TEXT("Slot paint requires a Slate renderer and M_ItemEffectRim."));
		return true;
	}
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UAcUiItemSlot* ItemSlot = Tree->ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(), TEXT("KitTestRimSlot"));
	ItemSlot->SetTileSize(50);
	ItemSlot->TakeWidget();
	ON_SCOPE_EXIT { ItemSlot->ReleaseSlateResources(true); };
	const TSharedPtr<SAcUiItemSlot> Slate = FAcUiItemSlotTestAccess::Slate(*ItemSlot);
	UMaterialInstanceDynamic* const Rim = UMaterialInstanceDynamic::Create(RimMaster, GetTransientPackage());
	Rim->SetScalarParameterValue(TEXT("Expand"), 1.2f);
	FAcUiItemArt Art;
	Art.Base = NewObject<UTexture2D>(GetTransientPackage());
	Art.EffectMaterial = Rim;
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(128.0, 128.0));
	FHittestGrid Grid;
	const FPaintArgs Args(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f);
	const AcUiKitStyle::FItemSlotPaint Colors =
		AcUiKitStyle::ResolveItemSlotPaint(AcUiKitStyle::FItemSlotState(), AcUiPresentation::IsHighContrast());
	// The scrim's width as painted (0: none).
	const auto ScrimWidth = [&]()
	{
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(50.0, 50.0), FSlateLayoutTransform(1.0f));
		Slate->SlatePrepass(1.0f);
		FSlateWindowElementList Elements(Window);
		Slate->OnPaint(Args, Geometry, FSlateRect(0.0f, 0.0f, 128.0f, 128.0f), Elements, 0, FWidgetStyle(), true);
		for (const FSlateBoxElement& Box : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
		{
			if (Box.GetTint().Equals(Colors.CooldownScrim))
			{
				return static_cast<float>(Box.GetLocalSize().X);
			}
		}
		return 0.0f;
	};

	// A rim drawn past the art (a Reversed spell's, #7821): the cooldown scrim reaches over it.
	ItemSlot->SetArt(Art);
	ItemSlot->SetCooldown(0.4f, 0.0f);
	const float ArtScrim = ScrimWidth();
	Art.EffectScale = 1.2f;
	ItemSlot->SetArt(Art);
	const float RimScrim = ScrimWidth();
	TestTrue(FString::Printf(TEXT("the scrim reaches over the rim's margin (%.1f past %.1f)"), RimScrim, ArtScrim),
		ArtScrim > 0.0f && FMath::IsNearlyEqual(RimScrim, ArtScrim * 1.2f, 0.5f));

	// Greyed: the band's rim is a copy of it in greys; the remaining art keeps the rim itself.
	ItemSlot->SetCooldownGreyed(true);
	const FAcUiItemSlotSlatePaint& Greyed = Slate->GetPaint();
	TestTrue(TEXT("the remaining art keeps the rim in colour"), Greyed.Layers[1].GetResourceObject() == Rim);
	const UMaterialInstanceDynamic* BandRim = Cast<UMaterialInstanceDynamic>(Greyed.GreyLayers[1].GetResourceObject());
	float Desaturation = -1.0f;
	float Expand = -1.0f;
	TestTrue(TEXT("the band's rim is the rim in greys, its own parameters kept"), BandRim && BandRim != Rim &&
		BandRim->Parent == RimMaster &&
		BandRim->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("Desaturation"))), Desaturation) &&
		FMath::IsNearlyEqual(Desaturation, AcUiKitMetrics::ItemSlotDesaturation) &&
		BandRim->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("Expand"))), Expand) &&
		FMath::IsNearlyEqual(Expand, 1.2f));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
