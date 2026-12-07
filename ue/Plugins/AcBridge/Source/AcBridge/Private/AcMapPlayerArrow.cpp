#include "AcMapPlayerArrow.h"

#include "Framework/Application/SlateApplication.h"
#include "Layout/Geometry.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

static void DrawFilled(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry,
	const FSlateResourceHandle& Handle, const TArray<FVector2f>& Points, const TArray<SlateIndex>& Indices,
	const FLinearColor& Color)
{
	const FSlateRenderTransform& Transform = Geometry.GetAccumulatedRenderTransform();
	const FColor Packed = Color.ToFColor(true);
	TArray<FSlateVertex> Vertices;
	Vertices.Reserve(Points.Num());
	for (const FVector2f& Point : Points)
	{
		Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, Point, FVector2f::ZeroVector, Packed));
	}
	FSlateDrawElement::MakeCustomVerts(Elements, Layer, Handle, Vertices, Indices, nullptr, 0, 0);
}

int32 AcMapPlayerArrow::Draw(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry,
	const FVector2D& Center, bool bHasHeading, float HeadingDegrees, float Alpha)
{
	const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(
		*FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")));
	const FVector2f At(static_cast<float>(Center.X), static_cast<float>(Center.Y));

	// The halo: a dark disc that sets the arrow off from the map and the symbols under it.
	constexpr int32 HaloSegments = 24;
	TArray<FVector2f> Halo;
	TArray<SlateIndex> HaloIndices;
	Halo.Add(At);
	for (int32 Segment = 0; Segment < HaloSegments; ++Segment)
	{
		const float Angle = 2.0f * PI * static_cast<float>(Segment) / static_cast<float>(HaloSegments);
		Halo.Add(At + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * static_cast<float>(HaloRadius));
		HaloIndices.Append({0, static_cast<SlateIndex>(Segment + 1),
			static_cast<SlateIndex>((Segment + 1) % HaloSegments + 1)});
	}
	DrawFilled(Elements, Layer, Geometry, Handle, Halo, HaloIndices, FLinearColor(0.0f, 0.0f, 0.0f, 0.55f * Alpha));

	// The arrow: tip, right wing, notch, left wing (a diamond when the heading is unknown), filled, edged in black.
	TArray<FVector2f> Arrow;
	if (bHasHeading)
	{
		const float Heading = FMath::DegreesToRadians(HeadingDegrees);
		const FVector2f Forward(FMath::Sin(Heading), -FMath::Cos(Heading));
		const FVector2f Right(-Forward.Y, Forward.X);
		Arrow = {At + Forward * 10.0f, At - Forward * 7.0f + Right * 7.0f, At - Forward * 3.0f,
			At - Forward * 7.0f - Right * 7.0f};
	}
	else
	{
		Arrow = {At + FVector2f(0.0f, -8.0f), At + FVector2f(8.0f, 0.0f), At + FVector2f(0.0f, 8.0f),
			At + FVector2f(-8.0f, 0.0f)};
	}
	DrawFilled(Elements, Layer + 1, Geometry, Handle, Arrow, {0, 1, 2, 0, 2, 3},
		FLinearColor(1.0f, 0.82f, 0.12f, Alpha));
	const FVector2f Tip = Arrow[0];
	Arrow.Add(Tip);
	FSlateDrawElement::MakeLines(Elements, Layer + 2, Geometry.ToPaintGeometry(), Arrow, ESlateDrawEffect::None,
		FLinearColor(0.0f, 0.0f, 0.0f, Alpha), true, 1.5f);
	return Layer + 2;
}
