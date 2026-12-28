#include "SAcGamepadCursor.h"

#include "AcGamepadStops.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Kit/SAcGamepadHintBar.h"

#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"

using EPalette = AcTextStyle::EAcPaletteRole;

void SAcGamepadCursor::Construct(const FArguments&)
{
	SetVisibility(EVisibility::HitTestInvisible);
	ForceVolatile(true);
	ChildSlot.HAlign(HAlign_Center).VAlign(VAlign_Bottom)
	[
		SAssignNew(Hints, SBox)
		[
			SAssignNew(Fitted, SBox)
			[
				SAssignNew(Line, SScaleBox).Stretch(EStretch::ScaleToFitX).StretchDirection(EStretchDirection::DownOnly)
			]
		]
	];
}

void SAcGamepadCursor::Show(const FState& NewState, float DeltaSeconds)
{
	State = NewState;
	if (State.Mark)
	{
		if (Drawn.bIsValid && State.MarkOn == TargetOn)
		{
			// What it is on moved, as a window does that docks beside another: the mark is on it all the way.
			Drawn.Min += State.Mark->Min - Target.Min;
			Drawn.Max += State.Mark->Max - Target.Max;
		}
		Target = *State.Mark;
		TargetOn = State.MarkOn;
		// Quick enough never to be waited for, slow enough to be followed.
		constexpr float GlideSeconds = 0.025f;
		const double Share = Drawn.bIsValid ? 1.0 - FMath::Exp(-DeltaSeconds / GlideSeconds) : 1.0;
		Drawn = FBox2D(FMath::Lerp(Drawn.Min, State.Mark->Min, Share), FMath::Lerp(Drawn.Max, State.Mark->Max, Share));
	}
	else
	{
		Drawn = FBox2D(ForceInit);
	}
	FString Now = FString::SanitizeFloat(AcUiPresentation::GetTextScale());
	for (const FAcGamepadHint& Hint : State.Hints)
	{
		Now += FString::Printf(TEXT("|%s %s %s"), *Hint.Key.ToString(), *Hint.OtherKey.ToString(), *Hint.Label.ToString());
	}
	if (Shown != Now)
	{
		Shown = Now;
		Plate = SNew(SBorder).BorderImage(&Disc).Padding(FMargin(10.0f, 3.0f))
			.BorderBackgroundColor(AcTextStyle::Color(EPalette::Backdrop, 0.85f))
			[
				SAcGamepadHintBar::MakeLine(State.Hints, TAttribute<float>::CreateSPLambda(this, [this]() { return State.MainHeld; }))
			];
		Line->SetContent(Plate.ToSharedRef());
		Plate->SlatePrepass(GetTickSpaceGeometry().Scale);
	}
	if (State.Under)
	{
		constexpr double Gap = 6.0;
		const FVector2D View(GetTickSpaceGeometry().GetLocalSize());
		const FVector2D At(GetTickSpaceGeometry().AbsoluteToLocal(*State.Under));
		State.Foot = FVector2D(At.X - View.X * 0.5, FMath::Max(View.Y - At.Y - Gap - Plate->GetDesiredSize().Y, 0.0));
		State.Free = FVector2D(Gap, View.X - Gap);
	}
	const double Room = FMath::Max(State.Free.Y - State.Free.X, 1.0);
	const double Half = FMath::Min(Plate->GetDesiredSize().X, Room) * 0.5;
	const double Middle = GetTickSpaceGeometry().GetLocalSize().X * 0.5;
	const double Center = FMath::Clamp(Middle + State.Foot.X, State.Free.X + Half, FMath::Max(State.Free.Y - Half, State.Free.X + Half));
	// Centered in what the padding leaves of the screen's width.
	const float Aside = static_cast<float>(Center - Middle) * 2.0f;
	Hints->SetPadding(FMargin(FMath::Max(Aside, 0.0f), 0.0f, FMath::Max(-Aside, 0.0f), static_cast<float>(State.Foot.Y)));
	Hints->SetRenderOpacity(State.HintsOpacity);
	Fitted->SetMaxDesiredWidth(static_cast<float>(Room));
	// Placed by the screen's size, which its first frame does not have yet.
	const bool bPlaced = GetTickSpaceGeometry().GetLocalSize().X > 1.0f;
	Hints->SetVisibility(State.Hints.IsEmpty() || !bPlaced ? EVisibility::Collapsed : EVisibility::HitTestInvisible);
}

static void PaintLine(const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, TArray<FVector2f> Points,
	const FLinearColor& Color, float Width)
{
	FSlateDrawElement::MakeLines(Out, Layer, Geometry.ToPaintGeometry(), MoveTemp(Points), ESlateDrawEffect::None, Color,
		true, Width);
}

void SAcGamepadCursor::PaintMark(const FGeometry& Geometry, FSlateWindowElementList& Out, int32& Layer) const
{
	const FGeometry& Tick = GetTickSpaceGeometry();
	const auto ToLocal = [&Tick](const FBox2D& Rect)
	{
		return FBox2f(FVector2f(Tick.AbsoluteToLocal(Rect.Min)), FVector2f(Tick.AbsoluteToLocal(Rect.Max)));
	};
	if (State.CarriedFrom)
	{
		// The place it left, dark: it goes back there unless it is put down.
		const FBox2f From = ToLocal(*State.CarriedFrom);
		FSlateDrawElement::MakeBox(Out, Layer++, Geometry.ToPaintGeometry(From.GetSize(), FSlateLayoutTransform(From.Min)),
			FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")), ESlateDrawEffect::None, AcTextStyle::Color(EPalette::Backdrop, 0.7f));
	}
	if (!Drawn.bIsValid)
	{
		return;
	}
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	const FLinearColor Dark = AcTextStyle::Color(EPalette::Backdrop, 0.95f);
	const FLinearColor Light = AcTextStyle::Color(State.bPressed || State.bCarrying ? EPalette::Accent : EPalette::Text);
	const FBox2f Marked = ToLocal(Drawn);
	const FMargin Room = State.MarkRoom ? *State.MarkRoom * (1.0f / FMath::Max(Tick.Scale, 0.01f)) : FMargin(MarkReach);
	// Between rows that touch, thin and on their line: it would cover the words of one or the other.
	constexpr float TightRoom = 4.0f;
	const bool bTight = FMath::Min(FMath::Min(Room.Left, Room.Right), FMath::Min(Room.Top, Room.Bottom)) < TightRoom;
	const auto Around = [&Marked, &Room](float By, float LineWidth)
	{
		// A box has room inside it, a row of words has not.
		const float Over = Marked.GetSize().Y >= 20.0f ? 1.0f : 2.5f;
		const auto Fit = [By, LineWidth, Over](float Side) { return FMath::Min(By, Side + Over - LineWidth * 0.5f); };
		return FBox2f(Marked.Min - FVector2f(Fit(Room.Left), Fit(Room.Top)), Marked.Max + FVector2f(Fit(Room.Right), Fit(Room.Bottom)));
	};
	// Pressed, it closes on what it marks.
	const float By = State.bPressed ? 0.0f : 2.0f;
	// A shape and not a color: a pale edge between dark ones, with corners that stand out on any ground.
	const float Width = bHighContrast ? (bTight ? 2.5f : 3.5f) : 2.0f;
	const float EdgeDark = Width + (bTight ? 1.0f : 3.0f);
	const float CornerDark = Width + (bTight ? 2.0f : 4.0f);
	const FBox2f Rect = Around(By, EdgeDark);
	const TArray<FVector2f> Edge = {Rect.Min, FVector2f(Rect.Max.X, Rect.Min.Y), Rect.Max, FVector2f(Rect.Min.X, Rect.Max.Y), Rect.Min};
	PaintLine(Geometry, Out, Layer++, Edge, Dark, EdgeDark);
	const FBox2f Outer = Around(By + (bHighContrast ? 4.0f : 3.0f), CornerDark);
	const float Arm = FMath::Clamp(Rect.GetSize().GetMin() * 0.3f, 5.0f, 14.0f);
	for (const bool bLight : {false, true})
	{
		for (int32 Corner = 0; Corner < 4; ++Corner)
		{
			const bool bRight = (Corner & 1) != 0;
			const bool bLow = (Corner & 2) != 0;
			const FVector2f At(bRight ? Outer.Max.X : Outer.Min.X, bLow ? Outer.Max.Y : Outer.Min.Y);
			PaintLine(Geometry, Out, Layer, {At + FVector2f(bRight ? -Arm : Arm, 0.0f), At, At + FVector2f(0.0f, bLow ? -Arm : Arm)},
				bLight ? Light : Dark, bLight ? Width + 1.0f : CornerDark);
		}
		++Layer;
	}
	PaintLine(Geometry, Out, Layer++, Edge, Light, Width);
}

static void PaintCircle(const FGeometry& Geometry, FSlateWindowElementList& Out, int32& Layer, const FVector2f& Middle,
	float Diameter, float Width, const FLinearColor& Color)
{
	constexpr int32 Sides = 48;
	TArray<FVector2f> Points;
	Points.Reserve(Sides + 1);
	for (int32 Side = 0; Side <= Sides; ++Side)
	{
		const float Angle = UE_TWO_PI * Side / Sides;
		Points.Add(Middle + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * Diameter * 0.5f);
	}
	PaintLine(Geometry, Out, Layer++, MoveTemp(Points), Color, Width);
}

void SAcGamepadCursor::PaintDot(const FGeometry& Geometry, FSlateWindowElementList& Out, int32& Layer, const FVector2f& At,
	float Diameter, const FLinearColor& Color) const
{
	const FVector2f Size(Diameter, Diameter);
	FSlateDrawElement::MakeBox(Out, Layer++, Geometry.ToPaintGeometry(Size, FSlateLayoutTransform(At - Size * 0.5f)),
		&Disc, ESlateDrawEffect::None, Color);
}

void SAcGamepadCursor::PaintRing(const FGeometry& Geometry, FSlateWindowElementList& Out, int32& Layer) const
{
	const FVector2f Middle(GetTickSpaceGeometry().AbsoluteToLocal(*State.Ring));
	const FLinearColor Dark = AcTextStyle::Color(EPalette::Backdrop, 0.9f);
	const FLinearColor Light = AcTextStyle::Color(EPalette::Text);
	// Wide enough to go around a town's sign; it closes on what is in it, and has a point in its middle over nothing. The
	// player's own arrow is left clear, so that it still shows which way they face.
	const float Across = State.bRingOnPlayer ? 58.0f : State.bRingOnPlace ? 40.0f : 48.0f;
	const float Width = State.bRingOnPlace || AcUiPresentation::IsHighContrast() ? 3.5f : 2.0f;
	PaintCircle(Geometry, Out, Layer, Middle, Across, Width + 3.0f, Dark);
	for (const bool bLight : {false, true})
	{
		for (const FVector2f& Way : {FVector2f(1.0f, 0.0f), FVector2f(-1.0f, 0.0f), FVector2f(0.0f, 1.0f), FVector2f(0.0f, -1.0f)})
		{
			constexpr float Arm = 7.0f;
			PaintLine(Geometry, Out, Layer, {Middle + Way * Across * 0.5f, Middle + Way * (Across * 0.5f + Arm)},
				bLight ? Light : Dark, bLight ? Width : Width + 3.0f);
		}
		++Layer;
	}
	PaintCircle(Geometry, Out, Layer, Middle, Across, Width, Light);
	if (!State.bRingOnPlace && !State.bRingOnPlayer)
	{
		PaintDot(Geometry, Out, Layer, Middle, 7.0f, Dark);
		PaintDot(Geometry, Out, Layer, Middle, 4.0f, Light);
	}
	if (!State.RingName.IsEmpty())
	{
		// Over the picture's own label, whose beginning the ring hides.
		const FSlateFontInfo Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud, 13);
		const FVector2f Text(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(State.RingName, Font));
		const FVector2f Padding(9.0f, 4.0f);
		const FVector2f Size = Text + Padding * 2.0f;
		const FVector2f At = Middle + FVector2f(Across * 0.5f + 12.0f, -Size.Y * 0.5f);
		FSlateDrawElement::MakeBox(Out, Layer++, Geometry.ToPaintGeometry(Size, FSlateLayoutTransform(At)), &Disc,
			ESlateDrawEffect::None, AcTextStyle::Color(EPalette::Backdrop, AcUiPresentation::IsHighContrast() ? 1.0f : 0.9f));
		FSlateDrawElement::MakeText(Out, Layer++, Geometry.ToPaintGeometry(Text, FSlateLayoutTransform(At + Padding)), State.RingName,
			Font, ESlateDrawEffect::None, Light);
	}
}

void SAcGamepadCursor::PaintCursor(const FGeometry& Geometry, FSlateWindowElementList& Out, int32& Layer) const
{
	// A ring about the exact point, so that what is under it stays readable; dark edges carry it over any ground.
	const FVector2f Middle(GetTickSpaceGeometry().AbsoluteToLocal(*State.Cursor));
	const FLinearColor Dark = AcTextStyle::Color(EPalette::Backdrop, 0.9f);
	const FLinearColor Light = AcTextStyle::Color(State.bPressed ? EPalette::Accent : EPalette::Text);
	const float Across = State.bPressed ? 20.0f : 26.0f;
	PaintCircle(Geometry, Out, Layer, Middle, Across, 5.0f, Dark);
	PaintCircle(Geometry, Out, Layer, Middle, Across, 2.5f, Light);
	PaintDot(Geometry, Out, Layer, Middle, 8.0f, Dark);
	PaintDot(Geometry, Out, Layer, Middle, 5.0f, Light);
}

FBox2D SAcGamepadCursor::GetHintsRect() const
{
	return Plate && !State.Hints.IsEmpty() ? AcGamepadStops::FindRect(Plate->GetTickSpaceGeometry()) : FBox2D(ForceInit);
}

int32 SAcGamepadCursor::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const int32 HintsLayer = SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId,
		InWidgetStyle, bParentEnabled);
	// A dropdown's list is painted after the whole viewport. The layers are one order for the window, so this one is
	// taken from far above and not reported, which would lift that list over it again.
	constexpr int32 OverPopups = 50000;
	int32 Layer = LayerId + OverPopups;
	PaintMark(AllottedGeometry, OutDrawElements, Layer);
	if (State.Ring)
	{
		PaintRing(AllottedGeometry, OutDrawElements, Layer);
	}
	if (State.Cursor)
	{
		PaintCursor(AllottedGeometry, OutDrawElements, Layer);
	}
	return HintsLayer;
}
