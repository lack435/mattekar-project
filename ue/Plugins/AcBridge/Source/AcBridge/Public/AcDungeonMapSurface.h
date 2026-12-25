#pragma once

#include "AcDungeonRevealFade.h"
#include "AcMapMarker.h"
#include "Components/Widget.h"
#include "Delegates/Delegate.h"

#include "AcDungeonMapSurface.generated.h"

class FSlateWindowElementList;
class SAcDungeonMapSurface;
class UAcDungeonMapService;
struct FGeometry;
class UTexture2D;
struct FAcDungeonMapArea;
struct FAcDungeonLandmark;
struct FAcDungeonMapView;

/** The dungeon page's authored layers (ue/SourceArt/Mattekar/UI/MapVellum and MapOrnaments), white on alpha. */
enum class EAcDungeonPageArt : uint8
{
	PaperFibre,
	PaperEdge,
	RoseInk,
	RoseFill,
	BannerInk,
	BannerFill,
	Count,
};

/** What a right click on the dungeon page was on: the window's context menu offers what fits it. */
struct FAcDungeonMapContext
{
	/** The player's marker under the pointer, or empty. */
	FString MarkerId;
	/** The spot is on a floor of the level shown (a marker can go there), at Cell and Position (landblock metres). */
	bool bOnFloor = false;
	uint16 Cell = 0;
	FVector Position{FVector::ZeroVector};
	/** Where the pointer is on screen (absolute): the menu opens there. */
	FVector2D ScreenPosition{FVector2D::ZeroVector};
};

DECLARE_MULTICAST_DELEGATE_OneParam(FAcDungeonContextMenuEvent, const FAcDungeonMapContext& /*Context*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FAcDungeonMarkerSelectedEvent, const FString& /*Id, empty: none*/);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FAcDungeonMarkerMovedEvent, const FString& /*Id*/, uint16 /*Cell*/,
	const FVector& /*Position*/);

/**
 * ADR 0058 section 6: the Map window's dungeon view. North-up and following the player like the Dereth
 * view; it draws the shown level fully and the levels just above and below faded, with the radar's
 * exploration rules (visited cells full, glimpsed cells as faint walls, every cell with Reveal Whole
 * Dungeon Maps). A drag pans (and stops following), the wheel zooms about the pointer. It never takes
 * the keyboard (ADR 0046 section 6).
 */
UCLASS()
class ACBRIDGE_API UAcDungeonMapSurface final : public UWidget
{
	GENERATED_BODY()

public:
	UAcDungeonMapSurface(const FObjectInitializer& ObjectInitializer);

	void SetDungeonMaps(UAcDungeonMapService* InDungeonMaps);
	/** The player's area and position now; false outside an enclosed area. */
	bool GetView(FAcDungeonMapView& OutView) const;
	/**
	 * Called by the window each tick: a new area (another dungeon, or a rebuild) resets the view to follow
	 * the player at its level. True when the area changed.
	 */
	bool Synchronize();

	/**
	 * ADR 0058 section 6: the page's reveal fade, advanced once a paint (NowSeconds, Slate's clock). On each level of each
	 * area it shows, the page starts after the reveals the last page showing that level had shown, so what was explored
	 * while the Map was closed (or showed another level or dungeon) fades in together.
	 */
	void AdvanceRevealFade(const FAcDungeonMapView& View, double NowSeconds);
	const FAcDungeonRevealFade& GetRevealFade() const { return RevealFade; }

	/** Zoom one step in (positive) or out (negative). */
	void ZoomBy(int32 Steps);
	bool CanZoomIn() const;
	bool CanZoomOut() const;

	void SetFollowPlayer(bool bFollow);
	bool IsFollowingPlayer() const { return bFollowPlayer; }

	/** Show a level (from the top); INDEX_NONE follows the player's level. */
	void ShowLevel(int32 Level);
	/** The level drawn now: the chosen one, else the player's. */
	int32 GetShownLevel() const;
	bool IsShowingChosenLevel() const { return ChosenLevel != INDEX_NONE; }

	/** Zoom, follow or the shown level changed (the window refreshes its controls). */
	FSimpleMulticastDelegate& OnViewChanged() { return ViewChanged; }

	float GetPixelsPerMetre() const;
	/** The view's centre in landblock metres (the player's position while following). */
	FVector2f GetCenter(const FAcDungeonMapView& View) const;

	/** A drag of Delta screen units (layout units) moves the view and stops following. */
	void PanBy(const FVector2f& Delta);
	/** A gamepad's ring in the page's middle, as UAcMapSurface's: every distance is in absolute pixels, Y down. */
	void MoveView(const FVector2D& Way);
	TOptional<FVector2D> FindPlace(const FVector2D& Way, double Least, const FVector2D& Within) const;
	bool IsPlayerInMiddle() const;
	/** Zoom by Steps keeping the landblock point under Anchor (offset from the surface centre) fixed. */
	void ZoomAbout(int32 Steps, const FVector2f& Anchor);

	/** One of the page's authored layers; null until loaded, or when it did not load (the page draws without it). */
	UTexture2D* GetPageArt(EAcDungeonPageArt Art) const;

	/** The dungeon's name, set in the page's title banner (the window passes the tab's title). */
	void SetTitle(const FText& InTitle) { Title = InTitle; }
	const FText& GetTitle() const { return Title; }

	/**
	 * ADR 0058 section 6: the personal markers in the shown area's landblock (the window's, from markers.json) and
	 * the one the editor shows. Each is drawn on its own level; a right click on a floor asks to place one there, a
	 * click on one selects it (on empty page, lets go), and a drag moves it to another floor of the level shown.
	 */
	void SetMarkers(const TArray<FAcMapMarkerRecord>& InMarkers, const FString& InSelectedId);
	FAcDungeonContextMenuEvent& OnContextMenuRequested() { return ContextMenuRequested; }
	FAcDungeonMarkerSelectedEvent& OnMarkerSelected() { return MarkerSelected; }
	FAcDungeonMarkerMovedEvent& OnMarkerMoved() { return MarkerMoved; }

	/** The page's pointer gestures (its Slate widget's), in its local units over a page Size across. */
	FVector2f ScreenToMetres(const FVector2f& Local, const FVector2f& Size) const;
	/** The marker drawn under Local (the last drawn wins), else an empty string. */
	FString FindMarkerAt(const FVector2f& Local, const FVector2f& Size) const;
	void HoverMarker(const FString& Id);
	const FString& GetHoveredMarker() const { return HoveredMarkerId; }
	/** The pointer rests at Local: a marker under it is hovered, else a landmark (its label shows), else nothing. */
	void HoverAt(const FVector2f& Local, const FVector2f& Size);
	/** The landmark hovered (its label shows): whether there is one, and its text. */
	bool GetHoveredLandmarkLabel(FString& OutLabel) const;
	/**
	 * The pointer left the page: nothing is hovered until it comes back. RefreshHover (the window's tick) tests the
	 * pointer's last place again, as the page moves under it (a pan, a zoom, following the player).
	 */
	void ClearHover();
	void RefreshHover();
	/** A held press moved the pointer to Local: RefreshHover tests that place (the press's own move hit-tests nothing). */
	void MoveHoverPointer(const FVector2f& Local, const FVector2f& Size);
	/** A landmark's symbol radius at Scale pixels to the metre (the page draws it, and the hover meets it). */
	static float GetLandmarkRadius(float Scale);
	/**
	 * A right click at Local (ScreenPosition on screen): the window's context menu for the player's marker there, or the
	 * floor of the level shown under it (a marker's place), or neither.
	 */
	void RequestContextMenu(const FVector2f& Local, const FVector2f& Size, const FVector2D& ScreenPosition);
	void RequestSelectMarker(const FString& Id);
	/** Starts dragging a marker grabbed at GrabbedAt (local units), which stays under the pointer as it moves. */
	void BeginMarkerDrag(const FString& Id, const FVector2f& GrabbedAt, const FVector2f& Size);
	void PreviewMarkerDrag(const FVector2f& Local, const FVector2f& Size);
	/** Ends a drag: committed on a floor, it asks the window to move the marker there. */
	void FinishMarkerDrag(bool bCommit);
	bool IsDraggingMarker() const { return !DraggedMarkerId.IsEmpty(); }
	/** Draws the hovered landmark's label (the page's paint calls it, after the landmarks). */
	void PaintLandmarkLabel(const FAcDungeonMapView& View, const FVector2f& Middle, const FVector2f& Center, float Scale,
		float Opacity, const FGeometry& Geometry, FSlateWindowElementList& OutDrawElements, int32 Layer) const;
	/** Draws the markers of the level shown (the page's paint calls it). */
	void PaintMarkers(const FAcDungeonMapView& View, int32 Shown, const FVector2f& Middle, const FVector2f& Center, float Scale,
		float Opacity, const FGeometry& Geometry, FSlateWindowElementList& OutDrawElements, int32 Layer) const;

	//~ UWidget
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	/** The landmarks drawn on the level shown: in or beside a known room. */
	void ForEachShownLandmark(const FAcDungeonMapView& View, TFunctionRef<void(const FAcDungeonLandmark&)> Visit) const;

	TWeakObjectPtr<UAcDungeonMapService> DungeonMaps;
	TSharedPtr<SAcDungeonMapSurface> SurfaceSlate;
	FSimpleMulticastDelegate ViewChanged;
	int32 ZoomStep = 3;
	bool bFollowPlayer = true;
	int32 ChosenLevel = INDEX_NONE;
	FVector2f PannedCenter{FVector2f::ZeroVector};
	TWeakPtr<const FAcDungeonMapArea, ESPMode::ThreadSafe> ShownArea;
	FAcDungeonRevealFade RevealFade;
	/** The area and level RevealFade follows (UAcDungeonMapService::GetAreaKey; MAX_uint64: none yet). */
	uint64 RevealFadeArea = MAX_uint64;
	int32 RevealFadeLevel = INDEX_NONE;
	FText Title;
	TArray<FAcMapMarkerRecord> Markers;
	FString SelectedMarkerId;
	FString HoveredMarkerId;
	FString DraggedMarkerId;
	/** The landmark hovered, by kind and place (its index may change as the record does); kind -1: none. */
	int32 HoveredLandmarkKind = INDEX_NONE;
	FVector HoveredLandmarkPosition{FVector::ZeroVector};
	/** Where the pointer last rested on the page, and the page's size then; bHoverPointer false once it left. */
	bool bHoverPointer = false;
	FVector2f HoverLocal{FVector2f::ZeroVector};
	FVector2f HoverSize{FVector2f::ZeroVector};
	/** Where a dragged marker is drawn, and the floor it would land on (0 off a floor: the drop does nothing). */
	FVector DraggedMarkerPosition{FVector::ZeroVector};
	uint16 DraggedMarkerCell = 0;
	/** The dragged marker's spot less the point grabbed, in metres (a pin is grabbed by its head, above its spot). */
	FVector2f DraggedMarkerGrabOffset{FVector2f::ZeroVector};
	FAcDungeonContextMenuEvent ContextMenuRequested;
	FAcDungeonMarkerSelectedEvent MarkerSelected;
	FAcDungeonMarkerMovedEvent MarkerMoved;
	/** Indexed by EAcDungeonPageArt. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTexture2D>> PageArt;
};
