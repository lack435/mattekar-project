#include "AcPreWorldTownMap.h"

#include "AcCompassLand.h"
#include "AcMapAtlas.h"
#include "AcMapModel.h"
#include "AcTextStyle.h"
#include "MattekarMapSubsystem.h"

#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Layout/Clipping.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SLeafWidget.h"

/** The tile that holds the whole world. */
static const FMattekarMapTileKey WholeWorld{8, 0, 0, true};

class SAcPreWorldTownMap final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcPreWorldTownMap) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&, const UAcPreWorldTownMap& InOwner)
	{
		SetCanTick(false);
		Owner = &InOwner;
	}

	FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D::ZeroVector;
	}

	int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&, FSlateWindowElementList& Elements,
		int32 Layer, const FWidgetStyle& Style, bool) const override
	{
		const UAcPreWorldTownMap* const Map = Owner.Get();
		return Map ? Map->PaintLand(Elements, Geometry, Layer, Style.GetColorAndOpacityTint().A) : Layer;
	}

private:
	TWeakObjectPtr<const UAcPreWorldTownMap> Owner;
};

TSharedRef<SWidget> UAcPreWorldTownMap::RebuildWidget()
{
	AcMapAtlas::LoadArt(Art);
	return SNew(SAcPreWorldTownMap, *this);
}

UMattekarMapSubsystem* UAcPreWorldTownMap::FindMap() const
{
	const UWorld* const World = GetWorld();
	UGameInstance* const Game = World ? World->GetGameInstance() : nullptr;
	UMattekarMapSubsystem* const Map = Game ? Game->GetSubsystem<UMattekarMapSubsystem>() : nullptr;
	return Map && Map->GetMapModel() && Map->GetMapModel()->IsReady() ? Map : nullptr;
}

bool UAcPreWorldTownMap::HasLand() const
{
	UMattekarMapSubsystem* const Map = FindMap();
	if (!Map)
	{
		return false;
	}
	Map->RequestTile(WholeWorld);
	return Map->FindTile(WholeWorld) != nullptr;
}

bool UAcPreWorldTownMap::FindTown(const FString& Name, FVector2D& OutShare) const
{
	FVector2D Place = FVector2D::ZeroVector;
	if (!HasLand() || !FindMap()->FindTownPlace(Name, Place))
	{
		return false;
	}
	OutShare = FVector2D(Place.X, 1.0 - Place.Y);
	return true;
}

int32 UAcPreWorldTownMap::PaintLand(FSlateWindowElementList& Elements, const FGeometry& Geometry, int32 Layer,
	float Opacity) const
{
	if (!HasLand())
	{
		return Layer;
	}
	UMattekarMapSubsystem& Map = *FindMap();
	const FVector2D Size(Geometry.GetLocalSize());
	// The coarsest tiles still as fine as the screen's own pixels, whatever its scale.
	constexpr double WorldMeters = AcCompassLand::WorldLandblocks * AcCompassLand::LandblockMeters;
	const int32 Level = AcCompassLand::TileLevelFor(FMath::Max(Size.X, Size.Y) * Geometry.Scale / WorldMeters);
	const int32 Count = AcCompassLand::WorldLandblocks >> Level;
	const FVector2D TileSize = Size / Count;
	/** Neighbours meet with no seam. */
	static constexpr double Overlap = 0.5;
	for (int32 Row = 0; Row < Count; ++Row)
	{
		for (int32 Column = 0; Column < Count; ++Column)
		{
			// Rows run down from the north, tiles up from the south.
			const FMattekarMapTileKey Key{Level, Column, Count - 1 - Row, true};
			Map.RequestTile(Key);
			UTexture2D* Texture = Map.FindTile(Key);
			FBox2f Part(FVector2f::ZeroVector, FVector2f::UnitVector);
			for (int32 Coarser = Level + 1; !Texture && Coarser <= WholeWorld.Level; ++Coarser)
			{
				// A coarser tile's part of it, while its own is on the way.
				const int32 Step = Coarser - Level;
				const int32 CoarseRow = Row >> Step;
				Texture = Map.FindTile(FMattekarMapTileKey{Coarser, Column >> Step, (Count >> Step) - 1 - CoarseRow,
					true});
				const float Share = 1.0f / static_cast<float>(1 << Step);
				const FVector2f From((Column - ((Column >> Step) << Step)) * Share, (Row - (CoarseRow << Step)) * Share);
				Part = FBox2f(From, From + FVector2f(Share, Share));
			}
			if (!Texture)
			{
				continue;
			}
			FSlateBrush Brush;
			Brush.DrawAs = ESlateBrushDrawType::Image;
			Brush.SetResourceObject(Texture);
			Brush.ImageSize = TileSize;
			Brush.SetUVRegion(Part);
			const FVector2D Extent(Column + 1 < Count ? TileSize.X + Overlap : TileSize.X,
				Row + 1 < Count ? TileSize.Y + Overlap : TileSize.Y);
			FSlateDrawElement::MakeBox(Elements, Layer, Geometry.ToPaintGeometry(Extent,
				FSlateLayoutTransform(FVector2D(Column, Row) * TileSize)), &Brush, ESlateDrawEffect::None,
				FLinearColor(1.0f, 1.0f, 1.0f, Opacity));
		}
	}
	// The paper's fibre is tiled past the map's edge.
	Elements.PushClip(FSlateClippingZone(Geometry));
	AcMapAtlas::DrawPage(Elements, Layer + 1, Geometry, Art, Opacity, FVector2D::ZeroVector, Size.X);
	Elements.PopClip();
	return Layer + 1;
}
