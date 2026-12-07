#pragma once

#include "Containers/UnrealString.h"
#include "Math/Color.h"
#include "Math/Vector2D.h"

class FSlateWindowElementList;
struct FGeometry;

/**
 * The Map's location and personal-marker symbols (ADR 0026), shared by the Dereth surface and the dungeon page (ADR
 * 0058): one drawn shape per icon key, in a dark outline under its colour, emphasised (a white edge) when selected.
 */
namespace AcMapMarkerGlyphs
{
	/** Draws IconKey's shape, Size across, centred at Center (local units), on Layer to Layer + 2. */
	void DrawIcon(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry, const FVector2D& Center,
		double Size, const FString& IconKey, const FLinearColor& Color, bool bEmphasized);

	/**
	 * How far IconKey's shape is drawn above the spot it marks, as a share of its size: a pin's and a waypoint's point
	 * is the spot, so its centre is half its size above it; every other shape is centred on its spot (0).
	 */
	double PointLift(const FString& IconKey);

	/** A personal marker's colour for its colour key (gold, blue, green, violet, red, white). */
	FLinearColor PersonalColor(const FString& ColorKey);
}
