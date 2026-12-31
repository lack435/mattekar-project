#include "AcMapWindow.h"

#include "AcDungeonMap.h"
#include "AcDungeonMapService.h"
#include "AcDungeonMapSurface.h"
#include "AcMapSurface.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/TextBlock.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiLevelColumn.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiWindowFrame.h"
#include "MattekarMapSubsystem.h"

// ADR 0058 section 6: the Map window's dungeon view. While the player is in an enclosed area whose map is
// built, the frame shows a "Dereth" / <dungeon> tab strip and the Map opens on the dungeon; leaving the area
// removes the tab. The dungeon tab shows the dungeon surface and its level column (the user's call of
// 2026-11-26: an elevator column, levels numbered from the top), and hides what only the Dereth map has:
// location search, filters and details. Personal markers live on both (markers.json's dungeon_markers here): the
// marker editor edits the selected one, a right click on a floor places one, and the level column dots each level
// holding one.

#define LOCTEXT_NAMESPACE "MattekarMap"

static constexpr int32 GDerethTab = 0;
static constexpr int32 GDungeonTab = 1;

UWidget* UAcMapWindow::BuildDungeonView()
{
	UWidgetTree& Tree = *WidgetTree;
	UHorizontalBox* View = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("MapDungeonView"));
	View->SetVisibility(ESlateVisibility::Collapsed);
	DungeonSurface = Tree.ConstructWidget<UAcDungeonMapSurface>(UAcDungeonMapSurface::StaticClass(), TEXT("MapDungeonSurface"));
	DungeonSurface->SetClipping(EWidgetClipping::ClipToBoundsAlways);
	if (UHorizontalBoxSlot* SurfaceSlot = View->AddChildToHorizontalBox(DungeonSurface))
	{
		SurfaceSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	DungeonLevels = Tree.ConstructWidget<UAcUiLevelColumn>(UAcUiLevelColumn::StaticClass(), TEXT("MapDungeonLevels"));
	if (UHorizontalBoxSlot* LevelsSlot = View->AddChildToHorizontalBox(DungeonLevels))
	{
		LevelsSlot->SetVerticalAlignment(VAlign_Fill); // the page's height, within which the column scrolls
		LevelsSlot->SetPadding(FMargin(8.0f, 8.0f, 0.0f, 0.0f));
	}
	MapDungeonView = View;
	return View;
}

void UAcMapWindow::BindDungeonView()
{
	if (!DungeonSurface || !DungeonLevels || !WindowChrome)
	{
		return;
	}
	DungeonSurface->SetDungeonMaps(Owner ? Owner->GetDungeonMaps() : nullptr);
	DungeonSurface->OnViewChanged().AddUObject(this, &UAcMapWindow::RefreshDungeonView);
	DungeonLevels->OnLevelChosen().AddUObject(this, &UAcMapWindow::HandleLevelChosen);
	DungeonSurface->OnContextMenuRequested().AddUObject(this, &UAcMapWindow::HandleDungeonContextMenu);
	DungeonSurface->OnMarkerSelected().AddUObject(this, &UAcMapWindow::HandleDungeonMarkerSelected);
	DungeonSurface->OnMarkerMoved().AddUObject(this, &UAcMapWindow::HandleDungeonMarkerMoved);
	WindowChrome->GetTabStrip()->OnTabSelected.AddUniqueDynamic(this, &UAcMapWindow::HandleMapTabSelected);
	// Each open starts on the dungeon while the player is in one (ADR 0058 section 6).
	bDungeonAvailable = false;
	SyncDungeonView();
}

void UAcMapWindow::UnbindDungeonView()
{
	if (DungeonSurface)
	{
		DungeonSurface->OnViewChanged().RemoveAll(this);
		DungeonSurface->OnContextMenuRequested().RemoveAll(this);
		DungeonSurface->OnMarkerSelected().RemoveAll(this);
		DungeonSurface->OnMarkerMoved().RemoveAll(this);
	}
	if (DungeonLevels)
	{
		DungeonLevels->OnLevelChosen().RemoveAll(this);
	}
	if (WindowChrome)
	{
		WindowChrome->GetTabStrip()->OnTabSelected.RemoveAll(this);
	}
}

FText UAcMapWindow::DungeonTitle() const
{
	FAcDungeonMapView View;
	if (!DungeonSurface || !DungeonSurface->GetView(View))
	{
		return FText::GetEmpty();
	}
	// The name table's name (ADR 0058 section 5), else a fallback title, never a classification.
	const UAcDungeonMapService* Service = Owner ? Owner->GetDungeonMaps() : nullptr;
	const FString Name = Service ? Service->FindDungeonName(View.Area->Landblock, View.Area->StartCell, &View.Area->Cells) : FString();
	if (!Name.IsEmpty())
	{
		return FText::FromString(Name);
	}
	return View.Area->bLandblockHasBuildings ? LOCTEXT("UndergroundTab", "Underground") : LOCTEXT("DungeonTab", "Dungeon");
}

void UAcMapWindow::SyncDungeonView()
{
	if (!DungeonSurface || !WindowChrome)
	{
		return;
	}
	DungeonSurface->Synchronize();
	FAcDungeonMapView View;
	// An area with no level floor to draw (no levels) gets no tab: there is nothing to show on it.
	const bool bAvailable = DungeonSurface->GetView(View) && !View.Area->LevelHeights.IsEmpty();
	// A marker added on a dungeon goes on the one it was asked for: when the page moves to another (a portal, a
	// recall), the open menu and Add dialog for the old one close rather than add to a dungeon no longer shown.
	const uint32 ShownLandblock = bAvailable ? View.Area->Landblock : 0;
	if (MarkerDialog == EAcMapMarkerDialog::Add && MarkerTarget.bDungeon && MarkerTarget.Landblock != ShownLandblock)
	{
		CloseMarkerDialog();
	}
	if (MapMarkerMenu && MapMarkerMenu->IsOpen() && MenuContext.bDungeon && MenuContext.Landblock != ShownLandblock)
	{
		MapMarkerMenu->Close();
	}
	const FText Title = bAvailable ? DungeonTitle() : FText::GetEmpty();
	DungeonSurface->SetTitle(Title); // the page's banner carries the tab's title
	if (bAvailable != bDungeonAvailable || !Title.EqualTo(DungeonTabTitle))
	{
		const bool bEntered = bAvailable && !bDungeonAvailable;
		bDungeonAvailable = bAvailable;
		DungeonTabTitle = Title;
		UAcUiTabStrip* Tabs = WindowChrome->GetTabStrip();
		Tabs->SetLabels(bAvailable ? TArray<FText>{ LOCTEXT("DerethTab", "Dereth"), Title } : TArray<FText>());
		// A window opened to show a place on Dereth (#10473) stays there.
		const bool bShowsPlace = Owner && Owner->GetPlaceMark().IsSet();
		ShowDungeonView(bAvailable && ((bEntered && !bShowsPlace) || bShowingDungeon));
		return;
	}
	if (bShowingDungeon)
	{
		RefreshDungeonView(); // the player's level, the follow state: each only when it changed
		DungeonSurface->RefreshHover(); // the page moves under a still pointer (following, a pan, a zoom)
	}
}

void UAcMapWindow::ShowDungeonView(bool bShow)
{
	const bool bWasShowingDungeon = bShowingDungeon;
	bShowingDungeon = bShow && bDungeonAvailable;
	if (bShowingDungeon != bWasShowingDungeon)
	{
		// The other tab's marker lets go, and its menu and dialog close (a pending "Remove marker?" unanswered).
		CloseMarkerDialog();
		if (MapMarkerMenu)
		{
			MapMarkerMenu->Close();
		}
		if (Owner)
		{
			Owner->SelectPersonalMarker(FString());
		}
	}
	const ESlateVisibility Dereth = bShowingDungeon ? ESlateVisibility::Collapsed : ESlateVisibility::Visible;
	for (UWidget* Widget : { static_cast<UWidget*>(MapSurface.Get()), MapPoiSearchRow.Get(), MapPoiFilterRow.Get() })
	{
		if (Widget && Widget->GetVisibility() != Dereth)
		{
			Widget->SetVisibility(Dereth);
		}
	}
	if (bShowingDungeon)
	{
		MapPoiDetailsOverlay->SetVisibility(ESlateVisibility::Collapsed);
		MapState->SetVisibility(ESlateVisibility::Collapsed);
	}
	MapDungeonView->SetVisibility(bShowingDungeon ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	if (bDungeonAvailable)
	{
		WindowChrome->GetTabStrip()->SetSelectedIndex(bShowingDungeon ? GDungeonTab : GDerethTab);
	}
	// The Dereth view's own state (its state block, its details, its title row) comes back with Refresh.
	Refresh();
}

void UAcMapWindow::HandleMapTabSelected(int32 TabIndex)
{
	ShowMapTab(TabIndex == GDungeonTab);
}

void UAcMapWindow::ShowMapTab(bool bDungeon)
{
	if (bDungeon != bShowingDungeon)
	{
		ShowDungeonView(bDungeon);
	}
}

void UAcMapWindow::HandleLevelChosen(int32 Level)
{
	if (DungeonSurface)
	{
		DungeonSurface->ShowLevel(Level);
	}
}

void UAcMapWindow::HandleDungeonControl(int32 ZoomSteps)
{
	if (!DungeonSurface)
	{
		return;
	}
	if (ZoomSteps == 0)
	{
		DungeonSurface->SetFollowPlayer(true);
		return;
	}
	DungeonSurface->ZoomBy(ZoomSteps);
}

FText UAcMapWindow::DungeonFollowLabel() const
{
	return DungeonSurface && DungeonSurface->IsFollowingPlayer() && !DungeonSurface->IsShowingChosenLevel()
		? LOCTEXT("DungeonFollowing", "Following Your Position")
		: LOCTEXT("DungeonFollow", "Follow Your Position");
}

void UAcMapWindow::RefreshDungeonView()
{
	if (!bShowingDungeon || !DungeonSurface || !DungeonLevels)
	{
		return;
	}
	FAcDungeonMapView View;
	if (!DungeonSurface->GetView(View) || View.Area->LevelHeights.IsEmpty())
	{
		return;
	}
	const int32 Levels = View.Area->LevelHeights.Num();
	const int32 Shown = DungeonSurface->GetShownLevel();
	DungeonLevels->SetLevels(Levels, Shown, View.PlayerLevel);
	// The personal markers in this landblock, the selected one, and the levels holding any (ADR 0058 section 6).
	TArray<FAcMapMarkerRecord> Markers;
	if (Owner && Owner->ArePersonalMarkersVisible())
	{
		Owner->GetDungeonMarkers(View.Area->Landblock, Markers);
	}
	FAcMapMarkerRecord Edited;
	DungeonSurface->SetMarkers(Markers, Owner && Owner->GetEditedPersonalMarker(Edited) ? Edited.Id : FString());
	TSet<int32> MarkerLevels;
	for (const FAcMapMarkerRecord& Marker : Markers)
	{
		if (View.Area->Cells.Contains(Marker.DungeonCell))
		{
			MarkerLevels.Add(AcDungeonMap::FindLevel(*View.Area, static_cast<float>(Marker.DungeonPosition.Z)));
		}
	}
	DungeonLevels->SetMarkerLevels(MarkerLevels);
	MapZoomIn->SetIsEnabled(DungeonSurface->CanZoomIn());
	MapZoomOut->SetIsEnabled(DungeonSurface->CanZoomOut());
	MapFollow->SetIsEnabled(true);
	const bool bFollowing = DungeonSurface->IsFollowingPlayer() && !DungeonSurface->IsShowingChosenLevel();
	if (MapFollow->IsToggled() != bFollowing)
	{
		MapFollow->SetToggled(bFollowing);
	}
	const FText Follow = DungeonFollowLabel();
	if (!MapFollow->GetAccessibleLabel().EqualTo(Follow))
	{
		MapFollow->SetAccessibleLabel(Follow);
	}
	const FText Line = Shown == View.PlayerLevel
		? FText::Format(LOCTEXT("DungeonLevelYours", "Level {0} of {1} (you are here)"), FText::AsNumber(Shown + 1),
			FText::AsNumber(Levels))
		: FText::Format(LOCTEXT("DungeonLevelOther", "Level {0} of {1}    You are on level {2}"), FText::AsNumber(Shown + 1),
			FText::AsNumber(Levels), FText::AsNumber(View.PlayerLevel + 1));
	if (!MapCoordinates->GetText().EqualTo(Line))
	{
		MapCoordinates->SetText(Line);
	}
	for (UWidget* Hidden : { static_cast<UWidget*>(MapState.Get()), static_cast<UWidget*>(MapPoiDetailsOverlay.Get()) })
	{
		if (Hidden && Hidden->GetVisibility() != ESlateVisibility::Collapsed)
		{
			Hidden->SetVisibility(ESlateVisibility::Collapsed);
		}
	}
}

void UAcMapWindow::HandleDungeonMarkerSelected(const FString& Id)
{
	if (!Owner)
	{
		return;
	}
	Owner->SelectPersonalMarker(Id);
	Refresh();
}

void UAcMapWindow::HandleDungeonMarkerMoved(const FString& Id, uint16 Cell, const FVector& Position)
{
	if (!Owner)
	{
		return;
	}
	FString Diagnostic;
	Owner->MoveDungeonMarker(Id, Cell, Position, Diagnostic);
	Refresh();
}

#undef LOCTEXT_NAMESPACE
