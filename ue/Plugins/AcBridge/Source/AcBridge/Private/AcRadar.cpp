#include "AcRadar.h"
#include "AcDungeonMap.h"
#include "AcDungeonMapInk.h"
#include "AcDungeonMapService.h"
#include "AcRadarRetailLayout.h"
#include "AcRadarRetailSurface.h"
#include "AcTextStyle.h"
#include "AcUiClassicArt.h"
#include "AcUiHudZones.h"

#include "AcUiModel.h"
#include "Blueprint/WidgetTree.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Overlay.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "HAL/IConsoleManager.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "Types/SlateVector2.h"
#include "Widgets/Input/SButton.h"
#include "MattekarMapSubsystem.h"
#include "Widgets/SLeafWidget.h"

#include <initializer_list>

static TAutoConsoleVariable<FString> CVarRadarPoseHoverLabel(
	TEXT("ac.RadarPoseHoverLabel"), TEXT(""),
	TEXT("Diagnostic (#2565): draw the radar's hover label with this name, as if a contact were hovered, ")
	TEXT("for a live capture. Empty: off."));

namespace
{
	constexpr float RadarDesiredSize = 280.0f;
	constexpr float RadarPadding = 9.0f;
	constexpr float RadarHitRadius = 13.0f; // Slate units: automatically DPI-scaled by the viewport

	TAutoConsoleVariable<int32> CVarRadarCoordinates(
		TEXT("ac.RadarCoordinates"), 1,
		TEXT("Show the client-authored coordinate readout when its retail option is enabled (0/1)."));

	FString FormatRadarCoordinates(float EastWest, float NorthSouth)
	{
		return FString::Printf(TEXT("%.1f%s, %.1f%s"),
			FMath::Abs(NorthSouth), NorthSouth >= 0.0f ? TEXT("N") : TEXT("S"),
			FMath::Abs(EastWest), EastWest >= 0.0f ? TEXT("E") : TEXT("W"));
	}

	FVector2f ContactPosition(const FAcUiRadarState& Radar, const FAcUiRadarContact& Contact,
		const FVector2f& Center, float Radius)
	{
		const float Scale = Radius / FMath::Max(Radar.Range, 1.0f);
		return Center + FVector2f(static_cast<float>(Contact.Relative.X) * Scale,
			-static_cast<float>(Contact.Relative.Y) * Scale);
	}

	void DrawLine(FSlateWindowElementList& Elements, int32 Layer, const FPaintGeometry& Geometry,
		std::initializer_list<FVector2f> Points, const FLinearColor& Color, float Thickness)
	{
		TArray<FVector2f> Line;
		Line.Reserve(static_cast<int32>(Points.size()));
		for (const FVector2f& Point : Points)
		{
			Line.Add(Point);
		}
		FSlateDrawElement::MakeLines(Elements, Layer, Geometry, MoveTemp(Line),
			ESlateDrawEffect::None, Color, true, Thickness);
	}

	void DrawCircle(FSlateWindowElementList& Elements, int32 Layer, const FPaintGeometry& Geometry,
		const FVector2f& Center, float Radius, const FLinearColor& Color, float Thickness,
		int32 Segments = 48)
	{
		TArray<FVector2f> Points;
		Points.Reserve(Segments + 1);
		for (int32 Index = 0; Index <= Segments; ++Index)
		{
			const float Angle = 2.0f * UE_PI * static_cast<float>(Index) / static_cast<float>(Segments);
			Points.Add(Center + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius);
		}
		FSlateDrawElement::MakeLines(Elements, Layer, Geometry, MoveTemp(Points),
			ESlateDrawEffect::None, Color, true, Thickness);
	}

	/** A blip's size: the half extent of its shape and its stroke, at the Mattekar radar's or (Classic) retail's scale. */
	struct FBlipSize
	{
		float R = 5.0f;
		/** The stroke's width over the Mattekar radar's (2.5 for a plus there). */
		float StrokeScale = 1.0f;
	};

	void DrawBlip(FSlateWindowElementList& Elements, int32 Layer, const FPaintGeometry& Geometry,
		const FVector2f& Center, int32 Shape, const FLinearColor& Color, const FBlipSize& Size = FBlipSize{})
	{
		const float R = Size.R;
		const float Grow = R * 0.2f; // the triangles reach a little further than the box, as at R = 5
		const float Thin = 1.8f * Size.StrokeScale;
		const float Mid = 2.2f * Size.StrokeScale;
		const float Thick = 2.5f * Size.StrokeScale;
		switch (Shape)
		{
		case 1: // retained retail circle/legacy value
			DrawCircle(Elements, Layer, Geometry, Center, R, Color, Mid, 16);
			break;
		case 2: // allegiance member: box
			DrawLine(Elements, Layer, Geometry,
				{ Center + FVector2f(-R, -R), Center + FVector2f(R, -R),
				  Center + FVector2f(R, R), Center + FVector2f(-R, R),
				  Center + FVector2f(-R, -R) }, Color, Mid);
			break;
		case 3: // PK/PKLite threat: X
			DrawLine(Elements, Layer, Geometry,
				{ Center + FVector2f(-R, -R), Center + FVector2f(R, R) }, Color, Thick);
			DrawLine(Elements, Layer, Geometry,
				{ Center + FVector2f(-R, R), Center + FVector2f(R, -R) }, Color, Thick);
			break;
		case 5: // fellowship leader: triangle
			DrawLine(Elements, Layer, Geometry,
				{ Center + FVector2f(0.0f, -R - Grow), Center + FVector2f(R + Grow, R),
				  Center + FVector2f(-R - Grow, R), Center + FVector2f(0.0f, -R - Grow) },
				Color, Mid);
			break;
		case 6: // fellowship member: inverted triangle
			DrawLine(Elements, Layer, Geometry,
				{ Center + FVector2f(-R - Grow, -R), Center + FVector2f(R + Grow, -R),
				  Center + FVector2f(0.0f, R + Grow), Center + FVector2f(-R - Grow, -R) },
				Color, Mid);
			break;
		case 7: // defensive support for the combined enum: allegiance box + threat X
			DrawLine(Elements, Layer, Geometry,
				{ Center + FVector2f(-R, -R), Center + FVector2f(R, -R),
				  Center + FVector2f(R, R), Center + FVector2f(-R, R),
				  Center + FVector2f(-R, -R) }, Color, Thin);
			DrawLine(Elements, Layer, Geometry,
				{ Center + FVector2f(-R, -R), Center + FVector2f(R, R) }, Color, Thin);
			DrawLine(Elements, Layer, Geometry,
				{ Center + FVector2f(-R, R), Center + FVector2f(R, -R) }, Color, Thin);
			break;
		case 4: // default: plus
		default: // unknown retail values fail visibly as the documented default
			DrawLine(Elements, Layer, Geometry,
				{ Center + FVector2f(-R, 0.0f), Center + FVector2f(R, 0.0f) }, Color, Thick);
			DrawLine(Elements, Layer, Geometry,
				{ Center + FVector2f(0.0f, -R), Center + FVector2f(0.0f, R) }, Color, Thick);
			break;
		}
	}
}

/**
 * #7636: the Classic radar at retail's proportions (re/wire/ui-radar.md), in retail pixels of its 120-pixel disc: the
 * contacts inside a radius of 50 (the ring's inside edge), the compass tokens 10 x 9 on a circle of 54.5 (on the ring),
 * a contact's plus 3 pixels across and the selection's square 7.
 */
static constexpr float ClassicDiscPixels = 120.0f;
static constexpr float ClassicContactRadius = 50.0f;
static constexpr float ClassicTokenRadius = 54.5f;
static constexpr float ClassicTokenWidth = 10.0f;
static constexpr float ClassicTokenHeight = 9.0f;

/** Where the contacts fall: inside the ring with Classic's art, else inside the padding. */
static float ContactRadius(const FVector2f& Size, const AcUiClassicArt::FRadarArt* Classic)
{
	const float Half = FMath::Min(Size.X, Size.Y) * 0.5f;
	return FMath::Max(1.0f, Classic ? Half * ClassicContactRadius / (ClassicDiscPixels * 0.5f) : Half - RadarPadding);
}

/** Retail's selection: a square outline without its corners, in the contact's colour, over a dark halo. */
static void DrawClassicSelection(FSlateWindowElementList& Elements, int32 Layer, const FPaintGeometry& Geometry,
	const FVector2f& Center, float Pixel, const FLinearColor& Halo, const FLinearColor& Color)
{
	const float H = 3.0f * Pixel;
	const float Inset = Pixel;
	const FVector2f Sides[4][2] = {
		{ FVector2f(-H + Inset, -H), FVector2f(H - Inset, -H) },
		{ FVector2f(H, -H + Inset), FVector2f(H, H - Inset) },
		{ FVector2f(H - Inset, H), FVector2f(-H + Inset, H) },
		{ FVector2f(-H, H - Inset), FVector2f(-H, -H + Inset) },
	};
	for (const FVector2f (&Side)[2] : Sides)
	{
		DrawLine(Elements, Layer, Geometry, { Center + Side[0], Center + Side[1] }, Halo, Pixel * 1.8f);
	}
	for (const FVector2f (&Side)[2] : Sides)
	{
		DrawLine(Elements, Layer + 1, Geometry, { Center + Side[0], Center + Side[1] }, Color, Pixel * 0.9f);
	}
}

/** Retail's player: a plus five pixels across at the centre, never dimmed, over a dark rim so it reads on a lit floor. */
static void DrawClassicPlayer(FSlateWindowElementList& Elements, int32 Layer, const FPaintGeometry& Geometry,
	const FVector2f& Center, float Pixel, float Opacity)
{
	const float R = 2.0f * Pixel;
	const FLinearColor Rim(0.0f, 0.0f, 0.0f, 0.7f * Opacity);
	FLinearColor Fill = AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Positive);
	Fill.A *= Opacity;
	const auto DrawPlus = [&](int32 PlusLayer, const FLinearColor& Color, float Width)
	{
		DrawLine(Elements, PlusLayer, Geometry,
			{ Center + FVector2f(-R, 0.0f), Center + FVector2f(R, 0.0f) }, Color, Width);
		DrawLine(Elements, PlusLayer, Geometry,
			{ Center + FVector2f(0.0f, -R), Center + FVector2f(0.0f, R) }, Color, Width);
	};
	DrawPlus(Layer, Rim, Pixel * 2.0f);
	DrawPlus(Layer + 1, Fill, Pixel);
}


static TAutoConsoleVariable<int32> CVarDungeonMapRadar(
	TEXT("ac.DungeonMapRadar"), 1,
	TEXT("ADR 0058: draw the player's dungeon map under the radar's blips (0/1)."));

/**
 * ADR 0058: the player's level of the dungeon around the player, heading-up at the radar's range,
 * under the grid and the blips, in light ink: floors a faint wash, ramps hatched (so a level change reads),
 * walls crisp lines, and everything clipped to the radar's circle. Only the cells the character stood in
 * draw fully; a cell a doorway beyond them draws as dashed walls; the rest stays
 * dark until explored, unless Reveal Whole Dungeon Maps is on. Returns the next free layer.
 */
static int32 DrawDungeonUnderlay(const FAcDungeonMapView& View, const FAcDungeonRevealFade& Fade, const FAcUiRadarState& Radar,
	const FGeometry& Geometry, const FVector2f& Center, float Radius, float Opacity,
	FSlateWindowElementList& OutDrawElements, int32 Layer)
{
	if (!View.Area.IsValid() || !FSlateApplication::IsInitialized())
	{
		return Layer;
	}
	const FAcDungeonMapArea& Area = *View.Area;
	const float Range = FMath::Max(Radar.Range, 1.0f);
	const float Scale = Radius / Range;
	const float ClipRadius = Radius - 1.0f;
	const FVector2f Player(static_cast<float>(View.Position.X), static_cast<float>(View.Position.Y));
	const float FootZ = static_cast<float>(View.Position.Z);
	const FBox2f Reach(Player - FVector2f(Range * 1.5f), Player + FVector2f(Range * 1.5f));
	const FSlateRenderTransform& Transform = Geometry.GetAccumulatedRenderTransform();
	auto ToScreen = [&](const FVector2f& Point)
	{
		return Center + AcDungeonMap::ToRadar(Point, Player, Radar.HeadingDegrees) * Scale;
	};

	// The Map's ink drawing in light ink on the radar's dark disc (the user's call of 2026-11-26: parchment for the Map
	// only): a faint wash for floors, hatched ramps, crisp walls, and glimpsed rooms dashed.
	auto Ink = [Opacity](float Alpha) { return AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Text, Alpha * Opacity).ToFColor(true); };
	const FColor LevelColor = Ink(0.10f);
	const FColor RampColor = Ink(0.05f);
	const FColor WallColor = Ink(0.82f);
	const FColor HatchColor = Ink(0.32f);
	const FColor GlimpsedColor = Ink(0.40f);
	auto IsVisited = [&View](uint16 Cell)
	{
		return View.bRevealAll || (View.Visited && View.Visited->Contains(Cell));
	};

	FAcDungeonMapInk Floors;
	FAcDungeonMapInk Lines;
	TArray<FAcDungeonMapSegment> Segments;
	TArray<FVector2f> Screen;
	for (const FAcDungeonMapFloor& Floor : Area.Floors)
	{
		if (!IsVisited(Floor.Cell) || !AcDungeonMap::IsFloorInSlice(Floor, FootZ) ||
			!Reach.Intersect(FBox2f(Floor.Points)))
		{
			continue;
		}
		Screen.Reset();
		for (const FVector2f& Point : Floor.Points)
		{
			Screen.Add(ToScreen(Point));
		}
		const TArray<FVector2f> Clipped = AcDungeonMap::ClipConvexToCircle(Screen, Center, ClipRadius);
		const float Reveal = Fade.GetAlpha(Floor.Cell).Alpha; // ADR 0058 section 6: a new room fades in
		Floors.AddConvex(Transform, Clipped, FAcDungeonRevealFade::FadeColor(Floor.bRamp ? RampColor : LevelColor, Reveal));
		if (Floor.bRamp)
		{
			Segments.Reset();
			AcDungeonMap::HatchConvex(Clipped, FMath::Clamp(Scale * 0.6f, 2.5f, 6.0f), Segments);
			for (const FAcDungeonMapSegment& Stroke : Segments)
			{
				Lines.AddStroke(Transform, Stroke.A, Stroke.B, 0.6f, FAcDungeonRevealFade::FadeColor(HatchColor, Reveal));
			}
		}
	}
	for (const FAcDungeonMapWall& Wall : Area.Walls)
	{
		const bool bVisited = IsVisited(Wall.Cell);
		if ((!bVisited && !(View.Glimpsed && View.Glimpsed->Contains(Wall.Cell))) ||
			!AcDungeonMap::IsWallInSlice(Wall, FootZ) ||
			!Reach.Intersect(FBox2f(Wall.A.ComponentMin(Wall.B), Wall.A.ComponentMax(Wall.B))))
		{
			continue;
		}
		FVector2f A = ToScreen(Wall.A);
		FVector2f B = ToScreen(Wall.B);
		if (!AcDungeonMap::ClipSegmentToCircle(A, B, Center, ClipRadius))
		{
			continue;
		}
		const FAcDungeonRevealAlpha Reveal = Fade.GetAlpha(Wall.Cell);
		if (bVisited)
		{
			Lines.AddStroke(Transform, A, B, 1.3f, FAcDungeonRevealFade::FadeColor(WallColor, Reveal.Alpha));
			if (!Reveal.bWasGlimpsed || Reveal.Alpha >= 1.0f)
			{
				continue;
			}
		}
		// Glimpsed: dashed (fading out under a visit's ink).
		const float DashAlpha = bVisited ? 1.0f - Reveal.Alpha : Reveal.Alpha;
		Segments.Reset();
		AcDungeonMap::DashSegment(A, B, 4.0f, 3.0f, Segments);
		for (const FAcDungeonMapSegment& Dash : Segments)
		{
			Lines.AddStroke(Transform, Dash.A, Dash.B, 0.9f, FAcDungeonRevealFade::FadeColor(GlimpsedColor, DashAlpha));
		}
	}
	// Drops on the player's level (ADR 0058 section 6's pits), cross-hatched in light ink inside the circle.
	for (const FAcDungeonMapShaft& Shaft : Area.Shafts)
	{
		if (!Shaft.bDrop || Shaft.Points.Num() < 3 || FMath::Abs(Shaft.Z - FootZ) > AcDungeonMap::FloorSliceMetres ||
			!Reach.Intersect(FBox2f(Shaft.Points)) ||
			!AcDungeonMap::IsDoorInKnownRoom(Area, Shaft.UpperCell, View.Visited, View.Glimpsed, View.bRevealAll))
		{
			continue;
		}
		Screen.Reset();
		for (const FVector2f& Point : Shaft.Points)
		{
			Screen.Add(ToScreen(Point));
		}
		const TArray<FVector2f> Clipped = AcDungeonMap::ClipConvexToCircle(Screen, Center, ClipRadius);
		Segments.Reset();
		AcDungeonMap::HatchConvexAcross(Clipped, 3.0f, FVector2f(1.0f, 1.0f), Segments);
		AcDungeonMap::HatchConvexAcross(Clipped, 3.0f, FVector2f(1.0f, -1.0f), Segments);
		for (const FAcDungeonMapSegment& Stroke : Segments)
		{
			Lines.AddStroke(Transform, Stroke.A, Stroke.B, 0.6f, HatchColor);
		}
	}
	// The doors the character has seen (ADR 0058 section 6), a bar across each opening on the player's level.
	// As the Map draws them: a slab across the opening (the disc's dark inside a light outline), in a known room.
	const FColor Slab = AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Backdrop, 0.95f * Opacity).ToFColor(true);
	for (const FAcDungeonDoor& Door : View.Doors ? *View.Doors : TArray<FAcDungeonDoor>())
	{
		const bool bKnownRoom = AcDungeonMap::IsDoorInKnownRoom(Area, Door.Cell, View.Visited, View.Glimpsed, View.bRevealAll);
		if (!bKnownRoom || FMath::Abs(static_cast<float>(Door.Position.Z) - FootZ) > AcDungeonMap::FloorSliceMetres)
		{
			continue;
		}
		const FAcDungeonMapSegment Span = AcDungeonMap::FindDoorSpan(Area, Door.Position, Door.AngleDegrees);
		FVector2f A = ToScreen(Span.A);
		FVector2f B = ToScreen(Span.B);
		const FVector2f Inset = (B - A) * 0.1f;
		A += Inset;
		B -= Inset;
		const FVector2f Across = FVector2f(-(B - A).Y, (B - A).X).GetSafeNormal() * 2.2f;
		const FVector2f Corners[] = { A + Across, B + Across, B - Across, A - Across };
		bool bInside = true;
		for (const FVector2f& Corner : Corners)
		{
			bInside &= FVector2f::Distance(Corner, Center) <= ClipRadius;
		}
		if (!bInside)
		{
			continue; // a door at the rim is left out rather than cut
		}
		const float Reveal = Fade.GetAlpha(Door.Cell).Alpha; // a door comes in with its room
		Lines.AddConvex(Transform, Corners, FAcDungeonRevealFade::FadeColor(Slab, Reveal));
		for (int32 Side = 0; Side < 4; ++Side)
		{
			Lines.AddStroke(Transform, Corners[Side], Corners[(Side + 1) % 4], 1.0f, FAcDungeonRevealFade::FadeColor(WallColor, Reveal));
		}
	}
	const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(
		*FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")));
	Floors.Draw(OutDrawElements, Layer, Handle);
	Lines.Draw(OutDrawElements, Layer + 1, Handle);
	return Layer + 2;
}

/**
 * ADR 0058: the player's own marker at the radar's centre over a dungeon map (the user's call of
 * 2026-11-26): a chevron pointing up, since the radar is heading-up, over the map and under the blips,
 * in the text colour with a dark rim so it reads on lit floor and dark rock alike.
 */
static void DrawPlayerMarker(FSlateWindowElementList& OutDrawElements, int32 Layer, const FGeometry& Geometry,
	const FVector2f& Center, float Opacity)
{
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}
	const FVector2f Tip = Center + FVector2f(0.0f, -8.0f);
	const FVector2f Right = Center + FVector2f(6.0f, 6.0f);
	const FVector2f Notch = Center + FVector2f(0.0f, 2.5f);
	const FVector2f Left = Center + FVector2f(-6.0f, 6.0f);
	FLinearColor Fill = AcTextStyle::Text();
	Fill.A *= Opacity;
	const FColor Packed = Fill.ToFColor(true);
	const FSlateRenderTransform& Transform = Geometry.GetAccumulatedRenderTransform();
	TArray<FSlateVertex> Vertices;
	for (const FVector2f& Point : { Tip, Right, Notch, Left })
	{
		Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, Point, FVector2f::ZeroVector, Packed));
	}
	TArray<SlateIndex> Indices = { 0, 1, 2, 0, 2, 3 };
	const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(
		*FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")));
	FSlateDrawElement::MakeCustomVerts(OutDrawElements, Layer, Handle, Vertices, Indices, nullptr, 0, 0);
	FSlateDrawElement::MakeLines(OutDrawElements, Layer + 1, Geometry.ToPaintGeometry(),
		TArray<FVector2f>{ Tip, Right, Notch, Left, Tip }, ESlateDrawEffect::None,
		FLinearColor(0.0f, 0.0f, 0.0f, 0.7f * Opacity), true, 1.2f);
}

/**
 * #7636: Classic's compass tokens (re/wire/ui-radar.md "Compass tokens"), each upright on its circle about the centre as the
 * player turns. The authored plaque is blank, so the letter is written on it: north in retail's green, the rest pale.
 */
static void DrawClassicCompass(const AcUiClassicArt::FRadarArt& Art, const FAcUiRadarState& Radar, const FGeometry& Geometry,
	const FVector2f& Center, float Pixel, float Opacity, FSlateWindowElementList& OutDrawElements, int32 Layer)
{
	static const TCHAR* const Letters[] = { TEXT("N"), TEXT("E"), TEXT("S"), TEXT("W") };
	const FVector2f TokenSize = FVector2f(ClassicTokenWidth, ClassicTokenHeight) * Pixel;
	const FSlateFontInfo Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Badge, AcTextStyle::EAcTextSurface::Hud, 12);
	const TSharedPtr<FSlateFontMeasure> Measure = FSlateApplication::IsInitialized()
		? FSlateApplication::Get().GetRenderer()->GetFontMeasureService() : TSharedPtr<FSlateFontMeasure>();
	// The authored plaque keeps 2 of its 22 x 20 units at its lower right for the shadow it stands on, so the box moves
	// by half that to centre the plaque itself on the circle.
	const FVector2f ShadowRoom = Art.bLetteredPlaques ? FVector2f::ZeroVector
		: TokenSize * FVector2f(1.0f / 22.0f, 1.0f / 20.0f);
	const FLinearColor Engraving(0.0f, 0.0f, 0.0f, 0.75f * Opacity);
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const float Delta = FMath::DegreesToRadians(90.0f * static_cast<float>(Index) - Radar.HeadingDegrees);
		const FVector2f TokenCenter = Center + FVector2f(FMath::Sin(Delta), -FMath::Cos(Delta)) * ClassicTokenRadius * Pixel;
		FSlateDrawElement::MakeBox(OutDrawElements, Layer,
			Geometry.ToPaintGeometry(TokenSize, FSlateLayoutTransform(TokenCenter - TokenSize * 0.5f + ShadowRoom)),
			Art.Plaques[Index], ESlateDrawEffect::None, FLinearColor(1.0f, 1.0f, 1.0f, Opacity));
		if (Art.bLetteredPlaques || !Measure)
		{
			continue;
		}
		const FString Letter(Letters[Index]);
		const FVector2f TextSize(Measure->Measure(Letter, Font));
		const FVector2f TextPosition = TokenCenter - TextSize * 0.5f;
		FLinearColor Color = Index == 0 ? AcTextStyle::Positive() : AcTextStyle::TextMuted();
		Color.A *= Opacity;
		// Lit from the upper left as the art is: the letter casts a dark edge to its lower right, so it reads cut into
		// the plate rather than printed on it.
		FSlateDrawElement::MakeText(OutDrawElements, Layer + 1,
			Geometry.ToPaintGeometry(FSlateLayoutTransform(TextPosition + FVector2f(1.0f, 1.0f))), Letter, Font,
			ESlateDrawEffect::None, Engraving);
		FSlateDrawElement::MakeText(OutDrawElements, Layer + 2,
			Geometry.ToPaintGeometry(FSlateLayoutTransform(TextPosition)), Letter, Font, ESlateDrawEffect::None, Color);
	}
}

class SAcRadarSurface final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcRadarSurface) {}
		SLATE_ARGUMENT(TWeakObjectPtr<UAcRadarSurface>, Owner)
	SLATE_END_ARGS()

	SAcRadarSurface()
		: BackgroundBrush(FLinearColor::White,
			FVector4(RadarDesiredSize * 0.5f, RadarDesiredSize * 0.5f,
				RadarDesiredSize * 0.5f, RadarDesiredSize * 0.5f),
			RimColor(), 1.5f)
		, HoverBrush(FLinearColor::White,
			FVector4(12.0f, 12.0f, 12.0f, 12.0f),
			AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Accent, 0.95f), 1.0f)
	{
	}

	// #2413: the rim and grid are frame lines, so they take the horn gold the theme gives rules and
	// edges (button.edge's alpha for the rim; the grid dimmed under it), never the Info status blue.
	static FLinearColor RimColor()
	{
		return AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Accent, 0.65f);
	}
	static FLinearColor GridColor(float Alpha)
	{
		FLinearColor Grid = AcTextStyle::Accent() * 0.55f;
		Grid.A = Alpha;
		return Grid;
	}

	void Construct(const FArguments& Args)
	{
		Owner = Args._Owner;
		SetAccessibleBehavior(EAccessibleBehavior::Custom,
			TAttribute<FText>(FText::FromString(TEXT("Radar"))));
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(RadarDesiredSize, RadarDesiredSize);
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const FAcUiRadarState* Radar = Owner.IsValid() ? Owner->GetRadarState() : nullptr;
		if (Radar == nullptr || !Radar->bValid || Radar->Range <= 0.0f)
		{
			return LayerId;
		}

		const FVector2f Size = UE::Slate::CastToVector2f(AllottedGeometry.GetLocalSize());
		const FVector2f Center = Size * 0.5f;
		// #7636: in Classic the radar is drawn in the theme's art, at retail's proportions.
		const AcUiClassicArt::FRadarArt* Classic = AcUiClassicArt::FindRadarArt();
		const float Radius = ContactRadius(Size, Classic);
		// One retail pixel of the Classic disc, in local units.
		const float RetailPixel = FMath::Min(Size.X, Size.Y) / ClassicDiscPixels;
		const FPaintGeometry PaintGeometry = AllottedGeometry.ToPaintGeometry();
		const float Opacity = InWidgetStyle.GetColorAndOpacityTint().A;
		const FLinearColor ArtTint(1.0f, 1.0f, 1.0f, Opacity);

		HoverBrush.OutlineSettings.Color =
			FSlateColor(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Accent, 0.95f));
		if (Classic)
		{
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId, PaintGeometry, Classic->Disc, ESlateDrawEffect::None,
				ArtTint);
		}
		else
		{
			BackgroundBrush.OutlineSettings.Color = FSlateColor(RimColor());
			FLinearColor BackgroundTint =
				AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Backdrop, 0.92f);
			BackgroundTint.A *= Opacity;
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId, PaintGeometry, &BackgroundBrush,
				ESlateDrawEffect::None, BackgroundTint);
		}
		int32 Layer = LayerId + 1;
		FAcDungeonMapView DungeonView;
		const bool bDungeonMap = CVarDungeonMapRadar.GetValueOnGameThread() != 0 && Owner->GetDungeonView(DungeonView);
		if (bDungeonMap)
		{
			RevealFade.Update(DungeonView, Args.GetCurrentTime());
			Layer = DrawDungeonUnderlay(DungeonView, RevealFade, *Radar, AllottedGeometry, Center, Radius,
				Opacity, OutDrawElements, Layer);
		}

		if (Classic)
		{
			// Retail's radar has no grid: the ring over the disc's edge (and the map's clipped rim), then the compass
			// tokens riding on it, each upright, on its circle about the centre as the player turns.
			if (Classic->Ring)
			{
				FSlateDrawElement::MakeBox(OutDrawElements, Layer, PaintGeometry, Classic->Ring, ESlateDrawEffect::None,
					ArtTint);
			}
			DrawClassicCompass(*Classic, *Radar, AllottedGeometry, Center, RetailPixel, Opacity, OutDrawElements, Layer + 1);
		}
		else
		{
			const FLinearColor Grid = GridColor(0.58f);
			DrawCircle(OutDrawElements, Layer, PaintGeometry, Center, Radius, Grid, 1.0f);
			// Over a dungeon map the inner ring and the cross-hair are only noise (the user's call of 2026-11-26).
			if (!bDungeonMap)
			{
				DrawCircle(OutDrawElements, Layer, PaintGeometry, Center, Radius * 0.5f, Grid, 0.8f);
				DrawLine(OutDrawElements, Layer, PaintGeometry,
					{ Center + FVector2f(-Radius, 0.0f), Center + FVector2f(Radius, 0.0f) },
					Grid.CopyWithNewOpacity(0.35f), 0.7f);
				DrawLine(OutDrawElements, Layer, PaintGeometry,
					{ Center + FVector2f(0.0f, -Radius), Center + FVector2f(0.0f, Radius) },
					Grid.CopyWithNewOpacity(0.35f), 0.7f);
			}

			const FSlateFontInfo CardinalFont =
				AcTextStyle::Font(AcTextStyle::EAcTextRole::Badge, AcTextStyle::EAcTextSurface::Hud, 12);
			const TCHAR* CardinalNames[] = { TEXT("N"), TEXT("E"), TEXT("S"), TEXT("W") };
			const float CardinalBearings[] = { 0.0f, 90.0f, 180.0f, 270.0f };
			for (int32 Index = 0; Index < 4; ++Index)
			{
				const float Delta = FMath::DegreesToRadians(CardinalBearings[Index] - Radar->HeadingDegrees);
				const FVector2f Position = Center + FVector2f(FMath::Sin(Delta), -FMath::Cos(Delta))
					* (Radius - 14.0f) + FVector2f(-4.0f, -7.0f);
				FSlateDrawElement::MakeText(OutDrawElements, Layer + 1,
					AllottedGeometry.ToPaintGeometry(FSlateLayoutTransform(Position)),
					FString(CardinalNames[Index]), CardinalFont, ESlateDrawEffect::None,
					Index == 0 ? AcTextStyle::Accent() : AcTextStyle::TextMuted());
			}

			if (bDungeonMap)
			{
				DrawPlayerMarker(OutDrawElements, Layer + 1, AllottedGeometry, Center, Opacity);
			}
		}

		const int32 ContactLayer = Layer + 3;
		// Classic's contacts at retail's size: a plus three retail pixels across, a stroke one pixel wide.
		const FBlipSize BlipSize = Classic ? FBlipSize{ 1.5f * RetailPixel, RetailPixel / 2.5f } : FBlipSize{};
		const FAcUiRadarContact* HoveredContact = nullptr;
		for (const FAcUiRadarContact& Contact : Radar->GetVisibleContacts())
		{
			const FVector2f Position = ContactPosition(*Radar, Contact, Center, Radius);
			FLinearColor BlipColor = Contact.Color;
			BlipColor.A *= FMath::Abs(static_cast<float>(Contact.Relative.Z)) < 5.0f ? 1.0f : 0.65f;
			DrawBlip(OutDrawElements, ContactLayer, PaintGeometry, Position, Contact.Shape, BlipColor, BlipSize);
			if (Contact.bSelected)
			{
				const FLinearColor Halo = AcTextStyle::Color(AcTextStyle::EAcPaletteRole::PanelInset, 0.9f);
				if (Classic)
				{
					DrawClassicSelection(OutDrawElements, ContactLayer + 1, PaintGeometry, Position, RetailPixel, Halo,
						UAcUiModel::ContactAccentColor(Contact));
				}
				else
				{
					// ADR 0046 P4: the ring in the pip's own accent (as the target frame and the world tooltip
					// draw it), over a thin dark halo so it still reads around a pip of the same colour.
					DrawCircle(OutDrawElements, ContactLayer + 1, PaintGeometry, Position, 10.0f, Halo, 3.6f, 24);
					DrawCircle(OutDrawElements, ContactLayer + 2, PaintGeometry, Position, 10.0f,
						UAcUiModel::ContactAccentColor(Contact), 1.7f, 24);
				}
			}
			if (Contact.ObjectIid == HoveredIid)
			{
				HoveredContact = &Contact;
			}
		}
		if (Classic)
		{
			// Retail draws the player last, over the contacts.
			DrawClassicPlayer(OutDrawElements, ContactLayer + 1, PaintGeometry, Center, RetailPixel, Opacity);
		}

		const FString PosedName = CVarRadarPoseHoverLabel.GetValueOnGameThread();
		const FString HoverName = !PosedName.IsEmpty() ? PosedName
			: HoveredContact ? HoveredContact->Name : FString();
		if (!Radar->bBlankBlips && !HoverName.IsEmpty())
		{
			const FAcRadarHoverLabel Label = UAcRadarSurface::LayoutHoverLabel(HoverName, Size,
				AllottedGeometry.Scale);
			FSlateDrawElement::MakeBox(OutDrawElements, ContactLayer + 2,
				AllottedGeometry.ToPaintGeometry(Label.PlateSize, FSlateLayoutTransform(Label.PlatePosition)),
				&HoverBrush, ESlateDrawEffect::None,
				AcTextStyle::Color(AcTextStyle::EAcPaletteRole::PanelInset, 0.96f));
			FSlateDrawElement::MakeText(OutDrawElements, ContactLayer + 3,
				AllottedGeometry.ToPaintGeometry(FSlateLayoutTransform(Label.TextPosition)),
				Label.Text, Label.Font, ESlateDrawEffect::None, AcTextStyle::Text());
		}

		if (Radar->bTruncated)
		{
			FSlateDrawElement::MakeText(OutDrawElements, ContactLayer + 3,
				AllottedGeometry.ToPaintGeometry(FSlateLayoutTransform(FVector2f(12.0f, 10.0f))),
				TEXT("!"), AcTextStyle::Font(AcTextStyle::EAcTextRole::Badge, AcTextStyle::EAcTextSurface::Hud, 14),
				ESlateDrawEffect::None, AcTextStyle::Warning());
		}

		return ContactLayer + 3;
	}

	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry,
		const FPointerEvent& MouseEvent) override
	{
		SelectIfPrimaryButton(MyGeometry, MouseEvent);
		return FReply::Handled(); // the complete bounds consume every pointer press
	}

	virtual FReply OnMouseButtonDoubleClick(const FGeometry& MyGeometry,
		const FPointerEvent& MouseEvent) override
	{
		SelectIfPrimaryButton(MyGeometry, MouseEvent); // retail double-click adds no other action
		return FReply::Handled();
	}

	virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent&) override
	{
		return FReply::Handled();
	}

	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		const int64 NewHoveredIid = HitTest(MyGeometry,
			UE::Slate::CastToVector2f(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition())));
		if (NewHoveredIid != HoveredIid)
		{
			HoveredIid = NewHoveredIid;
			Invalidate(EInvalidateWidgetReason::Paint);
		}
		return FReply::Handled();
	}

	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override
	{
		SLeafWidget::OnMouseLeave(MouseEvent);
		if (HoveredIid != 0)
		{
			HoveredIid = 0;
			Invalidate(EInvalidateWidgetReason::Paint);
		}
	}

private:
	int64 HitTest(const FGeometry& Geometry, const FVector2f& LocalPosition) const
	{
		const FAcUiRadarState* Radar = Owner.IsValid() ? Owner->GetRadarState() : nullptr;
		if (Radar == nullptr || !Radar->bValid || Radar->Range <= 0.0f)
		{
			return 0;
		}
		const FVector2f Size = UE::Slate::CastToVector2f(Geometry.GetLocalSize());
		const FVector2f Center = Size * 0.5f;
		const float Radius = ContactRadius(Size, AcUiClassicArt::FindRadarArt());
		float NearestDistanceSq = RadarHitRadius * RadarHitRadius;
		int64 NearestIid = 0;
		for (const FAcUiRadarContact& Contact : Radar->GetVisibleContacts())
		{
			const float DistanceSq = (ContactPosition(*Radar, Contact, Center, Radius) - LocalPosition).SizeSquared();
			if (DistanceSq < NearestDistanceSq)
			{
				NearestDistanceSq = DistanceSq;
				NearestIid = Contact.ObjectIid;
			}
		}
		return NearestIid;
	}

	void SelectIfPrimaryButton(const FGeometry& Geometry, const FPointerEvent& MouseEvent)
	{
		const FKey Button = MouseEvent.GetEffectingButton();
		if (Button != EKeys::LeftMouseButton && Button != EKeys::RightMouseButton)
		{
			return; // middle/Mouse4/Mouse5 are consumed but have no action
		}
		const int64 Iid = HitTest(Geometry,
			UE::Slate::CastToVector2f(Geometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition())));
		if (Iid != 0 && Owner.IsValid())
		{
			Owner->SelectRadarObject(Iid);
		}
	}

	TWeakObjectPtr<UAcRadarSurface> Owner;
	int64 HoveredIid = 0;
	// Refreshed from the palette in the (volatile) OnPaint so a live high-contrast toggle
	// reaches the rim and hover outlines without rebuilding the widget.
	mutable FSlateRoundedBoxBrush BackgroundBrush;
	mutable FSlateRoundedBoxBrush HoverBrush;
	/** ADR 0058 section 6: the dungeon underlay's new rooms fade in (the radar never closes, so it never catches up). */
	mutable FAcDungeonRevealFade RevealFade;
};

UAcRadarSurface::UAcRadarSurface(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bIsVolatile = true; // radar semantics change every client frame; never cache its paint output
}

void UAcRadarSurface::SetRadarWidget(UAcRadarWidget* InRadarWidget)
{
	RadarWidget = InRadarWidget;
}

const FAcUiRadarState* UAcRadarSurface::GetRadarState() const
{
	const UAcUiModel* Model = RadarWidget != nullptr ? RadarWidget->GetUiModel() : nullptr;
	return Model != nullptr ? &Model->GetRadar() : nullptr;
}

bool UAcRadarSurface::GetDungeonView(FAcDungeonMapView& OutView) const
{
	const UWorld* World = GetWorld();
	const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	const UMattekarMapSubsystem* Map = GameInstance ? GameInstance->GetSubsystem<UMattekarMapSubsystem>() : nullptr;
	const UAcDungeonMapService* DungeonMaps = Map ? Map->GetDungeonMaps() : nullptr;
	return DungeonMaps && DungeonMaps->GetView(OutView);
}

void UAcRadarSurface::SelectRadarObject(int64 ObjectIid) const
{
	if (UAcUiModel* Model = RadarWidget != nullptr ? RadarWidget->GetUiModel() : nullptr)
	{
		Model->Select(ObjectIid);
	}
}

FAcRadarHoverLabel UAcRadarSurface::LayoutHoverLabel(const FString& Name, const FVector2f& SurfaceSize,
	float LayoutScale)
{
	// #2565: the plate was sized from a guessed 7 units a character and a fixed 24-unit height, so a long name, or
	// any name at a larger Text Scale, ran past its border. It is now the drawn text's measured size plus padding.
	constexpr float EdgeMargin = 10.0f;
	constexpr float MinFontRatio = 0.75f; // a long name's face shrinks to fit, never below three quarters
	FAcRadarHoverLabel Label;
	Label.Text = Name;
	Label.Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud);
	if (!FSlateApplication::IsInitialized())
	{
		return Label;
	}
	const float Scale = LayoutScale > 0.0f ? LayoutScale : 1.0f;
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const auto MeasureText = [&Measure, Scale](const FString& Text, const FSlateFontInfo& Font)
	{
		return FVector2f(Measure->Measure(Text, Font, Scale)) / Scale;
	};
	const float Available = FMath::Max(1.0f,
		SurfaceSize.X - 2.0f * (EdgeMargin + FAcRadarHoverLabel::PaddingX));
	FVector2f TextSize = MeasureText(Label.Text, Label.Font);
	if (TextSize.X > Available)
	{
		const float MinSize = FMath::Max(8.0f, Label.Font.Size * MinFontRatio);
		Label.Font.Size = FMath::Max(MinSize, Label.Font.Size * Available / TextSize.X);
		TextSize = MeasureText(Label.Text, Label.Font);
		while (TextSize.X > Available && Label.Font.Size > MinSize)
		{
			Label.Font.Size = FMath::Max(MinSize, Label.Font.Size - 0.5f);
			TextSize = MeasureText(Label.Text, Label.Font);
		}
	}
	if (TextSize.X > Available)
	{
		// Still too wide at the smallest face: keep what fits and end it with an ellipsis.
		const FString Ellipsis(TEXT("..."));
		const float Room = FMath::Max(0.0f, Available - MeasureText(Ellipsis, Label.Font).X);
		int32 Keep = Measure->FindLastWholeCharacterIndexBeforeOffset(FStringView(Name), Label.Font,
			FMath::FloorToInt32(Room * Scale), Scale) + 1;
		Keep = FMath::Clamp(Keep, 0, Name.Len());
		do
		{
			Label.Text = Name.Left(Keep).TrimEnd() + Ellipsis;
			TextSize = MeasureText(Label.Text, Label.Font);
		}
		while (TextSize.X > Available && --Keep >= 0);
	}
	Label.PlateSize = FVector2f(FMath::CeilToFloat(TextSize.X) + 2.0f * FAcRadarHoverLabel::PaddingX,
		FMath::CeilToFloat(TextSize.Y) + 2.0f * FAcRadarHoverLabel::PaddingY);
	Label.PlatePosition = FVector2f(
		FMath::RoundToFloat(FMath::Max(EdgeMargin, (SurfaceSize.X - Label.PlateSize.X) * 0.5f)),
		FMath::RoundToFloat(SurfaceSize.Y - EdgeMargin - Label.PlateSize.Y));
	Label.TextPosition = Label.PlatePosition + FVector2f(FAcRadarHoverLabel::PaddingX, FAcRadarHoverLabel::PaddingY);
	return Label;
}

void UAcRadarSurface::ReleaseSlateResources(bool bReleaseChildren)
{
	UAcHudPanel::UnregisterHudPointerBlocker(this);
	Super::ReleaseSlateResources(bReleaseChildren);
	RadarSlate.Reset();
	AccessibleHost.Reset();
}

void UAcRadarSurface::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	if (RadarSlate.IsValid())
	{
		RadarSlate->SetAccessibleBehavior(EAccessibleBehavior::Custom,
			TAttribute<FText>(FText::FromString(TEXT("Radar"))));
	}
}

TSharedRef<SWidget> UAcRadarSurface::RebuildWidget()
{
	UAcHudPanel::RegisterHudPointerBlocker(this);
	RadarSlate = SNew(SAcRadarSurface).Owner(this);
	AccessibleHost = SNew(SButton)
		.ButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FButtonStyle>(TEXT("NoBorder")))
		.ContentPadding(0.0f)
		.IsFocusable(false)
		.AccessibleText(FText::FromString(TEXT("Radar")))
		[
			RadarSlate.ToSharedRef()
		];
	return AccessibleHost.ToSharedRef();
}

UAcRadarWidget::UAcRadarWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("Radar");
}

void UAcRadarWidget::NativeConstruct()
{
	Super::NativeConstruct();
	if (RadarSurface != nullptr)
	{
		RadarSurface->SetRadarWidget(this);
	}
}

void UAcRadarWidget::NativeDestruct()
{
	if (RadarSurface != nullptr)
	{
		RadarSurface->SetRadarWidget(nullptr);
	}
	Super::NativeDestruct();
}

void UAcRadarWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (RetailWindow)
	{
		UpdateRetailRadar();
		return;
	}
	if (CoordinatesText == nullptr)
	{
		return;
	}
	// Resolve the desired readout first, then push only what changed. The coordinate text is static
	// between player moves, so an unconditional per-frame SetText/SetVisibility would dirty Slate for
	// nothing; the radar's blip surface handles its own (legitimately volatile) per-frame repaint.
	UAcUiModel* Model = GetUiModel();
	// #7636: Classic writes the coordinates as retail's radar does ("42.1N,33.6E"), on the theme's plate.
	const AcUiClassicArt::FRadarArt* Classic = AcUiClassicArt::FindRadarArt();
	ESlateVisibility DesiredVisibility = ESlateVisibility::Collapsed;
	FString DesiredText;
	if (Model != nullptr)
	{
		const FAcUiRadarState& Radar = Model->GetRadar();
		const bool bShowCoordinates = CVarRadarCoordinates.GetValueOnGameThread() != 0 &&
			Radar.bCoordinatesEnabled && Radar.bCoordinatesValid;
		if (bShowCoordinates)
		{
			DesiredVisibility = ESlateVisibility::Visible;
			DesiredText = Classic
				? AcRadarRetail::FormatCoordinates(Radar.CoordinateEastWest, Radar.CoordinateNorthSouth)
				: FormatRadarCoordinates(Radar.CoordinateEastWest, Radar.CoordinateNorthSouth);
		}
	}
	const FSlateBrush* Plate = Classic ? Classic->CoordinatesPlate : nullptr;
	if (CoordinatesPlate && Plate != LastCoordinatesPlate)
	{
		CoordinatesPlate->SetBrush(Plate ? *Plate : FSlateBrush(FSlateNoResource()));
		CoordinatesPlate->SetPadding(Plate ? FMargin(14.0f, 3.0f) : FMargin(0.0f));
		LastCoordinatesPlate = Plate;
	}
	if (!LastCoordinatesVisibility.IsSet() || LastCoordinatesVisibility.GetValue() != DesiredVisibility)
	{
		CoordinatesText->SetVisibility(DesiredVisibility);
		if (CoordinatesPlate)
		{
			CoordinatesPlate->SetVisibility(DesiredVisibility == ESlateVisibility::Visible
				? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
		}
		LastCoordinatesVisibility = DesiredVisibility;
	}
	if (DesiredVisibility == ESlateVisibility::Visible && DesiredText != LastCoordinatesText)
	{
		CoordinatesText->SetText(FText::FromString(DesiredText));
		LastCoordinatesText = DesiredText;
	}
}

void UAcRadarWidget::SetRadarVisible(bool bVisible)
{
	if (!bVisible && RetailSurface)
	{
		RetailSurface->ClearContactHover();
	}
	if (RadarSurface != nullptr)
	{
		RadarSurface->SetVisibility(bVisible ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	// Only the surface and the Edit HUD name bar take clicks; the viewport-sized root passes the
	// rest through (ADR 0046 P2; ac_ui layout_check root_hit_testable).
	SetVisibility(bVisible ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
}

TSharedRef<SWidget> UAcRadarWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(
			UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;

		USizeBox* Panel = WidgetTree->ConstructWidget<USizeBox>(
			USizeBox::StaticClass(), TEXT("RadarPanel"));
		Panel->SetWidthOverride(RadarDesiredSize);
		Panel->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UCanvasPanelSlot* PanelSlot = Canvas->AddChildToCanvas(Panel))
		{
			AcUiHudZones::ApplySlot(*PanelSlot, GetHudPanelId(), AcUiHudZones::GReferenceViewport);
			PanelSlot->SetAutoSize(true);
		}

		UVerticalBox* Stack = WidgetTree->ConstructWidget<UVerticalBox>(
			UVerticalBox::StaticClass(), TEXT("RadarStack"));
		Stack->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Panel->AddChild(Stack);

		// #2316: the radar takes the base's Edit HUD name bar above its frame, as every unframed HUD element does
		// (#2308's strip over its square is gone), so the frame is as tall unlocked as locked.
		UOverlay* SurfaceStack = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("RadarSurfaceStack"));
		SurfaceStack->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UVerticalBoxSlot* SurfaceSlot = Stack->AddChildToVerticalBox(SurfaceStack))
		{
			SurfaceSlot->SetHorizontalAlignment(HAlign_Fill);
		}
		USizeBox* SurfaceFrame = WidgetTree->ConstructWidget<USizeBox>(
			USizeBox::StaticClass(), TEXT("RadarSurfaceFrame"));
		SurfaceFrame->SetWidthOverride(RadarDesiredSize);
		SurfaceFrame->SetHeightOverride(RadarDesiredSize);
		SurfaceStack->AddChildToOverlay(SurfaceFrame);
		RadarSurface = WidgetTree->ConstructWidget<UAcRadarSurface>(
			UAcRadarSurface::StaticClass(), TEXT("RadarSurface"));
		RadarSurface->SetRadarWidget(this);
		SurfaceFrame->AddChild(RadarSurface);

		// #7636: the coordinates stand on a plate in Classic (the theme's art); elsewhere the plate draws nothing.
		CoordinatesPlate = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("RadarCoordinatesPlate"));
		CoordinatesPlate->SetBrush(FSlateNoResource());
		CoordinatesPlate->SetPadding(FMargin(0.0f));
		CoordinatesPlate->SetHorizontalAlignment(HAlign_Center);
		CoordinatesPlate->SetVerticalAlignment(VAlign_Center);
		CoordinatesPlate->SetVisibility(ESlateVisibility::Collapsed);
		CoordinatesText = WidgetTree->ConstructWidget<UTextBlock>(
			UTextBlock::StaticClass(), TEXT("RadarCoordinates"));
		CoordinatesText->SetJustification(ETextJustify::Center);
		CoordinatesText->SetColorAndOpacity(FSlateColor(AcTextStyle::Accent()));
		AcTextStyle::RegisterText(CoordinatesText, AcTextStyle::EAcTextRole::Badge, AcTextStyle::EAcTextSurface::Hud, 11);
		CoordinatesPlate->SetContent(CoordinatesText);
		if (UVerticalBoxSlot* CoordinatesSlot = Stack->AddChildToVerticalBox(CoordinatesPlate))
		{
			CoordinatesSlot->SetPadding(FMargin(0.0f, 5.0f, 0.0f, 0.0f));
			CoordinatesSlot->SetHorizontalAlignment(HAlign_Center);
		}
	}

	return Super::RebuildWidget();
}
