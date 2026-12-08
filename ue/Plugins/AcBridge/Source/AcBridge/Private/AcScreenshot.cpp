#include "AcScreenshot.h"

#include "AcBridgeLog.h"
#include "AcUpscalerPolicy.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Layout/WidgetPath.h"
#include "Misc/Paths.h"
#include "RHIResources.h"
#include "Rendering/SlateRenderer.h"
#include "Slate/SceneViewport.h"
#include "UnrealClient.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

// The engine keeps its smoothed frame rate in a global that no public header declares; the
// engine's own users declare it the same way (UnrealEngine.cpp).
extern ENGINE_API float GAverageFPS;

namespace AcScreenshot
{
	const TCHAR* const DefaultModeName = TEXT("ui");
	const TCHAR* const DefaultFileStem = TEXT("ac_mirror");

	namespace
	{
		const FMode GModes[] = {
			{ TEXT("viewport"), false, true  },  // 3D scene only: no HUD, no editor chrome
			{ TEXT("ui"),       true,  true  },  // scene + Slate/UMG: the mode that can verify a HUD
			{ TEXT("editor"),   true,  false },  // whole editor as composited in PIE; same as 'ui' in -game
		};
	}

	FString ModeNames()
	{
		TArray<FString> Names;
		for (const FMode& Mode : GModes)
		{
			Names.Add(Mode.Name);
		}
		return FString::Join(Names, TEXT("|"));
	}

	const FMode* FindMode(const FString& ModeName)
	{
		for (const FMode& Candidate : GModes)
		{
			if (ModeName.Equals(Candidate.Name, ESearchCase::IgnoreCase))
			{
				return &Candidate;
			}
		}
		return nullptr;
	}

	FString SanitizeFileStem(const FString& Stem)
	{
		FString Sanitized = Stem;
		for (TCHAR& Ch : Sanitized)
		{
			if (!FChar::IsAlnum(Ch) && Ch != TEXT('_') && Ch != TEXT('-'))
			{
				Ch = TEXT('_');
			}
		}
		return Sanitized;
	}

	FString Request(const FMode& Mode, const FString& FileStem)
	{
		FScreenshotRequest::RequestScreenshot(FileStem, Mode.bShowUI, /*bAddFilenameSuffix*/ false,
			/*bHdrScreenshot*/ false, FIntRect(), Mode.bRestrictToGameViewport);
		return FScreenshotRequest::GetFilename();
	}

	const TCHAR* FindGameCaptureRefusal(const UWorld* World, const FSceneViewport* Scene)
	{
		if (World == nullptr || !World->IsGameWorld())
		{
			return TEXT("no_game_world");
		}
		const TSharedPtr<SViewport> Widget = Scene != nullptr ? Scene->GetViewportWidget().Pin() : nullptr;
		if (!Widget.IsValid())
		{
			return TEXT("no_game_viewport");
		}
		// PIE plays in a level viewport's widget, which shows the level editor's own viewport until PIE's
		// takes it over: a capture of the widget then would be the editor's frame.
		const TSharedPtr<ISlateViewport> Shown = Widget->GetViewportInterface().Pin();
		if (Shown.Get() != static_cast<const ISlateViewport*>(Scene))
		{
			return TEXT("game_viewport_not_shown");
		}
		const FIntPoint Size = Scene->GetSizeXY();
		if (Size.X <= 0 || Size.Y <= 0)
		{
			return TEXT("game_viewport_empty");
		}
		const TSharedPtr<SWindow> Window = FSlateApplication::IsInitialized()
			? FSlateApplication::Get().FindWidgetWindow(Widget.ToSharedRef()) : nullptr;
		if (!Window.IsValid())
		{
			return TEXT("no_game_viewport");
		}
		// Slate keeps the caller's pixel buffer until it draws the requested window.
		// A hidden or minimized window skips that draw, leaving the buffer queued past its lifetime.
		if (!Window->IsVisible() || Window->IsWindowMinimized())
		{
			return TEXT("game_viewport_window_not_drawable");
		}
		return nullptr;
	}

	const TCHAR* FindGameCaptureRefusal(const UGameViewportClient* Client)
	{
		return Client != nullptr ? FindGameCaptureRefusal(Client->GetWorld(), Client->GetGameViewport())
			: TEXT("no_game_world");
	}

	FString DescribeGameCaptureRefusal(const TCHAR* Refusal)
	{
		const FString Reason = Refusal != nullptr ? FString(Refusal) : FString();
		if (Reason == TEXT("no_game_world"))
		{
			return TEXT("no_game_world: no PIE or -game world is running; start PIE");
		}
		if (Reason == TEXT("no_game_viewport"))
		{
			return TEXT("no_game_viewport: the game world has no viewport in a window");
		}
		if (Reason == TEXT("game_viewport_not_shown"))
		{
			return TEXT("game_viewport_not_shown: the viewport widget does not show the game yet (PIE starting?); retry");
		}
		if (Reason == TEXT("game_viewport_empty"))
		{
			return TEXT("game_viewport_empty: the game viewport has no size (editor minimized?)");
		}
		if (Reason == TEXT("game_viewport_window_not_drawable"))
		{
			return TEXT("game_viewport_window_not_drawable: show or restore the game viewport window and retry");
		}
		return Reason;
	}

	FIntRect GetViewportPixelRect(const FVector2D& OriginInWindow, const FVector2D& DrawSize)
	{
		const FVector2D FarEdge = OriginInWindow + DrawSize;
		return FIntRect(FMath::RoundToInt32(OriginInWindow.X), FMath::RoundToInt32(OriginInWindow.Y),
			FMath::RoundToInt32(FarEdge.X), FMath::RoundToInt32(FarEdge.Y));
	}

	static bool CaptureCompositedViewport(const TSharedRef<SViewport>& Widget, TArray<FColor>& OutPixels, FIntPoint& OutSize)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		const TSharedPtr<SWindow> Window = Slate.FindWidgetWindow(Widget);
		FSlateRenderer* Renderer = Slate.GetRenderer();
		FWidgetPath Path;
		if (!Window || !Renderer || !Slate.GeneratePathToWidgetUnchecked(Widget, Path))
		{
			return false;
		}
		const FGeometry& Geometry = Path.Widgets.Last().Geometry;
		const FVector2D OriginInWindow = Geometry.GetAbsolutePosition() - FVector2D(Window->GetPositionInScreen());
		const FIntRect Rect = GetViewportPixelRect(OriginInWindow, FVector2D(Geometry.GetDrawSize()));
		if (Rect.IsEmpty())
		{
			return false;
		}
		// Slate rounds the viewport quad's vertices, as FSceneViewport::Paint does for its render size.
		// TakeScreenshot(widget) truncates the origin and size separately, so supply the painted rect.
		Slate.OnPreScreenshot().Broadcast(Widget);
		Renderer->PrepareToTakeScreenshot(Rect, &OutPixels, Window.Get());
		Slate.ForceRedrawWindow(Window.ToSharedRef());
		OutSize = Rect.Size();
		return true;
	}

	bool CaptureGameViewportPixels(UGameViewportClient* Client, const FMode& Mode, TArray<FColor>& OutPixels,
		FIntPoint& OutSize, FString& OutError)
	{
		OutPixels.Reset();
		OutSize = FIntPoint::ZeroValue;
		OutError.Reset();
		if (const TCHAR* Refusal = FindGameCaptureRefusal(Client))
		{
			OutError = DescribeGameCaptureRefusal(Refusal);
			return false;
		}
		FSceneViewport* Scene = Client->GetGameViewport();
		// The engine's own screenshot reads an HDR viewport back in linear colour and writes an EXR; this
		// capture reads 8-bit sRGB only, so it refuses rather than write wrong colours.
		if (Scene->GetSceneHDREnabled())
		{
			OutError = TEXT("game_viewport_hdr: the game viewport renders HDR, which this 8-bit capture does not read");
			return false;
		}
		const TSharedRef<SViewport> Widget = Client->GetGameViewportWidget().ToSharedRef();
		TArray<FColor> Bitmap;
		FIntPoint Size = FIntPoint::ZeroValue;
		bool bRead = false;
		if (Mode.bShowUI && Mode.bRestrictToGameViewport)
		{
			bRead = CaptureCompositedViewport(Widget, Bitmap, Size);
		}
		else if (Mode.bShowUI)
		{
			FSlateApplication& Slate = FSlateApplication::Get();
			if (const TSharedPtr<SWindow> Window = Slate.FindWidgetWindow(Widget))
			{
				FIntVector Captured = FIntVector::ZeroValue;
				bRead = Slate.TakeScreenshot(Window.ToSharedRef(), Bitmap, Captured);
				Size = FIntPoint(Captured.X, Captured.Y);
			}
		}
		else
		{
			Size = Scene->GetSizeXY();
			bRead = GetViewportScreenShot(Scene, Bitmap, FIntRect(FIntPoint::ZeroValue, Size));
		}
		const int64 Pixels = static_cast<int64>(Size.X) * Size.Y;
		if (!bRead || Pixels <= 0 || Bitmap.Num() < Pixels)
		{
			OutError = TEXT("the renderer returned no pixels for the game viewport");
			return false;
		}
		Bitmap.SetNum(static_cast<int32>(Pixels));
		for (FColor& Pixel : Bitmap)
		{
			Pixel.A = 255;
		}
		OutPixels = MoveTemp(Bitmap);
		OutSize = Size;
		return true;
	}

	bool CaptureGameViewport(UGameViewportClient* Client, const FMode& Mode, const FString& FileStem, FString& OutPath,
		FString& OutError)
	{
		OutPath.Reset();
		TArray<FColor> Bitmap;
		FIntPoint Size = FIntPoint::ZeroValue;
		if (!CaptureGameViewportPixels(Client, Mode, Bitmap, Size, OutError))
		{
			return false;
		}
		FString Path = FileStem;
		FScreenshotRequest::CreateViewportScreenShotFilename(Path);
		if (FPaths::GetExtension(Path).IsEmpty())
		{
			Path += TEXT(".png");
		}
		if (!FImageUtils::SaveImageByExtension(*Path, FImageView(Bitmap.GetData(), Size.X, Size.Y)))
		{
			OutError = FString::Printf(TEXT("could not write %s"), *Path);
			return false;
		}
		OutPath = Path;
		return true;
	}
}

namespace
{
	void AbortBurst();
	void CancelPerfCaptures();
}

namespace AcScreenshot
{
	void Shutdown()
	{
		AbortBurst();
		CancelPerfCaptures();
	}
}

namespace
{
	int32 ScreenshotConsoleInt(const TCHAR* Name)
	{
		const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
		return Variable != nullptr ? Variable->GetInt() : 0;
	}

	// -1 when the variable does not exist (an absent vendor plugin), so the log distinguishes
	// "not installed" from "off".
	int32 ScreenshotConsoleIntOrAbsent(const TCHAR* Name)
	{
		const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
		return Variable != nullptr ? Variable->GetInt() : -1;
	}

	float ScreenshotConsoleFloat(const TCHAR* Name)
	{
		const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
		return Variable != nullptr ? Variable->GetFloat() : 0.0f;
	}

	// The upscaler / frame-generation state the frame was rendered under (ADR 0042 stage 4): the
	// per-upscaler perf table is only as good as the proof that the intended reconstructor and
	// generator were the ones running when profilegpu sampled. DLSS-FG's presented-frame count
	// and rate come from the Streamline plugin through reflection (project code links no vendor
	// module); FSR frame interpolation exposes no equivalent, so only the rendered rate is known
	// there.
	// Pending ac.PerfCapture and ac.Delayed tickers, so module shutdown can cancel them (a fired
	// ticker removes its own handle); a delegate into an unloaded module must not survive a reload.
	TArray<FTSTicker::FDelegateHandle> GAcPerfCaptureTickers;

	void CancelPerfCaptures()
	{
		for (const FTSTicker::FDelegateHandle& Handle : GAcPerfCaptureTickers)
		{
			FTSTicker::GetCoreTicker().RemoveTicker(Handle);
		}
		GAcPerfCaptureTickers.Reset();
	}

	void LogUpscalerState(const FString& Label)
	{
		float DlssgFrameRate = 0.0f;
		int32 DlssgFramesPresented = 0;
		const bool bDlssgTiming =
			AcUpscalerPolicy::QueryDlssFrameTiming(DlssgFrameRate, DlssgFramesPresented);
		// FSR frame interpolation presents through an FRHICustomPresent that FSR's swapchain
		// provider attaches to the game viewport (Streamline's proxy is a DXGI-level swapchain,
		// not a custom present), so a custom present on the viewport is FSR's presenter: the only
		// in-engine evidence that FSR interpolation can run this session.
		// The game window's RHI viewport is the Slate renderer's viewport resource (the same lookup
		// the FSR plugin performs), which is where a custom present is attached.
		int32 CustomPresent = 0;
		if (GEngine != nullptr && GEngine->GameViewport != nullptr && FSlateApplication::IsInitialized())
		{
			const TSharedPtr<SWindow> Window = GEngine->GameViewport->GetWindow();
			FSlateRenderer* Renderer = FSlateApplication::Get().GetRenderer();
			if (Window.IsValid() && Renderer != nullptr)
			{
				const FRHIViewport* ViewportRHI =
					static_cast<FRHIViewport*>(Renderer->GetViewportResource(*Window));
				CustomPresent = ViewportRHI != nullptr && ViewportRHI->GetCustomPresent() != nullptr ? 1 : 0;
			}
		}
		UE_LOG(LogAcBridge, Display,
			TEXT("AC_PERF_CAPTURE UPSCALER label=%s screen_percentage=%.1f sg_resolution=%.1f "
				"dlss=%d fsr=%d fsr_mode=%d dlssg=%d dlssg_frames=%d fsr_fi=%d vsync=%d "
				"rendered_fps=%.1f dlssg_presented_fps=%.1f dlssg_presented_per_frame=%d "
				"viewport_custom_present=%d"),
			*Label,
			ScreenshotConsoleFloat(TEXT("r.ScreenPercentage")),
			ScreenshotConsoleFloat(TEXT("sg.ResolutionQuality")),
			ScreenshotConsoleIntOrAbsent(TEXT("r.NGX.DLSS.Enable")),
			ScreenshotConsoleIntOrAbsent(TEXT("r.FidelityFX.FSR.Enabled")),
			ScreenshotConsoleIntOrAbsent(TEXT("r.FidelityFX.FSR.QualityMode")),
			ScreenshotConsoleIntOrAbsent(TEXT("r.Streamline.DLSSG.Enable")),
			ScreenshotConsoleIntOrAbsent(TEXT("r.Streamline.DLSSG.FramesToGenerate")),
			ScreenshotConsoleIntOrAbsent(TEXT("r.FidelityFX.FI.Enabled")),
			ScreenshotConsoleInt(TEXT("r.VSync")),
			GAverageFPS,
			bDlssgTiming ? DlssgFrameRate : 0.0f,
			bDlssgTiming ? DlssgFramesPresented : 0,
			CustomPresent);
	}

	void SetConsoleInt(const TCHAR* Name, int32 Value)
	{
		if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name))
		{
			Variable->Set(Value, ECVF_SetByCode);
		}
	}

	FAutoConsoleCommand GAcScreenshotCmd(
		TEXT("ac.Screenshot"),
		TEXT("ac.Screenshot [viewport|ui|editor] [filename] -- capture the mirror in-process. "
			"viewport = 3D scene only, ui = scene + HUD/Slate, editor = whole editor (PIE). Default: ui."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			const FString ModeName = Args.Num() > 0 ? Args[0] : FString(AcScreenshot::DefaultModeName);
			const FString FileStem = Args.Num() > 1 ? Args[1] : FString(AcScreenshot::DefaultFileStem);
			const AcScreenshot::FMode* Mode = AcScreenshot::FindMode(ModeName);
			if (Mode == nullptr)
			{
				UE_LOG(LogAcBridge, Warning, TEXT("ac.Screenshot: unknown mode '%s' (expected %s)"),
					*ModeName, *AcScreenshot::ModeNames());
				return;
			}
			// #2252: the game viewport itself, written before the command returns.
			FString Path;
			FString Error;
			if (!AcScreenshot::CaptureGameViewport(GEngine != nullptr ? GEngine->GameViewport.Get() : nullptr, *Mode,
				FileStem, Path, Error))
			{
				UE_LOG(LogAcBridge, Warning, TEXT("ac.Screenshot refused: mode=%s: %s"), *ModeName, *Error);
				return;
			}
			UE_LOG(LogAcBridge, Display, TEXT("ac.Screenshot written: mode=%s -> %s"), *ModeName, *Path);
		}));

	// Temporal-stability aid (issue #1183): capture N viewport frames from a stationary camera,
	// named <stem>_00.png, <stem>_01.png, ... so an offline frame-to-frame difference can be
	// taken. FScreenshotRequest is a single global slot, so each request is issued only after
	// the previous one reports processed; the interval is therefore a minimum spacing. One
	// burst runs at a time; a new command, a lost game viewport, or module shutdown cancels it.
	struct FBurstState
	{
		FTSTicker::FDelegateHandle Ticker;
		FDelegateHandle Processed;
		int32 Count = 0;
		int32 Issued = 0;
		bool bAwaiting = false;
		bool bSettled = false;
		// ui: each frame is captured in-process, scene plus Slate, as ac.Screenshot ui does. Original View
		// draws its world in the Slate layer, so a viewport burst of it is black.
		bool bUi = false;
		double IssuedAt = 0.0;
		FString Stem;
		TArray<FString> ExpectedFiles;
	};
	FBurstState GBurst;
	constexpr double BurstAwaitTimeoutSeconds = 10.0;

	void ResetBurst()
	{
		if (GBurst.Ticker.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(GBurst.Ticker);
		}
		if (GBurst.Processed.IsValid())
		{
			FScreenshotRequest::OnScreenshotRequestProcessed().Remove(GBurst.Processed);
		}
		GBurst = FBurstState();
	}

	// Abort mid-burst: if the engine still holds this burst's outstanding request, disarm it so a
	// later frame cannot write an aborted frame's file.
	void AbortBurst()
	{
		if (GBurst.bAwaiting && FScreenshotRequest::IsScreenshotRequested()
			&& GBurst.ExpectedFiles.Num() > 0
			&& FScreenshotRequest::GetFilename() == GBurst.ExpectedFiles.Last())
		{
			FScreenshotRequest::Reset();
		}
		ResetBurst();
	}

	bool TickBurst(float)
	{
		if (GEngine == nullptr || GEngine->GameViewport == nullptr)
		{
			UE_LOG(LogAcBridge, Warning,
				TEXT("ac.ScreenshotBurst aborted: no game viewport after %d of %d frames -> %s_NN"),
				GBurst.Issued, GBurst.Count, *GBurst.Stem);
			AbortBurst();
			return false;
		}
		if (GBurst.bUi)
		{
			if (GBurst.Issued >= GBurst.Count)
			{
				UE_LOG(LogAcBridge, Display, TEXT("ac.ScreenshotBurst done: %d frames -> %s_NN"), GBurst.Count, *GBurst.Stem);
				ResetBurst();
				return false;
			}
			FString Path;
			FString Error;
			if (!AcScreenshot::CaptureGameViewport(GEngine->GameViewport.Get(), *AcScreenshot::FindMode(TEXT("ui")),
				FString::Printf(TEXT("%s_%02d"), *GBurst.Stem, GBurst.Issued), Path, Error))
			{
				UE_LOG(LogAcBridge, Warning, TEXT("ac.ScreenshotBurst aborted: frame %d refused: %s -> %s_NN"),
					GBurst.Issued, *Error, *GBurst.Stem);
				ResetBurst();
				return false;
			}
			++GBurst.Issued;
			return true;
		}
		if (GBurst.bAwaiting)
		{
			if (FPlatformTime::Seconds() - GBurst.IssuedAt > BurstAwaitTimeoutSeconds)
			{
				UE_LOG(LogAcBridge, Warning,
					TEXT("ac.ScreenshotBurst aborted: frame %d not served within %.0fs -> %s_NN"),
					GBurst.Issued - 1, BurstAwaitTimeoutSeconds, *GBurst.Stem);
				AbortBurst();
				return false;
			}
			return true;  // the previous request has not been served yet; keep the slot
		}
		if (GBurst.Issued < GBurst.Count)
		{
			const AcScreenshot::FMode* Mode = AcScreenshot::FindMode(TEXT("viewport"));
			// The engine resolves the path inside RequestScreenshot (see AcScreenshot::Request), so
			// arm the request first, then clear any earlier run's file: filenames are
			// deterministic and the disk check below must only be satisfiable by this burst's
			// own write. If the stale file cannot be removed, disarm and abort.
			const FString Path = AcScreenshot::Request(*Mode,
				FString::Printf(TEXT("%s_%02d"), *GBurst.Stem, GBurst.Issued));
			IFileManager::Get().Delete(*Path, /*bRequireExists*/ false, /*bEvenReadOnly*/ true);
			if (IFileManager::Get().FileExists(*Path))
			{
				UE_LOG(LogAcBridge, Warning,
					TEXT("ac.ScreenshotBurst aborted: could not remove stale %s"), *Path);
				FScreenshotRequest::Reset();
				ResetBurst();
				return false;
			}
			GBurst.ExpectedFiles.Add(Path);
			GBurst.IssuedAt = FPlatformTime::Seconds();
			++GBurst.Issued;
			GBurst.bAwaiting = true;
			return true;
		}
		if (!GBurst.bSettled)
		{
			GBurst.bSettled = true;  // the last PNG is written off-thread; give it one interval
			return true;
		}
		int32 Missing = 0;
		for (const FString& Path : GBurst.ExpectedFiles)
		{
			Missing += IFileManager::Get().FileSize(*Path) > 0 ? 0 : 1;
		}
		if (Missing == 0)
		{
			UE_LOG(LogAcBridge, Display, TEXT("ac.ScreenshotBurst done: %d frames -> %s_NN"),
				GBurst.Count, *GBurst.Stem);
		}
		else
		{
			UE_LOG(LogAcBridge, Warning,
				TEXT("ac.ScreenshotBurst done: %d frames -> %s_NN but %d missing or empty on disk"),
				GBurst.Count, *GBurst.Stem, Missing);
		}
		ResetBurst();
		return false;
	}

	FAutoConsoleCommand GAcScreenshotBurstCmd(
		TEXT("ac.ScreenshotBurst"),
		TEXT("ac.ScreenshotBurst [count] [interval_seconds] [stem] [viewport|ui] -- capture count "
			"frames at least interval_seconds apart as <stem>_NN.png (defaults 16, 0.25, ac_burst, viewport). "
			"ui captures the scene with the Slate layer, where Original View draws."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			AbortBurst();  // a new burst replaces any running one, outstanding request included
			GBurst.Count = FMath::Clamp(Args.Num() > 0 ? FCString::Atoi(*Args[0]) : 16, 1, 200);
			const float Interval = FMath::Clamp(
				Args.Num() > 1 ? FCString::Atof(*Args[1]) : 0.25f, 0.05f, 10.0f);
			// A bare file stem only: no separators or drive letters, so the deterministic
			// <stem>_NN paths (and the delete above them) stay inside Saved/Screenshots.
			GBurst.Stem = AcScreenshot::SanitizeFileStem(
				Args.Num() > 2 ? Args[2] : FString(TEXT("ac_burst")));
			GBurst.bUi = Args.Num() > 3 && Args[3].Equals(TEXT("ui"), ESearchCase::IgnoreCase);
			GBurst.Processed = FScreenshotRequest::OnScreenshotRequestProcessed().AddLambda([]()
			{
				GBurst.bAwaiting = false;
			});
			GBurst.Ticker = FTSTicker::GetCoreTicker().AddTicker(
				FTickerDelegate::CreateStatic(&TickBurst), Interval);
			UE_LOG(LogAcBridge, Display,
				TEXT("ac.ScreenshotBurst scheduled: count=%d interval=%.2fs stem=%s"),
				GBurst.Count, Interval, *GBurst.Stem);
		}));

	FAutoConsoleCommand GAcPerfCaptureCmd(
		TEXT("ac.PerfCapture"),
		TEXT("ac.PerfCapture [delay_seconds] [label] [ui|viewport|editor|none] -- after warmup, "
			"log exact renderer and upscaler state, capture a screenshot (default ui; none skips "
			"it), and run profilegpu. Several may be pending at once (a cold and a warm sample "
			"from one launch). Intended for packaged validation."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			const float DelaySeconds = FMath::Clamp(
				Args.Num() > 0 ? FCString::Atof(*Args[0]) : 15.0f, 0.0f, 600.0f);
			const FString Label = AcScreenshot::SanitizeFileStem(Args.Num() > 1 ? Args[1] : TEXT("perf"));
			// The screenshot is optional: FSR frame interpolation's presenter asserts on the UI
			// screenshot's back-buffer readback (ADR 0042 stage 4), so a profile-only capture
			// ('none') is what measures that configuration.
			const FString ShotMode = Args.Num() > 2 ? Args[2] : FString(TEXT("ui"));
			const bool bScreenshot = !ShotMode.Equals(TEXT("none"), ESearchCase::IgnoreCase);
			if (bScreenshot && AcScreenshot::FindMode(ShotMode) == nullptr)
			{
				UE_LOG(LogAcBridge, Warning, TEXT("ac.PerfCapture: unknown screenshot mode '%s' (expected %s|none)"),
					*ShotMode, *AcScreenshot::ModeNames());
				return;
			}

			// Each capture is its own one-shot ticker (returning false removes it), so a second
			// command scheduled behind the first does not cancel it: ADR 0042 stage 4 takes the
			// two samples per tier from one launch ('ac.PerfCapture 150 a' then '... 180 b').
			// The handle is tracked so module shutdown can cancel a capture still pending.
			TSharedRef<FTSTicker::FDelegateHandle> Handle = MakeShared<FTSTicker::FDelegateHandle>();
			*Handle = FTSTicker::GetCoreTicker().AddTicker(
				FTickerDelegate::CreateLambda([Label, Handle, ShotMode, bScreenshot](float)
				{
					GAcPerfCaptureTickers.Remove(*Handle);
					UGameViewportClient* GameViewport = GEngine != nullptr ? GEngine->GameViewport : nullptr;
					UWorld* World = GameViewport != nullptr ? GameViewport->GetWorld() : nullptr;
					FViewport* Viewport = GameViewport != nullptr ? GameViewport->Viewport : nullptr;
					if (World == nullptr || Viewport == nullptr)
					{
						UE_LOG(LogAcBridge, Error,
							TEXT("AC_PERF_CAPTURE FAIL label=%s reason=no_game_viewport"), *Label);
						return false;
					}

					// Keep the screenshot clean and the on-disk profile easy to parse.
					SetConsoleInt(TEXT("r.ProfileGPU.ShowUI"), 0);
					SetConsoleInt(TEXT("r.ProfileGPU.UnicodeOutput"), 0);
					SetConsoleInt(TEXT("r.ProfileGPU.TableFormatting"), 0);
					const FIntPoint Size = Viewport->GetSizeXY();
					const int32 NaniteProject = ScreenshotConsoleInt(TEXT("r.Nanite.ProjectEnabled"));
					const int32 NaniteRuntime = ScreenshotConsoleInt(TEXT("r.Nanite"));
					LogUpscalerState(Label);
					const FString Screenshot = bScreenshot
						? AcScreenshot::Request(*AcScreenshot::FindMode(ShotMode), Label + TEXT("_4k"))
						: FString(TEXT("none"));
					const bool bProfileQueued = GEngine->Exec(World, TEXT("profilegpu"));
					UE_LOG(LogAcBridge, Display,
						TEXT("AC_PERF_CAPTURE PASS label=%s viewport=%dx%d nanite_project=%d "
							"nanite_runtime=%d nanite_effective=%d profile_queued=%s screenshot=%s"),
						*Label, Size.X, Size.Y, NaniteProject, NaniteRuntime,
						NaniteProject != 0 && NaniteRuntime != 0 ? 1 : 0,
						bProfileQueued ? TEXT("yes") : TEXT("no"), *Screenshot);
					return false;
				}), DelaySeconds);
			GAcPerfCaptureTickers.Add(*Handle);
			UE_LOG(LogAcBridge, Display, TEXT("ac.PerfCapture scheduled: label=%s delay=%.1fs"),
				*Label, DelaySeconds);
		}));

	// A staged build has no MCP server and runs -ExecCmds on its first tick, before the world has
	// streamed in, so a measurement taken in a loaded world (memreport -full, #4807) is scheduled.
	FAutoConsoleCommand GAcDelayedCmd(
		TEXT("ac.Delayed"),
		TEXT("ac.Delayed <delay_seconds> <command...> -- run a console command after a delay, e.g. "
			"'ac.Delayed 150 memreport -full' from a staged build's -ExecCmds. Several may be pending."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (Args.Num() < 2)
			{
				UE_LOG(LogAcBridge, Warning, TEXT("ac.Delayed: expected <delay_seconds> <command...>"));
				return;
			}
			const float DelaySeconds = FMath::Clamp(FCString::Atof(*Args[0]), 0.0f, 3600.0f);
			// The console parser strips the quotes from a wholly quoted argument, so one holding
			// whitespace is quoted again or Exec would split it into several. That parser has no
			// escapes, so an argument that kept its own quotes (-Name="a b") is passed through as is.
			FString Command;
			for (int32 Index = 1; Index < Args.Num(); ++Index)
			{
				const FString& Arg = Args[Index];
				const bool bHasWhitespace = Arg.IsEmpty() || Arg.Contains(TEXT(" ")) || Arg.Contains(TEXT("\t"));
				const bool bNeedsQuotes = bHasWhitespace && !Arg.Contains(TEXT("\""));
				Command += Index > 1 ? TEXT(" ") : TEXT("");
				Command += bNeedsQuotes ? FString::Printf(TEXT("\"%s\""), *Arg) : Arg;
			}
			TSharedRef<FTSTicker::FDelegateHandle> Handle = MakeShared<FTSTicker::FDelegateHandle>();
			*Handle = FTSTicker::GetCoreTicker().AddTicker(
				FTickerDelegate::CreateLambda([Command, Handle](float)
				{
					GAcPerfCaptureTickers.Remove(*Handle);
					if (GEngine)
					{
						UWorld* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
						UE_LOG(LogAcBridge, Display, TEXT("ac.Delayed running: %s"), *Command);
						GEngine->Exec(World, *Command);
					}
					return false;
				}), DelaySeconds);
			GAcPerfCaptureTickers.Add(*Handle);
			UE_LOG(LogAcBridge, Display, TEXT("ac.Delayed scheduled in %.1fs: %s"), DelaySeconds, *Command);
		}));
}
