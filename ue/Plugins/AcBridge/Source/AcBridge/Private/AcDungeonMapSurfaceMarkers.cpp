#include "AcDungeonMapSurface.h"

#include "AcDungeonMap.h"
#include "AcDungeonMapService.h"
#include "AcGamepadView.h"
#include "AcMapMarkerGlyphs.h"
#include "AcMapPlayerArrow.h"
#include "AcTextStyle.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/Geometry.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

#define LOCTEXT_NAMESPACE "MattekarMap"

// ADR 0058 section 6: personal markers on the dungeon page. The window gives the page the markers of the shown area's
// landblock and the selected one; the page draws those on the level shown and turns the player's pointer gestures into
// requests (place, select, move) the window carries out through the map subsystem, which saves them in markers.json.

/** A marker's symbol, layout units across (the selected one a little larger, as on the Dereth map). */
static constexpr double GDungeonMarkerSize = 18.0;
/** How near the pointer must be to a marker's centre to be over it. */
static constexpr float GDungeonMarkerHitRadius = 12.0f;

static FVector2f MarkerToScreen(const FVector& Position, const FVector2f& Middle, const FVector2f& Center, float Scale)
{
	return Middle + FVector2f(static_cast<float>(Position.X) - Center.X, Center.Y - static_cast<float>(Position.Y)) * Scale;
}

/** Where a marker's symbol is drawn for its spot on screen: a pin above it, its point on the spot; the rest on it. */
static FVector2f MarkerSymbolCentre(const FAcMapMarkerRecord& Marker, const FVector2f& Spot)
{
	return Spot - FVector2f(0.0f, static_cast<float>(AcMapMarkerGlyphs::PointLift(Marker.IconKey) * GDungeonMarkerSize));
}

void UAcDungeonMapSurface::SetMarkers(const TArray<FAcMapMarkerRecord>& InMarkers, const FString& InSelectedId)
{
	Markers = InMarkers;
	SelectedMarkerId = InSelectedId;
	const auto Has = [this](const FString& Id)
	{
		return Markers.ContainsByPredicate([&Id](const FAcMapMarkerRecord& Marker) { return Marker.Id == Id; });
	};
	if (!HoveredMarkerId.IsEmpty() && !Has(HoveredMarkerId))
	{
		HoveredMarkerId.Reset();
	}
	if (!DraggedMarkerId.IsEmpty() && !Has(DraggedMarkerId))
	{
		DraggedMarkerId.Reset(); // deleted while dragged: the drag ends with nothing to move
	}
}

FVector2f UAcDungeonMapSurface::ScreenToMetres(const FVector2f& Local, const FVector2f& Size) const
{
	FAcDungeonMapView View;
	GetView(View);
	const FVector2f Middle = Size * 0.5f;
	const float Scale = GetPixelsPerMetre();
	const FVector2f Center = GetCenter(View);
	return FVector2f(Center.X + (Local.X - Middle.X) / Scale, Center.Y - (Local.Y - Middle.Y) / Scale); // north up
}

/** Where a marker stands now (a dragged one where the drag holds it), and whether it is drawn on the level shown. */
static bool IsMarkerShown(const FAcDungeonMapArea& Area, const FAcMapMarkerRecord& Marker, bool bDragged, int32 Shown,
	const FVector& DraggedPosition, FVector& OutPosition)
{
	OutPosition = bDragged ? DraggedPosition : Marker.DungeonPosition;
	return Marker.DungeonLandblock == Area.Landblock && (bDragged || Area.Cells.Contains(Marker.DungeonCell)) &&
		AcDungeonMap::FindLevel(Area, static_cast<float>(OutPosition.Z)) == Shown;
}

FString UAcDungeonMapSurface::FindMarkerAt(const FVector2f& Local, const FVector2f& Size) const
{
	FAcDungeonMapView View;
	if (!GetView(View) || !View.Area.IsValid())
	{
		return FString();
	}
	const int32 Shown = GetShownLevel();
	const FVector2f Middle = Size * 0.5f;
	const float Scale = GetPixelsPerMetre();
	const FVector2f Center = GetCenter(View);
	for (int32 Index = Markers.Num() - 1; Index >= 0; --Index)
	{
		const FAcMapMarkerRecord& Marker = Markers[Index];
		FVector Position;
		if (IsMarkerShown(*View.Area, Marker, Marker.Id == DraggedMarkerId, Shown, DraggedMarkerPosition, Position) &&
			FVector2f::Distance(MarkerSymbolCentre(Marker, MarkerToScreen(Position, Middle, Center, Scale)), Local) <=
				GDungeonMarkerHitRadius)
		{
			return Marker.Id;
		}
	}
	return FString();
}

void UAcDungeonMapSurface::HoverMarker(const FString& Id)
{
	HoveredMarkerId = Id;
}

float UAcDungeonMapSurface::GetLandmarkRadius(float Scale)
{
	return FMath::Clamp(Scale * 1.0f, 15.0f, 24.0f);
}

/** How far past a landmark's symbol radius the pointer still meets it (its outline's width). */
static constexpr float GDungeonLandmarkHitSlack = 2.0f;

void UAcDungeonMapSurface::ClearHover()
{
	bHoverPointer = false;
	HoveredMarkerId.Reset();
	HoveredLandmarkKind = INDEX_NONE;
}

void UAcDungeonMapSurface::RefreshHover()
{
	if (bHoverPointer && DraggedMarkerId.IsEmpty())
	{
		HoverAt(HoverLocal, HoverSize);
	}
}

void UAcDungeonMapSurface::MoveHoverPointer(const FVector2f& Local, const FVector2f& Size)
{
	bHoverPointer = true;
	HoverLocal = Local;
	HoverSize = Size;
}

void UAcDungeonMapSurface::ForEachShownLandmark(const FAcDungeonMapView& View,
	TFunctionRef<void(const FAcDungeonLandmark&)> Visit) const
{
	if (!View.Area.IsValid() || !View.Landmarks)
	{
		return;
	}
	const int32 Shown = GetShownLevel();
	for (const FAcDungeonLandmark& Landmark : *View.Landmarks)
	{
		if (AcDungeonMap::IsDoorInKnownRoom(*View.Area, Landmark.Cell, View.Visited, View.Glimpsed, View.bRevealAll) &&
			AcDungeonMap::FindLevel(*View.Area, static_cast<float>(Landmark.Position.Z)) == Shown)
		{
			Visit(Landmark);
		}
	}
}

void UAcDungeonMapSurface::MoveView(const FVector2D& Way)
{
	if (const float Scale = GetCachedGeometry().Scale; Scale > 0.0f)
	{
		PanBy(FVector2f(-Way / Scale));
	}
}

bool UAcDungeonMapSurface::IsPlayerInMiddle() const
{
	FAcDungeonMapView View;
	return GetView(View) && View.Area.IsValid() &&
		MarkerToScreen(View.Position, FVector2f::ZeroVector, GetCenter(View), GetPixelsPerMetre()).Size() < AcMapPlayerArrow::HaloRadius;
}

TOptional<FVector2D> UAcDungeonMapSurface::FindPlace(const FVector2D& Way, double Least, const FVector2D& Within) const
{
	FAcDungeonMapView View;
	if (!GetView(View) || !View.Area.IsValid())
	{
		return {};
	}
	const int32 Shown = GetShownLevel();
	const float Scale = GetPixelsPerMetre();
	const FVector2f Center = GetCenter(View);
	const double PixelScale = GetCachedGeometry().Scale;
	FAcGamepadPlaceChoice Choice(Way, Least, Within);
	for (const FAcMapMarkerRecord& Marker : Markers)
	{
		FVector Position;
		if (IsMarkerShown(*View.Area, Marker, false, Shown, FVector::ZeroVector, Position))
		{
			Choice.Consider(FVector2D(MarkerSymbolCentre(Marker, MarkerToScreen(Position, FVector2f::ZeroVector, Center, Scale))) * PixelScale);
		}
	}
	ForEachShownLandmark(View, [&Choice, &Center, Scale, PixelScale](const FAcDungeonLandmark& Landmark)
	{
		Choice.Consider(FVector2D(MarkerToScreen(Landmark.Position, FVector2f::ZeroVector, Center, Scale)) * PixelScale);
	});
	return Choice.Get();
}

void UAcDungeonMapSurface::HoverAt(const FVector2f& Local, const FVector2f& Size)
{
	bHoverPointer = true;
	HoverLocal = Local;
	HoverSize = Size;
	HoveredMarkerId.Reset();
	HoveredLandmarkKind = INDEX_NONE;
	if (Local.X < 0.0f || Local.Y < 0.0f || Local.X > Size.X || Local.Y > Size.Y)
	{
		return; // a held press dragged the pointer off the page: nothing is hovered until it comes back
	}
	HoveredMarkerId = FindMarkerAt(Local, Size);
	FAcDungeonMapView View;
	if (!HoveredMarkerId.IsEmpty() || !GetView(View) || !View.Area.IsValid() || !View.Landmarks)
	{
		return; // a marker wins over a landmark under it
	}
	// The nearest landmark.
	const FVector2f Middle = Size * 0.5f;
	const float Scale = GetPixelsPerMetre();
	const FVector2f Center = GetCenter(View);
	float Nearest = GetLandmarkRadius(Scale) + GDungeonLandmarkHitSlack;
	ForEachShownLandmark(View, [&](const FAcDungeonLandmark& Landmark)
	{
		const float Distance = FVector2f::Distance(MarkerToScreen(Landmark.Position, Middle, Center, Scale), Local);
		if (Distance <= Nearest)
		{
			Nearest = Distance;
			HoveredLandmarkKind = static_cast<int32>(Landmark.Kind);
			HoveredLandmarkPosition = Landmark.Position;
		}
	});
}

/** The hovered landmark's record, by kind and place. */
static const FAcDungeonLandmark* FindHoveredLandmark(const FAcDungeonMapView& View, int32 Kind, const FVector& Position)
{
	if (Kind == INDEX_NONE || !View.Landmarks)
	{
		return nullptr;
	}
	return View.Landmarks->FindByPredicate([Kind, &Position](const FAcDungeonLandmark& Landmark)
	{
		return static_cast<int32>(Landmark.Kind) == Kind && FVector::Dist(Landmark.Position, Position) <= 0.01;
	});
}

/** What a landmark's label says: its name (else its kind), and a portal's destination when it adds to the name. */
static FString DescribeLandmarkLabel(const FAcDungeonLandmark& Landmark)
{
	FString Label = Landmark.Name;
	if (Label.IsEmpty())
	{
		Label = (Landmark.Kind == EAcDungeonLandmarkKind::Portal ? LOCTEXT("LandmarkPortal", "Portal") :
			Landmark.Kind == EAcDungeonLandmarkKind::Lifestone ? LOCTEXT("LandmarkLifestone", "Lifestone") :
			LOCTEXT("LandmarkSwitch", "Lever or Button")).ToString();
	}
	if (!Landmark.Destination.IsEmpty() && !Label.Contains(Landmark.Destination))
	{
		Label += TEXT("\n") + FText::Format(LOCTEXT("LandmarkDestination", "Destination: {0}"),
			FText::FromString(Landmark.Destination)).ToString();
	}
	return Label;
}

bool UAcDungeonMapSurface::GetHoveredLandmarkLabel(FString& OutLabel) const
{
	FAcDungeonMapView View;
	const FAcDungeonLandmark* Landmark = GetView(View) ? FindHoveredLandmark(View, HoveredLandmarkKind, HoveredLandmarkPosition) : nullptr;
	if (!Landmark)
	{
		return false;
	}
	OutLabel = DescribeLandmarkLabel(*Landmark);
	return true;
}

/** A label on the page: its text in ink on a paper plate (it reads over walls and hatching), its top-left at At. */
static void PaintPageLabel(const FGeometry& Geometry, FSlateWindowElementList& OutDrawElements, int32 Layer, const FVector2D& At,
	const FString& Text, float Opacity)
{
	const FSlateFontInfo Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Badge, AcTextStyle::EAcTextSurface::Hud, 10);
	const FVector2D TextSize = FSlateApplication::IsInitialized()
		? FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text, Font) : FVector2D(160.0, 14.0);
	const FVector2D Padding(4.0, 2.0);
	FSlateDrawElement::MakeBox(OutDrawElements, Layer, Geometry.ToPaintGeometry(TextSize + Padding * 2.0, FSlateLayoutTransform(At)),
		FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")), ESlateDrawEffect::None,
		AcTextStyle::Color(AcTextStyle::EAcPaletteRole::DocumentGround, 0.9f * Opacity));
	FSlateDrawElement::MakeText(OutDrawElements, Layer + 1, Geometry.ToPaintGeometry(TextSize, FSlateLayoutTransform(At + Padding)),
		Text, Font, ESlateDrawEffect::None, AcTextStyle::Color(AcTextStyle::EAcPaletteRole::DocumentInk, Opacity));
}

void UAcDungeonMapSurface::PaintLandmarkLabel(const FAcDungeonMapView& View, const FVector2f& Middle, const FVector2f& Center,
	float Scale, float Opacity, const FGeometry& Geometry, FSlateWindowElementList& OutDrawElements, int32 Layer) const
{
	if (const FAcDungeonLandmark* Landmark = FindHoveredLandmark(View, HoveredLandmarkKind, HoveredLandmarkPosition))
	{
		const FVector2f Screen = MarkerToScreen(Landmark->Position, Middle, Center, Scale);
		PaintPageLabel(Geometry, OutDrawElements, Layer, FVector2D(Screen.X + GetLandmarkRadius(Scale) + 4.0f, Screen.Y - 9.0),
			DescribeLandmarkLabel(*Landmark), Opacity);
	}
}

/** The floor of the level shown under Metres: its cell and the height a marker stands at on it; false off a floor. */
static bool FindMarkerFloor(const FAcDungeonMapArea& Area, const FVector2f& Metres, int32 Shown, uint16& OutCell, float& OutZ)
{
	const int32 FloorIndex = AcDungeonMap::FindFloorAt(Area, Metres, Shown);
	if (FloorIndex == INDEX_NONE)
	{
		return false;
	}
	const FAcDungeonMapFloor& Floor = Area.Floors[FloorIndex];
	OutCell = Floor.Cell;
	OutZ = Floor.bSloped ? (Floor.MinZ + Floor.MaxZ) * 0.5f : Floor.MaxZ;
	return true;
}

void UAcDungeonMapSurface::RequestContextMenu(const FVector2f& Local, const FVector2f& Size,
	const FVector2D& ScreenPosition)
{
	FAcDungeonMapView View;
	if (!GetView(View) || !View.Area.IsValid())
	{
		return;
	}
	FAcDungeonMapContext Context;
	Context.MarkerId = FindMarkerAt(Local, Size);
	Context.ScreenPosition = ScreenPosition;
	const FVector2f Metres = ScreenToMetres(Local, Size);
	float Z = 0.0f;
	Context.bOnFloor = FindMarkerFloor(*View.Area, Metres, GetShownLevel(), Context.Cell, Z);
	Context.Position = FVector(Metres.X, Metres.Y, Z);
	ContextMenuRequested.Broadcast(Context);
}

void UAcDungeonMapSurface::RequestSelectMarker(const FString& Id)
{
	MarkerSelected.Broadcast(Id);
}

void UAcDungeonMapSurface::BeginMarkerDrag(const FString& Id, const FVector2f& GrabbedAt, const FVector2f& Size)
{
	const FAcMapMarkerRecord* Marker = Markers.FindByPredicate([&Id](const FAcMapMarkerRecord& Value) { return Value.Id == Id; });
	if (!Marker)
	{
		return;
	}
	DraggedMarkerId = Id;
	DraggedMarkerPosition = Marker->DungeonPosition;
	DraggedMarkerCell = Marker->DungeonCell;
	// The point grabbed (a pin's head, above its spot) stays under the pointer as it moves.
	DraggedMarkerGrabOffset = FVector2f(static_cast<float>(Marker->DungeonPosition.X),
		static_cast<float>(Marker->DungeonPosition.Y)) - ScreenToMetres(GrabbedAt, Size);
	MarkerSelected.Broadcast(Id); // a dragged marker is the one the editor shows
}

void UAcDungeonMapSurface::PreviewMarkerDrag(const FVector2f& Local, const FVector2f& Size)
{
	FAcDungeonMapView View;
	if (DraggedMarkerId.IsEmpty() || !GetView(View) || !View.Area.IsValid())
	{
		return;
	}
	const FVector2f Metres = ScreenToMetres(Local, Size) + DraggedMarkerGrabOffset;
	uint16 Cell = 0;
	float Z = static_cast<float>(DraggedMarkerPosition.Z);
	DraggedMarkerCell = FindMarkerFloor(*View.Area, Metres, GetShownLevel(), Cell, Z) ? Cell : 0; // off a floor: no drop
	DraggedMarkerPosition = FVector(Metres.X, Metres.Y, Z);
}

void UAcDungeonMapSurface::FinishMarkerDrag(bool bCommit)
{
	const FString Id = DraggedMarkerId;
	DraggedMarkerId.Reset();
	if (bCommit && !Id.IsEmpty() && DraggedMarkerCell != 0)
	{
		MarkerMoved.Broadcast(Id, DraggedMarkerCell, DraggedMarkerPosition);
	}
}

void UAcDungeonMapSurface::PaintMarkers(const FAcDungeonMapView& View, int32 Shown, const FVector2f& Middle,
	const FVector2f& Center, float Scale, float Opacity, const FGeometry& Geometry, FSlateWindowElementList& OutDrawElements,
	int32 Layer) const
{
	if (!View.Area.IsValid())
	{
		return;
	}
	for (const FAcMapMarkerRecord& Marker : Markers)
	{
		FVector Position;
		const bool bDragged = Marker.Id == DraggedMarkerId;
		if (!IsMarkerShown(*View.Area, Marker, bDragged, Shown, DraggedMarkerPosition, Position))
		{
			continue;
		}
		const FVector2f Screen = MarkerToScreen(Position, Middle, Center, Scale);
		const bool bSelected = Marker.Id == SelectedMarkerId;
		const bool bHovered = Marker.Id == HoveredMarkerId;
		const double Size = GDungeonMarkerSize + (bSelected ? 4.0 : bHovered ? 2.0 : 0.0);
		FLinearColor Color = AcMapMarkerGlyphs::PersonalColor(Marker.ColorKey);
		// Off a floor while dragged: drawn faint, as the drop there would place nothing.
		Color.A *= Opacity * (bDragged && DraggedMarkerCell == 0 ? 0.45f : 1.0f);
		// A pin's point is its spot (the drop or the right click), so the pin stands above it.
		const FVector2f Symbol = Screen - FVector2f(0.0f, static_cast<float>(AcMapMarkerGlyphs::PointLift(Marker.IconKey) * Size));
		AcMapMarkerGlyphs::DrawIcon(OutDrawElements, Layer, Geometry, FVector2D(Symbol), Size, Marker.IconKey, Color,
			bSelected || bHovered);
		if (bSelected || bHovered)
		{
			// Its name beside it, on the page's label plate.
			PaintPageLabel(Geometry, OutDrawElements, Layer + 3, FVector2D(Symbol.X + Size * 0.6, Symbol.Y - 9.0), Marker.Name,
				Opacity);
		}
	}
}

#undef LOCTEXT_NAMESPACE
