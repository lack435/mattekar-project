#include "SAcGamepadWheel.h"

#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Kit/SAcGamepadHintBar.h"

#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/ArrangedChildren.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"

#define LOCTEXT_NAMESPACE "MattekarGamepadWheel"

using EPalette = AcTextStyle::EAcPaletteRole;

/** All in units at Text Scale 1. */
static constexpr float InnerRadius = 112.0f;
static constexpr float OuterRadius = 292.0f;
static constexpr float ContentRadius = 208.0f;
static constexpr float MiddleRadius = 100.0f;
/** Between two places, and how far the marked one stands out. */
static constexpr float HalfGap = 3.0f;
static constexpr float MarkedReach = 12.0f;
static constexpr float GlyphSize = 60.0f;
static constexpr float HintsRoom = 56.0f;
static constexpr float FadeSeconds = 0.08f;
/** A place's small pictures, two by two, and how much of the size a wheel over the game has. */
static constexpr float PictureSize = 44.0f;
static constexpr float PicturePitch = PictureSize + 4.0f;
static constexpr float OverPlayScale = 0.8f;

/** From the wheel's middle, Turn radians clockwise from the top. */
static FVector2f AtTurn(float Turn, float Radius)
{
	return FVector2f(FMath::Sin(Turn), -FMath::Cos(Turn)) * Radius;
}

static TArray<FVector2f> MakeArc(const FVector2f& Middle, float From, float To, float Radius, int32 Steps)
{
	TArray<FVector2f> Points;
	for (int32 Step = 0; Step <= Steps; ++Step)
	{
		Points.Add(Middle + AtTurn(FMath::Lerp(From, To, static_cast<float>(Step) / Steps), Radius));
	}
	return Points;
}

static void PaintLines(const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, TArray<FVector2f> Points,
	const FLinearColor& Color, float Width)
{
	FSlateDrawElement::MakeLines(Out, Layer, Geometry.ToPaintGeometry(), MoveTemp(Points), ESlateDrawEffect::None, Color, true, Width);
}

/** Fills between two edges walked the same way. */
static void PaintBand(const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, const TArray<FVector2f>& Inner,
	const TArray<FVector2f>& Outer, const FLinearColor& Color)
{
	const FSlateRenderTransform& Transform = Geometry.GetAccumulatedRenderTransform();
	const FColor Tint = Color.ToFColor(true);
	TArray<FSlateVertex> Vertices;
	TArray<SlateIndex> Indexes;
	for (int32 Index = 0; Index < Inner.Num(); ++Index)
	{
		for (const FVector2f& Point : {Inner[Index], Outer[Index]})
		{
			Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, Point, FVector2f(0.5f, 0.5f), Tint));
		}
		if (Index > 0)
		{
			const int32 At = Index * 2;
			for (const int32 Corner : {At - 2, At - 1, At, At - 1, At + 1, At})
			{
				Indexes.Add(static_cast<SlateIndex>(Corner));
			}
		}
	}
	const FSlateResourceHandle White = FSlateApplication::Get().GetRenderer()->GetResourceHandle(
		*FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")));
	FSlateDrawElement::MakeCustomVerts(Out, Layer, White, Vertices, Indexes, nullptr, 0, 0);
}

static void PaintDisc(const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, const FVector2f& Middle,
	const TArray<FVector2f>& Rim, const FLinearColor& Color)
{
	TArray<FVector2f> Center;
	Center.Init(Middle, Rim.Num());
	PaintBand(Geometry, Out, Layer, Center, Rim, Color);
}

/** Centered on At; its size. */
static FVector2f PaintWords(const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, const FText& Words,
	FSlateFontInfo Font, float Fit, float MaxWidth, const FVector2f& At, const FLinearColor& Color)
{
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	Font.Size *= Fit;
	if (const float Width = static_cast<float>(Measure->Measure(Words, Font).X); Width > MaxWidth)
	{
		Font.Size *= MaxWidth / Width;
	}
	const FVector2f Size(Measure->Measure(Words, Font));
	FSlateDrawElement::MakeText(Out, Layer, Geometry.ToPaintGeometry(Size, FSlateLayoutTransform(At - Size * 0.5f)), Words, Font,
		ESlateDrawEffect::None, Color);
	return Size;
}

void SAcGamepadWheel::Construct(const FArguments& InArgs)
{
	Title = InArgs._Title;
	LetGo = InArgs._LetGo;
	bOverPlay = InArgs._OverPlay;
	bChat = InArgs._Chat && !bOverPlay;
	SetVisibility(EVisibility::HitTestInvisible);
	ForceVolatile(true);
	ChildSlot[SAssignNew(Hints, SBox)];
}

float SAcGamepadWheel::FindScale(const FVector2f& View) const
{
	return FMath::Min(AcUiPresentation::GetTextScale() * (bOverPlay ? OverPlayScale : 1.0f),
		static_cast<float>(View.GetMin()) / ((OuterRadius + MarkedReach + HintsRoom) * 2.0f));
}

void SAcGamepadWheel::Show(TArray<FPlace> NewPlaces, int32 NewMarked, const FKey& HoldKey)
{
	Places = MoveTemp(NewPlaces);
	Marked = NewMarked;
	const float TextScale = AcUiPresentation::GetTextScale();
	if (ShownKey != HoldKey || ShownTextScale != TextScale)
	{
		ShownKey = HoldKey;
		ShownTextScale = TextScale;
		TArray<FAcGamepadHint> Line;
		if (bOverPlay)
		{
			Line.Add({EKeys::Gamepad_Right2D, LOCTEXT("Choose", "Choose")});
		}
		else
		{
			Line.Add({EKeys::Gamepad_Left2D, LOCTEXT("Choose", "Choose"), EKeys::Gamepad_Right2D});
		}
		Line.Add({HoldKey, LetGo});
		if (bChat)
		{
			Line.Add({EKeys::Gamepad_FaceButton_Top, LOCTEXT("Chat", "Chat")});
		}
		Line.Add({EKeys::Gamepad_FaceButton_Right, LOCTEXT("Cancel", "Cancel")});
		Hints->SetContent(SNew(SBorder).BorderImage(&Plate).Padding(FMargin(10.0f, 3.0f))
			.BorderBackgroundColor(AcTextStyle::Color(EPalette::Backdrop, 0.9f))
			[
				SAcGamepadHintBar::MakeLine(Line)
			]);
	}
}

bool SAcGamepadWheel::Fade(bool bIn, bool bAtOnce, float DeltaSeconds)
{
	const float Step = bAtOnce ? 1.0f : DeltaSeconds / FadeSeconds;
	Shown = FMath::Clamp(Shown + (bIn ? Step : -Step), 0.0f, 1.0f);
	Hints->SetRenderOpacity(Shown);
	return bIn || Shown > 0.0f;
}

void SAcGamepadWheel::OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const
{
	// From the view it is drawn in, so the line is under the wheel from the first frame.
	const FVector2f View(AllottedGeometry.GetLocalSize());
	const FVector2f Size(Hints->GetDesiredSize());
	const float Down = (OuterRadius + MarkedReach + HintsRoom * 0.5f) * FindScale(View);
	ArrangedChildren.AddWidget(AllottedGeometry.MakeChild(Hints.ToSharedRef(), Size,
		FSlateLayoutTransform((View - Size) * 0.5f + FVector2f(0.0f, Down))));
}

FLinearColor SAcGamepadWheel::Tint(EPalette Role, float Alpha) const
{
	return AcTextStyle::Color(Role, Alpha * Shown);
}

void SAcGamepadWheel::PaintPlace(const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, int32 Index, float Scale) const
{
	const FPlace& Place = Places[Index];
	const bool bMarked = Index == Marked;
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	const FVector2f Middle = FVector2f(Geometry.GetLocalSize()) * 0.5f;
	const float Turn = UE_TWO_PI * Index / Places.Num();
	const float Half = UE_PI / Places.Num();
	const float In = InnerRadius * Scale;
	const float Reach = (OuterRadius + (bMarked ? MarkedReach : 0.0f)) * Scale;
	// The gap is as wide at the rim as at the middle.
	const float HalfIn = Half - FMath::Asin(HalfGap * Scale / In);
	const float HalfOut = Half - FMath::Asin(HalfGap * Scale / Reach);
	constexpr int32 Steps = 20;
	const TArray<FVector2f> Inner = MakeArc(Middle, Turn - HalfIn, Turn + HalfIn, In, Steps);
	const TArray<FVector2f> Outer = MakeArc(Middle, Turn - HalfOut, Turn + HalfOut, Reach, Steps);
	PaintBand(Geometry, Out, Layer, Inner, Outer, Tint(bMarked ? EPalette::PanelRaised : EPalette::Panel, bMarked ? 1.0f : 0.95f));
	TArray<FVector2f> Edge = Outer;
	for (int32 Step = Inner.Num() - 1; Step >= 0; --Step)
	{
		Edge.Add(Inner[Step]);
	}
	// Past the start, so the line closes without a notch.
	Edge.Append({FVector2f(Outer[0]), FVector2f(Outer[1])});
	const float EdgeWidth = (bMarked ? 4.0f : bHighContrast ? 2.0f : 1.25f) * Scale;
	const FLinearColor EdgeColor = bMarked
		? Tint(Place.bEnabled ? EPalette::Accent : EPalette::TextMuted) : Tint(EPalette::TextMuted, bHighContrast ? 1.0f : 0.45f);
	PaintLines(Geometry, Out, Layer + 1, MoveTemp(Edge), EdgeColor, EdgeWidth);

	if (Place.bOpen)
	{
		// A bar on the rim, as an open window's button has under it: a shape, and not only a color.
		const float Bar = Half * 0.42f;
		PaintLines(Geometry, Out, Layer + 2, MakeArc(Middle, Turn - Bar, Turn + Bar, Reach - 11.0f * Scale, 10),
			Tint(EPalette::Accent), 6.0f * Scale);
	}
	const FVector2f Content = Middle + AtTurn(Turn, (ContentRadius + (bMarked ? MarkedReach * 0.5f : 0.0f)) * Scale);
	const float Faded = !Place.bEnabled ? 0.35f : Place.bFaint ? 0.5f : 1.0f;
	const float Fit = Scale / AcUiPresentation::GetTextScale();
	if (!Place.Glyph.GetResourceObject())
	{
		const float Over = Place.Pictures.IsEmpty() ? 0.0f : 44.0f * Scale;
		PaintWords(Geometry, Out, Layer + 2, Place.Label, AcTextStyle::Font(AcTextStyle::EAcTextRole::Heading, 26), Fit,
			132.0f * Scale, Content - FVector2f(0.0f, Over), Tint(EPalette::Text, Faded));
		for (int32 At = 0; At < Place.Pictures.Num(); ++At)
		{
			// One alone, or the last of three, stands in the middle of its row.
			const bool bAlone = At % 2 == 0 && At + 1 == Place.Pictures.Num();
			const FVector2f PictureAt = Content + FVector2f((bAlone ? 0.0f : At % 2 - 0.5f) * PicturePitch,
				(At / 2) * PicturePitch - 6.0f) * Scale;
			const FVector2f Size = FVector2f(PictureSize, PictureSize) * Scale;
			FSlateDrawElement::MakeBox(Out, Layer + 2, Geometry.ToPaintGeometry(Size, FSlateLayoutTransform(PictureAt - Size * 0.5f)),
				&Place.Pictures[At], ESlateDrawEffect::None, FLinearColor(1.0f, 1.0f, 1.0f, Shown));
		}
		return;
	}
	const FLinearColor Ink = Tint(EPalette::Text, Faded);
	const FVector2f Glyph = FVector2f(GlyphSize, GlyphSize) * (bMarked ? 1.12f : 1.0f) * Scale;
	const FVector2f GlyphAt = Content - FVector2f(0.0f, 13.0f * Scale);
	FSlateDrawElement::MakeBox(Out, Layer + 2, Geometry.ToPaintGeometry(Glyph, FSlateLayoutTransform(GlyphAt - Glyph * 0.5f)),
		&Place.Glyph, ESlateDrawEffect::None, Ink);
	PaintWords(Geometry, Out, Layer + 2, Place.Label, AcTextStyle::Font(AcTextStyle::EAcTextRole::Button, 16),
		Fit, 132.0f * Scale, Content + FVector2f(0.0f, 36.0f * Scale), Ink);
}

void SAcGamepadWheel::PaintMiddle(const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, float Scale) const
{
	const FVector2f Middle = FVector2f(Geometry.GetLocalSize()) * 0.5f;
	constexpr int32 Steps = 64;
	const TArray<FVector2f> Rim = MakeArc(Middle, 0.0f, UE_TWO_PI, MiddleRadius * Scale, Steps);
	PaintDisc(Geometry, Out, Layer, Middle, Rim, Tint(EPalette::Panel, 0.95f));
	PaintLines(Geometry, Out, Layer + 1, Rim, Tint(EPalette::TextMuted, 0.45f), 1.25f * Scale);
	const float Fit = Scale / AcUiPresentation::GetTextScale();
	const float Widest = MiddleRadius * 1.7f * Scale;
	const FPlace* const Place = Places.IsValidIndex(Marked) ? &Places[Marked] : nullptr;
	const FText State = !Place ? FText::GetEmpty()
		: !Place->State.IsEmpty() ? Place->State
		: !Place->bEnabled ? LOCTEXT("NotNow", "Not Available Now")
		: Place->bOpen ? LOCTEXT("AlreadyOpen", "Already Open") : FText::GetEmpty();
	PaintWords(Geometry, Out, Layer + 2, !Place ? Title : Place->Name.IsEmpty() ? Place->Label : Place->Name,
		AcTextStyle::Font(AcTextStyle::EAcTextRole::Heading, 24), Fit, Widest,
		Middle - FVector2f(0.0f, State.IsEmpty() ? 0.0f : 14.0f * Scale),
		Tint(Place ? EPalette::Accent : EPalette::TextMuted));
	if (!State.IsEmpty())
	{
		PaintWords(Geometry, Out, Layer + 2, State, AcTextStyle::Font(AcTextStyle::EAcTextRole::Caption, 14), Fit, Widest,
			Middle + FVector2f(0.0f, 18.0f * Scale), Tint(EPalette::Text));
	}
}

int32 SAcGamepadWheel::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 BaseLayer, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const FVector2f View(AllottedGeometry.GetLocalSize());
	if (Places.IsEmpty() || View.GetMin() < 1.0f)
	{
		return BaseLayer;
	}
	// SAcGamepadCursor draws its mark from far above its own layer. This is over that, so the mark is back under the
	// wheel as it fades; as there, the layer is not reported.
	constexpr int32 OverMark = 60000;
	const int32 LayerId = BaseLayer + OverMark;
	if (!bOverPlay)
	{
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(),
			FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")), ESlateDrawEffect::None, Tint(EPalette::Backdrop, 0.45f));
	}
	const float Scale = FindScale(View);
	// Behind it all, so the gaps read as lines whatever window is under them.
	const FVector2f Middle = View * 0.5f;
	PaintDisc(AllottedGeometry, OutDrawElements, LayerId + 1, Middle,
		MakeArc(Middle, 0.0f, UE_TWO_PI, (OuterRadius + 1.0f) * Scale, 96), Tint(EPalette::Backdrop, 0.95f));
	for (int32 Index = 0; Index < Places.Num(); ++Index)
	{
		// The marked one last, over its neighbors' edges.
		PaintPlace(AllottedGeometry, OutDrawElements, LayerId + (Index == Marked ? 5 : 2), Index, Scale);
	}
	PaintMiddle(AllottedGeometry, OutDrawElements, LayerId + 2, Scale);
	SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId + 8, InWidgetStyle, bParentEnabled);
	return BaseLayer;
}

#undef LOCTEXT_NAMESPACE
