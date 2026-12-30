// UAcMapWindow for a gamepad (#9506, AcGamepadWindow.h): the map moves under a ring in its middle.

#include "AcMapWindow.h"

#include "AcDungeonMap.h"
#include "AcDungeonMapService.h"
#include "AcDungeonMapSurface.h"
#include "AcGamepadWindow.h"
#include "AcMapMarker.h"
#include "AcMapModel.h"
#include "AcMapSurface.h"
#include "Components/Border.h"
#include "Kit/AcUiButton.h"
#include "MattekarMapSubsystem.h"

#define LOCTEXT_NAMESPACE "MattekarMap"

void UAcMapWindow::DescribeForGamepad(FAcGamepadWindow& Out)
{
	if (!Owner || !BoundModel || !HasRequiredMapBindings() || !DungeonSurface)
	{
		return;
	}
	if (IsMarkerDialogOpen())
	{
		Out.Over = MapMarkerDialog->GetCachedWidget();
		if (MarkerDialog != EAcMapMarkerDialog::Remove)
		{
			Out.MainLabel = LOCTEXT("GamepadSaveMarker", "Save");
			Out.Main = [this]() { SaveMarkerDialog(); };
		}
		return;
	}
	const auto ShowTab = [this](bool bDungeon) { return [this, bDungeon]() { ShowMapTab(bDungeon); }; };
	Out.Panes = {{MapPoiSearchRow->GetCachedWidget(), 0, ShowTab(false)}, {MapPoiFilterRow->GetCachedWidget(), 0, ShowTab(false)},
		{MapSurface->GetCachedWidget(), 0, ShowTab(false)}};
	if (bDungeonAvailable)
	{
		Out.Panes.Add({DungeonSurface->GetCachedWidget(), 0, ShowTab(true)});
	}
	Out.bShouldersTakePanes = true;
	Out.StartPane = bShowingDungeon ? 3 : 2;
	const bool bPlayerOnMap = bShowingDungeon || bDungeonAvailable || BoundModel->HasPlayerPosition();
	if (bPlayerOnMap)
	{
		Out.MainLabel = LOCTEXT("GamepadMyPosition", "My Position");
		Out.Main = [this]() { GoToPlayer(); };
	}
	Out.OtherLabel = MapRecall->GetAccessibleLabel();
	Out.Other = [this]() { ToggleRecallMenu(); };
	FAcGamepadWindow::FView& View = Out.View.Emplace();
	View.Start = [this]()
	{
		if (bGamepadStarts)
		{
			bGamepadStarts = false;
			GoToPlayer();
		}
	};
	FAcMapMarkerRecord Selected;
	bool bSelected = Owner->HasPinnedPoi();
	if (bShowingDungeon)
	{
		DescribeDungeonView(View);
		bSelected = Owner->GetEditedPersonalMarker(Selected);
	}
	else
	{
		View.Root = MapSurface->GetCachedWidget();
		View.Move = [this](const FVector2D& Way) { MapSurface->MoveView(Way); };
		View.FindPlace = [this](const FVector2D& Way, double Least, const FVector2D& Within)
		{
			return MapSurface->FindPlace(Way, Least, Within);
		};
		View.FindKept = [this](const FString& Place) { return MapSurface->FindKept(Place); };
		View.bMoving = MapSurface->IsViewMoving() || Owner->IsMapFlyToPending();
		View.bOnPlayer = MapSurface->IsPlayerInMiddle();
		View.Place = Owner->GetHoveredPoi();
		View.PlaceName = FText::FromString(Owner->GetHoveredPoiName());
		if (!View.Place.IsEmpty())
		{
			View.PressLabel = Owner->IsClickZoomEnabled() ? LOCTEXT("GamepadZoomIn", "Zoom In") : LOCTEXT("GamepadSelect", "Select");
		}
	}
	if (View.PressLabel.IsEmpty() && bSelected)
	{
		View.PressLabel = LOCTEXT("GamepadLetGo", "Deselect");
	}
}

void UAcMapWindow::DescribeDungeonView(FAcGamepadWindow::FView& Out)
{
	Out.Root = DungeonSurface->GetCachedWidget();
	Out.Move = [this](const FVector2D& Way) { DungeonSurface->MoveView(Way); };
	Out.FindPlace = [this](const FVector2D& Way, double Least, const FVector2D& Within)
	{
		return DungeonSurface->FindPlace(Way, Least, Within);
	};
	Out.bOnPlayer = DungeonSurface->IsPlayerInMiddle();
	FString Landmark;
	if (DungeonSurface->GetHoveredLandmarkLabel(Landmark))
	{
		Out.Place = Landmark;
		Out.PlaceName = FText::FromString(Landmark);
	}
	if (FAcMapMarkerRecord Marker; Owner->GetPersonalMarker(DungeonSurface->GetHoveredMarker(), Marker))
	{
		Out.Place = Marker.Id;
		Out.PlaceName = FText::FromString(Marker.Name);
		Out.PressLabel = LOCTEXT("GamepadSelect", "Select");
	}
	FAcDungeonMapView View;
	const int32 Levels = DungeonSurface->GetView(View) ? View.Area->LevelHeights.Num() : 0;
	if (Levels > 1)
	{
		Out.StepFloor = [this, Levels](int32 Way)
		{
			DungeonSurface->ShowLevel(FMath::Clamp(DungeonSurface->GetShownLevel() + Way, 0, Levels - 1));
		};
	}
}

void UAcMapWindow::GoToPlayer()
{
	if (bDungeonAvailable && (bShowingDungeon || !BoundModel->HasPlayerPosition()))
	{
		ShowMapTab(true);
		DungeonSurface->SetFollowPlayer(true);
		return;
	}
	BoundModel->RecenterOnPlayer();
}

#undef LOCTEXT_NAMESPACE
