#include "AcMapMarkerGlyphs.h"

#include "Layout/Geometry.h"
#include "Rendering/DrawElements.h"

void AcMapMarkerGlyphs::DrawIcon(FSlateWindowElementList& Elements, int32 Layer,
	const FGeometry& Geometry, const FVector2D& Center, double Size,
	const FString& IconKey, const FLinearColor& Color, bool bEmphasized)
{
	const FVector2f C(static_cast<float>(Center.X), static_cast<float>(Center.Y));
	const float R = static_cast<float>(Size * 0.5);
	TArray<FVector2f> Shape;
	if (IconKey == TEXT("city"))
	{
		Shape = {C + FVector2f(-R, R), C + FVector2f(-R, -R * 0.15f),
			C + FVector2f(-R * 0.45f, -R * 0.15f), C + FVector2f(-R * 0.45f, -R),
			C + FVector2f(R * 0.15f, -R), C + FVector2f(R * 0.15f, -R * 0.4f),
			C + FVector2f(R, -R * 0.4f), C + FVector2f(R, R),
			C + FVector2f(-R, R)};
	}
	else if (IconKey == TEXT("outpost"))
	{
		Shape = {C + FVector2f(-R * 0.45f, R), C + FVector2f(-R * 0.45f, -R),
			C + FVector2f(R, -R * 0.55f), C + FVector2f(-R * 0.45f, -R * 0.05f)};
	}
	else if (IconKey == TEXT("portal"))
	{
		for (int32 Index = 0; Index <= 16; ++Index)
		{
			const float Angle = UE_TWO_PI * static_cast<float>(Index) / 16.0f;
			Shape.Add(C + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * R);
		}
	}
	else if (IconKey == TEXT("landmark"))
	{
		Shape = {C + FVector2f(-R, R), C + FVector2f(-R * 0.25f, -R * 0.55f),
			C + FVector2f(R * 0.1f, R * 0.05f), C + FVector2f(R * 0.45f, -R),
			C + FVector2f(R, R), C + FVector2f(-R, R)};
	}
	else if (IconKey == TEXT("star"))
	{
		for (int32 Index = 0; Index <= 10; ++Index)
		{
			const int32 Point = Index % 10;
			const float PointRadius = Point % 2 == 0 ? R : R * 0.42f;
			const float Angle = -UE_PI * 0.5f + UE_PI * static_cast<float>(Point) / 5.0f;
			Shape.Add(C + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * PointRadius);
		}
	}
	else if (IconKey == TEXT("lifestone"))
	{
		// The dungeon map's lifestone crystal (AcDungeonMapSurface.cpp PaintLifestone) in outline: point down, its
		// crown jagged, widest a third of the way down.
		Shape = {C + FVector2f(-0.16f, -0.92f) * R, C + FVector2f(0.14f, -0.86f) * R, C + FVector2f(0.44f, -0.2f) * R,
			C + FVector2f(0.0f, 0.92f) * R, C + FVector2f(-0.44f, -0.2f) * R, C + FVector2f(-0.16f, -0.92f) * R};
	}
	else if (IconKey == TEXT("vendor"))
	{
		// A coin purse: a round sack, its neck tied and its mouth flared.
		Shape = {C + FVector2f(-0.2f, -0.55f) * R, C + FVector2f(-0.45f, -0.9f) * R, C + FVector2f(0.45f, -0.9f) * R,
			C + FVector2f(0.2f, -0.55f) * R, C + FVector2f(0.75f, -0.1f) * R, C + FVector2f(0.85f, 0.45f) * R,
			C + FVector2f(0.5f, 0.9f) * R, C + FVector2f(-0.5f, 0.9f) * R, C + FVector2f(-0.85f, 0.45f) * R,
			C + FVector2f(-0.75f, -0.1f) * R, C + FVector2f(-0.2f, -0.55f) * R};
	}
	else if (IconKey == TEXT("dungeon"))
	{
		// A cave mouth: a round arch standing on its ground line.
		Shape.Add(C + FVector2f(-R, R * 0.8f));
		for (int32 Index = 0; Index <= 10; ++Index)
		{
			const float Angle = UE_PI + UE_PI * static_cast<float>(Index) / 10.0f;
			Shape.Add(C + FVector2f(FMath::Cos(Angle) * R * 0.85f, R * 0.8f + FMath::Sin(Angle) * R * 1.35f));
		}
		Shape.Add(C + FVector2f(R, R * 0.8f));
		Shape.Add(C + FVector2f(-R, R * 0.8f));
	}
	else if (IconKey == TEXT("settlement"))
	{
		// A cottage: a pitched roof over its walls.
		Shape = {C + FVector2f(-R * 0.75f, R * 0.85f), C + FVector2f(-R * 0.75f, -R * 0.1f), C + FVector2f(-R, -R * 0.1f),
			C + FVector2f(0.0f, -R), C + FVector2f(R, -R * 0.1f), C + FVector2f(R * 0.75f, -R * 0.1f),
			C + FVector2f(R * 0.75f, R * 0.85f), C + FVector2f(-R * 0.75f, R * 0.85f)};
	}
	else if (IconKey == TEXT("waypoint"))
	{
		// Point down, as the waypoint's painted art: its tip marks the spot (PointLift).
		Shape = {C + FVector2f(0.0f, R), C + FVector2f(-R, -R),
			C + FVector2f(R, -R), C + FVector2f(0.0f, R)};
	}
	else
	{
		Shape = {C + FVector2f(0.0f, R), C + FVector2f(-R * 0.75f, -R * 0.1f),
			C + FVector2f(-R * 0.55f, -R * 0.75f), C + FVector2f(0.0f, -R),
			C + FVector2f(R * 0.55f, -R * 0.75f), C + FVector2f(R * 0.75f, -R * 0.1f),
			C + FVector2f(0.0f, R)};
	}
	FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(),
		Shape, ESlateDrawEffect::None, FLinearColor::Black, true,
		bEmphasized ? 6.0f : 4.0f);
	if (bEmphasized)
	{
		FSlateDrawElement::MakeLines(Elements, Layer + 1, Geometry.ToPaintGeometry(),
			Shape, ESlateDrawEffect::None, FLinearColor::White, true, 4.0f);
	}
	FSlateDrawElement::MakeLines(Elements, Layer + 2, Geometry.ToPaintGeometry(),
		MoveTemp(Shape), ESlateDrawEffect::None, Color, true, 2.0f);
}

double AcMapMarkerGlyphs::PointLift(const FString& IconKey)
{
	// The pin is DrawIcon's shape for any key it does not name, and the waypoint points down as it does: each is drawn
	// lifted so its tip marks the spot. The other shapes it names are centred.
	static const TCHAR* const Centred[] = {TEXT("city"), TEXT("outpost"), TEXT("portal"), TEXT("landmark"), TEXT("star"),
		TEXT("lifestone"), TEXT("vendor"), TEXT("dungeon"), TEXT("settlement")};
	for (const TCHAR* Key : Centred)
	{
		if (IconKey == Key)
		{
			return 0.0;
		}
	}
	return 0.5;
}

FLinearColor AcMapMarkerGlyphs::PersonalColor(const FString& ColorKey)
{
	if (ColorKey == TEXT("gold")) return FLinearColor(0.95f, 0.78f, 0.25f, 0.98f);
	if (ColorKey == TEXT("blue")) return FLinearColor(0.25f, 0.65f, 1.0f, 0.98f);
	if (ColorKey == TEXT("green")) return FLinearColor(0.3f, 0.9f, 0.45f, 0.98f);
	if (ColorKey == TEXT("violet")) return FLinearColor(0.72f, 0.38f, 1.0f, 0.98f);
	if (ColorKey == TEXT("red")) return FLinearColor(1.0f, 0.3f, 0.25f, 0.98f);
	if (ColorKey == TEXT("white")) return FLinearColor::White;
	return FLinearColor(0.35f, 0.75f, 1.0f, 0.95f);
}
