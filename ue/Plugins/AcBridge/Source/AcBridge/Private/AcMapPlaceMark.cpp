#include "AcMapPlaceMark.h"

#include "AcMapCoordinates.h"
#include "AcMapSurfaceLabels.h"
#include "AcTextStyle.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/Geometry.h"
#include "MattekarMapSubsystem.h"
#include "Rendering/DrawElements.h"

static constexpr double PlaceMarkRingRadius = 13.0;
static constexpr double PlaceMarkDotRadius = 2.5;
static constexpr double PlaceMarkTextGap = 4.0;
static const FLinearColor PlaceMarkColor(0.92f, 0.16f, 0.1f, 1.0f);

/** Its coordinates in a town name's font, the largest the Map names a place with. */
static FSlateFontInfo PlaceMarkFont()
{
	return AcMapSurfaceLabels::PlaceLabelFont(TEXT("city"), 1.0f);
}

/** Where the coordinates stand: centered under the ring. */
static FBox2D FindPlaceMarkText(const FString& Text, const FVector2D& Screen)
{
	const FVector2D Size(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text, PlaceMarkFont()));
	const FVector2D TopLeft(Screen.X - Size.X * 0.5, Screen.Y + PlaceMarkRingRadius + PlaceMarkTextGap);
	return FBox2D(TopLeft, TopLeft + Size);
}

void AcMapPlaceMark::DrawRing(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry,
	const FVector2D& Center, double Radius, const FLinearColor& Color, bool bEmphasized)
{
	TArray<FVector2f> Ring;
	const FVector2f RingCenter(static_cast<float>(Center.X), static_cast<float>(Center.Y));
	constexpr int32 Segments = 24;
	for (int32 Index = 0; Index <= Segments; ++Index)
	{
		const float Angle = UE_TWO_PI * static_cast<float>(Index) / static_cast<float>(Segments);
		Ring.Add(RingCenter + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * static_cast<float>(Radius));
	}
	FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(), Ring, ESlateDrawEffect::None,
		FLinearColor::Black, true, bEmphasized ? 6.0f : 4.0f);
	if (bEmphasized)
	{
		FSlateDrawElement::MakeLines(Elements, Layer + 1, Geometry.ToPaintGeometry(), Ring, ESlateDrawEffect::None,
			FLinearColor::White, true, 4.0f);
	}
	FSlateDrawElement::MakeLines(Elements, Layer + 2, Geometry.ToPaintGeometry(), MoveTemp(Ring), ESlateDrawEffect::None,
		Color, true, 2.0f);
}

FBox2D AcMapPlaceMark::GetBounds(const FMattekarMapPlaceMark& Mark, const FVector2D& Screen)
{
	const FVector2D Reach(PlaceMarkRingRadius + 3.0);
	return FBox2D(Screen - Reach, Screen + Reach) +
		FindPlaceMarkText(AcMapCoordinates::Format(Mark.NorthSouth, Mark.EastWest), Screen);
}

void AcMapPlaceMark::Draw(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry,
	const FMattekarMapPlaceMark& Mark, const FVector2D& Screen)
{
	DrawRing(Elements, Layer, Geometry, Screen, PlaceMarkRingRadius, PlaceMarkColor, true);
	DrawRing(Elements, Layer, Geometry, Screen, PlaceMarkDotRadius, PlaceMarkColor, false);
	const FString Text = AcMapCoordinates::Format(Mark.NorthSouth, Mark.EastWest);
	const FBox2D Place = FindPlaceMarkText(Text, Screen);
	FSlateDrawElement::MakeText(Elements, Layer + 3, Geometry.ToPaintGeometry(Place.GetSize(),
		FSlateLayoutTransform(Place.Min)), Text, PlaceMarkFont(), ESlateDrawEffect::None,
		AcTextStyle::Color(AcTextStyle::EAcPaletteRole::DocumentInk, 1.0f));
}
