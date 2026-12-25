// UAcMapSurface under a gamepad's ring (#9506, FAcGamepadWindow::FView).

#include "AcMapSurface.h"

#include "AcGamepadView.h"
#include "AcMapInteraction.h"
#include "AcMapModel.h"
#include "AcMapPlayerArrow.h"
#include "AcMapSymbolGrid.h"
#include "MattekarMapSubsystem.h"

void UAcMapSurface::MoveView(const FVector2D& Way)
{
	UAcMapModel* Model = GetMapModel();
	const double Scale = GetCachedGeometry().Scale;
	if (!Model || !Model->IsReady() || Scale <= 0.0)
	{
		return;
	}
	ReleaseHover();
	const FVector2D Moved = Way / (Scale * AcMapInteraction::WorldPixelsForZoom(Model->GetZoomLevel()));
	Model->SetFollowPlayer(false);
	// North is up in the map's own coordinates.
	Model->SetCenterNormalized(Model->GetCenterNormalized() + FVector2D(Moved.X, -Moved.Y));
}

void UAcMapSurface::ForEachPlace(const FVector2D& Within,
	TFunctionRef<void(const FMattekarMapPoiFeature&, const FVector2D& Off)> Visit) const
{
	const UMattekarMapSubsystem* Subsystem = GetMapSubsystem();
	const UAcMapModel* Model = GetMapModel();
	const double Scale = GetCachedGeometry().Scale;
	FVector2D Center{FVector2D::ZeroVector};
	double Zoom = 0.0;
	if (!Subsystem || !Model || !Model->IsReady() || Scale <= 0.0 || !GetShownView(Center, Zoom))
	{
		return;
	}
	const double WorldPixels = AcMapInteraction::WorldPixelsForZoomContinuous(Zoom);
	const int32 Level = AcMapInteraction::TileLevelForZoom(FMath::RoundToInt(Zoom));
	// A symbol may be drawn a few cells from its place (AcMapSymbolGrid).
	constexpr double GridCells = 3.0;
	const FVector2D Reach = (Within / Scale + FVector2D(GridCells * AcMapSymbolGrid::CellPixels(Level))) / WorldPixels;
	TArray<FMattekarMapPoiFeature> Features;
	Subsystem->QueryPoiFeatures(Level, FBox2D(Center - Reach, Center + Reach), Features);
	for (const FMattekarMapPoiFeature& Feature : Features)
	{
		// A region's is a name over a whole land, not a place in it.
		if (Feature.Category != TEXT("region"))
		{
			const FVector2D Off = UMattekarMapSubsystem::FindPoiSymbol(Feature, Level, AcMapSymbolGrid::Strength(Zoom), 1.0 / WorldPixels) - Center;
			Visit(Feature, FVector2D(Off.X, -Off.Y) * WorldPixels * Scale);
		}
	}
}

TOptional<FVector2D> UAcMapSurface::FindPlace(const FVector2D& Way, double Least, const FVector2D& Within) const
{
	FAcGamepadPlaceChoice Choice(Way, Least, Within);
	ForEachPlace(Within, [&Choice](const FMattekarMapPoiFeature&, const FVector2D& Off) { Choice.Consider(Off); });
	return Choice.Get();
}

TOptional<FVector2D> UAcMapSurface::FindKept(const FString& Id) const
{
	constexpr double Near = 200.0;
	TOptional<FVector2D> Kept;
	ForEachPlace(FVector2D(Near), [&Kept, &Id](const FMattekarMapPoiFeature& Feature, const FVector2D& Off)
	{
		if (Feature.Id == Id)
		{
			Kept = Off;
		}
	});
	return Kept;
}

bool UAcMapSurface::IsPlayerInMiddle() const
{
	const UAcMapModel* Model = GetMapModel();
	FVector2D Center{FVector2D::ZeroVector};
	double Zoom = 0.0;
	return Model && Model->IsReady() && Model->HasPlayerPosition() && GetShownView(Center, Zoom) &&
		(Model->GetPlayerPositionNormalized() - Center).Size() * AcMapInteraction::WorldPixelsForZoomContinuous(Zoom) < AcMapPlayerArrow::HaloRadius;
}
