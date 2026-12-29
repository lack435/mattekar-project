#include "AcLightSlotEditSession.h"

#include "AcBridgeInput.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcLightSlotEdit.h"
#include "AcPrefabLightSlots.h"
#include "AcRetailLight.h"
#include "AcSceneExposure.h"
#include "AcUiFocusPolicy.h"
#include "AcUiZBands.h"
#include "AcWorldStreamer.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "CollisionQueryParams.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "DrawDebugHelpers.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/HitResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "MattekarCursorSubsystem.h"
#include "MattekarPlayerSettings.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Util/AcAtomicFile.h"
#include "Util/AcMeshCollision.h"
#include "Widgets/SWidget.h"

static const FName AcLightSlotEditOwner(TEXT("light.slot.edit"));
// A select click takes the slot whose light lies nearest the ray, within this distance (cm).
static constexpr double AcLightSlotPickReachCm = 60.0;
static constexpr int32 AcLightSlotTraceSteps = 16;
static constexpr double AcLightSlotTraceLengthCm = 20000.0;
// A drag regroups every streamed copy when it previews, so it previews at most this often.
static constexpr double AcLightSlotDragPreviewSeconds = 0.1;

static const FLinearColor AcSlotLitColor(0.25f, 1.0f, 0.35f);
static const FLinearColor AcSlotSuppressedColor(1.0f, 0.85f, 0.2f);
static const FLinearColor AcSlotBlockedColor(1.0f, 0.25f, 0.2f);
static const FLinearColor AcSlotIdleColor(0.65f, 0.65f, 0.7f);
static const FLinearColor AcLightSourceColor(1.0f, 0.55f, 0.1f);
// The building's cells: the room being edited, its other rooms, and cells in no room.
static const FLinearColor AcCellActiveColor(0.2f, 0.9f, 1.0f);
static const FLinearColor AcCellOtherColor(0.5f, 0.55f, 0.7f);
static const FLinearColor AcCellNoRoomColor(1.0f, 0.35f, 0.8f);
// A cell's outline is its bounds drawn this far inside, so neighbouring cells' outlines stay apart (cm).
static constexpr double AcCellOutlineInsetCm = 8.0;

TSharedRef<FAcLightSlotEditSession> FAcLightSlotEditSession::Get()
{
	static TSharedRef<FAcLightSlotEditSession> Session = MakeShared<FAcLightSlotEditSession>();
	return Session;
}

TConstArrayView<FAcLightSlotTool> FAcLightSlotEditSession::Tools()
{
	// Offsets come from the retail fixtures. A lantern hangs from a hook at its origin with its body
	// 56 cm below: about 30 cm off a wall on its bracket, hooked just under a ceiling, or stood on a
	// floor or table with its base on the top. The chandelier's origin sits about 180 cm under the
	// ceiling its chain reaches, and its medium and long chains (#4281) lower it by their plate's rise.
	// The torch kit is a wall sconce only.
	constexpr double No = FAcLightSlotTool::NoMount;
	static const FAcLightSlotTool Values[] = {
		{TEXT("select"), TEXT("Select")},
		{TEXT("torch"), TEXT("Torch"), TEXT("wall_torch"), TEXT(""), 0.0, No, No},
		{TEXT("lantern"), TEXT("Lantern"), TEXT("fixture"), TEXT("0x020001BD"), 30.0, 5.0, 56.0},
		{TEXT("iron-lantern"), TEXT("Iron lantern"), TEXT("fixture"), TEXT("0x020001BC"), 30.0, 5.0, 56.0},
		{TEXT("chandelier"), TEXT("Chandelier"), TEXT("fixture"), TEXT("0x02000081"), No,
			AcChandelierChain::CeilingDropCm(EAcChandelierChain::Short), No},
		{TEXT("chandelier-medium"), TEXT("Chandelier M"), TEXT("fixture"), TEXT("0x02000081"), No,
			AcChandelierChain::CeilingDropCm(EAcChandelierChain::Medium), No, TEXT("medium")},
		{TEXT("chandelier-long"), TEXT("Chandelier L"), TEXT("fixture"), TEXT("0x02000081"), No,
			AcChandelierChain::CeilingDropCm(EAcChandelierChain::Long), No, TEXT("long")},
		{TEXT("chandelier-extra-long"), TEXT("Chandelier XL"), TEXT("fixture"), TEXT("0x02000081"), No,
			AcChandelierChain::CeilingDropCm(EAcChandelierChain::ExtraLong), No, TEXT("extra-long")},
		{TEXT("oil-lamp"), TEXT("Tomb oil lamp"), TEXT("oil_lamp"), TEXT(""), 8.0, No, No},
	};
	return Values;
}

APlayerController* FAcLightSlotEditSession::GetController() const
{
	return Controller.Get();
}

UAcWorldStreamer* FAcLightSlotEditSession::GetStreamer() const
{
	UWorld* World = EditWorld.Get();
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
}

const UAcPrefabLightService* FAcLightSlotEditSession::GetService() const
{
	const UAcWorldStreamer* Streamer = GetStreamer();
	return Streamer ? Streamer->GetPrefabLightService() : nullptr;
}

bool FAcLightSlotEditSession::Open(UWorld& World)
{
	// Opening the session already editing this world keeps its edits: it only takes focus again.
	if (bSessionActive && EditWorld.Get() == &World)
	{
		if (Widget && FSlateApplication::IsInitialized()) { FSlateApplication::Get().SetKeyboardFocus(Widget); }
		return true;
	}
	Close();
	if (!GIsEditor)
	{
		Message = TEXT("The light slot editor runs in the editor's play session; it saves into the plugin's Resources.");
		return false;
	}
	EditWorld = &World;
	Controller = World.GetFirstPlayerController();
	Viewport = World.GetGameViewport();
	FString Error;
	if (!Controller.IsValid() || !Viewport.IsValid() || !FSlateApplication::IsInitialized() || !GetService() ||
		!FFileHelper::LoadFileToString(SavedText, *FAcPrefabLightTable::ShippedPath()) || !Document.Parse(SavedText, Error))
	{
		Message = Error.IsEmpty() ? TEXT("Start Play with the world streamed, then open the slot editor.") : Error;
		EditWorld.Reset(); Controller.Reset(); Viewport.Reset();
		return false;
	}
	bSessionActive = true;
	bDirty = false;
	bDragging = bDragPending = false;
	UndoStack.Reset();
	SelectedSlot.Reset();
	FocusCell = ActiveRoomCell = 0;
	ToolIndex = 0;
	PreviousCamera = Controller->GetViewTarget();
	Controller->GetPlayerViewPoint(CameraPosition, CameraRotation);
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	Camera = World.SpawnActor<ACameraActor>(Params);
	if (Camera.IsValid())
	{
		if (Controller->PlayerCameraManager)
		{
			Camera->GetCameraComponent()->SetFieldOfView(Controller->PlayerCameraManager->GetFOVAngle());
		}
		Camera->SetActorLocationAndRotation(CameraPosition, CameraRotation);
		Controller->SetViewTarget(Camera.Get());
	}
	Hud = Controller->GetHUD();
	if (Hud.IsValid()) { bOriginalShowHud = Hud->bShowHUD; Hud->bShowHUD = false; }
	PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
	Widget = BuildWidget();
	Viewport->AddViewportWidgetContent(Widget.ToSharedRef(), AcUiZBands::LightSlotEdit);
	AcUiFocusPolicy::RegisterKeyboardOwner(Widget.ToSharedRef());
	UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	InputOwner = Bridge ? Bridge->GetInputSource() : nullptr;
	if (UAcBridgeInput* Input = InputOwner.Get()) { Input->SetReviewInputBlocked(true); }
	UGameInstance* Game = World.GetGameInstance();
	CursorOwner = Game ? Game->GetSubsystem<UMattekarCursorSubsystem>() : nullptr;
	if (UMattekarCursorSubsystem* Cursor = CursorOwner.Get())
	{
		Cursor->SetRoleLease(AcLightSlotEditOwner, AC_CURSOR_ROLE_ARROW, 900, true);
		Cursor->SetVisibilityLease(AcLightSlotEditOwner, true, 900, true);
	}
	FInputModeUIOnly Mode;
	Mode.SetWidgetToFocus(Widget);
	Controller->SetInputMode(Mode);
	Viewport->SetMouseCaptureMode(EMouseCaptureMode::NoCapture);
	FSlateApplication::Get().ReleaseMouseCapture();
	FSlateApplication::Get().SetKeyboardFocus(Widget);
	Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(AsShared(), &FAcLightSlotEditSession::Tick));
	WorldCleanup = FWorldDelegates::OnWorldCleanup.AddLambda([Weak = AsWeak()](UWorld* CleaningWorld, bool, bool)
	{
		if (const auto Self = Weak.Pin(); Self && Self->EditWorld.Get() == CleaningWorld) { Self->Close(); }
	});
	if (const UAcPrefabLightService* Service = GetService()) { FocusOn(Service->FindCell(nullptr, CameraPosition)); }
	if (UAcWorldStreamer* Streamer = GetStreamer()) { Streamer->SetPrefabLightGhosts(true); }
	Message = TEXT("Click a wall to edit its room. Right-drag flies; edits preview live; Save writes the table.");
	return true;
}

void FAcLightSlotEditSession::Close()
{
	if (!bSessionActive) { return; }
	bSessionActive = false;
	// A drag in progress may have previewed a spot it has since left: restore the saved table.
	bDirty = bDirty || bDragging;
	bDragging = bDragPending = false;
	if (UAcWorldStreamer* Streamer = GetStreamer()) { Streamer->SetPrefabLightGhosts(false); }
	if (bDirty)
	{
		// Unsaved edits leave with the editor: the runtime goes back to the table on disk.
		FString Error;
		ApplyText(SavedText, Error);
		Message = TEXT("Closed without saving; the saved slot table is back in use.");
	}
	FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
	Ticker.Reset();
	FWorldDelegates::OnWorldCleanup.Remove(WorldCleanup);
	WorldCleanup.Reset();
	if (Widget) { AcUiFocusPolicy::UnregisterKeyboardOwner(Widget.ToSharedRef()); }
	if (Viewport.IsValid() && Widget) { Viewport->RemoveViewportWidgetContent(Widget.ToSharedRef()); }
	UAcBridgeInput* Input = InputOwner.Get();
	if (Input) { Input->SetReviewInputBlocked(false); }
	if (UMattekarCursorSubsystem* Cursor = CursorOwner.Get())
	{
		Cursor->ClearRoleLease(AcLightSlotEditOwner);
		Cursor->ClearVisibilityLease(AcLightSlotEditOwner);
	}
	if (Viewport.IsValid() && (!Input || !Input->IsModalInputBlocked()))
	{
		UAcBridgeInput::RestoreGameplayMouseCapture(*Viewport);
	}
	if (Controller.IsValid())
	{
		if (Camera.IsValid() && Controller->GetViewTarget() == Camera.Get() && PreviousCamera.IsValid())
		{
			Controller->SetViewTarget(PreviousCamera.Get());
		}
		if (!Input || !Input->IsModalInputBlocked())
		{
			Controller->SetInputMode(FInputModeGameAndUI());
			if (FSlateApplication::IsInitialized() && PreviousFocus.IsValid())
			{
				FSlateApplication::Get().SetKeyboardFocus(PreviousFocus.Pin());
			}
		}
	}
	if (Camera.IsValid()) { Camera->Destroy(); }
	if (Hud.IsValid()) { Hud->bShowHUD = bOriginalShowHud; }
	Hud.Reset(); Camera.Reset(); Controller.Reset(); PreviousCamera.Reset(); Viewport.Reset(); Widget.Reset();
	InputOwner.Reset(); CursorOwner.Reset(); EditWorld.Reset();
	bDirty = false;
}

bool FAcLightSlotEditSession::Tick(float DeltaTime)
{
	if (!Controller.IsValid() || !EditWorld.IsValid())
	{
		Close();
		return false;
	}
	if (Camera.IsValid()) { Camera->SetActorLocationAndRotation(CameraPosition, CameraRotation); }
	const double Now = FPlatformTime::Seconds();
	if (bDragPending && Now - LastDragPreviewSeconds >= AcLightSlotDragPreviewSeconds)
	{
		FString Error;
		if (!ApplyText(Document.Write(), Error)) { Message = FString::Printf(TEXT("Not applied: %s"), *Error); }
		bDragPending = false;
		LastDragPreviewSeconds = Now;
	}
	DrawWorld();
	return true;
}

void FAcLightSlotEditSession::SetLooking(bool bEnabled)
{
	if (UMattekarCursorSubsystem* Cursor = CursorOwner.Get())
	{
		Cursor->SetVisibilityLease(AcLightSlotEditOwner, !bEnabled, 900, true);
	}
}

void FAcLightSlotEditSession::LookCamera(const FVector2D& Delta)
{
	if (Delta.ContainsNaN()) { return; }
	CameraRotation.Yaw = FRotator::NormalizeAxis(CameraRotation.Yaw + Delta.X * 0.2);
	CameraRotation.Pitch = FMath::Clamp(CameraRotation.Pitch - Delta.Y * 0.2, -89.0, 89.0);
	CameraRotation.Roll = 0.0;
}

void FAcLightSlotEditSession::FlyCamera(const FVector& Axes, double DeltaSeconds)
{
	if (Axes.ContainsNaN() || !FMath::IsFinite(DeltaSeconds)) { return; }
	// Forward/strafe follow the view; Q/E always move vertically in world space.
	const FVector Direction = CameraRotation.RotateVector(FVector(Axes.X, Axes.Y, 0)) + FVector(0, 0, Axes.Z);
	CameraPosition += Direction.GetClampedToMaxSize(1.0) * CameraSpeed * FMath::Clamp(DeltaSeconds, 0.0, 0.1);
}

void FAcLightSlotEditSession::ScaleCameraSpeed(double Factor)
{
	CameraSpeed = FMath::Clamp(CameraSpeed * Factor, 25.0, 4000.0);
}

void FAcLightSlotEditSession::SetTool(int32 Index)
{
	if (Tools().IsValidIndex(Index)) { ToolIndex = Index; }
}

void FAcLightSlotEditSession::FocusOn(uint32 FullCellId)
{
	const UAcPrefabLightService* Service = GetService();
	if (!Service || FullCellId == 0) { return; }
	FocusCell = FullCellId;
	FAcPrefabLightRoomView View;
	if (Service->GetRoomView(FullCellId, View) || FAcPrefabLightTable::Shipped().FindRoom(Service->GetCellShape(FullCellId)))
	{
		ActiveRoomCell = FullCellId;
	}
}

FAcLightRoomEntry* FAcLightSlotEditSession::RoomForCell(uint32 FullCellId, FAcLightPrefabEntry** OutPrefab)
{
	const UAcPrefabLightService* Service = GetService();
	if (!Service || !FullCellId) { return nullptr; }
	FAcPrefabLightRoomView View;
	if (Service->GetRoomView(FullCellId, View))
	{
		if (const FAcLightRoom* Room = FAcPrefabLightTable::Shipped().GetRoom(View.RoomIndex))
		{
			return Document.FindRoom(Room->Prefab, Room->Name, OutPrefab);
		}
	}
	return Service->IsSurfaceCell(FullCellId) ? Document.FindRoomForShape(Service->GetCellShape(FullCellId), OutPrefab) : nullptr;
}

const FAcLightRoom* FAcLightSlotEditSession::TableRoomForCell(uint32 FullCellId) const
{
	const UAcPrefabLightService* Service = GetService();
	if (!Service || !FullCellId) { return nullptr; }
	FAcPrefabLightRoomView View;
	if (Service->GetRoomView(FullCellId, View)) { return FAcPrefabLightTable::Shipped().GetRoom(View.RoomIndex); }
	return Service->IsSurfaceCell(FullCellId) ? FAcPrefabLightTable::Shipped().FindRoom(Service->GetCellShape(FullCellId)) : nullptr;
}

FAcLightRoomEntry* FAcLightSlotEditSession::ActiveRoom(FAcLightPrefabEntry** OutPrefab)
{
	return RoomForCell(ActiveRoomCell, OutPrefab);
}

FAcLightSlotEntry* FAcLightSlotEditSession::SelectedEntry()
{
	FAcLightRoomEntry* Room = ActiveRoom();
	return Room ? Room->Slots.FindByPredicate([this](const FAcLightSlotEntry& Slot) { return Slot.Id == SelectedSlot; }) : nullptr;
}

bool FAcLightSlotEditSession::GetPrefabFrame(FTransform& OutFrame) const
{
	const UAcPrefabLightService* Service = GetService();
	// A dungeon room's slots stand in its anchor cell's frame, never another cell's (#3356): with the
	// anchor not built, nothing frame-dependent can be edited.
	FAcPrefabLightRoomView View;
	const UStaticMeshComponent* Shell = nullptr;
	if (Service && ActiveRoomCell && !Service->IsSurfaceCell(ActiveRoomCell))
	{
		Shell = Service->GetRoomView(ActiveRoomCell, View) ? View.Anchor.Get() : nullptr;
	}
	else if (Service)
	{
		Shell = Service->GetCellShell(ActiveRoomCell ? ActiveRoomCell : FocusCell);
	}
	if (!Shell) { return false; }
	OutFrame = Shell->GetComponentTransform();
	OutFrame.SetScale3D(FVector::OneVector);
	return true;
}

bool FAcLightSlotEditSession::ApplyText(const FString& Text, FString& OutError)
{
	FAcPrefabLightTable Table;
	if (!Table.LoadFromString(Text, OutError)) { return false; }
	FAcPrefabLightTable::ReplaceShipped(MoveTemp(Table));
	// The table is process-wide: every streamer keeps rooms by their index in it.
	UAcWorldStreamer::OnAnyPrefabLightTableChanged();
	return true;
}

void FAcLightSlotEditSession::AdoptEdits(const FString& BeforeText)
{
	// An edited generated family becomes hand-authored, so the interior light pass (#3091) keeps it.
	FAcPrefabLightSlotsDocument Before;
	FString Ignored;
	if (Before.Parse(BeforeText, Ignored)) { Document.AdoptEditedPrefabs(Before); }
}

bool FAcLightSlotEditSession::Commit(const FAcLightSlotUndo& Previous, const FString& What)
{
	// A drag still held goes on the undo stack first, so history stays in order.
	EndDrag();
	AdoptEdits(Previous.Text);
	const FString Text = Document.Write();
	FString Error;
	if (!ApplyText(Text, Error))
	{
		FString Ignored;
		Document.Parse(Previous.Text, Ignored);
		Message = FString::Printf(TEXT("Not applied: %s"), *Error);
		return false;
	}
	UndoStack.Add(Previous);
	bDirty = Text != SavedText;
	Message = What;
	if (!SelectedEntry()) { SelectedSlot.Reset(); }
	return true;
}

bool FAcLightSlotEditSession::Undo()
{
	EndDrag();
	if (UndoStack.IsEmpty()) { Message = TEXT("Nothing to undo."); return false; }
	const FAcLightSlotUndo Step = UndoStack.Pop();
	const FString& Previous = Step.Text;
	FString Error;
	if (!Document.Parse(Previous, Error) || !ApplyText(Previous, Error)) { Message = Error; return false; }
	bDirty = Previous != SavedText;
	Message = TEXT("Undone.");
	// Back to the room and slot the step was made on (a slot dragged into another room returns home).
	if (Step.RoomCell)
	{
		FocusCell = ActiveRoomCell = Step.RoomCell;
		SelectedSlot = Step.Slot;
	}
	if (!SelectedEntry()) { SelectedSlot.Reset(); }
	return true;
}

bool FAcLightSlotEditSession::Save()
{
	const FString Text = Document.Write();
	const FString Path = FAcPrefabLightTable::ShippedPath();
	FTCHARToUTF8 Utf8(*Text);
	if (Path.IsEmpty() || AcUtil::AcWriteFileAtomically(Path, TArrayView<const uint8>(
		reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length())) != AcUtil::EAcAtomicWriteResult::Written)
	{
		Message = FString::Printf(TEXT("Could not write %s"), *Path);
		return false;
	}
	SavedText = Text;
	bDirty = false;
	Message = FString::Printf(TEXT("Saved %s"), *FPaths::ConvertRelativePathToFull(Path));
	UE_LOG(LogAcBridge, Display, TEXT("Light slot editor saved %s"), *Path);
	return true;
}

bool FAcLightSlotEditSession::Trace(const FVector& Origin, const FVector& Direction, FHitResult& OutHit) const
{
	const UWorld* World = EditWorld.Get();
	if (!World) { return false; }
	const FVector Unit = Direction.GetSafeNormal();
	const FVector End = Origin + Unit * AcLightSlotTraceLengthCm;
	FCollisionQueryParams Query(SCENE_QUERY_STAT(AcLightSlotEditTrace), true);
	FVector From = Origin;
	// EnvCell portal faces are render-only on the camera channel: walk past them, as the follow camera does.
	for (int32 Step = 0; Step < AcLightSlotTraceSteps; ++Step)
	{
		if (FVector::DotProduct(End - From, Unit) <= 0.0 || !World->LineTraceSingleByChannel(OutHit, From, End, ECC_Camera, Query))
		{
			return false;
		}
		if (AcUtil::IsOpaqueCameraBlocker(OutHit)) { return true; }
		From = OutHit.Location + Unit;
	}
	return false;
}

void FAcLightSlotEditSession::Click(const FVector& RayOrigin, const FVector& RayDirection)
{
	const UAcPrefabLightService* Service = GetService();
	if (!Service) { return; }
	const FAcLightSlotTool& Tool = Tools()[ToolIndex];
	FHitResult Hit;
	const bool bHit = Trace(RayOrigin, RayDirection, Hit);
	if (FCString::Strlen(Tool.Kind) == 0)
	{
		const FString Picked = PickSlot(RayOrigin, RayDirection);
		if (!Picked.IsEmpty()) { Select(Picked); return; }
		// A miss keeps the previous focus: say so, rather than report that cell's membership as the click's.
		if (!bHit) { Message = TEXT("Nothing under the cursor."); return; }
		const uint32 Cell = Service->FindCell(Hit.GetComponent(), Hit.ImpactPoint);
		if (!Cell) { Message = TEXT("Click inside a building room."); return; }
		FocusOn(Cell);
		Message = ActiveRoomCell && ActiveRoomCell == FocusCell ? FString::Printf(TEXT("Editing %s."), *GetSummary())
			: TEXT("That cell belongs to no room yet: New room makes one.");
		return;
	}
	if (!bHit) { Message = TEXT("Nothing under the cursor."); return; }
	const uint32 Cell = Service->FindCell(Hit.GetComponent(), Hit.ImpactPoint);
	if (!Cell) { Message = TEXT("Click inside a building room."); return; }
	FocusOn(Cell);
	FAcLightRoomEntry* Room = ActiveRoom();
	if (!Room || ActiveRoomCell != Cell)
	{
		Message = FString::Printf(TEXT("Cell 0x%08X (shape 0x%08X) is in no room: New room, or Add cell to the room being edited."),
			Cell, Service->GetCellShape(Cell));
		return;
	}
	FAcLightSlotEntry Slot;
	if (!MountOnSurface(Tool, Hit, Slot.Location, Slot.Yaw)) { return; }
	const FAcLightSlotUndo Previous = Snapshot();
	Slot.Id = FAcPrefabLightSlotsDocument::UniqueSlotId(*Room, Tool.Name);
	Slot.Kind = Tool.Kind;
	Slot.Setup = Tool.Setup;
	Slot.Chain = Tool.Chain;
	for (const FAcLightSlotEntry& Other : Room->Slots) { Slot.Priority = FMath::Max(Slot.Priority, Other.Priority + 1); }
	Room->Slots.Add(Slot);
	SelectedSlot = Slot.Id;
	Commit(Previous, FString::Printf(TEXT("Placed %s."), *Slot.Id));
}

FString FAcLightSlotEditSession::PickSlot(const FVector& RayOrigin, const FVector& RayDirection) const
{
	TArray<FAcLightSlotMarker> Markers;
	GetMarkers(Markers);
	const FVector Unit = RayDirection.GetSafeNormal();
	double Best = AcLightSlotPickReachCm;
	FString BestId;
	for (const FAcLightSlotMarker& Marker : Markers)
	{
		const double Along = FVector::DotProduct(Marker.World - RayOrigin, Unit);
		const double Distance = FVector::Dist(Marker.World, RayOrigin + Unit * Along);
		if (Marker.bSlot && Along > 0.0 && Distance < Best) { Best = Distance; BestId = Marker.Label; }
	}
	return BestId;
}

bool FAcLightSlotEditSession::MountOnSurface(const FAcLightSlotTool& Kit, const FHitResult& Hit, FVector& OutLocation,
	double& InOutYaw)
{
	FTransform Frame;
	if (!GetPrefabFrame(Frame)) { return false; }
	const FVector Point = Frame.InverseTransformPosition(Hit.ImpactPoint);
	const FVector Normal = Frame.InverseTransformVectorNoScale(Hit.ImpactNormal).GetSafeNormal();
	const bool bWall = FMath::Abs(Normal.Z) <= 0.5;
	const double Offset = bWall ? Kit.WallCm : Normal.Z < 0.0 ? Kit.CeilingCm : Kit.FloorCm;
	if (Offset < 0.0)
	{
		TArray<FString> Surfaces;
		if (Kit.WallCm >= 0.0) { Surfaces.Add(TEXT("a wall")); }
		if (Kit.CeilingCm >= 0.0) { Surfaces.Add(TEXT("a ceiling")); }
		if (Kit.FloorCm >= 0.0) { Surfaces.Add(TEXT("a floor or table")); }
		Message = FString::Printf(TEXT("This kit mounts on %s."), *FString::Join(Surfaces, TEXT(" or ")));
		return false;
	}
	// A kit hung from a ceiling hangs straight down: off a pitched ceiling's normal, a long chandelier's chain
	// (#4281) slid a metre sideways and its plate missed the ceiling.
	const bool bCeiling = !bWall && Normal.Z < 0.0;
	OutLocation = Point + (bCeiling ? FVector::DownVector : Normal) * Offset;
	// On a wall the slot turns to face out (the torch kit stands out along local +Y); elsewhere it keeps
	// its yaw. Whole degrees: a wall a hair off its axis should not leave a torch at 0.3.
	if (bWall) { InOutYaw = FMath::RoundToDouble(FMath::RadiansToDegrees(FMath::Atan2(Normal.Y, Normal.X)) - 90.0); }
	return true;
}

bool FAcLightSlotEditSession::PlaceOnSurface(const FAcLightSlotEntry& Slot, const FVector& RayOrigin,
	const FVector& RayDirection, FVector& OutLocation, double& OutYaw, uint32& OutCell)
{
	const UAcPrefabLightService* Service = GetService();
	FAcLightPrefabEntry* Prefab = nullptr;
	FHitResult Hit;
	if (!Service || !ActiveRoom(&Prefab) || !Trace(RayOrigin, RayDirection, Hit)) { Message = TEXT("Nothing under the cursor."); return false; }
	const uint32 Cell = Service->FindCell(Hit.GetComponent(), Hit.ImpactPoint);
	const UStaticMeshComponent* Shell = Service->GetCellShell(Cell);
	const UStaticMeshComponent* Edited = Service->GetCellShell(ActiveRoomCell);
	FAcPrefabLightRoomView View;
	// The cells of one building copy share its frame: another copy (or another building) is not this
	// one. A dungeon room's copy is its own cells, each in its own frame (#3356).
	const bool bInside = Service->IsSurfaceCell(ActiveRoomCell)
		? Shell && Edited && Shell->GetComponentLocation().Equals(Edited->GetComponentLocation(), 10.0)
		: Service->GetRoomView(ActiveRoomCell, View) && View.Cells.Contains(Cell);
	if (!bInside)
	{
		Message = TEXT("Keep the slot inside the building or room being edited.");
		return false;
	}
	FAcLightPrefabEntry* HitPrefab = nullptr;
	if (!RoomForCell(Cell, &HitPrefab) || HitPrefab != Prefab)
	{
		Message = FString::Printf(TEXT("Cell 0x%08X is in no room: Add cell puts it in one."), Cell);
		return false;
	}
	OutCell = Cell;
	// A slot mounts as the kit that placed it; a fixture no kit places takes any surface as it is.
	FAcLightSlotTool Kit{TEXT(""), TEXT(""), *Slot.Kind, *Slot.Setup, 0.0, 0.0, 0.0};
	for (const FAcLightSlotTool& Tool : Tools())
	{
		if (Slot.Kind == Tool.Kind && Slot.Setup.Equals(Tool.Setup, ESearchCase::IgnoreCase) && Slot.Chain == Tool.Chain)
		{
			Kit = Tool;
		}
	}
	OutYaw = Slot.Yaw;
	return MountOnSurface(Kit, Hit, OutLocation, OutYaw);
}

bool FAcLightSlotEditSession::BeginDrag(const FVector& RayOrigin, const FVector& RayDirection)
{
	if (ToolIndex != 0 || SelectedSlot.IsEmpty() || !SelectedEntry() || PickSlot(RayOrigin, RayDirection) != SelectedSlot)
	{
		return false;
	}
	DragStart = Snapshot();
	bDragging = true;
	bDragPending = false;
	return true;
}

FAcLightSlotEntry* FAcLightSlotEditSession::PlaceSelected(const FVector& Location, double Yaw, uint32 Cell)
{
	FAcLightRoomEntry* From = ActiveRoom();
	FAcLightRoomEntry* To = RoomForCell(Cell);
	// A dungeon room's location is in its own anchor's frame: a slot dragged into another room's copy
	// would land in the wrong frame, so it stays in its room.
	if (To != From && From && (!From->FinishCells.IsEmpty() || (To && !To->FinishCells.IsEmpty()))) { return nullptr; }
	const int32 Index = From ? From->Slots.IndexOfByPredicate([this](const FAcLightSlotEntry& Slot) { return Slot.Id == SelectedSlot; })
		: INDEX_NONE;
	if (!To || Index == INDEX_NONE) { return nullptr; }
	FAcLightSlotEntry Slot = From->Slots[Index];
	Slot.Location = Location;
	Slot.Yaw = Yaw;
	if (To == From)
	{
		From->Slots[Index] = Slot;
		return &From->Slots[Index];
	}
	From->Slots.RemoveAt(Index);
	Slot.Id = FAcPrefabLightSlotsDocument::UniqueSlotId(*To, Slot.Id);
	SelectedSlot = Slot.Id;
	FocusCell = ActiveRoomCell = Cell;
	return &To->Slots.Add_GetRef(Slot);
}

void FAcLightSlotEditSession::DragTo(const FVector& RayOrigin, const FVector& RayDirection)
{
	const FAcLightSlotEntry* Slot = bDragging ? SelectedEntry() : nullptr;
	const FAcLightRoomEntry* From = ActiveRoom();
	FVector Location = FVector::ZeroVector;
	double Yaw = 0.0;
	uint32 Cell = 0;
	if (!Slot || !PlaceOnSurface(*Slot, RayOrigin, RayDirection, Location, Yaw, Cell)) { return; }
	const UAcPrefabLightService* Service = GetService();
	const bool bSameRoom = Service && RoomForCell(Cell) == From;
	if (bSameRoom && Location.Equals(Slot->Location, 0.5) && Yaw == Slot->Yaw) { return; }
	const FAcLightSlotEntry* Placed = PlaceSelected(Location, Yaw, Cell);
	const FAcLightRoomEntry* Room = ActiveRoom();
	if (!Placed || !Room) { return; }
	bDragPending = true;
	Message = FString::Printf(TEXT("Dragging %s in %s: [%.1f, %.1f, %.1f], yaw %.0f."), *Placed->Id, *Room->Name,
		Location.X, Location.Y, Location.Z, Yaw);
}

void FAcLightSlotEditSession::EndDrag()
{
	if (!bDragging) { return; }
	bDragging = bDragPending = false;
	AdoptEdits(DragStart.Text);
	const FString Text = Document.Write();
	if (Text == DragStart.Text) { return; }
	FString Error;
	if (!ApplyText(Text, Error))
	{
		FString Ignored;
		Document.Parse(DragStart.Text, Ignored);
		ApplyText(DragStart.Text, Ignored);
		Message = FString::Printf(TEXT("Not applied: %s"), *Error);
		return;
	}
	UndoStack.Add(DragStart);
	bDirty = Text != SavedText;
	const FAcLightSlotEntry* Slot = SelectedEntry();
	const FAcLightRoomEntry* Room = ActiveRoom();
	if (Slot && Room)
	{
		Message = FString::Printf(TEXT("Moved %s to %s [%.1f, %.1f, %.1f], yaw %.0f."), *Slot->Id, *Room->Name,
			Slot->Location.X, Slot->Location.Y, Slot->Location.Z, Slot->Yaw);
	}
}

bool FAcLightSlotEditSession::Snap(const FVector& RayOrigin, const FVector& RayDirection)
{
	const FAcLightSlotEntry* Slot = SelectedEntry();
	if (!Slot) { Message = TEXT("Select a slot first."); return false; }
	FVector Location = FVector::ZeroVector;
	double Yaw = 0.0;
	uint32 Cell = 0;
	if (!PlaceOnSurface(*Slot, RayOrigin, RayDirection, Location, Yaw, Cell)) { return false; }
	const FAcLightSlotUndo Previous = Snapshot();
	const FAcLightSlotEntry* Placed = PlaceSelected(Location, Yaw, Cell);
	const FAcLightRoomEntry* Room = ActiveRoom();
	if (!Placed || !Room) { return false; }
	return Commit(Previous, FString::Printf(TEXT("Moved %s to %s [%.1f, %.1f, %.1f], yaw %.0f."), *Placed->Id,
		*Room->Name, Location.X, Location.Y, Location.Z, Yaw));
}

bool FAcLightSlotEditSession::Select(const FString& SlotId)
{
	FAcLightRoomEntry* Room = ActiveRoom();
	if (!Room || !Room->Slots.ContainsByPredicate([&SlotId](const FAcLightSlotEntry& Slot) { return Slot.Id == SlotId; }))
	{
		Message = FString::Printf(TEXT("No slot %s in the room being edited."), *SlotId);
		return false;
	}
	SelectedSlot = SlotId;
	Message = FString::Printf(TEXT("Selected %s."), *SlotId);
	return true;
}

bool FAcLightSlotEditSession::Nudge(const FVector& LocalDelta, double YawDelta)
{
	const FAcLightSlotUndo Previous = Snapshot();
	FAcLightSlotEntry* Slot = SelectedEntry();
	if (!Slot) { Message = TEXT("Select a slot first."); return false; }
	Slot->Location += LocalDelta;
	Slot->Yaw = FRotator::NormalizeAxis(Slot->Yaw + YawDelta);
	return Commit(Previous, FString::Printf(TEXT("Moved %s to [%.1f, %.1f, %.1f], yaw %.0f."), *Slot->Id,
		Slot->Location.X, Slot->Location.Y, Slot->Location.Z, Slot->Yaw));
}

bool FAcLightSlotEditSession::NudgeView(double Right, double Forward, double Up, double YawDelta)
{
	FTransform Frame;
	if (!GetPrefabFrame(Frame)) { return false; }
	const FRotator Heading(0.0, CameraRotation.Yaw, 0.0);
	const FVector World = Heading.RotateVector(FVector(Forward, Right, 0.0)) + FVector(0.0, 0.0, Up);
	const FVector Local = Frame.InverseTransformVectorNoScale(World);
	// Keep a keyboard nudge on one prefab axis, so a slot moves along its wall rather than off it.
	const int32 Axis = Local.GetAbs().GetMax() == FMath::Abs(Local.X) ? 0 : Local.GetAbs().GetMax() == FMath::Abs(Local.Y) ? 1 : 2;
	FVector Snapped = FVector::ZeroVector;
	Snapped[Axis] = FMath::Sign(Local[Axis]) * Local.Size();
	return Nudge(Snapped, YawDelta);
}

bool FAcLightSlotEditSession::AdjustPriority(int32 Delta)
{
	const FAcLightSlotUndo Previous = Snapshot();
	FAcLightSlotEntry* Slot = SelectedEntry();
	if (!Slot) { Message = TEXT("Select a slot first."); return false; }
	Slot->Priority = FMath::Max(0, Slot->Priority + Delta);
	return Commit(Previous, FString::Printf(TEXT("%s priority %d."), *Slot->Id, Slot->Priority));
}

bool FAcLightSlotEditSession::ToggleRequired()
{
	const FAcLightSlotUndo Previous = Snapshot();
	FAcLightSlotEntry* Slot = SelectedEntry();
	if (!Slot) { Message = TEXT("Select a slot first."); return false; }
	Slot->bRequired = !Slot->bRequired;
	return Commit(Previous, FString::Printf(TEXT("%s %s."), *Slot->Id, Slot->bRequired ? TEXT("required") : TEXT("follows the count")));
}

bool FAcLightSlotEditSession::DeleteSelected()
{
	const FAcLightSlotUndo Previous = Snapshot();
	FAcLightRoomEntry* Room = ActiveRoom();
	const int32 Removed = Room ? Room->Slots.RemoveAll([this](const FAcLightSlotEntry& Slot) { return Slot.Id == SelectedSlot; }) : 0;
	if (Removed == 0) { Message = TEXT("Select a slot first."); return false; }
	const FString Id = SelectedSlot;
	SelectedSlot.Reset();
	return Commit(Previous, FString::Printf(TEXT("Deleted %s."), *Id));
}

bool FAcLightSlotEditSession::AdjustMinimum(int32 Delta)
{
	const FAcLightSlotUndo Previous = Snapshot();
	FAcLightRoomEntry* Room = ActiveRoom();
	if (!Room) { Message = TEXT("Click a room first."); return false; }
	Room->Minimum = FMath::Max(0, Room->Minimum + Delta);
	return Commit(Previous, FString::Printf(TEXT("%s needs %d lights."), *Room->Name, Room->Minimum));
}

bool FAcLightSlotEditSession::NewRoom(const FString& Name)
{
	const UAcPrefabLightService* Service = GetService();
	const uint32 Shape = Service ? Service->GetCellShape(FocusCell) : 0;
	if (!Shape) { Message = TEXT("Click the cell the new room starts from."); return false; }
	const bool bDungeon = !Service->IsSurfaceCell(FocusCell);
	if (RoomForCell(FocusCell) || (!bDungeon && Document.FindRoomForShape(Shape)))
	{
		Message = TEXT("That cell already belongs to a room.");
		return false;
	}
	const FAcLightSlotUndo Previous = Snapshot();
	// A prefab owns a room family (EnvironmentId): a new room joins the prefab already holding that family.
	// A dungeon room is keyed by shape and finish (#3356), so its family is only a name.
	FString PrefabName = bDungeon ? FString::Printf(TEXT("dungeon-%04X"), Shape >> 16) : FString::Printf(TEXT("family-%04X"), Shape >> 16);
	for (const FAcLightPrefabEntry& Prefab : Document.Prefabs)
	{
		for (const FAcLightRoomEntry& Room : Prefab.Rooms)
		{
			for (const FString& Cell : Room.Cells)
			{
				if (!bDungeon && (FCString::Strtoui64(*Cell.RightChop(2), nullptr, 16) >> 16) == (Shape >> 16)) { PrefabName = Prefab.Name; }
			}
		}
	}
	FAcLightPrefabEntry& Prefab = Document.FindOrAddPrefab(PrefabName);
	const FString RoomName = Name.IsEmpty() ? FString::Printf(TEXT("room-%04X"), Shape & 0xFFFF) : Name;
	if (Prefab.Rooms.ContainsByPredicate([&RoomName](const FAcLightRoomEntry& Other) { return Other.Name == RoomName; }))
	{
		FString Ignored;
		Document.Parse(Previous.Text, Ignored);
		Message = FString::Printf(TEXT("%s already has a room %s."), *PrefabName, *RoomName);
		return false;
	}
	FAcLightRoomEntry& Room = Prefab.Rooms.AddDefaulted_GetRef();
	Room.Name = RoomName;
	if (bDungeon)
	{
		// Every surface the cell carries: the strictest finish, which no other tileset of the shape
		// matches. Relax it in the table where a room design's copies differ in a trim surface.
		FAcLightRoomFinishCell& Finish = Room.FinishCells.AddDefaulted_GetRef();
		Finish.ShapeKey = Shape;
		Finish.Surfaces = TArray<uint32>(Service->GetCellSurfaces(FocusCell));
	}
	else
	{
		Room.Cells.Add(FAcPrefabLightSlotsDocument::ShapeText(Shape));
	}
	Room.Minimum = 1;
	const FString What = FString::Printf(TEXT("New room %s/%s."), *PrefabName, *Room.Name);
	if (!Commit(Previous, What)) { return false; }
	ActiveRoomCell = FocusCell;
	SelectedSlot.Reset();
	return true;
}

bool FAcLightSlotEditSession::AddFocusedCell()
{
	const UAcPrefabLightService* Service = GetService();
	const uint32 Shape = Service ? Service->GetCellShape(FocusCell) : 0;
	const FAcLightSlotUndo Previous = Snapshot();
	FAcLightRoomEntry* Room = ActiveRoom();
	if (!Room || !Shape) { Message = TEXT("Edit a room, then click the cell to add."); return false; }
	if (Room->FinishCells.IsEmpty() != Service->IsSurfaceCell(FocusCell))
	{
		Message = TEXT("A building room takes building cells, a dungeon room dungeon cells.");
		return false;
	}
	if (Room->FinishCells.IsEmpty())
	{
		if (Document.FindRoomForShape(Shape)) { Message = TEXT("That cell already belongs to a room."); return false; }
		Room->Cells.Add(FAcPrefabLightSlotsDocument::ShapeText(Shape));
		return Commit(Previous, FString::Printf(TEXT("Added shape 0x%08X to %s."), Shape, *Room->Name));
	}
	const TConstArrayView<uint32> Surfaces = Service->GetCellSurfaces(FocusCell);
	if (RoomForCell(FocusCell) || Room->FinishCells.ContainsByPredicate([Shape, Surfaces](const FAcLightRoomFinishCell& Finish)
		{ return Finish.Matches(Shape, Surfaces); }))
	{
		Message = TEXT("That cell already belongs to a room.");
		return false;
	}
	FAcLightRoomFinishCell& Finish = Room->FinishCells.AddDefaulted_GetRef();
	Finish.ShapeKey = Shape;
	Finish.Surfaces = TArray<uint32>(Surfaces);
	const FString Name = Room->Name;
	if (!Commit(Previous, FString::Printf(TEXT("Added shape 0x%08X and its finish to %s."), Shape, *Name))) { return false; }
	// A copy holds a match for every finish cell through portals: one the room cannot reach dissolves it.
	FAcPrefabLightRoomView View;
	if (!Service->GetRoomView(ActiveRoomCell, View) || !View.Cells.Contains(FocusCell))
	{
		Undo();
		Message = FString::Printf(TEXT("0x%08X is not joined to %s through a portal, so it cannot be part of it."), FocusCell, *Name);
		return false;
	}
	return true;
}

bool FAcLightSlotEditSession::RemoveFocusedCell()
{
	const UAcPrefabLightService* Service = GetService();
	const uint32 Shape = Service ? Service->GetCellShape(FocusCell) : 0;
	const FAcLightSlotUndo Previous = Snapshot();
	FAcLightPrefabEntry* Prefab = nullptr;
	FAcLightRoomEntry* Room = Shape ? RoomForCell(FocusCell, &Prefab) : nullptr;
	if (!Room) { Message = TEXT("Click a cell of the room first."); return false; }
	const FString Text = FAcPrefabLightSlotsDocument::ShapeText(Shape);
	FString What = FString::Printf(TEXT("Removed shape %s from %s."), *Text, *Room->Name);
	if (!Room->FinishCells.IsEmpty())
	{
		const TConstArrayView<uint32> Surfaces = Service->GetCellSurfaces(FocusCell);
		const int32 Index = Room->FinishCells.IndexOfByPredicate([Shape, Surfaces](const FAcLightRoomFinishCell& Finish)
			{ return Finish.Matches(Shape, Surfaces); });
		// The slots stand in the anchor's frame: it goes last, with the room.
		if (Index == 0 && Room->FinishCells.Num() > 1)
		{
			Message = TEXT("That is the room's anchor, whose frame its slots use: remove its other cells first.");
			return false;
		}
		if (Index != INDEX_NONE) { Room->FinishCells.RemoveAt(Index); }
	}
	else
	{
		Room->Cells.RemoveAll([&Text](const FString& Cell) { return Cell.Equals(Text, ESearchCase::IgnoreCase); });
	}
	if (Room->Cells.IsEmpty() && Room->FinishCells.IsEmpty())
	{
		What = FString::Printf(TEXT("Removed room %s (its last cell)."), *Room->Name);
		Prefab->Rooms.RemoveAll([Room](const FAcLightRoomEntry& Entry) { return &Entry == Room; });
	}
	if (ActiveRoomCell == FocusCell) { ActiveRoomCell = 0; }
	return Commit(Previous, What);
}

bool FAcLightSlotEditSession::SetExposure(TOptional<float> RangeEV, TOptional<float> BiasEV, bool bClear)
{
	const FAcLightSlotUndo Previous = Snapshot();
	FAcLightRoomEntry* Room = ActiveRoom();
	if (!Room || Room->FinishCells.IsEmpty())
	{
		Message = TEXT("Edit a dungeon room first: only a dungeon room takes an exposure profile.");
		return false;
	}
	if (bClear) { Room->Exposure = FAcRoomExposure(); }
	if (RangeEV.IsSet()) { Room->Exposure.RangeEV = FMath::Clamp(*RangeEV, 0.0f, 4.0f); }
	if (BiasEV.IsSet()) { Room->Exposure.BiasEV = FMath::Clamp(*BiasEV, -4.0f, 4.0f); }
	return Commit(Previous, Room->Exposure.IsSet()
		? FString::Printf(TEXT("%s exposure: range %s, bias %s."), *Room->Name,
			Room->Exposure.RangeEV.IsSet() ? *FString::SanitizeFloat(*Room->Exposure.RangeEV) : TEXT("inherited"),
			Room->Exposure.BiasEV.IsSet() ? *FString::SanitizeFloat(*Room->Exposure.BiasEV) : TEXT("inherited"))
		: FString::Printf(TEXT("%s exposure inherits the dungeon's."), *Room->Name));
}

void FAcLightSlotEditSession::GetMarkers(TArray<FAcLightSlotMarker>& OutMarkers) const
{
	const UAcPrefabLightService* Service = GetService();
	const uint32 Building = ActiveRoomCell ? ActiveRoomCell : FocusCell;
	TArray<uint32> Cells;
	if (Service && Building) { Service->GetBuildingCells(Building, Cells); }
	// A clicked dungeon cell outside the edited room's copy still carries its tag.
	if (Service && FocusCell) { Cells.AddUnique(FocusCell); }
	const FAcLightRoom* Active = TableRoomForCell(ActiveRoomCell);
	for (const uint32 Cell : Cells)
	{
		const UStaticMeshComponent* Shell = Service->GetCellShell(Cell);
		const UStaticMesh* Mesh = Shell ? Shell->GetStaticMesh() : nullptr;
		if (!Mesh) { continue; }
		const uint32 Shape = Service->GetCellShape(Cell);
		const FAcLightRoom* Room = TableRoomForCell(Cell);
		const FBox Box = Mesh->GetBoundingBox();
		FAcLightSlotMarker& Marker = OutMarkers.AddDefaulted_GetRef();
		Marker.World = Shell->GetComponentTransform().TransformPosition(FVector(Box.GetCenter().X, Box.GetCenter().Y, Box.Min.Z + 100.0));
		Marker.Label = FString::Printf(TEXT("%s %02X"), Room ? *Room->Name : TEXT("no room"), Shape & 0xFF);
		// The clicked cell's tag carries what its meter settles on (#3450), so it reads in place.
		if (Cell == FocusCell)
		{
			if (const FString Tag = GetFocusTag(); !Tag.IsEmpty()) { Marker.Label += TEXT("\n") + Tag; }
		}
		Marker.Color = !Room ? AcCellNoRoomColor : Room == Active ? AcCellActiveColor : AcCellOtherColor;
		Marker.bSelected = Cell == FocusCell;
		Marker.bCell = true;
	}
	FAcPrefabLightRoomView View;
	FTransform Frame;
	if (!Service || !ActiveRoomCell || !Service->GetRoomView(ActiveRoomCell, View) || !GetPrefabFrame(Frame)) { return; }
	const FAcLightRoom* Room = FAcPrefabLightTable::Shipped().GetRoom(View.RoomIndex);
	if (!Room) { return; }
	for (int32 Index = 0; Index < Room->Slots.Num(); ++Index)
	{
		const FAcLightSlot& Slot = Room->Slots[Index];
		const EAcLightSlotState State = View.Resolution.States.IsValidIndex(Index) ? View.Resolution.States[Index]
			: EAcLightSlotState::NotNeeded;
		FAcLightSlotMarker& Marker = OutMarkers.AddDefaulted_GetRef();
		Marker.World = Frame.TransformPosition(Slot.LightLocation());
		Marker.Label = Slot.Id;
		Marker.bSlot = true;
		Marker.bSelected = Slot.Id == SelectedSlot;
		Marker.Color = State == EAcLightSlotState::Lit ? AcSlotLitColor : State == EAcLightSlotState::Suppressed
			? AcSlotSuppressedColor : State == EAcLightSlotState::Blocked ? AcSlotBlockedColor : AcSlotIdleColor;
	}
	for (const FVector& Light : View.Lights)
	{
		FAcLightSlotMarker& Marker = OutMarkers.AddDefaulted_GetRef();
		Marker.World = Frame.TransformPosition(Light);
		Marker.Label = TEXT("light");
		Marker.Color = AcLightSourceColor;
	}
}

void FAcLightSlotEditSession::DrawCells() const
{
	const UAcPrefabLightService* Service = GetService();
	const UWorld* World = EditWorld.Get();
	const uint32 Building = ActiveRoomCell ? ActiveRoomCell : FocusCell;
	if (!World || !Service || !Building) { return; }
	const FAcLightRoom* Active = TableRoomForCell(ActiveRoomCell);
	TArray<uint32> Cells;
	Service->GetBuildingCells(Building, Cells);
	if (FocusCell) { Cells.AddUnique(FocusCell); }
	for (const uint32 Cell : Cells)
	{
		const UStaticMeshComponent* Shell = Service->GetCellShell(Cell);
		const UStaticMesh* Mesh = Shell ? Shell->GetStaticMesh() : nullptr;
		if (!Mesh) { continue; }
		const FAcLightRoom* Room = TableRoomForCell(Cell);
		const FLinearColor Color = !Room ? AcCellNoRoomColor : Room == Active ? AcCellActiveColor : AcCellOtherColor;
		const FBox Box = Mesh->GetBoundingBox().ExpandBy(-AcCellOutlineInsetCm);
		const FTransform Transform = Shell->GetComponentTransform();
		const float Thickness = Cell == FocusCell ? 3.0f : Room && Room == Active ? 1.5f : 0.5f;
		DrawDebugBox(World, Transform.TransformPosition(Box.GetCenter()), Box.GetExtent() * Transform.GetScale3D(),
			Transform.GetRotation(), Color.ToFColor(true), false, 0.0f, 0, Thickness);
	}
}

void FAcLightSlotEditSession::DrawWorld() const
{
	DrawCells();
	const UAcPrefabLightService* Service = GetService();
	const UWorld* World = EditWorld.Get();
	FAcPrefabLightRoomView View;
	FTransform Frame;
	if (!World || !Service || !ActiveRoomCell || !Service->GetRoomView(ActiveRoomCell, View) || !GetPrefabFrame(Frame)) { return; }
	const FAcLightRoom* Room = FAcPrefabLightTable::Shipped().GetRoom(View.RoomIndex);
	if (!Room) { return; }
	auto DrawLocalBox = [World, &Frame](const FBox& Box, const FColor& Color, float Thickness)
	{
		DrawDebugBox(World, Frame.TransformPosition(Box.GetCenter()), Box.GetExtent(), Frame.GetRotation(), Color, false, 0.0f, 0, Thickness);
	};
	for (int32 Index = 0; Index < Room->Slots.Num(); ++Index)
	{
		const FAcLightSlot& Slot = Room->Slots[Index];
		const EAcLightSlotState State = View.Resolution.States.IsValidIndex(Index) ? View.Resolution.States[Index]
			: EAcLightSlotState::NotNeeded;
		const FVector Light = Frame.TransformPosition(Slot.LightLocation());
		const FLinearColor Color = State == EAcLightSlotState::Lit ? AcSlotLitColor : State == EAcLightSlotState::Suppressed
			? AcSlotSuppressedColor : State == EAcLightSlotState::Blocked ? AcSlotBlockedColor : AcSlotIdleColor;
		const bool bSelected = Slot.Id == SelectedSlot;
		DrawDebugSphere(World, Light, bSelected ? 18.0f : 10.0f, 12, Color.ToFColor(true), false, 0.0f, 0, bSelected ? 2.0f : 1.0f);
		if (bSelected) { DrawLocalBox(Slot.PrefabClearance(), Color.ToFColor(true), 1.0f); }
		if (State == EAcLightSlotState::Suppressed)
		{
			for (const FVector& Source : View.Lights)
			{
				if (FVector::Dist(Source, Slot.LightLocation()) <= Slot.CoversCm)
				{
					DrawDebugLine(World, Light, Frame.TransformPosition(Source), AcSlotSuppressedColor.ToFColor(true), false, 0.0f, 0, 1.0f);
				}
			}
		}
		if (State == EAcLightSlotState::Blocked || bSelected)
		{
			for (const FBox& Prop : View.Props)
			{
				if (Prop.GetSize().Z >= AcPrefabLightSlots::MinBlockingPropHeightCm && Prop.Intersect(Slot.PrefabClearance()))
				{
					DrawLocalBox(Prop, AcSlotBlockedColor.ToFColor(true), 2.0f);
				}
			}
		}
	}
	for (const FVector& Source : View.Lights)
	{
		DrawDebugPoint(World, Frame.TransformPosition(Source), 8.0f, AcLightSourceColor.ToFColor(true), false, 0.0f);
	}
}

FString FAcLightSlotEditSession::GetSummary() const
{
	const UAcPrefabLightService* Service = GetService();
	FAcPrefabLightRoomView View;
	if (!Service || !ActiveRoomCell || !Service->GetRoomView(ActiveRoomCell, View)) { return TEXT("no room being edited"); }
	const FAcLightRoom* Room = FAcPrefabLightTable::Shipped().GetRoom(View.RoomIndex);
	if (!Room) { return TEXT("no room being edited"); }
	return FString::Printf(TEXT("%s/%s @%04X: %d of %d lights, %d slots%s"), *Room->Prefab, *Room->Name, View.Landblock,
		View.Resolution.LightCount, Room->Minimum, Room->Slots.Num(), bDirty ? TEXT(" (unsaved)") : TEXT(""));
}

bool FAcLightSlotEditSession::GetFocusExposure(AcSceneExposure::FCellExposure& OutExposure, bool& bOutDungeon) const
{
	const UAcPrefabLightService* Service = GetService();
	if (!Service || !FocusCell) { return false; }
	// The profile as the lighting controller reads it for a player standing in the cell.
	FAcRoomExposure Profile;
	bOutDungeon = !Service->IsSurfaceCell(FocusCell);
	if (!bOutDungeon || !Service->FindRoomExposure(FocusCell, Profile)) { Profile = FAcRoomExposure(); }
	OutExposure = AcSceneExposure::SettledCellExposure(bOutDungeon ? EAcExposureZone::Dungeon : EAcExposureZone::Surface,
		Profile.RangeEV, Profile.BiasEV, AcRetailLight::IsRoomLightingOn() ? AcSceneExposure::RetailDungeonBiasEV() : 0.0f);
	return true;
}

// Stops to two places, without trailing zeros; Signed puts + on a positive value.
static FString AcStopsText(float Value, bool bSigned)
{
	FString Text = FString::Printf(TEXT("%.2f"), Value);
	while (Text.EndsWith(TEXT("0"))) { Text.LeftChopInline(1); }
	if (Text.EndsWith(TEXT("."))) { Text.LeftChopInline(1); }
	if (Text == TEXT("-0") || Text.IsEmpty()) { return TEXT("0"); }
	return bSigned && Value > 0.0f ? TEXT("+") + Text : Text;
}

FString FAcLightSlotEditSession::GetFocusTag() const
{
	const UAcPrefabLightService* Service = GetService();
	AcSceneExposure::FCellExposure Exposure;
	bool bDungeon = false;
	if (!Service || !GetFocusExposure(Exposure, bDungeon)) { return FString(); }
	TArray<FString> Lines;
	FAcPrefabLightRoomView View;
	Lines.Add(TableRoomForCell(FocusCell) && Service->GetRoomView(FocusCell, View)
		? FString::Printf(TEXT("cell 0x%08X, room of %d cells"), FocusCell, View.Cells.Num())
		: FString::Printf(TEXT("cell 0x%08X"), FocusCell));
	// A building takes no room profile: its range is the building interior's, brighten / darken.
	const TCHAR* Inherited = bDungeon ? TEXT("inherited") : TEXT("building");
	const FString Range = Exposure.BrightenEV == Exposure.DarkenEV
		? FString::Printf(TEXT("+/-%s"), *AcStopsText(Exposure.BrightenEV, false))
		: FString::Printf(TEXT("+%s/-%s"), *AcStopsText(Exposure.BrightenEV, false), *AcStopsText(Exposure.DarkenEV, false));
	Lines.Add(FString::Printf(TEXT("range %s EV (%s)"), *Range, Exposure.bRoomRange ? TEXT("room") : Inherited));
	Lines.Add(FString::Printf(TEXT("bias %s EV (%s)"), *AcStopsText(Exposure.BiasEV, true),
		Exposure.bRoomBias ? TEXT("room") : Inherited));
	if (!UMattekarPlayerSettings::Get()->GetAutoExposureEnabled()) { Lines.Add(TEXT("auto exposure off")); }
	return FString::Join(Lines, TEXT("\n"));
}

FString FAcLightSlotEditSession::Status() const
{
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetBoolField(TEXT("open"), bSessionActive);
	Json->SetBoolField(TEXT("dirty"), bDirty);
	Json->SetStringField(TEXT("message"), Message);
	Json->SetStringField(TEXT("tool"), Tools()[ToolIndex].Name);
	Json->SetStringField(TEXT("focus_cell"), FString::Printf(TEXT("0x%08X"), FocusCell));
	Json->SetStringField(TEXT("selected"), SelectedSlot);
	const UAcPrefabLightService* Service = GetService();
	if (Service && FocusCell)
	{
		// What a dungeon room keys on (#3356): the focused cell's shape and finish.
		TArray<TSharedPtr<FJsonValue>> Surfaces;
		for (const uint32 Surface : Service->GetCellSurfaces(FocusCell))
		{
			Surfaces.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("0x%08X"), Surface)));
		}
		Json->SetStringField(TEXT("focus_shape"), FString::Printf(TEXT("0x%08X"), Service->GetCellShape(FocusCell)));
		Json->SetArrayField(TEXT("focus_surfaces"), Surfaces);
		Json->SetBoolField(TEXT("focus_dungeon"), !Service->IsSurfaceCell(FocusCell));
		if (const FAcLightRoom* Room = TableRoomForCell(FocusCell))
		{
			Json->SetStringField(TEXT("focus_room"), FString::Printf(TEXT("%s/%s"), *Room->Prefab, *Room->Name));
		}
		// What the panel shows (#3450): the settled automatic exposure, resolved, with each value's source.
		AcSceneExposure::FCellExposure Exposure;
		bool bDungeon = false;
		if (GetFocusExposure(Exposure, bDungeon))
		{
			const TSharedRef<FJsonObject> ExposureJson = MakeShared<FJsonObject>();
			ExposureJson->SetNumberField(TEXT("brighten_ev"), Exposure.BrightenEV);
			ExposureJson->SetNumberField(TEXT("darken_ev"), Exposure.DarkenEV);
			ExposureJson->SetNumberField(TEXT("bias_ev"), Exposure.BiasEV);
			ExposureJson->SetStringField(TEXT("range_source"), Exposure.bRoomRange ? TEXT("room") : TEXT("inherited"));
			ExposureJson->SetStringField(TEXT("bias_source"), Exposure.bRoomBias ? TEXT("room") : TEXT("inherited"));
			ExposureJson->SetBoolField(TEXT("auto_exposure"), UMattekarPlayerSettings::Get()->GetAutoExposureEnabled());
			Json->SetObjectField(TEXT("focus_exposure"), ExposureJson);
		}
	}
	FAcPrefabLightRoomView View;
	if (Service && ActiveRoomCell && Service->GetRoomView(ActiveRoomCell, View))
	{
		if (const FAcLightRoom* Room = FAcPrefabLightTable::Shipped().GetRoom(View.RoomIndex))
		{
			const TSharedRef<FJsonObject> RoomJson = MakeShared<FJsonObject>();
			RoomJson->SetStringField(TEXT("prefab"), Room->Prefab);
			RoomJson->SetStringField(TEXT("name"), Room->Name);
			RoomJson->SetStringField(TEXT("landblock"), FString::Printf(TEXT("%04X"), View.Landblock));
			RoomJson->SetNumberField(TEXT("minimum"), Room->Minimum);
			RoomJson->SetNumberField(TEXT("lights"), View.Resolution.LightCount);
			RoomJson->SetBoolField(TEXT("resolved"), View.bResolved);
			TArray<TSharedPtr<FJsonValue>> CopyCells;
			for (const uint32 Cell : View.Cells) { CopyCells.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("0x%08X"), Cell))); }
			RoomJson->SetArrayField(TEXT("copy_cells"), CopyCells);
			if (!Room->FinishCells.IsEmpty())
			{
				const TSharedRef<FJsonObject> ExposureJson = MakeShared<FJsonObject>();
				if (Room->Exposure.RangeEV.IsSet()) { ExposureJson->SetNumberField(TEXT("range_ev"), *Room->Exposure.RangeEV); }
				if (Room->Exposure.BiasEV.IsSet()) { ExposureJson->SetNumberField(TEXT("bias_ev"), *Room->Exposure.BiasEV); }
				RoomJson->SetObjectField(TEXT("exposure"), ExposureJson);
				RoomJson->SetNumberField(TEXT("finish_cells"), Room->FinishCells.Num());
			}
			TArray<TSharedPtr<FJsonValue>> Slots;
			for (int32 Index = 0; Index < Room->Slots.Num(); ++Index)
			{
				const FAcLightSlot& Slot = Room->Slots[Index];
				const TSharedRef<FJsonObject> SlotJson = MakeShared<FJsonObject>();
				SlotJson->SetStringField(TEXT("id"), Slot.Id);
				SlotJson->SetNumberField(TEXT("priority"), Slot.Priority);
				// To 0.1, as the table stores them (a double would print 0.1 as 0.10000000000000001).
				auto Tenth = [](double Value) -> TSharedPtr<FJsonValue>
				{
					FString Text = FString::Printf(TEXT("%.1f"), FMath::RoundToDouble(Value * 10.0) / 10.0);
					if (Text.EndsWith(TEXT(".0"))) { Text.LeftChopInline(2); }
					return MakeShared<FJsonValueNumberString>(Text == TEXT("-0") ? FString(TEXT("0")) : Text);
				};
				const FVector Location = Slot.Mount.GetLocation();
				SlotJson->SetArrayField(TEXT("location"), {Tenth(Location.X), Tenth(Location.Y), Tenth(Location.Z)});
				SlotJson->SetField(TEXT("yaw"), Tenth(Slot.Mount.Rotator().Yaw));
				SlotJson->SetBoolField(TEXT("required"), Slot.bRequired);
				SlotJson->SetStringField(TEXT("state"), View.Resolution.States.IsValidIndex(Index)
					? AcPrefabLightSlots::StateName(View.Resolution.States[Index]) : TEXT("unresolved"));
				Slots.Add(MakeShared<FJsonValueObject>(SlotJson));
			}
			RoomJson->SetArrayField(TEXT("slots"), Slots);
			Json->SetObjectField(TEXT("room"), RoomJson);
		}
	}
	FString Text;
	FJsonSerializer::Serialize(Json, TJsonWriterFactory<>::Create(&Text));
	return Text;
}

static bool AcArgVector(const FJsonObject& Args, const TCHAR* Field, FVector& OutValue)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Args.TryGetArrayField(Field, Values) || Values->Num() != 3) { return false; }
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		double Value = 0.0;
		if (!(*Values)[Axis]->TryGetNumber(Value) || !FMath::IsFinite(Value)) { return false; }
		OutValue[Axis] = Value;
	}
	return true;
}

FString FAcLightSlotEditSession::Control(UWorld& World, const FString& Action, const FJsonObject& Args)
{
	if (Action == TEXT("open")) { Open(World); return Status(); }
	if (Action == TEXT("status")) { return Status(); }
	if (!bSessionActive || EditWorld.Get() != &World)
	{
		return FString::Printf(TEXT("{\"error\":\"the slot editor is not open\",\"message\":\"%s\"}"), *Message.ReplaceCharWithEscapedChar());
	}
	FString Text;
	double Number = 0.0;
	FVector Vector = FVector::ZeroVector;
	// An action naming a slot acts on that slot or on nothing, never on whatever was selected before.
	FString NamedSlot;
	if (Action != TEXT("add") && Args.HasField(TEXT("id")))
	{
		if (!Args.TryGetStringField(TEXT("id"), NamedSlot))
		{
			Message = TEXT("A slot id must be a string.");
			return Status();
		}
		if (!Select(NamedSlot)) { return Status(); }
	}
	if (Action == TEXT("close")) { Close(); }
	else if (Action == TEXT("tool") && Args.TryGetStringField(TEXT("name"), Text))
	{
		const int32 Index = Tools().IndexOfByPredicate([&Text](const FAcLightSlotTool& Tool) { return Text == Tool.Name; });
		if (Index == INDEX_NONE) { Message = FString::Printf(TEXT("No tool %s."), *Text); } else { SetTool(Index); }
	}
	else if (Action == TEXT("click") && AcArgVector(Args, TEXT("origin"), Vector))
	{
		FVector Direction = FVector::ZeroVector;
		if (AcArgVector(Args, TEXT("direction"), Direction)) { Click(Vector, Direction); }
	}
	else if (Action == TEXT("focus") && Args.TryGetStringField(TEXT("cell"), Text))
	{
		FocusOn(static_cast<uint32>(FCString::Strtoui64(*Text, nullptr, 16)));
		Message = GetSummary();
	}
	else if (Action == TEXT("add") && AcArgVector(Args, TEXT("location"), Vector) && Args.TryGetStringField(TEXT("kind"), Text))
	{
		const FAcLightSlotUndo Previous = Snapshot();
		FAcLightRoomEntry* Room = ActiveRoom();
		if (!Room) { Message = TEXT("Focus a room cell first."); return Status(); }
		FAcLightSlotEntry Slot;
		Slot.Kind = Text;
		Args.TryGetStringField(TEXT("setup"), Slot.Setup);
		Args.TryGetStringField(TEXT("chain"), Slot.Chain);
		Args.TryGetStringField(TEXT("fixing"), Slot.Fixing);
		FString Stem = Slot.Kind == TEXT("wall_torch") ? TEXT("torch") : Slot.Kind.Replace(TEXT("_"), TEXT("-"));
		Args.TryGetStringField(TEXT("id"), Stem);
		Slot.Id = FAcPrefabLightSlotsDocument::UniqueSlotId(*Room, Stem);
		Slot.Location = Vector;
		Args.TryGetNumberField(TEXT("yaw"), Slot.Yaw);
		for (const FAcLightSlotEntry& Other : Room->Slots) { Slot.Priority = FMath::Max(Slot.Priority, Other.Priority + 1); }
		Args.TryGetNumberField(TEXT("priority"), Slot.Priority);
		Args.TryGetBoolField(TEXT("required"), Slot.bRequired);
		Room->Slots.Add(Slot);
		SelectedSlot = Slot.Id;
		Commit(Previous, FString::Printf(TEXT("Placed %s."), *Slot.Id));
	}
	else if (Action == TEXT("select") && !NamedSlot.IsEmpty()) {}
	else if (Action == TEXT("move"))
	{
		const FAcLightSlotUndo Previous = Snapshot();
		if (FAcLightSlotEntry* Slot = SelectedEntry())
		{
			if (AcArgVector(Args, TEXT("location"), Vector)) { Slot->Location = Vector; }
			if (Args.TryGetNumberField(TEXT("yaw"), Number)) { Slot->Yaw = Number; }
			Commit(Previous, FString::Printf(TEXT("Moved %s."), *Slot->Id));
		}
		else { Message = TEXT("Select a slot first."); }
	}
	else if (Action == TEXT("snap") && AcArgVector(Args, TEXT("origin"), Vector))
	{
		FVector Direction = FVector::ZeroVector;
		if (AcArgVector(Args, TEXT("direction"), Direction)) { Snap(Vector, Direction); }
	}
	else if (Action == TEXT("nudge"))
	{
		double Yaw = 0.0;
		AcArgVector(Args, TEXT("delta"), Vector);
		Args.TryGetNumberField(TEXT("yaw"), Yaw);
		Nudge(Vector, Yaw);
	}
	else if (Action == TEXT("set"))
	{
		const FAcLightSlotUndo Previous = Snapshot();
		if (FAcLightSlotEntry* Slot = SelectedEntry())
		{
			if (Args.TryGetNumberField(TEXT("priority"), Number)) { Slot->Priority = FMath::Max(0, FMath::RoundToInt(Number)); }
			Args.TryGetBoolField(TEXT("required"), Slot->bRequired);
			if (Args.TryGetNumberField(TEXT("covers_cm"), Number)) { Slot->bHasCovers = true; Slot->CoversCm = Number; }
			Commit(Previous, FString::Printf(TEXT("Updated %s."), *Slot->Id));
		}
		else { Message = TEXT("Select a slot first."); }
	}
	else if (Action == TEXT("delete")) { DeleteSelected(); }
	else if (Action == TEXT("minimum"))
	{
		FAcLightRoomEntry* Room = ActiveRoom();
		if (Args.TryGetNumberField(TEXT("value"), Number) && Room) { AdjustMinimum(FMath::RoundToInt(Number) - Room->Minimum); }
		else if (Args.TryGetNumberField(TEXT("delta"), Number)) { AdjustMinimum(FMath::RoundToInt(Number)); }
	}
	else if (Action == TEXT("new_room")) { Args.TryGetStringField(TEXT("name"), Text); NewRoom(Text); }
	else if (Action == TEXT("add_cell")) { AddFocusedCell(); }
	else if (Action == TEXT("remove_cell")) { RemoveFocusedCell(); }
	else if (Action == TEXT("exposure"))
	{
		TOptional<float> Range;
		TOptional<float> Bias;
		bool bClear = false;
		if (Args.TryGetNumberField(TEXT("range_ev"), Number)) { Range = static_cast<float>(Number); }
		if (Args.TryGetNumberField(TEXT("bias_ev"), Number)) { Bias = static_cast<float>(Number); }
		Args.TryGetBoolField(TEXT("clear"), bClear);
		if (!Range.IsSet() && !Bias.IsSet() && !bClear) { Message = TEXT("Give range_ev, bias_ev or clear."); }
		else { SetExposure(Range, Bias, bClear); }
	}
	else if (Action == TEXT("undo")) { Undo(); }
	else if (Action == TEXT("save")) { Save(); }
	else
	{
		return FString::Printf(TEXT("{\"error\":\"unknown action or missing argument: %s\"}"), *Action.ReplaceCharWithEscapedChar());
	}
	return Status();
}

FString AcControlLightSlotEdit(UWorld& World, const FString& Action, const FString& ArgsJson)
{
	TSharedPtr<FJsonObject> Args = MakeShared<FJsonObject>();
	if (!ArgsJson.TrimStartAndEnd().IsEmpty() &&
		(!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ArgsJson), Args) || !Args.IsValid()))
	{
		return TEXT("{\"error\":\"arguments must be a JSON object\"}");
	}
	return FAcLightSlotEditSession::Get()->Control(World, Action, *Args);
}

static FAutoConsoleCommandWithWorldAndArgs GAcLightSlotEditCommand(
	TEXT("ac.LightSlotEdit"),
	TEXT("The in-PIE light slot editor (#2928). ac.LightSlotEdit [open|close|status|save|undo|<action> {json args}]; no action opens it."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!World) { return; }
		const FString Action = Args.IsEmpty() ? FString(TEXT("open")) : Args[0];
		TArray<FString> Rest = Args;
		if (!Rest.IsEmpty()) { Rest.RemoveAt(0); }
		UE_LOG(LogAcBridge, Display, TEXT("%s"), *AcControlLightSlotEdit(*World, Action, FString::Join(Rest, TEXT(" "))));
	}));
