// === AcBridgeInput: camera & cursor ===
// Mouse-look / camera orbit / zoom / shoulder plus cursor & viewport-hover
// helpers for UAcBridgeInput. Split out of AcBridgeInput.cpp (verbatim).

#include "AcBridgeInput.h"
#include "AcAppFocus.h"
#include "AcBridgeInputLog.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcHudPanel.h"
#include "AcLobbyDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcOriginalViewCamera.h"
#include "AcOriginalViewKeymap.h"
#include "AcOverlayComposite.h"
#include "AcRynthPanelsDomain.h"
#include "AcTargetHud.h"
#include "AcTeleportGate.h"
#include "AcUiModel.h"
#include "AcViewportPointerRouting.h"
#include "AcWindowsApplication.h"
#include "CoreGlobals.h"
#include "MattekarCursorSubsystem.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "InputActionValue.h"
#include "Engine/GameViewportClient.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Layout/WidgetPath.h"
#include "Widgets/SViewport.h"
#include "InputCoreTypes.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

namespace
{
	constexpr float YawSensDeg = 0.7f;    // character yaw degrees per mouse-X unit
	constexpr float PitchSensDeg = 0.5f;  // camera pitch degrees per mouse-Y unit
	// Degrees per measured stock mouse count, converted to Mouse2D's configured axis scale.
	constexpr float MouseAxisScale = 0.07f;
	constexpr float OriginalViewYawSensDeg = 0.179f / MouseAxisScale;
	constexpr float OriginalViewPitchSensDeg = 0.0406f / MouseAxisScale;
	constexpr float PitchMinDeg = -80.0f; // look down
	constexpr float PitchMaxDeg = 25.0f;  // look up (AC stops well short of straight up)
	constexpr float FirstPersonPitchMaxDeg = 40.0f; // #3713: retail's in-head view tilts about 39 deg up
	constexpr float OriginalViewInHeadPitchLimitDeg = 53.1301f; // asin(0.8), the settled aim vector limit
	constexpr float ZoomStepCm = 80.0f;   // arm-length change per scroll notch
	constexpr float ArmMinCm = UAcBridgeInput::MinArmLengthCm; // closest zoom; first person is its own view (#3713)
	constexpr float ArmMaxCm = UAcBridgeInput::MaxArmLengthCm; // max zoom-out
	constexpr float ExamineMaxDrag = 3.0f; // mouse units: RMB hold under this total motion
	                                       // is a click (examine), not a look drag
	constexpr float ExamineClickMaxTravelPx = 4.0f;     // #3699: a right click that moves less examines
	constexpr float CameraKeyYawDegPerSecond = 120.0f;  // #3698: held camera keys
	constexpr float CameraKeyPitchDegPerSecond = 60.0f;
	constexpr float CameraKeyZoomCmPerSecond = 600.0f;
}

static bool GAcLookCursorRestore = true;
static FAutoConsoleVariableRef CVarAcLookCursorRestore(
	TEXT("ac.LookCursorRestore"),
	GAcLookCursorRestore,
	TEXT("#9172: a mouse-look keeps the cursor in the window and ends with it where the button was pressed (1, the default), ")
	TEXT("or leaves it wherever the mouse went, as before (0). Read when a look starts."));

UMattekarCursorSubsystem* UAcBridgeInput::FindCursorSubsystem() const
{
	const APlayerController* PC = BoundPC.Get();
	const UWorld* CursorWorld = PC ? PC->GetWorld() : World.Get();
	const UGameInstance* GameInstance = CursorWorld ? CursorWorld->GetGameInstance() : nullptr;
	return GameInstance ? GameInstance->GetSubsystem<UMattekarCursorSubsystem>() : nullptr;
}

void UAcBridgeInput::SetLookCursorHidden(bool bHidden)
{
	if (UMattekarCursorSubsystem* Cursor = FindCursorSubsystem())
	{
		if (bHidden)
		{
			Cursor->SetVisibilityLease(TEXT("input.mouselook"), false, 900, EMattekarCursorLeaseScope::LocalGameplay);
		}
		else Cursor->ClearVisibilityLease(TEXT("input.mouselook"));
	}
	if (!bHidden)
	{
		LookCursorHold.End(MakeLookCursorCalls());
	}
}

void UAcBridgeInput::HoldLookCursor(const TOptional<FVector2D>& ScreenPress)
{
	if (!GAcLookCursorRestore)
	{
		return;
	}
	const FAcLookCursorHold::FCalls Calls = MakeLookCursorCalls();
	LookCursorHold.Begin(Calls, ScreenPress ? ScreenPress->IntPoint() : Calls.ReadCursor());
}

FVector2D UAcBridgeInput::FindLookPress(const FPointerEvent& Event) const
{
	const TOptional<FIntPoint>& Held = LookCursorHold.GetStart();
	return Held ? FVector2D(Held.GetValue()) : FVector2D(Event.GetScreenSpacePosition());
}

FAcLookCursorHold::FCalls UAcBridgeInput::MakeLookCursorCalls() const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (LookCursorCallsForTest)
	{
		return LookCursorCallsForTest.GetValue();
	}
#endif
	// FApp, not AcAppFocus: a Pixel Streaming viewer's look must not move the cursor of the machine it runs on. The
	// same goes for a press the UI tooling sends, which also runs under a stand-in platform application.
	const auto HasFocus = []
	{
		return FSlateApplication::IsInitialized() && FApp::HasFocus() && !AcWindowsApplication::IsOverridden();
	};
	FAcLookCursorHold::FCalls Calls;
	Calls.HasFocus = HasFocus;
	Calls.ReadCursor = []
	{
		return FSlateApplication::IsInitialized()
			? FVector2D(FSlateApplication::Get().GetCursorPos()).IntPoint() : FIntPoint::ZeroValue;
	};
	// Slate's own move, which also resets the position it measures the next mouse move from: no camera turn.
	Calls.PlaceCursor = [](const FIntPoint& Position)
	{
		FSlateApplication::Get().SetCursorPos(FVector2D(Position));
	};
	Calls.Lock = [this, HasFocus]
	{
		const APlayerController* Controller = BoundPC.Get();
		const UWorld* PlayerWorld = Controller ? Controller->GetWorld() : nullptr;
		const UGameViewportClient* Viewport = PlayerWorld ? PlayerWorld->GetGameViewport() : nullptr;
		const TSharedPtr<SViewport> Widget = Viewport ? Viewport->GetGameViewportWidget() : nullptr;
		if (!Widget || !HasFocus())
		{
			return false;
		}
		// Only a reply may lock the cursor; one with no event path does nothing else.
		FSlateApplication::Get().ProcessReply(FWidgetPath(), FReply::Handled().LockMouseToWidget(Widget.ToSharedRef()),
			nullptr, nullptr);
		return true;
	};
	Calls.Unlock = []
	{
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().ProcessReply(FWidgetPath(), FReply::Handled().ReleaseMouseLock(), nullptr, nullptr);
		}
	};
	return Calls;
}

bool UAcBridgeInput::IsMouseOverGameViewport() const
{
	const APlayerController* PC = BoundPC.Get();
	const UWorld* W = PC ? PC->GetWorld() : nullptr;
	const UGameViewportClient* VC = W ? W->GetGameViewport() : nullptr;
	if (VC == nullptr)
	{
		return false;
	}
	const TSharedPtr<SViewport> Widget = VC->GetGameViewportWidget();
	return Widget.IsValid() && Widget->IsHovered();
}

FString AcViewportPointerRouting::DescribeBlocker(const FWidgetPath& HitPath, const SWidget& Viewport,
	const FSlateUser* User, uint32 PointerIndex)
{
	if (User && User->IsDragDropping())
	{
		return TEXT("Slate drag and drop is active");
	}
	const TSharedPtr<SWidget> Captor = User ? User->GetPointerCaptor(PointerIndex) : nullptr;
	if (Captor && Captor.Get() != &Viewport)
	{
		return FString::Printf(TEXT("pointer captured by %s"), *Captor->GetTypeAsString());
	}
	if (!HitPath.IsValid())
	{
		return TEXT("no Slate widget at the pointer");
	}
	if (!HitPath.ContainsWidget(&Viewport))
	{
		return FString::Printf(TEXT("Slate hit %s outside the game viewport"),
			*HitPath.GetLastWidget()->GetTypeAsString());
	}
	return FString();
}

FString UAcBridgeInput::DescribeViewportPointerBlocker(const FPointerEvent& Event) const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (ViewportPointerBlockerForTest.IsSet())
	{
		return *ViewportPointerBlockerForTest;
	}
#endif
	const APlayerController* Controller = BoundPC.Get();
	const UWorld* PlayerWorld = Controller ? Controller->GetWorld() : nullptr;
	const UGameViewportClient* Viewport = PlayerWorld ? PlayerWorld->GetGameViewport() : nullptr;
	const TSharedPtr<SViewport> Widget = Viewport ? Viewport->GetGameViewportWidget() : nullptr;
	if (!Widget || !FSlateApplication::IsInitialized())
	{
		return TEXT("game viewport unavailable");
	}

	// Preprocessors run before Slate routes the event. Mouse enter/leave records can lag or be
	// skipped during capture. Hit-test this event, using the same windows and user as Slate.
	FSlateApplication& Slate = FSlateApplication::Get();
	const FWidgetPath HitPath = Slate.LocateWindowUnderMouse(Event.GetScreenSpacePosition(),
		Slate.GetInteractiveTopLevelWindows(), false, Event.GetUserIndex());
	const TSharedPtr<FSlateUser> User = Slate.GetUser(Event.GetUserIndex());
	return AcViewportPointerRouting::DescribeBlocker(HitPath, *Widget, User.Get(), Event.GetPointerIndex());
}

bool UAcBridgeInput::IsPressOverDecalWindow(const FPointerEvent& Event) const
{
	// Slate runs the overlay's preprocessor first only while nothing else took index 0 after it, and other
	// domains register there later; asking it directly keeps a Decal click from also selecting the world.
	const UAcBridgeSubsystem* Bridge = Cast<UAcBridgeSubsystem>(GetOuter());
	const UAcOverlayComposite* Overlay = Bridge ? Bridge->GetDomain<UAcOverlayComposite>() : nullptr;
	return Overlay && Overlay->TakesPointerPressAt(Event.GetScreenSpacePosition(), Event.GetEffectingButton(),
		Event.GetUserIndex());
}

bool UAcBridgeInput::IsPressOverRynthWindow(const FPointerEvent& Event) const
{
	const UAcBridgeSubsystem* Bridge = Cast<UAcBridgeSubsystem>(GetOuter());
	const UAcRynthPanelsDomain* RynthPanels = Bridge ? Bridge->GetDomain<UAcRynthPanelsDomain>() : nullptr;
	return RynthPanels && RynthPanels->TakesPointerPressAt(Event.GetScreenSpacePosition(), Event.GetEffectingButton(),
		Event.GetUserIndex());
}

void UAcBridgeInput::OnLookPressed(const FInputActionValue& /*Value*/)
{
	// #3699: a look held on another button owns the look; the right button neither joins nor examines.
	if (IsGameplayInputSuppressed() || !HeldLookButtons.IsEmpty() || (UsesOriginalViewMouseSamples() && bMouseLook))
	{
		return;
	}
	// Need a live character heading to seed from, else set_heading(0) would snap+network
	// the facing. Ignore the press until the mirror has fed a heading (in-world frame).
	if (!bHaveCharHeading)
	{
		return;
	}
	// #9506: a gamepad's right click on a window, which nothing there took, does not look at what is behind it.
	if (AcGamepad::IsEnabled() && GamepadCursor.IsOn() &&
		UAcHudPanel::IsPointerOverHud(FSlateApplication::Get().GetCursorPos()))
	{
		return;
	}
	bMouseLook = true;
	bLookUsedForMouseRun = false;
	OriginalViewMouseInput.Begin(FPlatformTime::Seconds());
	CancelCameraOrbitGesture();
	SetLookCursorHidden(true);
	HeadingDeg = CharHeadingDeg; // seed from the live heading so the character doesn't snap
	LookDragAccum = 0.0f;        // click-vs-drag: fresh accumulator for this RMB hold
	SyncMouseRunState();
}

void UAcBridgeInput::OnLookReleased(const FInputActionValue& /*Value*/)
{
	// RMB click-vs-drag (retail AC examine): a release with (near) zero accumulated
	// look motion is a CLICK -> latch examine intent for the object under the cursor
	// (the raw-input capture pinned the cursor at the press point, so the release
	// cursor is the press cursor). Any real drag stays pure mouse-look. bMouseLook
	// gates it: a press swallowed pre-world (no char heading) or force-cleared by
	// focus loss never examines. A look held on another button is not this one's (#3699).
	if (!HeldLookButtons.IsEmpty() || bOriginalViewAlternateLook)
	{
		return;
	}
	if (!bUseNativeOriginalViewCamera && bMouseLook && !bLookUsedForMouseRun &&
		LookDragAccum < ExamineMaxDrag && IsMouseOverGameViewport())
	{
		bExaminePressed = true;
	}
	bMouseLook = false;
	bLookUsedForMouseRun = false;
	SyncMouseRunState();
	OriginalViewMouseInput.ClearGesture();
	// A press and release within one frame reach here after the preprocessor already showed the cursor.
	SetLookCursorHidden(false);
}

void UAcBridgeInput::OnMouseMove(const FInputActionValue& Value)
{
	if (IsGameplayInputSuppressed()) { return; }
	if (!bMouseLook || UsesOriginalViewMouseSamples())
	{
		return;
	}
	const FVector2D D = Value.Get<FVector2D>();
	LookDragAccum += static_cast<float>(FMath::Abs(D.X) + FMath::Abs(D.Y)); // click-vs-drag
	const float YawSensitivity = bUseNativeOriginalViewCamera ? OriginalViewYawSensDeg : YawSensDeg;
	const float PitchSensitivity = bUseNativeOriginalViewCamera ? OriginalViewPitchSensDeg : PitchSensDeg;
	const float YawDelta = D.X * YawSensitivity * LookHorizontalSensitivity;
	if (IsMouseLookTurning())
	{
		// Keep heading in [0,360) during long mouselook holds.
		HeadingDeg = FMath::Fmod(HeadingDeg + YawDelta, 360.0f);
		if (HeadingDeg < 0.0f) { HeadingDeg += 360.0f; }
	}
	else
	{
		PendingOrbitYawDelta += YawDelta;
		bOrbitRotated |= !D.IsNearlyZero();
	}
	const float VerticalSign = bInvertVerticalLook ? -1.0f : 1.0f;
	PitchDeg = ClampCameraPitch(PitchDeg + D.Y * PitchSensitivity * LookVerticalSensitivity * VerticalSign);
}

void UAcBridgeInput::PollOriginalViewMouse(double Now, double FrameSeconds)
{
	if (bMouseLook && UsesOriginalViewMouseSamples())
	{
		if (const TOptional<FVector2f> Counts = OriginalViewMouseInput.Poll(Now))
		{
			ApplyOriginalViewMouseSample(Counts.GetValue(), Now, FrameSeconds);
		}
	}
}

#if WITH_EDITOR
bool UAcBridgeInput::SetDiagnosticOriginalViewMouseLook(bool bHeld)
{
	const double Now = FPlatformTime::Seconds();
	if (bHeld)
	{
		if (bMouseLook || !UsesOriginalViewMouseSamples() || IsGameplayInputSuppressed() || !bHaveCharHeading)
		{
			return false;
		}
		OriginalViewMouseInput.Begin(Now);
	}
	else if (!bDiagnosticOriginalViewMouseLook)
	{
		return false;
	}
	else
	{
		OriginalViewMouseInput.ClearGesture();
	}
	// This is the logical input boundary. Only a real viewport press owns cursor capture.
	bDiagnosticOriginalViewMouseLook = bHeld;
	bMouseLook = bHeld;
	bLookUsedForMouseRun = false;
	SyncMouseRunState();
	if (AcOriginalView::IsMouseReplayTraceEnabled())
	{
		UE_LOG(LogAcBridge, Display, TEXT("AC_OV_DRAG_EDGE frame=%llu clock=%.9f held=%d ")
			TEXT("steering=%d inversion=%d sensitivity=%.6f smoothing=%.6f adjustment=%.6f"),
			GFrameCounter, Now, bHeld, bOriginalViewMouseTurning, bOriginalViewInvertMouseLook,
			OriginalViewMouseSensitivity, OriginalViewMouseSmoothing, OriginalViewAdjustmentSpeed);
	}
	return true;
}

bool UAcBridgeInput::QueueDiagnosticOriginalViewMouse(const FVector2f& Counts)
{
	if (!bDiagnosticOriginalViewMouseLook || !bMouseLook || !UsesOriginalViewMouseSamples() || Counts.ContainsNaN())
	{
		return false;
	}
	OriginalViewMouseInput.Queue(Counts);
	return true;
}
#endif

void UAcBridgeInput::ApplyOriginalViewMouseSample(const FVector2f& Counts, double Now, double FrameSeconds)
{
	const bool bTurnsPlayer = IsMouseLookTurning();
	const FVector2f Qualified = OriginalViewMouseInput.Accept(Counts, Now, OriginalViewMouseSensitivity,
		OriginalViewMouseSmoothing, bOriginalViewInvertMouseLook, bTurnsPlayer, FrameSeconds, OriginalViewAdjustmentSpeed);
#if WITH_EDITOR
	if (bDiagnosticOriginalViewMouseLook && AcOriginalView::IsMouseReplayTraceEnabled())
	{
		UE_LOG(LogAcBridge, Display, TEXT("AC_OV_DRAG_SAMPLE frame=%llu clock=%.9f counts=%.5f,%.5f qualified=%.6f,%.6f turn=%.6f"),
			GFrameCounter, Now, Counts.X, Counts.Y, Qualified.X, Qualified.Y, OriginalViewMouseInput.GetTurnRate());
	}
#endif
	if (Qualified.X != 0.0f)
	{
		OriginalViewCamera.LeaveTemporaryView();
		if (!bTurnsPlayer)
		{
			if (OriginalViewCamera.GetView() == EAcCameraView::FirstPerson)
			{
				if (UAcLobbyDomain* Lobby = NativeLobby.Get())
				{
					Lobby->RequestNativeMovementAction(Qualified.X > 0.0f ? EAcNativeMovementAction::InHeadTurnRight :
						EAcNativeMovementAction::InHeadTurnLeft);
				}
			}
			else
			{
				OriginalViewCamera.SetFollowOffset(OriginalViewCamera.GetOffset()
					.RotateAngleAxis(-8.0 * Qualified.X, FVector::UpVector));
			}
		}
	}
	if (OriginalViewCamera.HasTemporaryView() || Qualified.Y == 0.0f)
	{
		return;
	}
	const float Vertical = OriginalViewMouseInput.StartVerticalAdjustment(Qualified.Y, Now, FrameSeconds,
		OriginalViewAdjustmentSpeed);
	if (Vertical == 0.0f)
	{
		return;
	}
	if (OriginalViewCamera.GetView() == EAcCameraView::FirstPerson)
	{
		OriginalViewCamera.SetAimPitch(AcOriginalView::StepInHeadPitch(OriginalViewCamera.GetAimPitch(), Vertical > 0.0f));
	}
	else
	{
		FVector Offset = OriginalViewCamera.GetOffset();
		if (!AcOriginalView::TryMouseElevation(Offset, -(bTurnsPlayer ? 2.0 : 8.0) * Vertical))
		{
			return;
		}
		OriginalViewCamera.SetFollowOffset(Offset);
	}
	OriginalViewMouseInput.FinishVerticalAdjustment();
}

void UAcBridgeInput::OnUsePressed(const FInputActionValue& /*Value*/)
{
	if (IsGameplayInputSuppressed()) { return; }
	bUsePressed = true;
}

void UAcBridgeInput::OnShoulderPressed(const FInputActionValue& /*Value*/)
{
	if (IsGameplayInputSuppressed()) { return; }
	// 0 -> right -> left -> 0. Keep the default centered so existing players retain
	// the familiar orbit until they opt into an over-the-shoulder view.
	CameraShoulderSide = CameraShoulderSide == 0 ? 1 : (CameraShoulderSide == 1 ? -1 : 0);
}

bool UAcBridgeInput::NotifyViewportPointerDown(const FPointerEvent& Event)
{
	const bool bSuppressed = IsGameplayInputSuppressed();
	const bool bRightButtonHeld = Event.IsMouseButtonDown(EKeys::RightMouseButton);
	const FString ViewportBlocker = DescribeViewportPointerBlocker(Event);
	if (!bSuppressed && !IsKeyAwaitingRelease(EKeys::LeftMouseButton) && IsMouseLookTurning() &&
		ViewportBlocker.IsEmpty())
	{
		OrbitRefusal.Clear();
		CancelCameraOrbitGesture();
		bClickPressAccepted = false;
		bMouseLeftWorldHeld = true;
		SyncMouseRunState();
		return true;
	}
	// Same-frame press race: RMB-down already hid the cursor for mouse-look before Enhanced Input's
	// OnLookPressed fires later in this tick. Record the left hold so OnLookPressed starts mouse-run.
	if (!bSuppressed && !IsKeyAwaitingRelease(EKeys::LeftMouseButton) && bRightButtonHeld &&
		IsMouseLookButton(EKeys::RightMouseButton) && ViewportBlocker.IsEmpty())
	{
		OrbitRefusal.Clear();
		CancelCameraOrbitGesture();
		bClickPressAccepted = false;
		bMouseLeftWorldHeld = true;
		bMouseLeftParticipatedInRun = true;
		return true;
	}
	const FString Refusal = bSuppressed
		? FString::Printf(TEXT("input held back by %s"), *DescribeGameplayInputSuppression())
		: bMouseLook ? FString(TEXT("mouse-look held"))
		: bRightButtonHeld ? FString(TEXT("right button held"))
		: ViewportBlocker;
	if (!Refusal.IsEmpty())
	{
		NoteLeftPressRefused(Event, Refusal);
		CancelCameraOrbitGesture();
		bClickPressAccepted = false;
		return false;
	}
	OrbitRefusal.Clear();
	OrbitGesture.Begin(Event.GetScreenSpacePosition(), FPlatformTime::Seconds());
	bClickPressAccepted = true;
	bMouseLeftWorldHeld = true;
	bMouseLeftParticipatedInRun = false;
	return false;
}

void UAcBridgeInput::NoteLeftPressRefused(const FPointerEvent& Event, const FString& Reason)
{
	if (Event.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		OrbitRefusal.Note(Reason);
		// A press whose release was lost (input torn down mid-press) must not make this refused one look accepted.
		bClickPressAccepted = false;
	}
}

void UAcBridgeInput::ReportOrbitAbandoned(const TCHAR* Reason)
{
	if (OrbitRefusal.TakeReport(FPlatformTime::Seconds()))
	{
		UE_LOG(LogAcBridgeInput, Log, TEXT("Left drag stopped orbiting the camera: %s"), Reason);
	}
}

bool UAcBridgeInput::NotifyViewportPointerMove(const FPointerEvent& Event)
{
	if (!OrbitGesture.IsHeld())
	{
		// #8164: a refused left press dragged like an orbit says which gate refused it, so a report names it.
		const FString Refused = OrbitRefusal.TakeDragReason(Event.GetCursorDelta(),
			Event.IsMouseButtonDown(EKeys::LeftMouseButton), FPlatformTime::Seconds());
		if (!Refused.IsEmpty())
		{
			UE_LOG(LogAcBridgeInput, Log, TEXT("Left drag did not orbit the camera: %s"), *Refused);
		}
	}
	if (!Event.IsTouchEvent() && bMouseLook && UsesOriginalViewMouseSamples())
	{
#if WITH_EDITOR
		if (bDiagnosticOriginalViewMouseLook)
		{
			return false;
		}
#endif
		OriginalViewMouseInput.Queue(FVector2f(Event.GetCursorDelta()));
		return false;
	}
	if (!OrbitGesture.IsHeld())
	{
		return false;
	}
	if (IsGameplayInputSuppressed() || bMouseLook ||
		!Event.IsMouseButtonDown(EKeys::LeftMouseButton) ||
		Event.IsMouseButtonDown(EKeys::RightMouseButton))
	{
		if (Event.IsMouseButtonDown(EKeys::LeftMouseButton) && IsGameplayInputSuppressed())
		{
			ReportOrbitAbandoned(*FString::Printf(TEXT("input held back by %s"), *DescribeGameplayInputSuppression()));
		}
		CancelCameraOrbitGesture();
		return false;
	}
	const FVector2D Delta = Event.GetCursorDelta();
	// A gesture that began in the world owns its drag through release, even across
	// HUD geometry. Never steal a HUD-originated drag (the down preprocessor gates it).
	// #3490: past the threshold, a press on an object that can be picked up drags it instead (retail's drag
	// from the world into the Inventory). Asked before Move, so the pick still reads the press, not an orbit.
	const bool bCrossesDragThreshold = OrbitGesture.CrossesDragThreshold(Delta);
	if (bCrossesDragThreshold && WorldDragStarter.IsBound() &&
		WorldDragStarter.Execute(OrbitGesture.GetPressPosition(), Event))
	{
		CancelCameraOrbitGesture();
		CancelMouseRun();
		return true;
	}
	if (bOriginalViewBindings && bCrossesDragThreshold)
	{
		// Empty-world left drags cancel the click. They never enter camera orbit.
		ReportOrbitAbandoned(TEXT("Original View's keys are live"));
		CancelCameraOrbitGesture();
		return false;
	}
	const bool bWasDragging = OrbitGesture.IsDragging();
	if (!OrbitGesture.Move(Delta)) { return false; }
	if (!bWasDragging && !AcquireGestureCapture(&Event, OrbitGesture.GetPressPosition()))
	{
		ReportOrbitAbandoned(TEXT("the game viewport refused the mouse capture"));
		CancelCameraOrbitGesture();
		return false;
	}
	// RMB's Mouse2D action inherits this legacy axis scalar from Enhanced Input
	// (0.07 by default). Slate deltas have not passed through that modifier.
	FInputAxisProperties MouseProperties;
	const APlayerController* PC = BoundPC.Get();
	const float MouseScale = PC && PC->PlayerInput &&
		PC->PlayerInput->GetAxisProperties(EKeys::Mouse2D, MouseProperties)
		? MouseProperties.Sensitivity : 1.0f;
	PendingOrbitYawDelta += Delta.X * MouseScale * YawSensDeg * LookHorizontalSensitivity;
	const float VerticalSign = bInvertVerticalLook ? -1.0f : 1.0f;
	// Slate Y is down; Enhanced Input Mouse2D Y is up.
	PitchDeg = ClampCameraPitch(PitchDeg - Delta.Y * MouseScale * PitchSensDeg *
		LookVerticalSensitivity * VerticalSign);
	bOrbitRotated |= !Delta.IsNearlyZero();
	return true;
}

bool UAcBridgeInput::NotifyViewportPointerUp(const FPointerEvent& Event)
{
	const bool bParticipatedInRun = bMouseLeftParticipatedInRun || bMouseRunActive;
	bMouseLeftWorldHeld = false;
	bMouseLeftParticipatedInRun = false;
	SyncMouseRunState();
	if (bParticipatedInRun)
	{
		OrbitRefusal.Clear();
		bClickPressAccepted = false;
		OrbitGesture.Cancel();
		return true;
	}
	const bool bWasDragging = OrbitGesture.IsDragging();
	const FVector2D ReleasePosition = Event.GetScreenSpacePosition();
	FAcWorldClickRelease Release;
	Release.ViewportBlocker = DescribeViewportPointerBlocker(Event);
	const bool bOverHud = UAcHudPanel::IsPointerOverHud(ReleasePosition);
	const bool bSuppressed = IsGameplayInputSuppressed();
	const bool bOverWorld = !bSuppressed && !bMouseLook && Release.ViewportBlocker.IsEmpty() && !bOverHud;
	Release.bPressAccepted = bClickPressAccepted;
	Release.bPressHeld = OrbitGesture.IsHeld();
	Release.bDragged = bWasDragging;
	Release.PressRefusal = OrbitRefusal.GetReason();
	OrbitRefusal.Clear(); // a refusal belongs to its press only
	bClickPressAccepted = false;
	const int32 ClickCount = OrbitGesture.End(bOverWorld);
	bSelectPressed |= ClickCount > 0;
	bUsePressed |= ClickCount == 2;
	if (Event.GetEffectingButton() == EKeys::LeftMouseButton && ClickCount == 0 && !bWasDragging)
	{
		// #7462, #8422: a left click that latches no select says why, so a player's log names a stuck gate.
		Release.Suppression = bSuppressed ? DescribeGameplayInputSuppression() : FString();
		Release.bMouseLook = bMouseLook;
		Release.HudAtRelease = bOverHud ? UAcHudPanel::DescribePointerBlockersAt(ReleasePosition) : FString();
		const FString Reason = Release.DescribeDroppedClick(ClickCount);
		if (!Reason.IsEmpty() && DroppedWorldClickLog.ShouldLog(Reason, FPlatformTime::Seconds()))
		{
			UE_LOG(LogAcBridgeInput, Log, TEXT("Left click selected nothing at screen (%.0f, %.0f): %s"),
				ReleasePosition.X, ReleasePosition.Y, *Reason);
		}
	}
	ReleaseCameraOrbitCapture();
	return bWasDragging;
}

bool UAcBridgeInput::AcquireGestureCapture(const FPointerEvent* Event, const TOptional<FVector2D>& ScreenPress)
{
	// The cursor hidden and held in place, with raw deltas: while the viewport holds this capture it also feeds them
	// to Mouse2D, as during the right button's own capture.
	const APlayerController* PlayerController = BoundPC.Get();
	UGameViewportClient* Viewport = PlayerController && PlayerController->GetWorld()
		? PlayerController->GetWorld()->GetGameViewport() : nullptr;
	const TSharedPtr<SViewport> Widget = Viewport ? Viewport->GetGameViewportWidget() : nullptr;
	FWidgetPath WidgetPath;
	if (!FSlateApplication::IsInitialized() || !Widget.IsValid() ||
		!FSlateApplication::Get().GeneratePathToWidgetUnchecked(Widget.ToSharedRef(), WidgetPath))
	{
		return false;
	}
	SetLookCursorHidden(true);
	// Before the capture: over remote desktop its simulated raw input reads the cursor's bounds as it starts.
	HoldLookCursor(ScreenPress);
	OrbitCapturedViewport = Widget;
	bOrbitCaptureTaken = true;
	FSlateApplication::Get().ProcessReply(WidgetPath,
		FReply::Handled().UseHighPrecisionMouseMovement(Widget.ToSharedRef()).SetUserFocus(Widget.ToSharedRef()),
		nullptr, Event, Event ? Event->GetUserIndex() : 0);
	return true;
}

void UAcBridgeInput::BeginOriginalViewAlternateLook()
{
	if (!UsesOriginalViewMouseSamples() || bMouseLook || !bHaveCharHeading || IsGameplayInputSuppressed() ||
		!AcAppFocus::HasInputFocus() || !IsMouseOverGameViewport())
	{
		return;
	}
	CancelCameraOrbitGesture();
	if (AcquireGestureCapture(nullptr, {}))
	{
		OriginalViewMouseInput.Begin(FPlatformTime::Seconds());
		bMouseLook = true;
		bOriginalViewAlternateLook = true;
		bLookUsedForMouseRun = false;
		SyncMouseRunState();
	}
}

void UAcBridgeInput::EndOriginalViewAlternateLook()
{
	if (bOriginalViewAlternateLook)
	{
		bOriginalViewAlternateLook = false;
		bMouseLook = false;
		bLookUsedForMouseRun = false;
		SyncMouseRunState();
		OriginalViewMouseInput.ClearGesture();
		ReleaseCameraOrbitCapture();
	}
}

void UAcBridgeInput::BeginButtonLook(const FPointerEvent& Event)
{
	// #3699: mouse-look held on a button other than the right one (only the right button reaches Enhanced Input).
	// The same look as OnLookPressed, under the capture a left-button orbit takes. A second look button joins it; a
	// right-button look already held keeps the look to itself (bMouseLook below), as this one does from OnLookPressed.
	if (!HeldLookButtons.IsEmpty())
	{
		HeldLookButtons.AddUnique(Event.GetEffectingButton());
		return;
	}
	if (IsGameplayInputSuppressed() || bMouseLook || !bHaveCharHeading || (!IsMouseOverGameViewport() && !bMouseLeftWorldHeld))
	{
		return;
	}
	const FVector2D LookPress = FindLookPress(Event);
	CancelCameraOrbitGesture();
	if (!AcquireGestureCapture(&Event, LookPress))
	{
		return;
	}
	bMouseLook = true;
	bLookUsedForMouseRun = false;
	OriginalViewMouseInput.Begin(FPlatformTime::Seconds());
	HeldLookButtons.Add(Event.GetEffectingButton());
	HeadingDeg = CharHeadingDeg;
	LookDragAccum = 0.0f;
	SyncMouseRunState();
}

void UAcBridgeInput::EndButtonLook(const FKey& Button)
{
	// The look ends with the last of its buttons.
	if (HeldLookButtons.Remove(Button) == 0 || !HeldLookButtons.IsEmpty())
	{
		return;
	}
	bMouseLook = false;
	bLookUsedForMouseRun = false;
	SyncMouseRunState();
	OriginalViewMouseInput.ClearGesture();
	ReleaseCameraOrbitCapture();
}

void UAcBridgeInput::BeginExamineClick()
{
	// #3699: with mouse-look off the right button, a right click without a drag examines, as retail's does.
	bExamineClickHeld = !IsGameplayInputSuppressed() && !bMouseLook && IsMouseOverGameViewport();
	ExamineClickTravel = 0.0f;
}

void UAcBridgeInput::NotifyExamineClickMove(const FPointerEvent& Event)
{
	if (bExamineClickHeld)
	{
		ExamineClickTravel += static_cast<float>(Event.GetCursorDelta().Size());
	}
}

void UAcBridgeInput::EndExamineClick()
{
	if (bExamineClickHeld && (bUseNativeOriginalViewCamera || ExamineClickTravel <= ExamineClickMaxTravelPx) &&
		!IsGameplayInputSuppressed() &&
		IsMouseOverGameViewport())
	{
		bExaminePressed = true;
	}
	bExamineClickHeld = false;
}

void UAcBridgeInput::ReleaseCameraOrbitCapture()
{
	if (!HeldLookButtons.IsEmpty() || bOriginalViewAlternateLook)
	{
		return; // a button look holds this capture until EndButtonLook (a left click mid-look must not drop it)
	}
	if (const TSharedPtr<SViewport> Widget = OrbitCapturedViewport.Pin())
	{
		if (FSlateApplication::IsInitialized() && Widget->HasMouseCapture() && !bMouseLook)
		{
			FWidgetPath WidgetPath;
			FSlateApplication::Get().GeneratePathToWidgetUnchecked(
				Widget.ToSharedRef(), WidgetPath, EVisibility::All);
			FSlateApplication::Get().ProcessReply(WidgetPath,
				FReply::Handled().ReleaseMouseCapture(), nullptr, nullptr);
		}
	}
	// Even when the viewport went away mid-gesture; but only for a capture taken here: a right-button look hides the
	// cursor for itself, a moment before bMouseLook says so.
	if (bOrbitCaptureTaken)
	{
		bOrbitCaptureTaken = false;
		SetLookCursorHidden(bMouseLook);
	}
	OrbitCapturedViewport.Reset();
}

void UAcBridgeInput::CancelCameraOrbitGesture()
{
	OrbitGesture.Cancel();
	// Keep already-sampled camera motion until the camera consumes it. The physical
	// button can be up before Slate routes its queued release (notably quick flicks).
	// Focus/modal teardown discards pending motion explicitly in ReleaseHeldInput.
	ReleaseCameraOrbitCapture();
}

void UAcBridgeInput::SyncMouseRunState()
{
	const bool bActive = bMouseLeftWorldHeld && IsMouseLookTurning() && !IsWorldMovementInterrupted();
	if (bActive)
	{
		if (!bMouseRunActive)
		{
			CancelCameraOrbitGesture();
			bClickPressAccepted = false;
		}
		bMouseRunActive = true;
		bMouseLeftParticipatedInRun = true;
		bLookUsedForMouseRun = true;
	}
	else
	{
		bMouseRunActive = false;
	}
}

void UAcBridgeInput::CancelMouseRun(bool bPreserveLeftConsumed)
{
	const bool bKeepConsumed = bPreserveLeftConsumed && (bMouseLeftParticipatedInRun || bMouseRunActive);
	bMouseLeftWorldHeld = false;
	bMouseRunActive = false;
	bMouseLeftParticipatedInRun = bKeepConsumed;
}

bool UAcBridgeInput::IsWorldMovementInterrupted() const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (WorldMovementInterruptedForTest.IsSet())
	{
		return WorldMovementInterruptedForTest.GetValue();
	}
	if (InWorldOverrideForTest.IsSet() && !InWorldOverrideForTest.GetValue())
	{
		return true;
	}
#endif
	const UAcBridgeSubsystem* Bridge = Cast<UAcBridgeSubsystem>(GetOuter());
	if (!Bridge)
	{
		return false;
	}
	if (!Bridge->WasLastFrameInWorld())
	{
		return true;
	}
	if (const UAcTeleportGate* TeleportGate = Bridge->GetDomain<UAcTeleportGate>();
		TeleportGate && TeleportGate->IsHolding())
	{
		return true;
	}
	if (const UAcUiModel* UiModel = Bridge->GetUiModel())
	{
		const FAcUiVitals& Vitals = UiModel->GetVitals();
		if (Vitals.bValid && Vitals.HealthCurrent <= 0)
		{
			return true;
		}
	}
	return false;
}

void UAcBridgeInput::ReconcileWorldInterruptions()
{
	bool bNewPortal = false;
	if (const UAcBridgeSubsystem* Bridge = Cast<UAcBridgeSubsystem>(GetOuter()))
	{
		if (const UAcTeleportGate* TeleportGate = Bridge->GetDomain<UAcTeleportGate>())
		{
			const int32 Holds = TeleportGate->GetHoldsBegun();
			bNewPortal = Holds != LastObservedPortalHolds;
			LastObservedPortalHolds = Holds;
		}
	}
	if (bNewPortal || IsWorldMovementInterrupted())
	{
		CancelMouseRun(true);
	}
}

uint32 UAcBridgeInput::ComposeMovementButtonMask(uint32 BaseMask) const
{
	return IsMouseRunActive() ? (BaseMask | AC_IN_FORWARD) : BaseMask;
}

bool UAcBridgeInput::ConsumeCameraOrbitRotation(float& OutYawDelta)
{
	OutYawDelta = PendingOrbitYawDelta;
	PendingOrbitYawDelta = 0.0f;
	const bool bRotated = bOrbitRotated;
	bOrbitRotated = false;
	return bRotated;
}

void UAcBridgeInput::NotifyWheelPointer(const FPointerEvent& Event)
{
	// #2430: one rule for the whole UI, the one a press follows. A scroll box at its end (EConsumeMouseWheel::
	// WhenScrollingPossible, SScrollBox's default) leaves the wheel unhandled, so it bubbles to the viewport and
	// Enhanced Input; what is under the pointer decides instead. Every window, HUD panel, menu plate and shell
	// registers its exact interactive bounds as a pointer blocker, so this needs no per-surface handling, and a
	// HUD panel's see-through room (not a blocker) still zooms. Popups (a dropdown's list) sit outside the viewport
	// and never reach it. Slate routes each wheel event right after the preprocessors see it, and the viewport
	// client asks IsWheelKeyOverHud as that event arrives, before Enhanced Input sums the frame's wheel: each event
	// is judged by its own place.
	bWheelOverHud = UAcHudPanel::IsPointerOverHud(Event.GetScreenSpacePosition());
	++WheelEventSerial;
}

bool UAcBridgeInput::IsWheelKeyOverHud(const FKey& Key) const
{
	return bWheelOverHud && (Key == EKeys::MouseWheelAxis || Key == EKeys::MouseScrollUp || Key == EKeys::MouseScrollDown);
}

void UAcBridgeInput::PollOriginalViewCameraPreferences()
{
	if (bUseNativeOriginalViewCamera && OriginalViewControlPreferences.Poll(Cast<UAcBridgeSubsystem>(GetOuter())))
	{
		OriginalViewAdjustmentSpeed = AcOriginalView::ParseCameraAdjustmentSpeed(
			OriginalViewControlPreferences.Read(TEXT("Camera.AdjustmentSpeed")));
		OriginalViewCamera.SetStiffnessPreference(AcOriginalView::ParseCameraStiffness(
			OriginalViewControlPreferences.Read(TEXT("Camera.Stiffness"))));
		const FString MouseTurning = OriginalViewControlPreferences.Read(TEXT("Input.UseMouseTurning")).TrimStartAndEnd();
		const bool bMouseTurning = MouseTurning.Equals(TEXT("True"), ESearchCase::IgnoreCase) || MouseTurning == TEXT("1");
		if (bOriginalViewMouseTurning != bMouseTurning)
		{
			bOriginalViewMouseTurning = bMouseTurning;
			SyncMouseRunState();
			if (APlayerController* PlayerController = BoundPC.Get())
			{
				ApplyLookCaptureMode(*PlayerController);
			}
		}
		const FString InvertMouse = OriginalViewControlPreferences.Read(TEXT("Input.InvertMouseLookYAxis")).TrimStartAndEnd();
		bOriginalViewInvertMouseLook = InvertMouse.Equals(TEXT("True"), ESearchCase::IgnoreCase) || InvertMouse == TEXT("1");
		const FString MouseSensitivity = OriginalViewControlPreferences.Read(TEXT("Input.MouseLookSensitivity")).TrimStartAndEnd();
		OriginalViewMouseSensitivity = MouseSensitivity.IsNumeric() ? FMath::Max(0.0f, FCString::Atof(*MouseSensitivity)) : 0.25f;
		const FString MouseSmoothing = OriginalViewControlPreferences.Read(TEXT("Input.MouseLookSmoothingAmount")).TrimStartAndEnd();
		OriginalViewMouseSmoothing = MouseSmoothing.IsNumeric() ? FMath::Clamp(FCString::Atof(*MouseSmoothing), 0.0f, 1.0f) : 0.0f;
	}
}

void UAcBridgeInput::RequestOriginalViewHeadingStep(EAcCameraRotation Direction)
{
	if (UAcLobbyDomain* Lobby = NativeLobby.Get())
	{
		Lobby->RequestNativeMovementAction(Direction == EAcCameraRotation::Right ? EAcNativeMovementAction::InHeadTurnRight :
			EAcNativeMovementAction::InHeadTurnLeft);
	}
}

void UAcBridgeInput::ApplyHeldCameraKeys(float DeltaSeconds)
{
	if (bUseNativeOriginalViewCamera)
	{
		// Alternate arrows still deliver their edges while mouse-look suspends repeats.
		RefreshOriginalViewAlternateArrows();
		if (bMouseLook)
		{
			return;
		}
		const double Now = FPlatformTime::Seconds();
		const double FrameSeconds = OriginalViewCamera.GetZoomFrameSeconds(DeltaSeconds);
		if (const TOptional<EAcCameraRotation> Turn =
			OriginalViewCamera.UpdateRotation(Now, FrameSeconds, OriginalViewAdjustmentSpeed, GFrameCounter))
		{
			RequestOriginalViewHeadingStep(Turn.GetValue());
		}
		OriginalViewCamera.UpdateZoom(Now, FrameSeconds, OriginalViewAdjustmentSpeed);
		OriginalViewCamera.UpdateElevation(Now, FrameSeconds, OriginalViewAdjustmentSpeed, bOriginalViewMouseTurning);
		return;
	}
	static const FName RotateLeft(TEXT("camera.rotate_left"));
	static const FName RotateRight(TEXT("camera.rotate_right"));
	static const FName RotateUp(TEXT("camera.rotate_up"));
	static const FName RotateDown(TEXT("camera.rotate_down"));
	static const FName MoveToward(TEXT("camera.move_toward"));
	static const FName MoveAway(TEXT("camera.move_away"));
	float Yaw = 0.0f;
	float Pitch = 0.0f;
	float Zoom = 0.0f;
	// Retail names the camera's orbit around the character. The follow rig stores
	// the lens rotation toward the character, which changes in the opposite direction.
	for (const int32 Index : ActiveRuntimeBindings)
	{
		if (!RuntimeBindings.IsValidIndex(Index))
		{
			continue;
		}
		const FName ActionId = RuntimeBindings[Index].ActionId;
		Yaw += ActionId == RotateLeft ? 1.0f : ActionId == RotateRight ? -1.0f : 0.0f;
		Pitch += ActionId == RotateDown ? 1.0f : ActionId == RotateUp ? -1.0f : 0.0f;
		Zoom += ActionId == MoveAway ? 1.0f : ActionId == MoveToward ? -1.0f : 0.0f;
	}
	for (const int32 Index : ActiveDecalBindings)
	{
		const FName ActionId = DecalBindings[Index].ActionId;
		Yaw += ActionId == RotateLeft ? 1.0f : ActionId == RotateRight ? -1.0f : 0.0f;
		Pitch += ActionId == RotateDown ? 1.0f : ActionId == RotateUp ? -1.0f : 0.0f;
		Zoom += ActionId == MoveAway ? 1.0f : ActionId == MoveToward ? -1.0f : 0.0f;
	}
	// #5943: retail's CameraAlternateControls while its key is held: Left / Right turn the camera, Up / Down raise and
	// lower it (re/wire/original-view-camera.md, "The alternate camera keys").
	if (IsAlternateCameraHeld() && !IsGameTextEntryFocused())
	{
		const auto Held = [this](const FKey& Key) { return IsArrowKeyHeld(Key) ? 1.0f : 0.0f; };
		Yaw += Held(EKeys::Left) - Held(EKeys::Right);
		Pitch += Held(EKeys::Down) - Held(EKeys::Up);
	}
	// In-head rotation is a turn in place, so Left still aims to the left.
	const float YawDirection = CameraView == EAcCameraView::FirstPerson ? -1.0f : 1.0f;
	const float YawDelta = YawDirection * FMath::Clamp(Yaw, -1.0f, 1.0f) * CameraKeyYawDegPerSecond * DeltaSeconds;
	if (YawDelta != 0.0f)
	{
		PendingOrbitYawDelta += YawDelta;
		bOrbitRotated = true;
	}
	const float PitchDelta = FMath::Clamp(Pitch, -1.0f, 1.0f) * CameraKeyPitchDegPerSecond * DeltaSeconds;
	PitchDeg = ClampCameraPitch(PitchDeg + PitchDelta);
	if (Zoom != 0.0f)
	{
		ZoomCamera(FMath::Clamp(Zoom, -1.0f, 1.0f) * CameraKeyZoomCmPerSecond * DeltaSeconds);
	}
}

bool UAcBridgeInput::DispatchCameraBinding(FName ActionId)
{
	if (ActionId == TEXT("camera.shoulder"))
	{
		OnShoulderPressed(FInputActionValue(true));
	}
	else if (ActionId == TEXT("camera.view_default"))
	{
		ResetCameraView();
	}
	else if (ActionId == TEXT("camera.recenter"))
	{
		bCameraRecenterRequested |= !GamepadLockOn.Toggle();
	}
	else if (ActionId == TEXT("camera.look_down"))
	{
		LookDown();
	}
	else if (ActionId == TEXT("camera.first_person"))
	{
		ToggleCameraView(EAcCameraView::FirstPerson);
	}
	else if (ActionId == TEXT("camera.map_view"))
	{
		ToggleCameraView(EAcCameraView::Map);
	}
	else
	{
		return false;
	}
	return true;
}

static const TPair<FKey, FName> OriginalViewAlternateCameraKeys[] = {
	{EKeys::Left, TEXT("camera.rotate_left")},
	{EKeys::Right, TEXT("camera.rotate_right")},
	{EKeys::Up, TEXT("camera.rotate_up")},
	{EKeys::Down, TEXT("camera.rotate_down")},
};

void UAcBridgeInput::RefreshOriginalViewAlternateArrows()
{
	if (!bUseNativeOriginalViewCamera)
	{
		return;
	}
	const uint32 Previous = OriginalViewAlternateArrowMask;
	OriginalViewAlternateArrowMask = 0;
	if (IsAlternateCameraHeld() && !IsGameTextEntryFocused() && !IsGameplayInputSuppressed())
	{
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(OriginalViewAlternateCameraKeys); ++Index)
		{
			// An arrow held through a transition turns the camera only after its release.
			const FKey& Arrow = OriginalViewAlternateCameraKeys[Index].Key;
			if (IsArrowKeyHeld(Arrow) && !IsKeyAwaitingRelease(Arrow))
			{
				OriginalViewAlternateArrowMask |= 1u << Index;
			}
		}
	}
	const uint32 Released = Previous & ~OriginalViewAlternateArrowMask;
	const uint32 Pressed = OriginalViewAlternateArrowMask & ~Previous;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(OriginalViewAlternateCameraKeys); ++Index)
	{
		if (Released & (1u << Index))
		{
			DispatchOriginalViewCameraAdjustment(OriginalViewAlternateCameraKeys[Index].Value, false);
		}
	}
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(OriginalViewAlternateCameraKeys); ++Index)
	{
		if (Pressed & (1u << Index))
		{
			DispatchOriginalViewCameraAdjustment(OriginalViewAlternateCameraKeys[Index].Value, true);
		}
	}
}

bool UAcBridgeInput::DispatchOriginalViewCameraAdjustment(FName ActionId, bool bPressed)
{
	static const FName MoveToward(TEXT("camera.move_toward"));
	static const FName MoveAway(TEXT("camera.move_away"));
	static const FName RotateLeft(TEXT("camera.rotate_left"));
	static const FName RotateRight(TEXT("camera.rotate_right"));
	static const FName Raise(TEXT("camera.rotate_up"));
	static const FName Lower(TEXT("camera.rotate_down"));
	const bool bZoom = ActionId == MoveToward || ActionId == MoveAway;
	const bool bRotate = ActionId == RotateLeft || ActionId == RotateRight;
	const bool bElevate = ActionId == Raise || ActionId == Lower;
	if (!bUseNativeOriginalViewCamera || (!bZoom && !bRotate && !bElevate))
	{
		return false;
	}
	if (bPressed)
	{
		const double Now = FPlatformTime::Seconds();
		const double FrameSeconds = OriginalViewCamera.GetZoomFrameSeconds(FApp::GetDeltaTime());
		if (bZoom)
		{
			OriginalViewCamera.SetZoom(ActionId == MoveToward ? EAcCameraZoom::Closer : EAcCameraZoom::Farther,
				true, Now, FrameSeconds, OriginalViewAdjustmentSpeed);
		}
		else if (bRotate)
		{
			const EAcCameraRotation Direction = ActionId == RotateLeft ? EAcCameraRotation::Left : EAcCameraRotation::Right;
			if (OriginalViewCamera.PressRotation(Direction, Now, FrameSeconds, OriginalViewAdjustmentSpeed, GFrameCounter))
			{
				RequestOriginalViewHeadingStep(Direction);
			}
		}
		else
		{
			OriginalViewCamera.SetElevation(ActionId == Raise ? EAcCameraElevation::Raise : EAcCameraElevation::Lower,
				Now, FrameSeconds, OriginalViewAdjustmentSpeed, bOriginalViewMouseTurning);
		}
		return true;
	}
	for (const int32 Index : ActiveRuntimeBindings)
	{
		if (RuntimeBindings.IsValidIndex(Index) && RuntimeBindings[Index].ActionId == ActionId)
		{
			return true;
		}
	}
	for (const int32 Index : ActiveDecalBindings)
	{
		if (DecalBindings[Index].ActionId == ActionId)
		{
			return true;
		}
	}
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(OriginalViewAlternateCameraKeys); ++Index)
	{
		if ((OriginalViewAlternateArrowMask & (1u << Index)) && OriginalViewAlternateCameraKeys[Index].Value == ActionId)
		{
			return true;
		}
	}
	if (bZoom)
	{
		OriginalViewCamera.ReleaseZoom(ActionId == MoveToward ? EAcCameraZoom::Closer : EAcCameraZoom::Farther);
	}
	else if (bRotate)
	{
		OriginalViewCamera.ReleaseRotation();
	}
	else
	{
		OriginalViewCamera.ReleaseElevation(ActionId == Raise ? EAcCameraElevation::Raise : EAcCameraElevation::Lower);
	}
	return true;
}

void UAcBridgeInput::ResetCameraView()
{
	// #3698: retail's CameraViewDefault: behind the character at the default distance and tilt, centered.
	if (GetCameraView() == EAcCameraView::FirstPerson)
	{
		OriginalViewMouseInput.ClearGesture();
	}
	if (bUseNativeOriginalViewCamera)
	{
		OriginalViewCamera.SetDefaultView();
	}
	else
	{
		CameraView = EAcCameraView::Follow;
		PitchDeg = DefaultPitchDeg;
		// #8415: the player's default distance (Settings > Controls); Original View keeps retail's above.
		ArmLengthCm = PreferredArmLengthCm;
	}
	CameraShoulderSide = 0;
	bCameraRecenterRequested = true;
}

void UAcBridgeInput::SetDefaultFollowDistanceCm(float ArmCm)
{
	const float NewDefault = FMath::IsFinite(ArmCm) ? FMath::Clamp(ArmCm, ArmMinCm, ArmMaxCm) : DefaultArmLengthCm;
	// A camera still where the old default put it (a new session's start, or the reset key's) takes the new one, so
	// the setting shows at once and a new session starts there; a distance the player zoomed to stays theirs.
	if (FMath::IsNearlyEqual(ArmLengthCm, PreferredArmLengthCm, 0.5f))
	{
		ArmLengthCm = NewDefault;
	}
	PreferredArmLengthCm = NewDefault;
}

bool UAcBridgeInput::GetRemasteredFollowDistanceCm(float& OutArmCm) const
{
	// First person and map mode draw at their own distances; only the follow view shows the distance it keeps.
	if (bUseNativeOriginalViewCamera || CameraView != EAcCameraView::Follow)
	{
		return false;
	}
	OutArmCm = ArmLengthCm;
	return true;
}

void UAcBridgeInput::LookDown()
{
	if (bUseNativeOriginalViewCamera)
	{
		OriginalViewCamera.ToggleLookDown();
		return;
	}
	LeaveCameraView();
	PitchDeg = PitchMinDeg;
}

void UAcBridgeInput::ToggleCameraView(EAcCameraView View)
{
	if (bUseNativeOriginalViewCamera)
	{
		if (View == EAcCameraView::Map)
		{
			OriginalViewCamera.ToggleMap();
		}
		else if (View == EAcCameraView::FirstPerson)
		{
			if (OriginalViewCamera.GetView() != View)
			{
				OriginalViewMouseInput.ClearGesture();
			}
			OriginalViewCamera.SetInHeadView();
			bCameraRecenterRequested = true;
		}
		return;
	}
	if (CameraView == View)
	{
		LeaveCameraView();
		return;
	}
	if (CameraView == EAcCameraView::Follow)
	{
		FollowPitchDeg = PitchDeg;
	}
	if (CameraView != View)
	{
		OriginalViewMouseInput.ClearGesture();
	}
	CameraView = View;
	PitchDeg = View == EAcCameraView::FirstPerson ? 0.0f : FollowPitchDeg;
	bCameraRecenterRequested = true;
}

void UAcBridgeInput::LeaveCameraView()
{
	if (CameraView != EAcCameraView::Follow)
	{
		OriginalViewMouseInput.ClearGesture();
		CameraView = EAcCameraView::Follow;
		PitchDeg = FollowPitchDeg;
	}
}

void UAcBridgeInput::ZoomCamera(float DeltaCm)
{
	if (CameraView == EAcCameraView::FirstPerson)
	{
		// Retail: moving the camera away from the head leaves first person at the closest view behind; toward it
		// there is nowhere to go.
		if (DeltaCm > 0.0f)
		{
			LeaveCameraView();
			ArmLengthCm = ArmMinCm;
		}
		return;
	}
	// Retail's zoom leaves map mode, from the follow view it kept.
	LeaveCameraView();
	ArmLengthCm = FMath::Clamp(ArmLengthCm + DeltaCm, ArmMinCm, ArmMaxCm);
}

float UAcBridgeInput::GetCameraPitchDeg() const
{
	if (!bUseNativeOriginalViewCamera)
	{
		return PitchDeg;
	}
	if (GetCameraView() == EAcCameraView::FirstPerson)
	{
		return OriginalViewCamera.GetAimPitch();
	}
	const FVector Offset = OriginalViewCamera.GetFollowOffset();
	return DefaultPitchDeg + FMath::RadiansToDegrees(FMath::Atan(0.30) - FMath::Atan2(Offset.Z, Offset.Size2D()));
}

float UAcBridgeInput::GetCameraArmLengthCm() const
{
	const double DefaultStockArmCm = FVector(275.0, 0.0, 82.5).Size();
	return bUseNativeOriginalViewCamera ? DefaultArmLengthCm * OriginalViewCamera.GetFollowOffset().Size() / DefaultStockArmCm
		: ArmLengthCm;
}

void UAcBridgeInput::RestoreCameraPose(EAcCameraView View, float Pitch, float ArmLength, int32 ShoulderSide,
	const FAcOriginalViewViewpoint* OriginalViewBase)
{
	if (bUseNativeOriginalViewCamera)
	{
		if (OriginalViewBase)
		{
			OriginalViewCamera.RestoreViewpoint(*OriginalViewBase);
		}
		else
		{
			OriginalViewCamera.SetDefaultView();
			if (View == EAcCameraView::FirstPerson)
			{
				OriginalViewCamera.SetInHeadView();
				OriginalViewCamera.SetAimPitch(ClampCameraPitch(Pitch));
			}
			else
			{
				OriginalViewCamera.SetFollowOffset(AcOriginalView::MakeFollowOffset(ClampCameraPitch(Pitch),
					AcOriginalView::ClampFollowArm(ArmLength)));
			}
		}
		if (View == EAcCameraView::Map)
		{
			OriginalViewCamera.ToggleMap();
		}
		else if (View == EAcCameraView::LookDown)
		{
			OriginalViewCamera.ToggleLookDown();
		}
		OriginalViewMouseInput.ClearGesture();
		bCameraRecenterRequested = true;
		CameraShoulderSide = FMath::Clamp(ShoulderSide, -1, 1);
		return;
	}
	if (View == EAcCameraView::LookDown)
	{
		View = EAcCameraView::Follow;
	}
	if (View != CameraView)
	{
		OriginalViewMouseInput.ClearGesture();
	}
	CameraView = View;
	PitchDeg = ClampCameraPitch(Pitch);
	if (View == EAcCameraView::Follow)
	{
		FollowPitchDeg = PitchDeg;
	}
	else
	{
		// As ToggleCameraView: first person and map mode face along the character.
		bCameraRecenterRequested = true;
	}
	ArmLengthCm = FMath::Clamp(ArmLength, ArmMinCm, ArmMaxCm);
	CameraShoulderSide = FMath::Clamp(ShoulderSide, -1, 1);
}

void UAcBridgeInput::AddCameraOrbitYaw(float DeltaDeg)
{
	PendingOrbitYawDelta += DeltaDeg;
	bOrbitRotated = true;
}

float UAcBridgeInput::ClampCameraPitch(float Pitch) const
{
	if (bUseNativeOriginalViewCamera && GetCameraView() == EAcCameraView::FirstPerson)
	{
		return FMath::Clamp(Pitch, -OriginalViewInHeadPitchLimitDeg, OriginalViewInHeadPitchLimitDeg);
	}
	return FMath::Clamp(Pitch, PitchMinDeg,
		CameraView == EAcCameraView::FirstPerson ? FirstPersonPitchMaxDeg : PitchMaxDeg);
}

bool UAcBridgeInput::ConsumeCameraRecenter()
{
	const bool bRequested = bCameraRecenterRequested;
	bCameraRecenterRequested = false;
	return bRequested;
}

void UAcBridgeInput::OnZoom(const FInputActionValue& Value)
{
	if (!IsGameplayInputSuppressed())
	{
		ZoomCamera(-Value.Get<float>() * ZoomStepCm);
	}
}

bool UAcBridgeInput::HandleOriginalViewWheel(const FKey& Key)
{
	const bool bCloser = Key == EKeys::MouseScrollUp;
	if (!bUseNativeOriginalViewCamera || (!bCloser && Key != EKeys::MouseScrollDown))
	{
		return false;
	}
	if (!IsGameplayInputSuppressed() && OriginalViewKeymap && OriginalViewKeymap->HasWheelZoomBinding(bCloser))
	{
		const EAcCameraZoom Direction = bCloser ? EAcCameraZoom::Closer : EAcCameraZoom::Farther;
		OriginalViewCamera.SetZoom(Direction, true, FPlatformTime::Seconds(),
			OriginalViewCamera.GetZoomFrameSeconds(FApp::GetDeltaTime()), OriginalViewAdjustmentSpeed);
		OriginalViewCamera.ReleaseZoom(Direction);
	}
	return true;
}
