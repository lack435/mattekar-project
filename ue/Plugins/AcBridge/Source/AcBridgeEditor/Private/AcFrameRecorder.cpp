// ac.FrameRecord: consecutive real-time frames of the PIE viewport (docs/lod-audit.md "Seeing a swap").
//
// ac.ScreenshotBurst reads each frame back synchronously, which stalls the game thread and spaces
// frames ~200 ms apart: too coarse for a 0.25 s dithered LOD fade or a moving camera. This reads the
// composited PIE back buffer at Slate's present callback, then writes PNGs off the game thread once
// the last frame arrives. <stem>.json lists the frames and their request times.
// Editor-only: it needs PIE's shared scene viewport.

#include "AcFrameRecorder.h"
#include "AcBridgeEditorLog.h"
#include "Util/AcConsoleVariableOverride.h"

#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "IAssetViewport.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "PlayInEditorDataTypes.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "Rendering/SlateRenderer.h"
#include "Slate/SceneViewport.h"
#include "Slate/SlateViewportProvider.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"
#if PLATFORM_WINDOWS
#include "GenericPlatform/GenericWindow.h"
#include "Windows/WindowsHWrapper.h"
#endif

// The budget of frames held in memory before they are written: a 4K viewport is 33 MB a frame.
static constexpr int64 MaxRecordingBytes = 2048ll * 1024 * 1024;
static constexpr int32 MaxRecordingFrames = 900;
static constexpr double RecordingTimeoutSeconds = 60.0;
// Slate draws no minimized window, so its viewport hands the grabber no frame and a recording would
// otherwise wait out the whole timeout with none (#4825). A minimized window is refused or ends the
// recording at once; any other case of no frame arriving (a hidden viewport tab) ends it once requests
// have gone unanswered for this long over at least this many ticks, so one long game-thread hitch
// (a dungeon load) is not mistaken for it.
static constexpr double NoFrameSeconds = 5.0;
static constexpr int32 NoFrameTicks = 10;
static const TCHAR* const MinimizedReason =
	TEXT("the editor window is minimized, so the PIE viewport is not drawn; restore it and record again");
namespace
{
	struct FRecordedFrame
	{
		FIntPoint BufferSize = FIntPoint::ZeroValue;
		TArray<FColor> ColorBuffer;
	};

	class FViewportFrameReader final
	{
	public:
		FViewportFrameReader(FSlateRenderer& Renderer, SWindow& Window, const FIntRect& Rect)
			: TargetWindow(&Window), CaptureRect(Rect)
		{
			FlushRenderingCommands();
			Present = Renderer.OnBackBufferReadyToPresent().AddRaw(this, &FViewportFrameReader::ReadPresentedFrame);
		}

		~FViewportFrameReader()
		{
			// Drain any callback already submitted before removing its registration and freeing the reader.
			FlushRenderingCommands();
			if (FSlateApplication::IsInitialized())
			{
				FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().Remove(Present);
			}
		}

		void RequestFrame()
		{
			// Request in render-command order so an older frame already presenting cannot take this slot.
			ENQUEUE_RENDER_COMMAND(AcRequestRecordedViewportFrame)([this](FRHICommandListImmediate&)
			{
				++PendingCount;
			});
		}

		TArray<FRecordedFrame> TakeFrames()
		{
			FScopeLock Lock(&FramesLock);
			TArray<FRecordedFrame> Result;
			Swap(Result, ReadyFrames);
			return Result;
		}

	private:
		void ReadPresentedFrame(SWindow& Window, ISlateViewportProvider& Viewport)
		{
			if (&Window != TargetWindow || PendingCount == 0)
			{
				return;
			}
			--PendingCount;
			FRecordedFrame Frame;
			Frame.BufferSize = CaptureRect.Size();
			const FTextureRHIRef BackBuffer = Viewport.GetBackBufferResource();
			const FIntPoint Extent = BackBuffer ? BackBuffer->GetDesc().Extent : FIntPoint::ZeroValue;
			if (BackBuffer && CaptureRect.Max.X <= Extent.X && CaptureRect.Max.Y <= Extent.Y)
			{
				// Like an ordinary Slate screenshot, read the completed image directly. The old
				// FrameGrabber resample pass could leave the first destination partially undrawn.
				FRHICommandListImmediate::Get().ReadSurfaceData(BackBuffer.GetReference(), CaptureRect, Frame.ColorBuffer,
					FReadSurfaceDataFlags());
			}
			FScopeLock Lock(&FramesLock);
			ReadyFrames.Add(MoveTemp(Frame));
		}

		const SWindow* TargetWindow = nullptr;
		FIntRect CaptureRect;
		FDelegateHandle Present;
		int32 PendingCount = 0; // Render thread only.
		FCriticalSection FramesLock;
		TArray<FRecordedFrame> ReadyFrames;
	};
}

static TUniquePtr<FViewportFrameReader> GGrabber;
static FTSTicker::FDelegateHandle GTicker;
static TArray<FRecordedFrame> GFrames;
// When each frame was requested, in order; frames arrive in request order, so frame i is request i.
static TArray<double> GRequestSeconds;
static FString GStem;
static FString GStopReason;
static int32 GCount = 0;
static int32 GLimit = 0;
static int32 GRequested = 0;
static double GMaxSeconds = 0.0;
static double GStartedSeconds = 0.0;
// The window the PIE viewport is drawn in, watched for being minimized; and when a frame last arrived
// (or the recording started), with the ticks since, for the no-frame watchdog.
static TWeakPtr<SWindow> GWindow;
static double GLastFrameSeconds = 0.0;
static int32 GTicksSinceFrame = 0;
// An unfocused editor runs at the player's background frame-rate limit (t.MaxFPS), which would starve
// the recording; lifted while recording, then put back exactly, set-by priority included.
static FAcConsoleVariableOverride GMaxFps;
// A stem is one recording: a new recording on a stem still recording or being written is refused, so a
// stem's frames and listing always belong to one run. The writer tasks' futures (game thread only) let
// module shutdown wait until every writer has returned.
static FCriticalSection GWritersLock;
static TSet<FString> GWritingStems;
static TArray<TFuture<void>> GWriters;

static TSharedPtr<FSceneViewport> FindPlayViewport()
{
	if (!GEditor || !GEditor->PlayWorld)
	{
		return nullptr;
	}
	for (const TPair<FName, FSlatePlayInEditorInfo>& Pair : GEditor->SlatePlayInEditorMap)
	{
		if (Pair.Value.SlatePlayInEditorWindowViewport.IsValid())
		{
			return Pair.Value.SlatePlayInEditorWindowViewport;
		}
		if (TSharedPtr<IAssetViewport> Destination = Pair.Value.DestinationSlateViewport.Pin())
		{
			if (TSharedPtr<FSceneViewport> Viewport = Destination->GetSharedActiveViewport())
			{
				return Viewport;
			}
		}
	}
	return nullptr;
}

static TSharedPtr<SWindow> FindViewportWindow(const FSceneViewport& Viewport)
{
	const TSharedPtr<SViewport> Widget = Viewport.GetViewportWidget().Pin();
	if (!Widget || !FSlateApplication::IsInitialized())
	{
		return nullptr;
	}
	return FSlateApplication::Get().FindWidgetWindow(Widget.ToSharedRef());
}

static FIntRect FindCaptureRect(const FSceneViewport& Viewport, const SWindow& Window)
{
	const TSharedPtr<SViewport> Widget = Viewport.GetViewportWidget().Pin();
	FWidgetPath Path;
	if (!Widget || !FSlateApplication::Get().GeneratePathToWidgetUnchecked(Widget.ToSharedRef(), Path))
	{
		return FIntRect(0, 0, 0, 0);
	}
	const FGeometry& Geometry = Path.Widgets.Last().Geometry;
	const FVector2D Minimum = Geometry.GetAbsolutePosition() - FVector2D(Window.GetPositionInScreen());
	const FVector2D Maximum = Minimum + FVector2D(Geometry.GetDrawSize());
	return FIntRect(FMath::RoundToInt32(Minimum.X), FMath::RoundToInt32(Minimum.Y),
		FMath::RoundToInt32(Maximum.X), FMath::RoundToInt32(Maximum.Y));
}

static bool ResizeCaptureWindowBeyondWorkArea(const SWindow& Window, const FIntPoint& Delta)
{
#if PLATFORM_WINDOWS
	const TSharedPtr<const FGenericWindow> NativeWindow = Window.GetNativeWindow();
	const HWND Handle = NativeWindow ? static_cast<HWND>(NativeWindow->GetOSWindowHandle()) : nullptr;
	RECT Bounds{};
	if (Handle && ::GetWindowRect(Handle, &Bounds))
	{
		// As for Unreal's fullscreen resize, skip WM_WINDOWPOSCHANGING's desktop size clamp.
		// This is the floating PIE window, with its position, activation and z-order left alone.
		return ::SetWindowPos(Handle, nullptr, 0, 0, Bounds.right - Bounds.left + Delta.X,
			Bounds.bottom - Bounds.top + Delta.Y,
			SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSENDCHANGING) != 0;
	}
#endif
	return false;
}

static void ResizeCaptureViewport(const TArray<FString>& Args, FOutputDevice& Output)
{
	FIntPoint Requested = FIntPoint::ZeroValue;
	const bool bBeyondWorkArea = Args.Num() == 3 && Args[2] == TEXT("native");
	if ((Args.Num() != 2 && !bBeyondWorkArea) || !LexTryParseString(Requested.X, *Args[0]) || !LexTryParseString(Requested.Y, *Args[1]) ||
		Requested.X < 640 || Requested.X > 4096 || Requested.Y < 480 || Requested.Y > 2160 || !GEditor)
	{
		Output.Log(TEXT("Use ac.FrameRecord.ViewportSize <width> <height> for a floating PIE window."));
		return;
	}
	for (const TPair<FName, FSlatePlayInEditorInfo>& Pair : GEditor->SlatePlayInEditorMap)
	{
		const TSharedPtr<FSceneViewport>& Viewport = Pair.Value.SlatePlayInEditorWindowViewport;
		const TSharedPtr<SWindow> Window = Viewport ? FindViewportWindow(*Viewport) : nullptr;
		if (Window && !Window->IsWindowMinimized() && Window->GetWindowMode() == EWindowMode::Windowed)
		{
			const FIntPoint Current = Viewport->GetSizeXY();
			Output.Logf(TEXT("AC_CAPTURE_VIEWPORT %dx%d"), Current.X, Current.Y);
			if (Current.X > 0 && Current.Y > 0 && Current != Requested)
			{
				const FIntPoint Delta = Requested - Current;
				if (!bBeyondWorkArea || !ResizeCaptureWindowBeyondWorkArea(*Window, Delta))
				{
					// PIE's initial placement fits the desktop work area. Resize only its owned window,
					// preserving the difference between its client area and the viewport inside it.
					const FVector2D ClientSize = Window->GetClientSizeInScreen();
					Window->Resize(ClientSize + FVector2D(Delta.X, Delta.Y));
				}
			}
			return;
		}
	}
	Output.Log(TEXT("No floating PIE capture window."));
}

static FAutoConsoleCommandWithArgsAndOutputDevice GAcCaptureViewportSizeCommand(
	TEXT("ac.FrameRecord.ViewportSize"),
	TEXT("Resize the floating PIE viewport for exact captures: <width> <height> [native]."),
	FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateStatic(&ResizeCaptureViewport));

static bool IsWindowMinimized()
{
	const TSharedPtr<SWindow> Window = GWindow.Pin();
	return Window && Window->IsWindowMinimized();
}

static FString ListingPath(const FString& Stem)
{
	return FPaths::Combine(FPaths::ConvertRelativePathToFull(FPaths::ScreenShotDir()), Stem + TEXT(".json"));
}

static void EndRecording()
{
	if (GTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(GTicker);
		GTicker.Reset();
	}
	GGrabber.Reset();
	GMaxFps.Restore();
	GFrames.Reset();
	GRequestSeconds.Reset();
	GRequested = 0;
	GWindow.Reset();
}

// The listing is the caller's done signal, so an abort writes one too, naming why.
static void AbortRecording(const TCHAR* Reason)
{
	UE_LOG(LogAcBridgeEditor, Warning, TEXT("ac.FrameRecord aborted after %d of %d frames: %s"),
		GFrames.Num(), GCount, Reason);
	const FString Stem = GStem;
	EndRecording();
	FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"frames\": [], \"error\": \"%s\"}"), Reason), *ListingPath(Stem));
}

static void WriteFrames(TArray<FRecordedFrame>&& Frames, TArray<double>&& RequestSeconds, const FString& Stem,
	double StartedSeconds, const FString& StopReason)
{
	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ScreenShotDir());
	{
		FScopeLock Lock(&GWritersLock);
		GWritingStems.Add(Stem);
	}
	GWriters.RemoveAll([](const TFuture<void>& Writer) { return Writer.IsReady(); });
	// The frames move into the task; PNG encoding of a few hundred frames takes seconds.
	GWriters.Add(Async(EAsyncExecution::ThreadPool, [Frames = MoveTemp(Frames), RequestSeconds = MoveTemp(RequestSeconds), Stem,
		StartedSeconds, StopReason, Directory]() mutable
	{
		IFileManager::Get().MakeDirectory(*Directory, true);
		FString Listing = FString::Printf(TEXT("{\"stopped\": \"%s\", \"frames\": ["), *StopReason);
		int32 Written = 0;
		for (int32 Index = 0; Index < Frames.Num(); ++Index)
		{
			FRecordedFrame& Frame = Frames[Index];
			for (FColor& Pixel : Frame.ColorBuffer)
			{
				Pixel.A = 255;
			}
			const FString Path = FPaths::Combine(Directory, FString::Printf(TEXT("%s_%03d.png"), *Stem, Index));
			const bool bSaved = Frame.ColorBuffer.Num() >= Frame.BufferSize.X * Frame.BufferSize.Y &&
				FImageUtils::SaveImageByExtension(*Path,
					FImageView(Frame.ColorBuffer.GetData(), Frame.BufferSize.X, Frame.BufferSize.Y));
			Listing += FString::Printf(TEXT("%s{\"file\": \"%s\", \"seconds\": %.4f, \"ok\": %s}"),
				Index ? TEXT(", ") : TEXT(""), *Path.Replace(TEXT("\\"), TEXT("/")),
				RequestSeconds.IsValidIndex(Index) ? RequestSeconds[Index] - StartedSeconds : -1.0,
				bSaved ? TEXT("true") : TEXT("false"));
			Written += bSaved ? 1 : 0;
		}
		Listing += TEXT("]}");
		// Written last: its presence means every frame file is complete.
		FFileHelper::SaveStringToFile(Listing, *FPaths::Combine(Directory, Stem + TEXT(".json")));
		UE_LOG(LogAcBridgeEditor, Display, TEXT("ac.FrameRecord done: %d of %d frames (stopped by %s) -> %s/%s_NNN.png"),
			Written, Frames.Num(), *StopReason, *Directory, *Stem);
		FScopeLock Lock(&GWritersLock);
		GWritingStems.Remove(Stem);
	}));
}

static bool TickRecording(float)
{
	if (!GEditor || !GEditor->PlayWorld)
	{
		AbortRecording(TEXT("PIE ended"));
		return false;
	}
	const double Now = FPlatformTime::Seconds();
	if (Now - GStartedSeconds > RecordingTimeoutSeconds)
	{
		AbortRecording(TEXT("timed out"));
		return false;
	}
	if (IsWindowMinimized())
	{
		AbortRecording(MinimizedReason);
		return false;
	}
	if (GStopReason.IsEmpty())
	{
		if (GMaxSeconds > 0.0 && Now - GStartedSeconds >= GMaxSeconds)
		{
			GStopReason = TEXT("seconds");
		}
		else if (GRequested >= GLimit && GLimit < GCount)
		{
			GStopReason = TEXT("memory");
		}
		else if (GRequested >= GCount)
		{
			GStopReason = TEXT("frames");
		}
		else
		{
			GGrabber->RequestFrame();
			GRequestSeconds.Add(Now);
			++GRequested;
		}
	}
	const int32 FramesBefore = GFrames.Num();
	TArray<FRecordedFrame> ReadyFrames = GGrabber->TakeFrames();
	for (const FRecordedFrame& Frame : ReadyFrames)
	{
		if (Frame.ColorBuffer.Num() != Frame.BufferSize.X * Frame.BufferSize.Y)
		{
			AbortRecording(TEXT("the PIE viewport back buffer did not contain the capture rectangle"));
			return false;
		}
	}
	GFrames.Append(MoveTemp(ReadyFrames));
	if (GFrames.Num() > FramesBefore || GFrames.Num() >= GRequested)
	{
		GLastFrameSeconds = Now;
		GTicksSinceFrame = 0;
	}
	else if (++GTicksSinceFrame >= NoFrameTicks && Now - GLastFrameSeconds >= NoFrameSeconds)
	{
		AbortRecording(*FString::Printf(TEXT("no frame was drawn for %.0f s (is the PIE viewport hidden?)"), NoFrameSeconds));
		return false;
	}
	// Requested frames resolve on the render thread; finish once every one of them has arrived.
	if (GStopReason.IsEmpty() || GFrames.Num() < GRequested)
	{
		return true;
	}
	TArray<FRecordedFrame> Frames = MoveTemp(GFrames);
	TArray<double> RequestSeconds = MoveTemp(GRequestSeconds);
	const FString Stem = GStem;
	const FString StopReason = GStopReason;
	const double StartedSeconds = GStartedSeconds;
	EndRecording();
	WriteFrames(MoveTemp(Frames), MoveTemp(RequestSeconds), Stem, StartedSeconds, StopReason);
	return false;
}

static void StartRecording(const TArray<FString>& Args)
{
	FString Stem = Args.Num() > 1 ? FPaths::GetBaseFilename(FPaths::GetCleanFilename(Args[1])) : FString(TEXT("ac_frames"));
	if (Stem.IsEmpty())
	{
		Stem = TEXT("ac_frames");
	}
	bool bStemBusy = GGrabber && GStem == Stem;
	{
		FScopeLock Lock(&GWritersLock);
		bStemBusy = bStemBusy || GWritingStems.Contains(Stem);
	}
	if (bStemBusy)
	{
		// That run still owns this stem's frames and listing, which its caller is waiting for; use another stem.
		UE_LOG(LogAcBridgeEditor, Warning, TEXT("ac.FrameRecord refused: %s is still recording or being written"), *Stem);
		return;
	}
	if (GGrabber)
	{
		AbortRecording(TEXT("replaced by a new recording"));  // one at a time; the new one replaces it
	}
	// Clear a previous run's listing first: its presence is the done signal.
	IFileManager::Get().Delete(*ListingPath(Stem), false, true);
	GStem = Stem;
	const TSharedPtr<FSceneViewport> Viewport = FindPlayViewport();
	if (!Viewport.IsValid())
	{
		AbortRecording(TEXT("no PIE viewport (start PIE first)"));
		return;
	}
	const TSharedPtr<SWindow> Window = FindViewportWindow(*Viewport);
	const FIntRect CaptureRect = Window ? FindCaptureRect(*Viewport, *Window) : FIntRect(0, 0, 0, 0);
	if (CaptureRect.IsEmpty() || CaptureRect.Min.X < 0 || CaptureRect.Min.Y < 0)
	{
		AbortRecording(TEXT("the PIE viewport has no drawable capture rectangle"));
		return;
	}
	const FIntPoint Size = CaptureRect.Size();
	const int64 FrameBytes = FMath::Max<int64>(1, static_cast<int64>(Size.X) * Size.Y * 4);
	GLimit = static_cast<int32>(FMath::Clamp<int64>(MaxRecordingBytes / FrameBytes, 1, MaxRecordingFrames));
	GCount = FMath::Clamp(Args.Num() > 0 ? FCString::Atoi(*Args[0]) : 60, 1, MaxRecordingFrames);
	GMaxSeconds = Args.Num() > 2 ? FMath::Max(0.0, FCString::Atod(*Args[2])) : 0.0;
	GStopReason.Reset();
	GRequested = 0;
	GFrames.Reset();
	GRequestSeconds.Reset();
	GWindow = Window;
	if (IsWindowMinimized())
	{
		AbortRecording(MinimizedReason);
		return;
	}
	GStartedSeconds = FPlatformTime::Seconds();
	GLastFrameSeconds = GStartedSeconds;
	GTicksSinceFrame = 0;
	// A bounded cadence can cover a timed recording even at a large raster.
	const int32 MaxFps = Args.Num() > 3 ? FMath::Max(0, FCString::Atoi(*Args[3])) : 0;
	GMaxFps.Apply(TEXT("t.MaxFPS"), *FString::FromInt(MaxFps));
	GGrabber = MakeUnique<FViewportFrameReader>(*FSlateApplication::Get().GetRenderer(), *Window, CaptureRect);
	GTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickRecording));
	UE_LOG(LogAcBridgeEditor, Display,
		TEXT("ac.FrameRecord started: up to %d frames%s (memory limit %d at %dx%d) -> %s_NNN.png"),
		GCount, GMaxSeconds > 0.0 ? *FString::Printf(TEXT(" or %.2f s"), GMaxSeconds) : TEXT(""), GLimit,
		Size.X, Size.Y, *Stem);
}

void AcFrameRecorder::Shutdown()
{
	if (GGrabber)
	{
		AbortRecording(TEXT("editor module shut down"));
	}
	// A future is ready only after its task has returned, so no writer still runs this module's code.
	for (TFuture<void>& Writer : GWriters)
	{
		Writer.Wait();
	}
	GWriters.Reset();
}

static FAutoConsoleCommand GAcFrameRecordCommand(
	TEXT("ac.FrameRecord"),
	TEXT("ac.FrameRecord [frames] [stem] [seconds] [max_fps] -- record the PIE viewport's frames at full rate "
		"or the supplied cap, until frames (default 60, at most 900), seconds or the 2 GB memory budget, whichever comes "
		"first, as Saved/Screenshots/<platform>/<stem>_NNN.png; then <stem>.json lists them with their times and "
		"what stopped the recording, or the error that ended it."),
	FConsoleCommandWithArgsDelegate::CreateStatic(&StartRecording));
