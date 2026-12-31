#include "MattekarGameViewportClient.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "Engine/Console.h"
#include "Engine/GameEngine.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/InputSettings.h"
#include "HAL/IConsoleManager.h"
#include "MattekarCursorSubsystem.h"
#include "MattekarGameUserSettings.h"
#include "MattekarViewportRenderTarget.h"
#include "RenderingThread.h"
#include "UnrealClient.h"

#if WITH_DEV_AUTOMATION_TESTS
void UMattekarGameViewportClient::AddViewportWidgetContent(TSharedRef<SWidget> ViewportContent, int32 ZOrder)
{
	Super::AddViewportWidgetContent(ViewportContent, ZOrder);
	PresentationOwners.RecordWidget(ViewportContent);
}

void UMattekarGameViewportClient::AddViewportWidgetForPlayer(ULocalPlayer* Player,
	TSharedRef<SWidget> ViewportContent, int32 ZOrder)
{
	Super::AddViewportWidgetForPlayer(Player, ViewportContent, ZOrder);
	PresentationOwners.RecordWidget(ViewportContent);
}

void UMattekarGameViewportClient::AddGameLayerWidget(TSharedRef<SWidget> ViewportContent, int32 ZOrder)
{
	Super::AddGameLayerWidget(ViewportContent, ZOrder);
	PresentationOwners.RecordWidget(ViewportContent);
}

TArray<FString> UMattekarGameViewportClient::FindVisibleMattekarWidgets() const
{
	return PresentationOwners.FindVisibleMattekarWidgets(GetWorld());
}
#endif

void UMattekarGameViewportClient::Draw(FViewport* InViewport, FCanvas* SceneCanvas)
{
	if (InViewport)
	{
		// BeginRenderFrame is already queued; resolve the CURRENT texture on the render
		// thread, before Super::Draw queues the scene (and Streamline's view tracking).
		// Never cache a texture across viewport resize / backbuffer rotation. Viewport
		// destruction flushes rendering commands before releasing the viewport.
		ENQUEUE_RENDER_COMMAND(MattekarNameViewportTarget)(
			[InViewport](FRHICommandListImmediate&)
			{
				MattekarViewportRenderTarget::EnsureName(
					InViewport->GetRenderTargetTexture().GetReference());
			});
	}
	Super::Draw(InViewport, SceneCanvas);
}

UMattekarCursorSubsystem* UMattekarGameViewportClient::GetCursorSubsystem() const
{
	UGameInstance* OwnerGameInstance = GetGameInstance();
	return OwnerGameInstance != nullptr
		? OwnerGameInstance->GetSubsystem<UMattekarCursorSubsystem>() : nullptr;
}

FString UMattekarGameViewportClient::DescribeP0State() const
{
	const UMattekarCursorSubsystem* Cursor = GetCursorSubsystem();
	return Cursor != nullptr ? Cursor->DescribeState() : TEXT("subsystem=unavailable");
}

EMouseCursor::Type UMattekarGameViewportClient::GetCursor(
	FViewport* InViewport, int32 X, int32 Y)
{
	if (UMattekarCursorSubsystem* Cursor = GetCursorSubsystem())
	{
		if (Cursor->QueryViewportCursor(*this) == EMouseCursor::Custom)
		{
			return EMouseCursor::Custom;
		}
	}
	return Super::GetCursor(InViewport, X, Y);
}

void UMattekarGameViewportClient::MouseEnter(FViewport* InViewport, int32 X, int32 Y)
{
	Super::MouseEnter(InViewport, X, Y);
	if (UMattekarCursorSubsystem* Cursor = GetCursorSubsystem())
	{
		Cursor->NotifyPointerEnter(*this);
	}
}

void UMattekarGameViewportClient::MouseLeave(FViewport* InViewport)
{
	if (UMattekarCursorSubsystem* Cursor = GetCursorSubsystem())
	{
		Cursor->NotifyPointerLeave(*this);
	}
	Super::MouseLeave(InViewport);
}

void UMattekarGameViewportClient::LostFocus(FViewport* InViewport)
{
	if (UWorld* ViewportWorld = GetWorld())
	{
		if (UAcBridgeSubsystem* Bridge = ViewportWorld->GetSubsystem<UAcBridgeSubsystem>())
		{
			if (UAcBridgeInput* Input = Bridge->GetInputSource())
			{
				Input->ClearNativeMovementTaps();
			}
		}
	}
	if (UMattekarCursorSubsystem* Cursor = GetCursorSubsystem())
	{
		Cursor->NotifyFocusLost(*this);
	}
	Super::LostFocus(InViewport);
}

void UMattekarGameViewportClient::ReceivedFocus(FViewport* InViewport)
{
	Super::ReceivedFocus(InViewport);
	if (UMattekarCursorSubsystem* Cursor = GetCursorSubsystem())
	{
		Cursor->NotifyFocusReceived(*this);
	}
}

void UMattekarGameViewportClient::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (UMattekarCursorSubsystem* Cursor = GetCursorSubsystem())
	{
		Cursor->TickPresenter(*this);
	}
}

bool UMattekarGameViewportClient::IsWheelOverMattekarUi(const FKey& Key) const
{
	const UWorld* ViewportWorld = GetWorld();
	const UAcBridgeSubsystem* Bridge = ViewportWorld != nullptr ? ViewportWorld->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcBridgeInput* Input = Bridge != nullptr ? Bridge->GetInputSource() : nullptr;
	return Input != nullptr && Input->IsWheelKeyOverHud(Key);
}

bool UMattekarGameViewportClient::ToggleFullscreen()
{
	UMattekarGameUserSettings* Settings = Cast<UGameEngine>(GEngine)
		? Cast<UMattekarGameUserSettings>(GEngine->GetGameUserSettings()) : nullptr;
	if (!Settings || !Viewport)
	{
		return false;
	}
	if (Settings->IsTemporaryWindow())
	{
		// The Status Only tile has a size of its own; the way out of it is its button.
		return true;
	}
	static const TConsoleVariableData<int32>* FullscreenModeVariable =
		IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.FullScreenMode"));
	const bool bExclusive = FullscreenModeVariable && FullscreenModeVariable->GetValueOnGameThread() == 0
		&& Viewport->IsExclusiveFullscreenSupported();
	EWindowMode::Type Mode = Viewport->IsFullscreen() ? EWindowMode::Windowed
		: bExclusive ? EWindowMode::Fullscreen : EWindowMode::WindowedFullscreen;

	const int32 MonitorIndex = Viewport->GetCurrentMonitorIndex();
	const FDisplayMetrics& Metrics = FSlateApplication::Get().GetCachedDisplayMetricsByRef();
	if (Metrics.MonitorInfo.IsValidIndex(MonitorIndex))
	{
		Settings->SetDisplayProperties(Metrics.MonitorInfo[MonitorIndex].ID, MonitorIndex);
	}
	FIntPoint Size = Settings->GetToggleResolution(Mode);
	UGameEngine::DetermineGameWindowResolution(Size.X, Size.Y, Mode, true, MonitorIndex);
	Settings->SetScreenResolution(Size);
	Settings->SetFullscreenMode(Mode);
	Settings->ConfirmVideoMode();
	Settings->ApplySettings(false);
	OnToggleFullscreen().Broadcast(Mode != EWindowMode::Windowed);
	return true;
}

bool UMattekarGameViewportClient::InputKey(const FInputKeyEventArgs& EventArgs)
{
	if (EventArgs.Event == IE_Pressed && (EventArgs.Key == EKeys::Enter || EventArgs.Key == EKeys::F11))
	{
		const FModifierKeysState Modifiers = FSlateApplication::Get().GetModifierKeys();
		const UInputSettings* InputSettings = GetDefault<UInputSettings>();
		const bool bToggle = EventArgs.Key == EKeys::Enter
			? Modifiers.IsAltDown() && InputSettings->bAltEnterTogglesFullscreen
			: InputSettings->bF11TogglesFullscreen && !Modifiers.IsAltDown() && !Modifiers.IsControlDown();
		if (bToggle && ToggleFullscreen())
		{
			return true;
		}
	}
	// #2430: a scroll box at its end leaves the wheel unhandled and Slate bubbles it here; over Mattekar UI it is
	// the UI's, so the player's input (camera.zoom) never sees it. FSceneViewport::OnMouseWheel sends MouseScrollUp
	// or MouseScrollDown here and MouseWheelAxis to InputAxis.
	if (IsWheelOverMattekarUi(EventArgs.Key))
	{
		return true;
	}
	if (UWorld* ViewportWorld = GetWorld())
	{
		if (UAcBridgeSubsystem* Bridge = ViewportWorld->GetSubsystem<UAcBridgeSubsystem>())
		{
			if (UAcBridgeInput* Input = Bridge->GetInputSource())
			{
				if (EventArgs.Event == IE_Pressed &&
					(EventArgs.Key == EKeys::MouseScrollUp || EventArgs.Key == EKeys::MouseScrollDown) &&
					Input->HandleOriginalViewWheel(EventArgs.Key))
				{
					return true;
				}
				// Both viewport edges may arrive before Enhanced Input evaluates its held state.
				Input->RecordNativeMovementKey(EventArgs.Key, EventArgs.Event,
					!IgnoreInput() && (!ViewportConsole || !ViewportConsole->ConsoleActive()));
			}
		}
	}
	return Super::InputKey(EventArgs);
}

bool UMattekarGameViewportClient::InputAxis(const FInputKeyEventArgs& EventArgs)
{
	if (IsWheelOverMattekarUi(EventArgs.Key))
	{
		return true;
	}
	return Super::InputAxis(EventArgs);
}

bool UMattekarGameViewportClient::Exec(
	UWorld* InWorld, const TCHAR* Cmd, FOutputDevice& Ar)
{
	if (FParse::Command(&Cmd, TEXT("ac.CursorP0")))
	{
		UMattekarCursorSubsystem* Cursor = GetCursorSubsystem();
		if (Cursor == nullptr)
		{
			Ar.Log(TEXT("AC_CURSOR_P0 subsystem=unavailable"));
			return true;
		}
		if (FParse::Command(&Cmd, TEXT("Status")))
		{
			Ar.Log(*Cursor->DescribeState());
			return true;
		}
		if (FParse::Command(&Cmd, TEXT("Stress")))
		{
			int32 Alternations = 1000;
			FParse::Value(Cmd, TEXT("Count="), Alternations);
			Cursor->RunCacheStress(FMath::Clamp(Alternations, 1, 100000));
			Ar.Log(*Cursor->DescribeState());
			return true;
		}
		if (FParse::Command(&Cmd, TEXT("Certify")))
		{
			FString Result;
			Cursor->RunCertification(*this, Result);
			Ar.Log(*Result);
			return true;
		}
		Ar.Log(TEXT("usage: ac.CursorP0 Status | Stress [Count=1000] | Certify"));
		return true;
	}
	const TCHAR* Toggle = Cmd;
	if ((FParse::Command(&Toggle, TEXT("TOGGLE_FULLSCREEN")) || FParse::Command(&Toggle, TEXT("FULLSCREEN")))
		&& ToggleFullscreen())
	{
		return true;
	}
	return Super::Exec(InWorld, Cmd, Ar);
}

void UMattekarGameViewportClient::BeginDestroy()
{
	if (UMattekarCursorSubsystem* Cursor = GetCursorSubsystem())
	{
		Cursor->DetachViewport(*this);
	}
	Super::BeginDestroy();
}
