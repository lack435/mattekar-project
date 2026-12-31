#pragma once

#include "Math/Box2D.h"
#include "Math/Vector2D.h"

class FSlateWindowElementList;
struct FGeometry;
struct FLinearColor;
struct FMattekarMapPlaceMark;

// The mark on a place the Map was asked to show (#10473): a ring around the spot, a dot on it, and its coordinates.

namespace AcMapPlaceMark
{
	/** A ring in Color with a dark edge (and a white one while emphasized), over Layer to Layer + 2. */
	void DrawRing(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry, const FVector2D& Center,
		double Radius, const FLinearColor& Color, bool bEmphasized);
	/** What the mark with its spot at Screen covers, its coordinates included: names keep clear of it. */
	FBox2D GetBounds(const FMattekarMapPlaceMark& Mark, const FVector2D& Screen);
	/** Draws the mark, over Layer to Layer + 3. */
	void Draw(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry, const FMattekarMapPlaceMark& Mark,
		const FVector2D& Screen);
}
