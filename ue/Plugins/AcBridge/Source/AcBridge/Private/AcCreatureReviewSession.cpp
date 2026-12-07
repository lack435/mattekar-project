#include "AcCreatureReviewSession.h"
#include "AcUiZBands.h"
#include "AcCreaturePilotComponent.h"
#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcUiFocusPolicy.h"
#include "AcUiModel.h"
#include "MattekarCursorSubsystem.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/HUD.h"
#include "HAL/IConsoleManager.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/SWidget.h"

namespace
{
	const FName ReviewOwner(TEXT("creature.review"));
	UAcBridgeInput* ReviewInput(UWorld* World)
	{
		UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		return Bridge ? Bridge->GetInputSource() : nullptr;
	}
	UMattekarCursorSubsystem* ReviewCursor(UWorld* World)
	{
		UGameInstance* Game = World ? World->GetGameInstance() : nullptr;
		return Game ? Game->GetSubsystem<UMattekarCursorSubsystem>() : nullptr;
	}
}

TSharedRef<FAcCreatureReviewSession> FAcCreatureReviewSession::Get()
{
	static TSharedRef<FAcCreatureReviewSession> Session = MakeShared<FAcCreatureReviewSession>();
	return Session;
}

UWorld* FAcCreatureReviewSession::GetWorld() const
{
	return ReviewWorld.Get();
}

APlayerController* FAcCreatureReviewSession::GetController() const
{
	return Controller.Get();
}

bool FAcCreatureReviewSession::Open(UWorld& World, uint32 ObjectId)
{
	Close();
	CaptureViews.Reset();
	CaptureState.Reset();
	CaptureDirectory.Reset();
	bCaptureNeutral = false;
	if (ObjectId == 0)
	{
		UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
		const UAcUiModel* Ui = Bridge ? Bridge->GetUiModel() : nullptr;
		if (Ui && Ui->GetSelection().bValid && Ui->GetSelection().bHasTarget)
		{
			ObjectId = static_cast<uint32>(Ui->GetSelection().SelectedIid);
		}
	}
	Pilot = FindLivePilot(World, ObjectId);
	Controller = World.GetFirstPlayerController();
	Viewport = World.GetGameViewport();
	if (!Pilot.IsValid() || !Controller.IsValid() || !Viewport.IsValid() || !FSlateApplication::IsInitialized())
	{
		Pilot.Reset(); Controller.Reset(); Viewport.Reset();
		Message = TEXT("Select a live authored creature in Play, then open review.");
		return false;
	}
	Baseline = {Pilot->Grips, Pilot->FitSettings};
	Pilot->ReviewPlayback.Reset();
	Pilot->bReviewRecording = true;
	TargetObjectId = ObjectId;
	ReviewWorld = &World;
	bSessionActive = true;
	Edit = Baseline;
	UndoStack.Reset();
	bBaseline = bFrozen = bMoveHand = bPointing = bHaveMarker = false;
	HandSide = 1;
	PreviousCamera = Controller->GetViewTarget();
	Hud = Controller->GetHUD();
	if (Hud.IsValid()) { bOriginalShowHud = Hud->bShowHUD; Hud->bShowHUD = false; }
	PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
	if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.ExposureEV")))
	{
		Exposure = OriginalExposure = CVar->GetFloat();
	}
	GetClips();
	Widget = BuildWidget();
	Viewport->AddViewportWidgetContent(Widget.ToSharedRef(), AcUiZBands::CreatureReview);
	// The review tool drives its own keys (undo, camera); ADR 0046's focus policy must
	// not hand them to gameplay while it is open.
	AcUiFocusPolicy::RegisterKeyboardOwner(Widget.ToSharedRef());
	InputOwner = ReviewInput(&World);
	CursorOwner = ReviewCursor(&World);
	if (UAcBridgeInput* Input = InputOwner.Get()) { Input->SetReviewInputBlocked(true); }
	if (UMattekarCursorSubsystem* Cursor = CursorOwner.Get())
	{
		Cursor->SetRoleLease(ReviewOwner, AC_CURSOR_ROLE_ARROW, 900, true);
		Cursor->SetVisibilityLease(ReviewOwner, true, 900, true);
	}
	FInputModeUIOnly Mode;
	Mode.SetWidgetToFocus(Widget);
	Controller->SetInputMode(Mode);
	Viewport->SetMouseCaptureMode(EMouseCaptureMode::NoCapture);
	FSlateApplication::Get().ReleaseMouseCapture();
	FSlateApplication::Get().SetKeyboardFocus(Widget);
	Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(AsShared(), &FAcCreatureReviewSession::Tick));
	WorldCleanup = FWorldDelegates::OnWorldCleanup.AddLambda([Weak = AsWeak()](UWorld* CleaningWorld, bool, bool)
	{
		if (const auto Self = Weak.Pin(); Self && Self->GetWorld() == CleaningWorld) { Self->Close(); }
	});
	Message = TEXT("Preview only. Close restores the starting values. Copy edits exports authored parameters.");
	return true;
}

void FAcCreatureReviewSession::ApplyAndClose()
{
	if (!IsOpen() || bCapturing) { return; }
	// Keep authored constants on this instance; Close still releases all review
	// input, cameras, materials and sampled presentation state. No assets are saved.
	Baseline = Edit;
	bBaseline = false;
	Close();
	Message = TEXT("Edits applied to this live creature. Gameplay resumed; assets are not saved.");
}

void FAcCreatureReviewSession::Close()
{
	CancelCapture();
	ClearClip();
	Clips.Reset();
	ClipSetupId = 0;
	const bool bWasActive = bSessionActive;
	bSessionActive = false;
	ReviewMaterials.Restore();
	ContrastMode = TEXT("normal");
	ContrastLegend.Reset();
	FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
	Ticker.Reset();
	FWorldDelegates::OnWorldCleanup.Remove(WorldCleanup);
	WorldCleanup.Reset();
	ReleasePilot();
	TargetObjectId = 0;
	bWaitingForPilot = false;
	PilotLostSeconds = 0;
	HeldPose = {};
	if (Widget) { AcUiFocusPolicy::UnregisterKeyboardOwner(Widget.ToSharedRef()); }
	if (Viewport.IsValid() && Widget) { Viewport->RemoveViewportWidgetContent(Widget.ToSharedRef()); }
	UAcBridgeInput* Input = InputOwner.Get();
	if (Input) { Input->SetReviewInputBlocked(false); }
	if (UMattekarCursorSubsystem* Cursor = CursorOwner.Get())
	{
		Cursor->ClearRoleLease(ReviewOwner);
		Cursor->ClearVisibilityLease(ReviewOwner);
	}
	if (bWasActive) { SetExposure(OriginalExposure); }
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
	Hud.Reset();
	ReviewWorld.Reset(); InputOwner.Reset(); CursorOwner.Reset(); bSessionActive = false;
	Camera.Reset(); Controller.Reset(); PreviousCamera.Reset(); Pilot.Reset(); Viewport.Reset(); Widget.Reset();
	bCameraActive = bFreeCamera = bFrozen = false;
}

void FAcCreatureReviewSession::ReleasePilot()
{
	if (UAcCreaturePilotComponent* Current = Pilot.Get())
	{
		Current->Grips = Baseline.Grips;
		Current->FitSettings = Baseline.Fit;
		Current->bReviewDirty = true;
		Current->bReviewFrozen = false;
		Current->ReviewFrozenPose.Reset();
		Current->ReviewFrozenAttachments.Reset();
		Current->ReviewLastAttachments.Reset();
		Current->ReviewPlayback.Reset();
		Current->bReviewRecording = false;
	}
	Pilot.Reset();
}

void FAcCreatureReviewSession::RememberHeldPose()
{
	if (Pilot.IsValid() && Pilot->bReviewFrozen)
	{
		HeldPose.Pose = Pilot->ReviewFrozenPose;
		HeldPose.World = Pilot->ReviewFrozenWorld;
		HeldPose.Attachments = Pilot->ReviewFrozenAttachments;
	}
}

UAcCreaturePilotComponent* FAcCreatureReviewSession::FindLivePilot(const UWorld& World, uint32 ObjectId)
{
	for (TObjectIterator<UAcCreaturePilotComponent> It; It; ++It)
	{
		if (IsValid(*It) && It->GetWorld() == &World && !It->HasFailed() && It->TargetObjectId == ObjectId)
		{
			return *It;
		}
	}
	return nullptr;
}

void FAcCreatureReviewSession::BindPilot(UAcCreaturePilotComponent& Replacement)
{
	Pilot = &Replacement;
	bWaitingForPilot = false;
	PilotLostSeconds = 0;
	// The recorded timeline belonged to the old instance; recording restarts on this one.
	Replacement.ReviewPlayback.Reset();
	Replacement.bReviewRecording = true;
	Apply();
	// A replacement fits the same authored payload, so a held pose has its part count.
	if (bFrozen && HeldPose.Pose.Num() == Replacement.PartBones.Num())
	{
		Replacement.bReviewFrozen = true;
		Replacement.ReviewFrozenPose = HeldPose.Pose;
		Replacement.ReviewFrozenWorld = HeldPose.World;
		Replacement.ReviewFrozenAttachments = HeldPose.Attachments;
	}
	else
	{
		bFrozen = false;
	}
	Message = FString::Printf(TEXT("Creature 0x%08X was rebound; edits kept, recorded timeline restarted."), TargetObjectId);
}

bool FAcCreatureReviewSession::FollowPilot(float DeltaTime)
{
	static constexpr double GraceSeconds = 5;
	if (!bWaitingForPilot)
	{
		FinishCapture(TEXT("failed: creature pilot replaced"));
		ReleasePilot();
		bWaitingForPilot = true;
		PilotLostSeconds = 0;
		Message = FString::Printf(TEXT("Waiting for creature 0x%08X to return."), TargetObjectId);
	}
	if (UAcCreaturePilotComponent* Replacement = GetWorld() ? FindLivePilot(*GetWorld(), TargetObjectId) : nullptr)
	{
		BindPilot(*Replacement);
		return true;
	}
	PilotLostSeconds += DeltaTime;
	return PilotLostSeconds < GraceSeconds;
}

bool FAcCreatureReviewSession::Tick(float DeltaTime)
{
	if (!Controller.IsValid())
	{
		Close();
		return false;
	}
	if (Pilot.IsValid() && !Pilot->HasFailed())
	{
		// Playback advances the held sample on the pilot's own tick.
		RememberHeldPose();
	}
	else if (!FollowPilot(DeltaTime))
	{
		const uint32 ObjectId = TargetObjectId;
		Close();
		Message = FString::Printf(TEXT("Creature 0x%08X did not return; review closed."), ObjectId);
		return false;
	}
	TickClip(DeltaTime);
	UpdateCamera();
	UpdateContrast();
	TickCapture();
	return true;
}

void FAcCreatureReviewSession::Apply()
{
	if (Pilot.IsValid())
	{
		const auto& Current = bBaseline ? Baseline : Edit;
		Pilot->Grips = Current.Grips;
		Pilot->FitSettings = Current.Fit;
		Pilot->bReviewDirty = true;
	}
}

void FAcCreatureReviewSession::BeginEdit()
{
	if (bCapturing) { return; }
	if (UndoStack.Num() >= 64) { UndoStack.RemoveAt(0); }
	UndoStack.Add(Edit);
	bBaseline = false;
}

void FAcCreatureReviewSession::Undo()
{
	if (bCapturing) { return; }
	if (!UndoStack.IsEmpty()) { Edit = UndoStack.Pop(); bBaseline = false; Apply(); }
}

void FAcCreatureReviewSession::Reset()
{
	if (bCapturing) { return; }
	BeginEdit(); Edit = Baseline; Apply();
}

void FAcCreatureReviewSession::SetBaseline(bool bEnabled)
{
	if (bCapturing) { return; }
	bBaseline = bEnabled; Apply();
}

void FAcCreatureReviewSession::SetFrozen(bool bEnabled)
{
	if (!Pilot.IsValid() || bCapturing) { return; }
	Pilot->ReviewPlayback.Live();
	bFrozen = bEnabled;
	Pilot->bReviewFrozen = bEnabled;
	Pilot->ReviewFrozenPose = bEnabled ? Pilot->LastPose : TArray<FTransform>();
	Pilot->ReviewFrozenWorld = Pilot->GetComponentTransform();
	Pilot->ReviewFrozenAttachments = bEnabled ? Pilot->ReviewLastAttachments : TArray<FAcObjectAttachmentV1>();
	Pilot->bReviewDirty = true;
	RememberHeldPose();
}

void FAcCreatureReviewSession::SetSide(int32 Side)
{
	HandSide = FMath::Clamp(Side, 0, 1);
	bHaveMarker = false;
}

void FAcCreatureReviewSession::SetExposure(double Value)
{
	if (bCapturing || !FMath::IsFinite(Value)) { return; }
	Exposure = FMath::Clamp(Value, -12.0, 12.0);
	if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.ExposureEV")))
	{
		CVar->Set(static_cast<float>(Exposure), ECVF_SetByConsole);
	}
}

void FAcCreatureReviewSession::SetCamera(const FString& View)
{
	if (bCapturing || !Controller.IsValid() || !Pilot.IsValid()) { return; }
	if (View == TEXT("normal"))
	{
		bCameraActive = bFreeCamera = false;
		if (PreviousCamera.IsValid()) { Controller->SetViewTarget(PreviousCamera.Get()); }
		return;
	}
	if (!Camera.IsValid())
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		Camera = GetWorld()->SpawnActor<ACameraActor>(Params);
		if (!Camera.IsValid()) { return; }
		Camera->GetCameraComponent()->SetFieldOfView(50);
	}
	if (View == TEXT("free"))
	{
		if (!bFreeCamera)
		{
			Controller->GetPlayerViewPoint(FreeCameraPosition, FreeCameraRotation);
			if (Controller->PlayerCameraManager)
			{
				Camera->GetCameraComponent()->SetFieldOfView(Controller->PlayerCameraManager->GetFOVAngle());
			}
		}
		bFreeCamera = bCameraActive = true;
		UpdateCamera();
		Controller->SetViewTarget(Camera.Get());
		return;
	}
	bFreeCamera = false;
	Camera->GetCameraComponent()->SetFieldOfView(50);
	const double Yaw = GetFacingYaw();
	CameraPitch = 10;
	CameraDistance = View == TEXT("body") ? 320 : 170;
	if (View == TEXT("front")) { CameraYaw = Yaw; }
	else if (View == TEXT("right")) { CameraYaw = Yaw + 90; }
	else if (View == TEXT("left")) { CameraYaw = Yaw - 90; }
	else if (View == TEXT("back")) { CameraYaw = Yaw + 180; }
	else if (View == TEXT("above")) { CameraPitch = 80; }
	else
	{
		const FVector Center = HasHands() ? Pilot->GetBoneLocation(HandSide ? TEXT("RightHand") : TEXT("LeftHand")) : Pilot->Bounds.Origin;
		FVector Eye; FRotator Rotation;
		Controller->GetPlayerViewPoint(Eye, Rotation);
		CameraYaw = (Eye - Center).Rotation().Yaw;
	}
	bCameraActive = true;
	UpdateCamera();
	Controller->SetViewTarget(Camera.Get());
}

void FAcCreatureReviewSession::UpdateCamera()
{
	if (!bCameraActive || !Camera.IsValid() || !Pilot.IsValid()) { return; }
	if (bFreeCamera)
	{
		Camera->SetActorLocationAndRotation(FreeCameraPosition, FreeCameraRotation);
		return;
	}
	const FVector Center = HasHands() ? FMath::Lerp(Pilot->GetBoneLocation(HandSide ? TEXT("RightHand") : TEXT("LeftHand")),
		Pilot->GetBoneLocation(HandSide ? TEXT("RightArm") : TEXT("LeftArm")), 0.2) : Pilot->Bounds.Origin;
	const FVector Eye = Center + FRotator(CameraPitch, CameraYaw, 0).Vector() * CameraDistance;
	Camera->SetActorLocationAndRotation(Eye, (Center - Eye).Rotation());
}

bool FAcCreatureReviewSession::HasHands() const
{
	return Pilot.IsValid() && !Pilot->Fit.IsRigid();
}

double FAcCreatureReviewSession::GetFacingYaw() const
{
	if (!Pilot.IsValid()) { return 0; }
	if (HasHands())
	{
		// Authored skeletons need not face component +X: the shoulders say which way the creature faces.
		const FVector Right = Pilot->GetBoneLocation(TEXT("RightArm")) - Pilot->GetBoneLocation(TEXT("LeftArm"));
		return Right.Rotation().Yaw - 90;
	}
	// A rigid creature has no shoulders, and its Local rig may be modelled facing either way along its frame (the
	// Mattekar faces +Y, the Olthoi -Y). Its host faces the creature's front: AC objects face local +Y, which the
	// mirror negates, so the actor faces its -Y (as the object shot frames it). Taken in the driver's frame and put
	// back through the pilot's, which follows the driver, so a frozen pose keeps its front after the host turns.
	FVector Forward = FVector::RightVector;
	if (const USkeletalMeshComponent* Driver = Pilot->Source.Get())
	{
		if (const AActor* Host = Driver->GetOwner())
		{
			Forward = Driver->GetComponentTransform().InverseTransformVectorNoScale(-Host->GetActorRightVector());
		}
	}
	return Pilot->GetComponentTransform().TransformVectorNoScale(Forward).Rotation().Yaw;
}

void FAcCreatureReviewSession::SetCameraLooking(bool bEnabled)
{
	if (!bSessionActive) { return; }
	if (UMattekarCursorSubsystem* Cursor = CursorOwner.Get())
	{
		Cursor->SetVisibilityLease(ReviewOwner, !bEnabled, 900, true);
	}
}

void FAcCreatureReviewSession::LookCamera(const FVector2D& Delta)
{
	if (bCapturing || !bFreeCamera || Delta.ContainsNaN()) { return; }
	FreeCameraRotation.Yaw = FRotator::NormalizeAxis(FreeCameraRotation.Yaw + Delta.X * 0.2);
	FreeCameraRotation.Pitch = FMath::Clamp(FreeCameraRotation.Pitch - Delta.Y * 0.2, -89.0, 89.0);
	FreeCameraRotation.Roll = 0;
	UpdateCamera();
}

void FAcCreatureReviewSession::FlyCamera(const FVector& Axes, double DeltaSeconds)
{
	if (bCapturing || !bFreeCamera || Axes.ContainsNaN() || !FMath::IsFinite(DeltaSeconds)) { return; }
	// Forward/strafe follow the view; Q/E always move vertically in world space.
	const FVector Direction = FreeCameraRotation.RotateVector(FVector(Axes.X, Axes.Y, 0)) + FVector(0, 0, Axes.Z);
	FreeCameraPosition += Direction.GetClampedToMaxSize(1.0) * CameraSpeed * FMath::Clamp(DeltaSeconds, 0.0, 0.1);
	UpdateCamera();
}
