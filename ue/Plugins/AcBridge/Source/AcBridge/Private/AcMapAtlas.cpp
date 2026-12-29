#include "AcMapAtlas.h"

#include "AcBridgeLog.h"
#include "AcTextStyle.h"
#include "Containers/Set.h"
#include "Engine/Texture2D.h"
#include "Layout/Geometry.h"
#include "Rendering/DrawElements.h"
#include "Styling/SlateBrush.h"
#include "UObject/SoftObjectPath.h"

/**
 * How far a colour washes into the page (0: bare vellum, 1: the colour itself multiplied onto it): the regional and
 * world zooms, and the close ones (levels 0-2), where a lighter wash lost the hillshade and the woods' edges.
 */
static constexpr float GAtlasWash = 0.76f;
static constexpr float GAtlasCloseWash = 0.88f;
static constexpr int32 GAtlasCloseLevel = 2;
/** A colour this light (0-255) or lighter is bare page. */
static constexpr float GAtlasPaperLevel = 205.0f;
/** The vellum layers as the dungeon page draws them: the fibre's strength, the aged edge's corner size and strength. */
static constexpr float GFibreStrength = 0.22f;
static constexpr double GFibreFinestPeriod = 512.0;
static constexpr float GEdgeImage = 400.0f;
static constexpr float GEdgeMargin = 0.25f;
static constexpr float GEdgeStrength = 0.75f;
/** The compass rose: its margin, its art's aspect, and the smallest map it is drawn on. */
static constexpr float GRoseMargin = 18.0f;
static constexpr float GRoseAspect = 268.0f / 256.0f;
static constexpr float GRoseMinimumWidth = 420.0f;
static constexpr float GRoseMinimumHeight = 315.0f;
/** The pin's and waypoint's tip below their square's centre, a share of its side (map_symbol_pin_128.png: row 120). */
static constexpr double GSymbolTipShare = 0.44;

/** Each EAcMapAtlasArt's texture. */
static const TCHAR* const GArtPaths[] = {
	TEXT("/Game/Mattekar/UI/MapVellum/T_MapVellum_Fibre.T_MapVellum_Fibre"),
	TEXT("/Game/Mattekar/UI/MapVellum/T_MapVellum_Edge.T_MapVellum_Edge"),
	TEXT("/Game/Mattekar/UI/MapOrnaments/T_MapOrnament_RoseInk.T_MapOrnament_RoseInk"),
	TEXT("/Game/Mattekar/UI/MapOrnaments/T_MapOrnament_RoseFill.T_MapOrnament_RoseFill"),
	TEXT("/Game/Mattekar/UI/MapSymbols/T_MapSymbol_City.T_MapSymbol_City"),
	TEXT("/Game/Mattekar/UI/MapSymbols/T_MapSymbol_Outpost.T_MapSymbol_Outpost"),
	TEXT("/Game/Mattekar/UI/MapSymbols/T_MapSymbol_Portal.T_MapSymbol_Portal"),
	TEXT("/Game/Mattekar/UI/MapSymbols/T_MapSymbol_Landmark.T_MapSymbol_Landmark"),
	TEXT("/Game/Mattekar/UI/MapSymbols/T_MapSymbol_Lifestone.T_MapSymbol_Lifestone"),
	TEXT("/Game/Mattekar/UI/MapSymbols/T_MapSymbol_Vendor.T_MapSymbol_Vendor"),
	TEXT("/Game/Mattekar/UI/MapSymbols/T_MapSymbol_Dungeon.T_MapSymbol_Dungeon"),
	TEXT("/Game/Mattekar/UI/MapSymbols/T_MapSymbol_Settlement.T_MapSymbol_Settlement"),
	TEXT("/Game/Mattekar/UI/MapSymbols/T_MapSymbol_Pin.T_MapSymbol_Pin"),
	TEXT("/Game/Mattekar/UI/MapSymbols/T_MapSymbol_Star.T_MapSymbol_Star"),
	TEXT("/Game/Mattekar/UI/MapSymbols/T_MapSymbol_Waypoint.T_MapSymbol_Waypoint"),
	TEXT("/Game/Mattekar/UI/MapSymbols/T_MapSymbol_Group.T_MapSymbol_Group"),
};
static_assert(UE_ARRAY_COUNT(GArtPaths) == static_cast<int32>(EAcMapAtlasArt::Count), "a path per atlas texture");

static UTexture2D* FindArt(const AcMapAtlas::FArt& Art, EAcMapAtlasArt Which)
{
	const int32 Index = static_cast<int32>(Which);
	return Art.IsValidIndex(Index) ? Art[Index].Get() : nullptr;
}

/** A location's icon key (the catalog's and a personal marker's) to its painted symbol; anything else is a pin. */
static EAcMapAtlasArt SymbolFor(const FString& IconKey)
{
	static const TPair<const TCHAR*, EAcMapAtlasArt> Symbols[] = {
		{TEXT("city"), EAcMapAtlasArt::SymbolCity},
		{TEXT("outpost"), EAcMapAtlasArt::SymbolOutpost},
		{TEXT("portal"), EAcMapAtlasArt::SymbolPortal},
		{TEXT("landmark"), EAcMapAtlasArt::SymbolLandmark},
		{TEXT("lifestone"), EAcMapAtlasArt::SymbolLifestone},
		{TEXT("vendor"), EAcMapAtlasArt::SymbolVendor},
		{TEXT("dungeon"), EAcMapAtlasArt::SymbolDungeon},
		{TEXT("settlement"), EAcMapAtlasArt::SymbolSettlement},
		{TEXT("star"), EAcMapAtlasArt::SymbolStar},
		{TEXT("waypoint"), EAcMapAtlasArt::SymbolWaypoint},
		{TEXT("group"), EAcMapAtlasArt::SymbolGroup},
	};
	for (const TPair<const TCHAR*, EAcMapAtlasArt>& Symbol : Symbols)
	{
		if (IconKey.Equals(Symbol.Key, ESearchCase::IgnoreCase))
		{
			return Symbol.Value;
		}
	}
	return EAcMapAtlasArt::SymbolPin;
}

/** The vellum's colour (theme document.ground). */
static FLinearColor PageGround(float Opacity)
{
	return AcTextStyle::Color(AcTextStyle::EAcPaletteRole::DocumentGround, Opacity);
}

TConstArrayView<const TCHAR*> AcMapAtlas::GetArtPaths()
{
	return GArtPaths;
}

void AcMapAtlas::LoadArt(FArt& OutArt)
{
	OutArt.SetNum(static_cast<int32>(EAcMapAtlasArt::Count));
	for (int32 Index = 0; Index < OutArt.Num(); ++Index)
	{
		if (OutArt[Index])
		{
			continue;
		}
		OutArt[Index] = Cast<UTexture2D>(FSoftObjectPath(GArtPaths[Index]).TryLoad());
		if (!OutArt[Index])
		{
			static TSet<int32> Reported;
			bool bAlreadyReported = false;
			Reported.Add(Index, &bAlreadyReported);
			if (!bAlreadyReported)
			{
				UE_LOG(LogAcUi, Warning, TEXT("Map: the atlas art %s did not load; the map draws without it"),
					GArtPaths[Index]);
			}
		}
	}
}

bool AcMapAtlas::DrawSymbolArt(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry,
	const FArt& Art, const FString& IconKey, const FVector2D& Center, double Size, const FLinearColor& Tint)
{
	UTexture2D* Texture = FindArt(Art, SymbolFor(IconKey));
	if (!Texture)
	{
		return false;
	}
	FSlateBrush Brush;
	Brush.SetResourceObject(Texture);
	Brush.DrawAs = ESlateBrushDrawType::Image;
	Brush.ImageSize = FVector2D(Size, Size);
	FSlateDrawElement::MakeBox(Elements, Layer, Geometry.ToPaintGeometry(FVector2D(Size, Size),
		FSlateLayoutTransform(Center - FVector2D(Size * 0.5))), &Brush, ESlateDrawEffect::None, Tint);
	return true;
}

double AcMapAtlas::SymbolLift(const FString& IconKey)
{
	const EAcMapAtlasArt Symbol = SymbolFor(IconKey);
	return Symbol == EAcMapAtlasArt::SymbolPin || Symbol == EAcMapAtlasArt::SymbolWaypoint ? GSymbolTipShare : 0.0;
}

FLinearColor AcMapAtlas::SeaGround(float Opacity)
{
	// The deep sea's colour (the terrain palette's WaterDeepSea) as the far zooms draw flat ground: shaded by 0.94.
	TArray<FColor> Sea = {FColor(42, 90, 131)};
	GradeTile(Sea, GAtlasCloseLevel + 1);
	return FLinearColor(Sea[0]).CopyWithNewOpacity(Opacity);
}

FColor AcMapAtlas::CoastInk()
{
	return FColor(58, 46, 34);
}

void AcMapAtlas::GradeTile(TArray<FColor>& Pixels, int32 Level)
{
	// The vellum's colour (theme document.ground); tiles render off the game thread, so it is fixed here.
	const FVector3f Vellum(230.0f, 218.0f, 192.0f);
	const float LevelWash = Level <= GAtlasCloseLevel ? GAtlasCloseWash : GAtlasWash;
	for (FColor& Pixel : Pixels)
	{
		const FVector3f Colour(Pixel.R, Pixel.G, Pixel.B);
		const float Luminance = (0.2126f * Colour.X + 0.7152f * Colour.Y + 0.0722f * Colour.Z) / 255.0f;
		// Ink (a dark line, an outline, deep shade) keeps its full strength; the rest is a wash.
		const float Wash = FMath::Lerp(1.0f, LevelWash, FMath::SmoothStep(0.12f, 0.32f, Luminance));
		FVector3f Out;
		for (int32 Channel = 0; Channel < 3; ++Channel)
		{
			const float Ratio = FMath::Min(Colour[Channel] / GAtlasPaperLevel, 1.0f);
			Out[Channel] = Vellum[Channel] * FMath::Lerp(1.0f, Ratio, Wash);
		}
		Pixel = FColor(static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Out.X), 0, 255)),
			static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Out.Y), 0, 255)),
			static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Out.Z), 0, 255)), 255);
	}
}

void AcMapAtlas::GradeParchment(TArray<FColor>& Pixels)
{
	const FVector3f Ink(52.0f, 32.0f, 14.0f);
	const FVector3f Brown(134.0f, 94.0f, 46.0f);
	const FVector3f Pale(232.0f, 204.0f, 150.0f);
	const FVector3f Sea(196.0f, 160.0f, 104.0f);
	const FVector3f Paper(0.90f, 0.80f, 0.59f);
	/** The land's own colours left in it. */
	static constexpr float Trace = 0.22f;
	for (FColor& Pixel : Pixels)
	{
		const FVector3f Colour(Pixel.R, Pixel.G, Pixel.B);
		const float Luminance = (0.2126f * Colour.X + 0.7152f * Colour.Y + 0.0722f * Colour.Z) / 255.0f;
		const float Light = FMath::Clamp((Luminance - 0.12f) / 0.68f, 0.0f, 1.0f);
		const FVector3f Shade = Light < 0.5f ? FMath::Lerp(Ink, Brown, Light * 2.0f)
			: FMath::Lerp(Brown, Pale, Light * 2.0f - 1.0f);
		// Water is what is bluer than it is red, and no greener than blue.
		const float Water = FMath::SmoothStep(4.0f, 26.0f, Colour.Z - Colour.X)
			* FMath::SmoothStep(-14.0f, 2.0f, Colour.Z - Colour.Y);
		const FVector3f Out = FMath::Lerp(FMath::Lerp(Shade, Colour * Paper, Trace),
			Sea * (0.8f + 0.45f * Luminance), Water);
		Pixel = FColor(static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Out.X), 0, 255)),
			static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Out.Y), 0, 255)),
			static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Out.Z), 0, 255)), 255);
	}
}

/**
 * One layer of the fibre, tiled with a period of Period pixels on screen and pinned to the map: its tiles start at
 * world pixel 0, so they move with the land. Slate tiles a box by its texture's own size, so the layer is drawn
 * scaled from that size to Period.
 */
static void DrawFibreLayer(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry,
	UTexture2D& Fibre, double Period, const FVector2D& MapOrigin, const FLinearColor& Tint)
{
	const double TextureSize = static_cast<double>(Fibre.GetSurfaceWidth());
	if (Tint.A <= 0.0f || Period <= 0.0 || TextureSize <= 0.0)
	{
		return;
	}
	FSlateBrush Brush;
	Brush.SetResourceObject(&Fibre);
	Brush.DrawAs = ESlateBrushDrawType::Image;
	Brush.Tiling = ESlateBrushTileType::Both;
	const FVector2D Phase(FMath::Fmod(MapOrigin.X, Period), FMath::Fmod(MapOrigin.Y, Period));
	const FVector2D Start(-(Phase.X < 0.0 ? Phase.X + Period : Phase.X), -(Phase.Y < 0.0 ? Phase.Y + Period : Phase.Y));
	const double Scale = Period / TextureSize;
	const FVector2D Covered = FVector2D(Geometry.GetLocalSize()) + FVector2D(Period);
	FSlateDrawElement::MakeBox(Elements, Layer,
		Geometry.ToPaintGeometry(Covered / Scale, FSlateLayoutTransform(static_cast<float>(Scale), Start)),
		&Brush, ESlateDrawEffect::None, Tint);
}

void AcMapAtlas::DrawPage(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry, const FArt& Art,
	float Opacity, const FVector2D& MapOrigin, double WorldPixels)
{
	const FLinearColor Rule = AcTextStyle::Color(AcTextStyle::EAcPaletteRole::DocumentRule, 1.0f);
	if (UTexture2D* Fibre = FindArt(Art, EAcMapAtlasArt::PaperFibre); Fibre && WorldPixels > 0.0)
	{
		// The fibre is a fixed share of the world, so it scales with the land as the view zooms. Its period is kept
		// between 512 and 1024 pixels by halving it a step at a time, the coarse step fading out as the fine one (which
		// becomes the next coarse one) fades in, so the grain never pops and never grows past twice its size.
		const double Octaves = FMath::Log2(WorldPixels / GFibreFinestPeriod);
		const double Coarse = WorldPixels / FMath::Pow(2.0, FMath::FloorToDouble(Octaves));
		const float Handover = static_cast<float>(Octaves - FMath::FloorToDouble(Octaves));
		const float Strength = GFibreStrength * Opacity;
		DrawFibreLayer(Elements, Layer, Geometry, *Fibre, Coarse, MapOrigin,
			Rule.CopyWithNewOpacity(Strength * (1.0f - Handover)));
		DrawFibreLayer(Elements, Layer, Geometry, *Fibre, Coarse * 0.5, MapOrigin,
			Rule.CopyWithNewOpacity(Strength * Handover));
	}
	if (UTexture2D* Edge = FindArt(Art, EAcMapAtlasArt::PaperEdge))
	{
		FSlateBrush Brush;
		Brush.SetResourceObject(Edge);
		Brush.DrawAs = ESlateBrushDrawType::Box;
		Brush.Margin = FMargin(GEdgeMargin);
		Brush.ImageSize = FVector2D(GEdgeImage, GEdgeImage);
		FLinearColor Aged = Rule * 0.8f;
		Aged.A = GEdgeStrength * Opacity;
		FSlateDrawElement::MakeBox(Elements, Layer, Geometry.ToPaintGeometry(), &Brush, ESlateDrawEffect::None, Aged);
	}
	const FVector2f Size = UE::Slate::CastToVector2f(Geometry.GetLocalSize());
	const TArray<FVector2f> Border = {FVector2f(1.5f, 1.5f), FVector2f(Size.X - 1.5f, 1.5f),
		FVector2f(Size.X - 1.5f, Size.Y - 1.5f), FVector2f(1.5f, Size.Y - 1.5f), FVector2f(1.5f, 1.5f)};
	FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(), Border, ESlateDrawEffect::None,
		Rule.CopyWithNewOpacity(0.8f * Opacity), true, 1.0f);
}

void AcMapAtlas::DrawRose(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry, const FArt& Art,
	float Opacity)
{
	// The dungeon page's compass rose, in the lower-right corner.
	const FVector2f Size = UE::Slate::CastToVector2f(Geometry.GetLocalSize());
	UTexture2D* RoseFill = FindArt(Art, EAcMapAtlasArt::RoseFill);
	UTexture2D* RoseInk = FindArt(Art, EAcMapAtlasArt::RoseInk);
	if (!RoseFill || !RoseInk || Size.X < GRoseMinimumWidth || Size.Y < GRoseMinimumHeight)
	{
		return;
	}
	const FLinearColor Rule = AcTextStyle::Color(AcTextStyle::EAcPaletteRole::DocumentRule, 1.0f);
	const float RoseWidth = FMath::Clamp(FMath::Min(Size.X, Size.Y) * 0.16f, 64.0f, 112.0f);
	const FVector2f RoseExtent(RoseWidth, RoseWidth * GRoseAspect);
	const FVector2f RoseAt = Size - FVector2f(GRoseMargin) - RoseExtent;
	FLinearColor Fill = FMath::Lerp(PageGround(1.0f), Rule, 0.10f);
	Fill.A = 0.9f * Opacity;
	const FLinearColor Ink = AcTextStyle::Color(AcTextStyle::EAcPaletteRole::DocumentInk, 0.92f * Opacity);
	const TPair<UTexture2D*, FLinearColor> Layers[] = {{RoseFill, Fill}, {RoseInk, Ink}};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Layers); ++Index)
	{
		FSlateBrush Brush;
		Brush.SetResourceObject(Layers[Index].Key);
		Brush.DrawAs = ESlateBrushDrawType::Image;
		Brush.ImageSize = FVector2D(RoseExtent);
		FSlateDrawElement::MakeBox(Elements, Layer + Index,
			Geometry.ToPaintGeometry(RoseExtent, FSlateLayoutTransform(RoseAt)), &Brush, ESlateDrawEffect::None,
			Layers[Index].Value);
	}
}
