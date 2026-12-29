#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/Color.h"
#include "Math/Vector2D.h"
#include "UObject/ObjectPtr.h"

class FSlateWindowElementList;
class UTexture2D;
struct FGeometry;

/** The textures the world map's atlas look draws, in the order AcMapAtlas::LoadArt holds them. */
enum class EAcMapAtlasArt : uint8
{
	PaperFibre,
	PaperEdge,
	RoseInk,
	RoseFill,
	SymbolCity,
	SymbolOutpost,
	SymbolPortal,
	SymbolLandmark,
	SymbolLifestone,
	SymbolVendor,
	SymbolDungeon,
	SymbolSettlement,
	SymbolPin,
	SymbolStar,
	SymbolWaypoint,
	SymbolGroup,
	Count
};

/**
 * The world map drawn as the dungeon map is, ink on vellum (#4917, one atlas look for both tabs): the terrain washed
 * onto the page with its coasts inked (GradeTile, CoastInk), the vellum's fibre and aged edge and a ruled border over
 * it, a compass rose, and painted symbols for the locations (ue/SourceArt/Mattekar/UI/MapSymbols).
 */
namespace AcMapAtlas
{
	/** The textures, indexed by EAcMapAtlasArt; the map surface holds them (UAcMapSurface). */
	using FArt = TArray<TObjectPtr<UTexture2D>>;

	/** The textures' paths, in the same order. */
	TConstArrayView<const TCHAR*> GetArtPaths();

	/** Loads each texture OutArt does not hold yet; one that does not load is reported once and drawn without. */
	void LoadArt(FArt& OutArt);

	/**
	 * Draws IconKey's painted symbol (city, outpost, portal, landmark, lifestone, vendor, dungeon, settlement, star,
	 * waypoint, group; anything else a pin), Size across, centred at Center, multiplied by Tint (white: as painted; a
	 * personal marker's colour fills its pale inside). False when the art is not loaded (draw the line glyph).
	 */
	bool DrawSymbolArt(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry, const FArt& Art,
		const FString& IconKey, const FVector2D& Center, double Size, const FLinearColor& Tint);

	/**
	 * How far IconKey's painted symbol is drawn above the spot it marks, as a share of its size: the pin and the
	 * waypoint point at their spot with their tip (the art's lowest ink, 0.44 of its square below its centre); every
	 * other symbol is centred on its spot (0).
	 */
	double SymbolLift(const FString& IconKey);

	/**
	 * A rendered tile's colours laid on the vellum as a wash: light colours fade into the page, ink stays dark. The
	 * close levels (where the hillshade and contours carry the land's shape) keep more of their colour. Any thread.
	 */
	void GradeTile(TArray<FColor>& Pixels, int32 Level);

	/**
	 * A graded tile browned like an old chart: the land in brown inks by its light and shade with a trace of its colours,
	 * the sea the bare parchment. Any thread.
	 */
	void GradeParchment(TArray<FColor>& Pixels);

	/** The coastline's ink. */
	FColor CoastInk();

	/** The page beyond the world's edge: the deep sea's wash, so the world sits in one sea. */
	FLinearColor SeaGround(float Opacity);

	/**
	 * The vellum's fibre, its aged edge and the ruled border over the map, on Layer. The fibre is pinned to the map
	 * (MapOrigin: the view's top-left in world pixels; WorldPixels: the world's width at this zoom), so the land does
	 * not slide under it as the view pans; the edge and the border stay with the frame.
	 */
	void DrawPage(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry, const FArt& Art,
		float Opacity, const FVector2D& MapOrigin, double WorldPixels);

	/** The compass rose in the lower-right corner, on Layer and Layer + 1 (over the locations: a player pans). */
	void DrawRose(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry, const FArt& Art,
		float Opacity);
}
