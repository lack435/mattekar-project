#include "AcStatusOnlyWindow.h"

#include "AcBridgeLog.h"
#include "AcLocalSettingsScope.h"
#include "Engine/GameEngine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "MattekarGameUserSettings.h"
#include "MattekarSettingsSubsystem.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Slate/SceneViewport.h"
#include "UnrealEngine.h"
#include "Util/AcAtomicFile.h"
#include "Widgets/SWindow.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

static constexpr int32 StatusTileMinWidth = 360;
static constexpr int32 StatusTileMinHeight = 320;

static FIntRect ToIntegerRect(const FSlateRect& Rect)
{
	return FIntRect(FMath::RoundToInt(Rect.Left), FMath::RoundToInt(Rect.Top),
		FMath::RoundToInt(Rect.Right), FMath::RoundToInt(Rect.Bottom));
}

static FSlateRect ToSlateRect(const FIntRect& Rect)
{
	return FSlateRect(Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y);
}

static bool IsValidStatusTile(const FIntRect& Rect)
{
	constexpr int32 MaxCoordinate = 131072;
	constexpr int32 MaxSize = 16384;
	return Rect.Min.X >= -MaxCoordinate && Rect.Min.Y >= -MaxCoordinate
		&& Rect.Max.X <= MaxCoordinate && Rect.Max.Y <= MaxCoordinate
		&& Rect.Max.X > Rect.Min.X && Rect.Max.Y > Rect.Min.Y
		&& Rect.Width() <= MaxSize && Rect.Height() <= MaxSize;
}

TOptional<FIntRect> FAcStatusOnlyWindow::LoadTile(const FString& Path)
{
	FString Text;
	TArray<FString> Fields;
	const int64 FileSize = Path.IsEmpty() ? -1 : IFileManager::Get().FileSize(*Path);
	if (FileSize <= 0 || FileSize > 128 || !FFileHelper::LoadFileToString(Text, *Path)
		|| Text.ParseIntoArrayWS(Fields) != 4)
	{
		return {};
	}
	FIntRect Rect(0, 0, 0, 0);
	if (LexTryParseString(Rect.Min.X, *Fields[0]) && LexTryParseString(Rect.Min.Y, *Fields[1])
		&& LexTryParseString(Rect.Max.X, *Fields[2]) && LexTryParseString(Rect.Max.Y, *Fields[3])
		&& IsValidStatusTile(Rect))
	{
		return Rect;
	}
	return {};
}

bool FAcStatusOnlyWindow::SaveTile(const FString& Path, const FIntRect& Rect)
{
	if (!IsValidStatusTile(Rect) || Path.IsEmpty())
	{
		return false;
	}
	const FString Text = FString::Printf(TEXT("%d %d %d %d\n"), Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y);
	const FTCHARToUTF8 Bytes(*Text);
	return AcUtil::AcWriteFileAtomically(Path,
		MakeArrayView(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length()))
		== AcUtil::EAcAtomicWriteResult::Written;
}

static FIntRect InsetWorkAreaForWindowFrame(FIntRect WorkArea)
{
	// Reserve space for the title bar and resize frame around the client area.
	WorkArea.Min += FIntPoint(12, 42);
	WorkArea.Max -= FIntPoint(12, 12);
	return WorkArea;
}

static FIntRect FitWindowRect(const FIntRect& Rect, const FIntRect& WorkArea, FIntPoint MinimumSize)
{
	if (WorkArea.Width() <= 0 || WorkArea.Height() <= 0)
	{
		return Rect;
	}
	const FIntPoint Size(
		FMath::Min(FMath::Max(Rect.Width(), MinimumSize.X), WorkArea.Width()),
		FMath::Min(FMath::Max(Rect.Height(), MinimumSize.Y), WorkArea.Height()));
	const FIntPoint Position(
		FMath::Clamp(Rect.Min.X, WorkArea.Min.X, WorkArea.Max.X - Size.X),
		FMath::Clamp(Rect.Min.Y, WorkArea.Min.Y, WorkArea.Max.Y - Size.Y));
	return FIntRect(Position, Position + Size);
}

FIntRect FAcStatusOnlyWindow::FitTile(const FIntRect& Rect, const FIntRect& WorkArea)
{
	return FitWindowRect(Rect, WorkArea, FIntPoint(StatusTileMinWidth, StatusTileMinHeight));
}

int32 FAcStatusOnlyWindow::FOriginalPlacement::FindMonitor(const FDisplayMetrics& Displays) const
{
	if (!MonitorId.IsEmpty())
	{
		return Displays.MonitorInfo.IndexOfByPredicate([this](const FMonitorInfo& Monitor)
		{
			return Monitor.ID == MonitorId;
		});
	}
	return Displays.MonitorInfo.IndexOfByPredicate([this](const FMonitorInfo& Monitor)
	{
		return Monitor.DisplayRect.Left == MonitorOrigin.X && Monitor.DisplayRect.Top == MonitorOrigin.Y;
	});
}

FIntRect FAcStatusOnlyWindow::FOriginalPlacement::ResolveRestoreRect(
	const FIntRect& Bounds, const FDisplayMetrics& Displays, int32 MonitorIndex) const
{
	if (Displays.MonitorInfo.IsValidIndex(MonitorIndex))
	{
		const FPlatformRect& Display = Displays.MonitorInfo[MonitorIndex].DisplayRect;
		return Bounds + (FIntPoint(Display.Left, Display.Top) - MonitorOrigin);
	}
	if (Mode == EWindowMode::Windowed)
	{
		const FPlatformRect& WorkArea = Displays.PrimaryDisplayWorkAreaRect;
		const FIntRect ClientWorkArea = InsetWorkAreaForWindowFrame(
			FIntRect(WorkArea.Left, WorkArea.Top, WorkArea.Right, WorkArea.Bottom));
		return FitWindowRect(Bounds, ClientWorkArea, FIntPoint(1, 1));
	}
	return Bounds;
}

static UMattekarGameUserSettings* GetVideoSettings()
{
	return GEngine ? Cast<UMattekarGameUserSettings>(GEngine->GetGameUserSettings()) : nullptr;
}

TSharedPtr<FAcStatusOnlyWindow> FAcStatusOnlyWindow::Park(UGameViewportClient& Viewport)
{
	// PIE lives inside the editor. Only reshape the main OS window in a standalone game.
	const UGameEngine* GameEngine = Cast<UGameEngine>(GEngine);
	if (!FApp::IsGame() || !GameEngine || GameEngine->GameViewport != &Viewport
		|| !FSlateApplication::IsInitialized() || FSlateApplication::Get().IsRenderingOffScreen())
	{
		return nullptr;
	}
	const TSharedPtr<SWindow> Window = Viewport.GetWindow();
	FSceneViewport* SceneViewport = Viewport.GetGameViewport();
	if (!SceneViewport || !Window || !Window->GetNativeWindow())
	{
		return nullptr;
	}

	if (const UGameInstance* GameInstance = Viewport.GetGameInstance())
	{
		UMattekarSettingsSubsystem* Settings = GameInstance->GetSubsystem<UMattekarSettingsSubsystem>();
		if (Settings && Settings->IsSystemMenuOpen())
		{
			// Close the shell before capturing geometry so it can revert an unconfirmed display preview.
			Settings->CloseSystemMenu();
		}
	}

	const FIntRect ClientRect = ToIntegerRect(Window->GetClientRectInScreen());
	if (ClientRect.Width() <= 0 || ClientRect.Height() <= 0)
	{
		return nullptr;
	}
	TSharedRef<FAcStatusOnlyWindow> Parked = MakeShared<FAcStatusOnlyWindow>();
	Parked->GameWindow = Window;
	Parked->ViewportClient = &Viewport;
	Parked->OriginalSizeLimits = Window->GetSizeLimits();
	FOriginalPlacement& Original = Parked->Original;
	Original.Mode = Window->GetWindowMode();
	Original.ClientRect = ClientRect;
	Original.bMaximized = Original.Mode == EWindowMode::Windowed && Window->IsWindowMaximized();
#if PLATFORM_WINDOWS
	const HWND Handle = static_cast<HWND>(Window->GetNativeWindow()->GetOSWindowHandle());
	if (Original.Mode == EWindowMode::Windowed && Window->IsWindowMinimized())
	{
		WINDOWPLACEMENT Placement{};
		Placement.length = sizeof(Placement);
		Original.bMaximized = ::GetWindowPlacement(Handle, &Placement)
			&& (Placement.flags & WPF_RESTORETOMAXIMIZED) != 0;
	}
#endif
	if (Original.bMaximized)
	{
		Original.NormalBounds = ToIntegerRect(Window->GetNonMaximizedRectInScreen());
	}
	Original.MonitorOrigin = ToIntegerRect(Window->GetFullScreenInfo()).Min;
	FSlateApplication& Slate = FSlateApplication::Get();
	const FDisplayMetrics& Displays = Slate.GetCachedDisplayMetricsByRef();
	if (const int32 Index = Original.FindMonitor(Displays); Displays.MonitorInfo.IsValidIndex(Index))
	{
		Original.MonitorId = Displays.MonitorInfo[Index].ID;
	}

	const FAcLocalAccountScope Account = AcLocalSettingsScope::ResolveAccountScope();
	if (Account.bWritable)
	{
		Parked->TilePath = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("StatusOnly"), Account.Token + TEXT(".txt"));
	}
	FIntRect Tile = Parked->LoadTile(Parked->TilePath).Get(FIntRect(0, 0, 0, 0));
	if (!IsValidStatusTile(Tile))
	{
		const FIntRect WorkArea = ToIntegerRect(Slate.GetWorkArea(ToSlateRect(ClientRect)));
		const float Scale = FPlatformApplicationMisc::GetDPIScaleFactorAtPoint(WorkArea.Min.X, WorkArea.Min.Y);
		const FIntPoint Size(FMath::RoundToInt(500 * Scale), FMath::RoundToInt(380 * Scale));
		const FIntPoint Position(WorkArea.Max.X - Size.X - 20, WorkArea.Min.Y + 48);
		Tile = FIntRect(Position, Position + Size);
	}
	const FIntRect WorkArea = InsetWorkAreaForWindowFrame(ToIntegerRect(Slate.GetWorkArea(ToSlateRect(Tile))));
	Tile = FitTile(Tile, WorkArea);
	Parked->LastNormalTile = Tile;

	// The engine takes the size of a windowed game for the player's Resolution (#9822).
	if (UMattekarGameUserSettings* Settings = GetVideoSettings())
	{
		Settings->BeginTemporaryWindow();
	}
	Window->SetSizeLimits(FWindowSizeLimits().SetMinWidth(StatusTileMinWidth).SetMinHeight(StatusTileMinHeight));
#if PLATFORM_WINDOWS
	if (Window->IsWindowMinimized() || Window->IsWindowMaximized())
	{
		// Windows can minimize an exclusive fullscreen game when focus leaves it.
		::ShowWindow(Handle, SW_SHOWNOACTIVATE);
	}
#endif
	if (Original.Mode != EWindowMode::Windowed)
	{
		SceneViewport->ResizeFrame(Tile.Width(), Tile.Height(), EWindowMode::Windowed);
	}
	Window->ReshapeWindow(ToSlateRect(Tile));
	Parked->WindowClosedHandle = Window->GetOnWindowClosedEvent().AddSP(Parked, &FAcStatusOnlyWindow::OnWindowClosed);
	UE_LOG(LogAcBridge, Log, TEXT("[status-only] window parked mode=%d on monitor %d,%d: %dx%d at %d,%d"),
		static_cast<int32>(Original.Mode), Original.MonitorOrigin.X, Original.MonitorOrigin.Y,
		Tile.Width(), Tile.Height(), Tile.Min.X, Tile.Min.Y);
	return Parked;
}

void FAcStatusOnlyWindow::RememberTile()
{
	if (const TSharedPtr<SWindow> Window = GameWindow.Pin(); Window && Window->GetNativeWindow())
	{
		RememberTile(*Window);
	}
}

void FAcStatusOnlyWindow::RememberTile(const SWindow& Window)
{
	if (Window.GetWindowMode() == EWindowMode::Windowed && !Window.IsWindowMinimized() && !Window.IsWindowMaximized())
	{
		const FIntRect Tile = ToIntegerRect(Window.GetClientRectInScreen());
		if (IsValidStatusTile(Tile))
		{
			LastNormalTile = Tile;
		}
	}
}

void FAcStatusOnlyWindow::SaveCurrentTile(const SWindow& Window)
{
	RememberTile(Window);
	if (!TilePath.IsEmpty() && LastNormalTile.IsSet() && !SaveTile(TilePath, LastNormalTile.GetValue()))
	{
		UE_LOG(LogAcBridge, Warning, TEXT("[status-only] could not save the status window placement"));
	}
}

void FAcStatusOnlyWindow::OnWindowClosed(const TSharedRef<SWindow>& Window)
{
	SaveCurrentTile(*Window);
	GameWindow.Reset();
}

void FAcStatusOnlyWindow::Restore()
{
	const TSharedPtr<SWindow> Window = GameWindow.Pin();
	GameWindow.Reset();
	// The player's size stays held for a game closing while parked, which saves its settings after this, and for a
	// window left as the tile.
	bool bTileGone = !Window || !Window->GetNativeWindow();
	ON_SCOPE_EXIT
	{
		UMattekarGameUserSettings* Settings = bTileGone && !IsEngineExitRequested() ? GetVideoSettings() : nullptr;
		if (Settings)
		{
			Settings->EndTemporaryWindow();
		}
	};
	if (bTileGone)
	{
		return;
	}
	Window->GetOnWindowClosedEvent().Remove(WindowClosedHandle);
	SaveCurrentTile(*Window);
	Window->SetSizeLimits(OriginalSizeLimits);

	UGameViewportClient* Viewport = ViewportClient.Get();
	FSceneViewport* SceneViewport = Viewport ? Viewport->GetGameViewport() : nullptr;
	if (!SceneViewport || IsEngineExitRequested())
	{
		return;
	}

	const FDisplayMetrics& Displays = FSlateApplication::Get().GetCachedDisplayMetricsByRef();
	const int32 MonitorIndex = Original.FindMonitor(Displays);
	const FIntRect Rect = Original.ResolveRestoreRect(Original.ClientRect, Displays, MonitorIndex);
	if (Original.Mode == EWindowMode::Windowed)
	{
		Window->ReshapeWindow(ToSlateRect(Rect));
		if (Original.bMaximized)
		{
#if PLATFORM_WINDOWS
			// The saved non-maximized bounds include the native frame. Restore those before
			// maximizing so a later double-click returns to the original normal window.
			const FIntRect NormalBounds = Original.ResolveRestoreRect(Original.NormalBounds, Displays, MonitorIndex);
			::SetWindowPos(static_cast<HWND>(Window->GetNativeWindow()->GetOSWindowHandle()), nullptr,
				NormalBounds.Min.X, NormalBounds.Min.Y, NormalBounds.Width(), NormalBounds.Height(),
				SWP_NOACTIVATE | SWP_NOZORDER);
#endif
			Window->GetNativeWindow()->Maximize();
		}
	}
	else
	{
		// Move first: the native fullscreen switch chooses the window's current monitor.
		Window->ReshapeWindow(ToSlateRect(Rect));
		SceneViewport->SetMonitorIndexForResize(MonitorIndex);
		SceneViewport->ResizeFrame(Rect.Width(), Rect.Height(), Original.Mode);
		SceneViewport->SetMonitorIndexForResize(GSystemResolution.MonitorIndex);
	}
	bTileGone = true;
	UE_LOG(LogAcBridge, Log, TEXT("[status-only] window restored mode=%d: %dx%d at %d,%d"),
		static_cast<int32>(Original.Mode), Rect.Width(), Rect.Height(), Rect.Min.X, Rect.Min.Y);
}
