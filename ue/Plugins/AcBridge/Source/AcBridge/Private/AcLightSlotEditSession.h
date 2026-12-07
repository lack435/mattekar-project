#pragma once

#include "AcPrefabLightService.h"
#include "AcPrefabLightSlotsDocument.h"
#include "AcSceneExposure.h"
#include "Containers/Ticker.h"
#include "Math/Color.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

class ACameraActor;
class AHUD;
class APlayerController;
class FJsonObject;
class SWidget;
class UAcBridgeInput;
class UAcWorldStreamer;
class UGameViewportClient;
class UMattekarCursorSubsystem;
class UStaticMeshComponent;
class UWorld;

/** What a left click does: select a slot, or place one of these kits. */
struct FAcLightSlotTool
{
	const TCHAR* Name = TEXT("");
	const TCHAR* Label = TEXT("");
	/** Serialized slot kind and, for a fixture, its setup; empty for selecting. */
	const TCHAR* Kind = TEXT("");
	const TCHAR* Setup = TEXT("");
	/** How far the slot's origin sits out from a wall, down from a ceiling and up from a floor or table
	 *  it mounts on (cm, along the surface's normal); negative where the kit does not mount. */
	double WallCm = NoMount;
	double CeilingCm = NoMount;
	double FloorCm = NoMount;
	/** A chandelier's chain as the slot writes it ("medium", "long", "extra-long"); empty for the short, retail one. */
	const TCHAR* Chain = TEXT("");

	static constexpr double NoMount = -1.0;
};

/** One undo step: the table before it, and the room and slot it was made on, so undoing a slot's
 *  move into another room returns the editor to the slot in its old room. */
struct FAcLightSlotUndo
{
	FString Text;
	uint32 RoomCell = 0;
	FString Slot;
};

/** One thing the editor draws: a slot, a light source the copy already has, or a prop in the way. */
struct FAcLightSlotMarker
{
	FVector World = FVector::ZeroVector;
	FString Label;
	FLinearColor Color = FLinearColor::White;
	bool bSelected = false;
	bool bSlot = false;
	/** A cell of the building: its room and cell number, at the cell's middle. */
	bool bCell = false;
};

/**
 * The in-PIE light slot editor (#2928). Opened in a play session, it takes over input like
 * creature review: a fly camera (right-drag, WASD/QE), a side panel and click-to-place. Every edit
 * changes the slot table in memory, swaps it in for the runtime (FAcPrefabLightTable::ReplaceShipped)
 * and regroups every built room, so each streamed copy previews it at once; Save writes the table
 * (Resources/Lighting/prefab_light_slots_v1.json) in its canonical layout. Closing with unsaved
 * edits returns the runtime to the saved table. Agents drive the same session through Control.
 */
class FAcLightSlotEditSession final : public TSharedFromThis<FAcLightSlotEditSession>
{
public:
	static TSharedRef<FAcLightSlotEditSession> Get();
	static TConstArrayView<FAcLightSlotTool> Tools();

	/** One action with its JSON arguments; returns the status JSON (or an error JSON). */
	FString Control(UWorld& World, const FString& Action, const FJsonObject& Args);

	bool Open(UWorld& World);
	void Close();
	bool IsOpen() const { return bSessionActive; }

	void SetTool(int32 ToolIndex);
	int32 GetTool() const { return ToolIndex; }
	/** A click along a world ray: select the nearest slot (select tool) or place the current kit. */
	void Click(const FVector& RayOrigin, const FVector& RayDirection);
	bool Select(const FString& SlotId);
	/** Start dragging the selected slot when the ray picks its marker (select tool); true when a drag began. */
	bool BeginDrag(const FVector& RayOrigin, const FVector& RayDirection);
	/** Slide the dragged slot onto the surface under the ray: a wall kit re-snaps to the wall it lands on
	 *  and turns to face out, and a surface in another room of the building takes the slot into that
	 *  room. The preview follows on the next tick. */
	void DragTo(const FVector& RayOrigin, const FVector& RayDirection);
	/** Finish the drag as one undoable move. */
	void EndDrag();
	bool IsDragging() const { return bDragging; }
	/** Move the selected slot onto the surface under the ray, as a drag ending there would. */
	bool Snap(const FVector& RayOrigin, const FVector& RayDirection);
	/** Move the selected slot by a prefab-local offset (cm) and turn it (degrees). */
	bool Nudge(const FVector& LocalDelta, double YawDelta);
	/** Nudge along the view: Right/Forward follow the camera on the floor plane, Up is vertical. */
	bool NudgeView(double Right, double Forward, double Up, double YawDelta);
	bool AdjustPriority(int32 Delta);
	bool ToggleRequired();
	bool DeleteSelected();
	bool AdjustMinimum(int32 Delta);
	/** Make the focused cell's shape a new room of its own; a dungeon cell's shape and finish (#3356). */
	bool NewRoom(const FString& Name);
	/** Add the focused cell's shape (a dungeon cell's shape and finish) to, or remove it from, the
	 *  room being edited. */
	bool AddFocusedCell();
	bool RemoveFocusedCell();
	/** The dungeon room's exposure profile (#3356): set either value, or clear both back to inherited. */
	bool SetExposure(TOptional<float> RangeEV, TOptional<float> BiasEV, bool bClear);
	bool Undo();
	bool Save();

	void SetLooking(bool bEnabled);
	void LookCamera(const FVector2D& Delta);
	void FlyCamera(const FVector& Axes, double DeltaSeconds);
	void ScaleCameraSpeed(double Factor);

	void GetMarkers(TArray<FAcLightSlotMarker>& OutMarkers) const;
	FString GetSummary() const;
	FString GetMessage() const { return Message; }
	bool IsDirty() const { return bDirty; }
	FString Status() const;
	APlayerController* GetController() const;

private:
	bool Tick(float DeltaTime);
	TSharedRef<SWidget> BuildWidget();
	UAcWorldStreamer* GetStreamer() const;
	const UAcPrefabLightService* GetService() const;
	/** The document room being edited (ActiveRoomCell's), or null. */
	FAcLightRoomEntry* ActiveRoom(FAcLightPrefabEntry** OutPrefab = nullptr);
	/** The document room the service has a cell's copy in (a ceiling cap matches many dungeon rooms'
	 *  finish cells; the copy says which), else by its shape; null when in none. */
	FAcLightRoomEntry* RoomForCell(uint32 FullCellId, FAcLightPrefabEntry** OutPrefab = nullptr);
	/** The table room of RoomForCell, as the runtime resolves it. */
	const FAcLightRoom* TableRoomForCell(uint32 FullCellId) const;
	/** Click or focus on a cell: it becomes the active room when it belongs to one. */
	void FocusOn(uint32 FullCellId);
	/** The automatic exposure the clicked cell settles on, and whether it is a dungeon's; false when none is clicked. */
	bool GetFocusExposure(AcSceneExposure::FCellExposure& OutExposure, bool& bOutDungeon) const;
	/** The clicked cell's in-world tag lines (#3450): its id and room size, and the range and bias its
	 *  meter settles on, each marked as the room's or inherited; empty when no cell is clicked. */
	FString GetFocusTag() const;
	FAcLightSlotEntry* SelectedEntry();
	/** Prefab-local space: the focused cell's shell frame (every cell of a building shares it). */
	bool GetPrefabFrame(FTransform& OutFrame) const;
	/** The table, room and selection now: what an undo step returns to. */
	FAcLightSlotUndo Snapshot() const { return {Document.Write(), ActiveRoomCell, SelectedSlot}; }
	/** Validate, swap in and regroup the edited document; the previous state goes on the undo stack. */
	bool Commit(const FAcLightSlotUndo& Previous, const FString& What);
	/** Mark every generated prefab the edit changed (against BeforeText) as hand-authored. */
	void AdoptEdits(const FString& BeforeText);
	bool ApplyText(const FString& Text, FString& OutError);
	bool Trace(const FVector& Origin, const FVector& Direction, struct FHitResult& OutHit) const;
	/** The slot whose light lies nearest the ray, within reach; empty if none. */
	FString PickSlot(const FVector& RayOrigin, const FVector& RayDirection) const;
	/** Where a slot of this kit mounts on the surface Hit (a wall, a ceiling, or a floor or table top),
	 *  prefab-local; false (and why, in Message) when the kit does not mount there. Yaw turns a slot on a
	 *  wall to face out from it. */
	bool MountOnSurface(const FAcLightSlotTool& Kit, const struct FHitResult& Hit, FVector& OutLocation, double& InOutYaw);
	/** Slot's position on the surface under the ray, mounted as its kit mounts, and the cell hit: a room
	 *  cell of the building being edited (false, and why, in Message, for any other surface). */
	bool PlaceOnSurface(const FAcLightSlotEntry& Slot, const FVector& RayOrigin, const FVector& RayDirection,
		FVector& OutLocation, double& OutYaw, uint32& OutCell);
	/** Put the selected slot at Location and Yaw in the room holding Cell, moving it there (its id kept,
	 *  made unique in that room) when Cell is in another room, which becomes the one being edited. */
	FAcLightSlotEntry* PlaceSelected(const FVector& Location, double Yaw, uint32 Cell);
	void DrawWorld() const;
	/** Outline every cell of the building being edited, coloured by its room. */
	void DrawCells() const;

	FAcPrefabLightSlotsDocument Document;
	FString SavedText;
	TArray<FAcLightSlotUndo> UndoStack;
	bool bDirty = false;
	/** The cell last clicked, and the last clicked cell that belongs to a room (the room being edited). */
	uint32 FocusCell = 0;
	uint32 ActiveRoomCell = 0;
	FString SelectedSlot;
	/** The table when the drag began; the drag's edits preview at most every AcLightSlotDragPreviewSeconds. */
	FAcLightSlotUndo DragStart;
	bool bDragging = false;
	bool bDragPending = false;
	double LastDragPreviewSeconds = 0.0;
	int32 ToolIndex = 0;
	FString Message;

	bool bSessionActive = false;
	TWeakObjectPtr<UWorld> EditWorld;
	TWeakObjectPtr<APlayerController> Controller;
	TWeakObjectPtr<UGameViewportClient> Viewport;
	TWeakObjectPtr<AActor> PreviousCamera;
	TWeakObjectPtr<ACameraActor> Camera;
	TWeakObjectPtr<AHUD> Hud;
	bool bOriginalShowHud = true;
	TWeakObjectPtr<UAcBridgeInput> InputOwner;
	TWeakObjectPtr<UMattekarCursorSubsystem> CursorOwner;
	TSharedPtr<SWidget> Widget;
	TWeakPtr<SWidget> PreviousFocus;
	FTSTicker::FDelegateHandle Ticker;
	FDelegateHandle WorldCleanup;
	FVector CameraPosition = FVector::ZeroVector;
	FRotator CameraRotation = FRotator::ZeroRotator;
	double CameraSpeed = 300.0;
};
