#pragma once

#include "Containers/UnrealString.h"
#include "Fonts/SlateFontInfo.h"
#include "Math/Vector2D.h"

class FSlateWindowElementList;
struct FGeometry;

/** The world map surface's place-name type (ADR 0026): region names painted over their area, and a location's name. */
namespace AcMapSurfaceLabels
{
	/**
	 * A region's or island's name painted over it (#2569): no pin, muted, spaced type that is largest just before it
	 * hides as the map zooms in and fades as it gets there, so the names of towns and landmarks take over.
	 */
	FSlateFontInfo RegionLabelFont(int32 TileLevel);

	/** The on-screen size of a region's name at a level: what it draws and what hover and click hit. */
	FVector2D MeasureRegionLabel(const FString& Name, int32 TileLevel);

	/** A location's name beside its symbol: a town's a size larger, ink in a rim of the page. */
	FSlateFontInfo PlaceLabelFont(const FString& Category, float Alpha);

	/** A region's name centred at Center, on Layer, emphasized while hovered or chosen. */
	void DrawRegionLabel(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry,
		const FVector2D& Center, const FString& Name, int32 TileLevel, bool bEmphasized);
}
