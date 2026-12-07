#pragma once

#include "Rendering/DrawElements.h"
#include "Rendering/RenderingCommon.h"

#include <initializer_list>

/**
 * ADR 0058's dungeon map strokes (the Map's ink on vellum and the radar's light ink on its dark disc): one batch of
 * vertices drawn in a single custom-verts element. Slate's custom vertices are not antialiased, so a stroke carries
 * its own soft edge: a solid core with a fringe a pixel wide on each side fading to nothing. Each stroke runs half
 * its width past both ends (a square cap), so two walls meeting at a corner close it.
 */
struct FAcDungeonMapInk
{
	TArray<FSlateVertex> Vertices;
	TArray<SlateIndex> Indices;

	bool IsEmpty() const { return Indices.IsEmpty(); }

	void AddStroke(const FSlateRenderTransform& Transform, const FVector2f& InA, const FVector2f& InB, float Width,
		const FColor& Color)
	{
		const FVector2f Along = (InB - InA).GetSafeNormal();
		if (Along.IsNearlyZero())
		{
			return;
		}
		const float Half = Width * 0.5f;
		const FVector2f A = InA - Along * Half;
		const FVector2f B = InB + Along * Half;
		const FVector2f Across(-Along.Y, Along.X);
		FColor Clear = Color;
		Clear.A = 0;
		// Five rows across the stroke: fringe, core edge, core edge, fringe (the middle is the core's own quad).
		const float Offsets[] = { -(Half + Fringe), -Half, Half, Half + Fringe };
		const FColor Colors[] = { Clear, Color, Color, Clear };
		const SlateIndex First = static_cast<SlateIndex>(Vertices.Num());
		for (int32 Row = 0; Row < 4; ++Row)
		{
			for (const FVector2f& End : { A, B })
			{
				Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, End + Across * Offsets[Row],
					FVector2f::ZeroVector, Colors[Row]));
			}
		}
		for (int32 Band = 0; Band < 3; ++Band)
		{
			const SlateIndex Low = static_cast<SlateIndex>(First + Band * 2);
			const SlateIndex High = static_cast<SlateIndex>(Low + 2);
			Indices.Append({ Low, static_cast<SlateIndex>(Low + 1), static_cast<SlateIndex>(High + 1),
				Low, static_cast<SlateIndex>(High + 1), High });
		}
	}

	/** A filled convex polygon (a floor's wash), as a fan. */
	void AddConvex(const FSlateRenderTransform& Transform, TArrayView<const FVector2f> Points, const FColor& Color)
	{
		const SlateIndex First = static_cast<SlateIndex>(Vertices.Num());
		for (const FVector2f& Point : Points)
		{
			Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, Point, FVector2f::ZeroVector, Color));
		}
		for (int32 Index = 1; Index + 1 < Points.Num(); ++Index)
		{
			Indices.Append({ First, static_cast<SlateIndex>(First + Index), static_cast<SlateIndex>(First + Index + 1) });
		}
	}

	void Draw(FSlateWindowElementList& OutDrawElements, int32 Layer, const FSlateResourceHandle& Handle) const
	{
		if (!IsEmpty())
		{
			FSlateDrawElement::MakeCustomVerts(OutDrawElements, Layer, Handle, Vertices, Indices, nullptr, 0, 0);
		}
	}

private:
	static constexpr float Fringe = 1.0f;
};
