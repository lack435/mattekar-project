#include "AcPanelCapture.h"
#include "Kit/AcUiContextMenu.h"

#include "AcBridgeLog.h"
#include "AcHudPanel.h"
#include "AcScreenshot.h"
#include "AcUiPanelRegistry.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/FileHelper.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Slate/SGameLayerManager.h"
#include "UnrealClient.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

// A hair under a pixel: a panel edge at 299.9999 is the edge at 300, not one pixel more.
static constexpr double GAcPanelCaptureEdgeEpsilon = 1e-3;

AcPanelCapture::FFrameOrigin AcPanelCapture::ComputeFrameOrigin(const FVector2D& ViewportAbsolutePosition,
	const FVector2D& WindowPosition, const FVector2D& ViewportAbsoluteSize)
{
	// Keep the panel's desktop-space crop in the same pixel grid as the composited frame.
	const FIntRect Rect = AcScreenshot::GetViewportPixelRect(ViewportAbsolutePosition - WindowPosition,
		ViewportAbsoluteSize);
	return {WindowPosition + FVector2D(Rect.Min), Rect.Size()};
}

AcPanelCapture::FPixelCrop AcPanelCapture::OffsetAbsoluteToFrame(const FSlateRect& PanelAbsolute,
	const FVector2D& FrameOriginAbsolute, const FIntPoint& FrameSize, float PaddingPx)
{
	const double Padding = FMath::Max(0.0, static_cast<double>(PaddingPx));
	const double Left = PanelAbsolute.Left - Padding - FrameOriginAbsolute.X;
	const double Top = PanelAbsolute.Top - Padding - FrameOriginAbsolute.Y;
	const double Right = PanelAbsolute.Right + Padding - FrameOriginAbsolute.X;
	const double Bottom = PanelAbsolute.Bottom + Padding - FrameOriginAbsolute.Y;
	// Every pixel the rect touches: frame pixel x covers [x, x + 1) from the origin.
	const FIntRect Touched(
		FMath::FloorToInt32(Left + GAcPanelCaptureEdgeEpsilon),
		FMath::FloorToInt32(Top + GAcPanelCaptureEdgeEpsilon),
		FMath::CeilToInt32(Right - GAcPanelCaptureEdgeEpsilon),
		FMath::CeilToInt32(Bottom - GAcPanelCaptureEdgeEpsilon));
	const FIntRect Clamped(
		FMath::Clamp(Touched.Min.X, 0, FrameSize.X), FMath::Clamp(Touched.Min.Y, 0, FrameSize.Y),
		FMath::Clamp(Touched.Max.X, 0, FrameSize.X), FMath::Clamp(Touched.Max.Y, 0, FrameSize.Y));
	FPixelCrop Crop;
	Crop.bClipped = Clamped != Touched;
	if (Clamped.Width() > 0 && Clamped.Height() > 0)
	{
		Crop.Rect = Clamped;
	}
	return Crop;
}

bool AcPanelCapture::CropPixels(TConstArrayView64<FColor> Frame, const FIntPoint& FrameSize, const FIntRect& Rect,
	TArray<FColor>& OutPixels)
{
	OutPixels.Reset();
	if (Rect.Width() <= 0 || Rect.Height() <= 0 || Rect.Min.X < 0 || Rect.Min.Y < 0 ||
		Rect.Max.X > FrameSize.X || Rect.Max.Y > FrameSize.Y ||
		Frame.Num() < static_cast<int64>(FrameSize.X) * FrameSize.Y)
	{
		return false;
	}
	OutPixels.Reserve(Rect.Width() * Rect.Height());
	for (int32 Row = Rect.Min.Y; Row < Rect.Max.Y; ++Row)
	{
		const int64 RowStart = static_cast<int64>(Row) * FrameSize.X + Rect.Min.X;
		OutPixels.Append(Frame.GetData() + RowStart, Rect.Width());
	}
	return true;
}

static TArray<TSharedPtr<FJsonValue>> PanelCaptureJsonIntegers(std::initializer_list<int32> Values)
{
	TArray<TSharedPtr<FJsonValue>> Array;
	for (const int32 Value : Values)
	{
		Array.Add(MakeShared<FJsonValueNumber>(Value));
	}
	return Array;
}

FString AcPanelCapture::ManifestToJson(const FManifest& Manifest)
{
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("name"), Manifest.Name);
	Json->SetStringField(TEXT("dir"), Manifest.Dir);
	Json->SetStringField(TEXT("frame"), Manifest.Frame);
	Json->SetArrayField(TEXT("frame_px"), PanelCaptureJsonIntegers({Manifest.FramePx.X, Manifest.FramePx.Y}));
	Json->SetStringField(TEXT("world"), Manifest.World);
	TArray<TSharedPtr<FJsonValue>> Panels;
	for (const FManifestPanel& Panel : Manifest.Panels)
	{
		const TSharedRef<FJsonObject> PanelJson = MakeShared<FJsonObject>();
		PanelJson->SetStringField(TEXT("id"), Panel.Id.ToString());
		PanelJson->SetStringField(TEXT("file"), Panel.File);
		const FIntPoint Size = Panel.RectPx.Size();
		PanelJson->SetArrayField(TEXT("rect_px"),
			PanelCaptureJsonIntegers({Panel.RectPx.Min.X, Panel.RectPx.Min.Y, Size.X, Size.Y}));
		if (Panel.RectUnits.bIsValid)
		{
			// One decimal, as the registry prints layout units.
			const FVector2D UnitsSize = Panel.RectUnits.GetSize();
			TArray<TSharedPtr<FJsonValue>> Units;
			for (const double Value : {Panel.RectUnits.Min.X, Panel.RectUnits.Min.Y, UnitsSize.X, UnitsSize.Y})
			{
				Units.Add(MakeShared<FJsonValueNumberString>(FString::Printf(TEXT("%.1f"), Value)));
			}
			PanelJson->SetArrayField(TEXT("rect_units"), Units);
		}
		else
		{
			PanelJson->SetField(TEXT("rect_units"), MakeShared<FJsonValueNull>());
		}
		if (Panel.ZOrder == INDEX_NONE)
		{
			PanelJson->SetField(TEXT("z"), MakeShared<FJsonValueNull>());
		}
		else
		{
			PanelJson->SetNumberField(TEXT("z"), Panel.ZOrder);
		}
		PanelJson->SetBoolField(TEXT("clipped"), Panel.bClipped);
		Panels.Add(MakeShared<FJsonValueObject>(PanelJson));
	}
	Json->SetArrayField(TEXT("panels"), Panels);
	TArray<TSharedPtr<FJsonValue>> Skipped;
	for (const FManifestSkip& Skip : Manifest.Skipped)
	{
		const TSharedRef<FJsonObject> SkipJson = MakeShared<FJsonObject>();
		SkipJson->SetStringField(TEXT("id"), Skip.Id.ToString());
		SkipJson->SetStringField(TEXT("reason"), Skip.Reason);
		Skipped.Add(MakeShared<FJsonValueObject>(SkipJson));
	}
	Json->SetArrayField(TEXT("skipped"), Skipped);
	TArray<TSharedPtr<FJsonValue>> Pairs;
	for (const FManifestPair& Pair : Manifest.Pairs)
	{
		const TSharedRef<FJsonObject> PairJson = MakeShared<FJsonObject>();
		PairJson->SetStringField(TEXT("id"), Pair.Id.ToString());
		PairJson->SetStringField(TEXT("host"), Pair.Host.ToString());
		PairJson->SetStringField(TEXT("file"), Pair.File);
		const FIntPoint Size = Pair.RectPx.Size();
		PairJson->SetArrayField(TEXT("rect_px"),
			PanelCaptureJsonIntegers({Pair.RectPx.Min.X, Pair.RectPx.Min.Y, Size.X, Size.Y}));
		Pairs.Add(MakeShared<FJsonValueObject>(PairJson));
	}
	Json->SetArrayField(TEXT("pairs"), Pairs);
	FString Line;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Line);
	FJsonSerializer::Serialize(Json, Writer);
	return Line;
}

#if !UE_BUILD_SHIPPING

namespace
{
	/** The one capture in flight: armed, waiting for a frame on which the game viewport shows the game. */
	struct FPanelCaptureSession
	{
		TWeakObjectPtr<UWorld> World;
		/** None = every visible registered panel. */
		FName PanelId = NAME_None;
		FString Name;
		FString Dir;
		FString FramePath;
		int32 PaddingUnits = 0;
		double StartedAt = 0.0;
		/** The frame Begin ran on; the frame is read on a later one. */
		uint64 ArmedFrame = 0;
		AcPanelCapture::FOnFinished OnFinished;
	};
}

static TOptional<FPanelCaptureSession> GAcPanelCaptureSession;
static FTSTicker::FDelegateHandle GAcPanelCaptureWatchdog;
// Generous: this only has to outlast a stalled frame, not a slow one.
static constexpr double GAcPanelCaptureTimeoutSeconds = 30.0;
static const TCHAR* const GAcPanelCaptureFrameStem = TEXT("_frame");
static const TCHAR* const GAcPanelCaptureManifest = TEXT("manifest.json");
/** Written instead of the manifest when a queued capture fails, for file-polling harnesses. */
static const TCHAR* const GAcPanelCaptureFailure = TEXT("manifest.error.json");

static void ClearPanelCaptureWatchdog()
{
	if (GAcPanelCaptureWatchdog.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(GAcPanelCaptureWatchdog);
		GAcPanelCaptureWatchdog.Reset();
	}
}

/** Write through a temp file and a rename, so a file's existence means it is complete. */
static bool WritePanelCaptureFileAtomically(const FString& Path, const FString& Text)
{
	const FString TempPath = Path + TEXT(".tmp");
	if (!FFileHelper::SaveStringToFile(Text, *TempPath, FFileHelper::EEncodingOptions::ForceAnsi) ||
		!IFileManager::Get().Move(*Path, *TempPath, /*bReplace*/ true, /*bEvenIfReadOnly*/ true))
	{
		IFileManager::Get().Delete(*TempPath, /*bRequireExists*/ false, /*bEvenReadOnly*/ true);
		return false;
	}
	return true;
}

/** {name, reason}: the failure a console caller would otherwise see only in the log. */
static void WritePanelCaptureFailure(const FPanelCaptureSession& Session, const FString& Reason)
{
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("name"), Session.Name);
	Json->SetStringField(TEXT("reason"), Reason);
	FString Line;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Line);
	FJsonSerializer::Serialize(Json, Writer);
	WritePanelCaptureFileAtomically(Session.Dir / GAcPanelCaptureFailure, Line);
}

static void FinishPanelCapture(FPanelCaptureSession& Session, bool bSucceeded, const FString& ManifestJsonOrError,
	int32 PanelCount, int32 SkippedCount)
{
	if (bSucceeded)
	{
		UE_LOG(LogAcUi, Display, TEXT("AC_UI_CAPTURE PASS name=%s panels=%d skipped=%d manifest=%s"),
			*Session.Name, PanelCount, SkippedCount, *(Session.Dir / GAcPanelCaptureManifest));
	}
	else
	{
		UE_LOG(LogAcUi, Warning, TEXT("AC_UI_CAPTURE FAIL name=%s reason=%s"),
			*Session.Name, *ManifestJsonOrError);
		WritePanelCaptureFailure(Session, ManifestJsonOrError);
	}
	if (Session.OnFinished)
	{
		Session.OnFinished(bSucceeded, ManifestJsonOrError);
	}
}

/** The game viewport's frame as the engine will cut it, and the layout host's scale. */
static bool ReadPanelCaptureFrame(UWorld& World, AcPanelCapture::FFrameOrigin& OutFrame, float& OutHostScale)
{
	UGameViewportClient* Client = World.GetGameViewport();
	const TSharedPtr<SViewport> Viewport = Client ? Client->GetGameViewportWidget() : nullptr;
	if (!Viewport || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	const TSharedPtr<SWindow> Window = FSlateApplication::Get().FindWidgetWindow(Viewport.ToSharedRef());
	if (!Window)
	{
		return false;
	}
	const FGeometry& Geometry = Viewport->GetTickSpaceGeometry();
	OutFrame = AcPanelCapture::ComputeFrameOrigin(FVector2D(Geometry.GetAbsolutePosition()),
		FVector2D(Window->GetPositionInScreen()), FVector2D(Geometry.GetDrawSize()));
	OutHostScale = 1.0f;
	if (const TSharedPtr<IGameLayerManager> Layers = Client->GetGameLayerManager())
	{
		OutHostScale = Layers->GetViewportWidgetHostGeometry().GetAccumulatedLayoutTransform().GetScale();
	}
	return true;
}

/** Crop one panel out of the frame into <Id>.png, or record why it was skipped. */
static void CropPanelIntoManifest(const FAcUiPanelState& State, const FImage& Frame,
	const FVector2D& FrameOriginAbsolute, float PaddingPx, const FString& Dir,
	AcPanelCapture::FManifest& InOutManifest)
{
	AcPanelCapture::FManifestSkip Skip;
	Skip.Id = State.Id;
	if (!State.bVisible)
	{
		Skip.Reason = TEXT("not_visible");
		InOutManifest.Skipped.Add(MoveTemp(Skip));
		return;
	}
	if (!State.bHasRect)
	{
		Skip.Reason = TEXT("no_frame");
		InOutManifest.Skipped.Add(MoveTemp(Skip));
		return;
	}
	const FIntPoint FrameSize(Frame.SizeX, Frame.SizeY);
	// The window's open kit menu is shown above it and is part of what it shows (ADR 0046 P3-20d).
	FSlateRect Shown = State.AbsoluteRect;
	FSlateRect MenuRect;
	const UAcUiContextMenu* Menu = UAcUiContextMenu::GetOpenMenu();
	const UAcHudPanel* MenuOwner = Menu != nullptr ? Menu->GetTypedOuter<UAcHudPanel>() : nullptr;
	if (MenuOwner != nullptr && MenuOwner->GetHudPanelId() == State.Id && Menu->GetOpenRect(MenuRect))
	{
		Shown = Shown.Expand(MenuRect);
	}
	const AcPanelCapture::FPixelCrop Crop =
		AcPanelCapture::OffsetAbsoluteToFrame(Shown, FrameOriginAbsolute, FrameSize, PaddingPx);
	TArray<FColor> Pixels;
	if (!AcPanelCapture::CropPixels(Frame.AsBGRA8(), FrameSize, Crop.Rect, Pixels))
	{
		Skip.Reason = TEXT("offscreen");
		InOutManifest.Skipped.Add(MoveTemp(Skip));
		return;
	}
	// Chat.Combat's '.' becomes '_': the stem is a bare file name.
	const FString File = AcScreenshot::SanitizeFileStem(State.Id.ToString()) + TEXT(".png");
	const FImageView View(Pixels.GetData(), Crop.Rect.Width(), Crop.Rect.Height());
	if (!FImageUtils::SaveImageByExtension(*(Dir / File), View))
	{
		Skip.Reason = TEXT("write_failed");
		InOutManifest.Skipped.Add(MoveTemp(Skip));
		return;
	}
	AcPanelCapture::FManifestPanel Panel;
	Panel.Id = State.Id;
	Panel.File = File;
	Panel.RectPx = Crop.Rect;
	Panel.RectUnits = State.RectUnits;
	Panel.ZOrder = State.ZOrder;
	Panel.bClipped = Crop.bClipped;
	InOutManifest.Panels.Add(MoveTemp(Panel));
}

/**
 * ADR 0046 P3: a target in a docked group (a docked guest, or a host with docked guests) is also
 * cropped with its whole group, the union of the host and its docked guests, into <Id>_pair.png.
 */
static void CropDockPairIntoManifest(const FAcUiSnapshot& Snapshot, const FAcUiPanelState& Target, const FImage& Frame,
	const FVector2D& FrameOriginAbsolute, float PaddingPx, const FString& Dir, AcPanelCapture::FManifest& InOutManifest)
{
	const auto Find = [&Snapshot](FName Id)
	{
		return Snapshot.Panels.FindByPredicate([Id](const FAcUiPanelState& State) { return State.Id == Id; });
	};
	const FName HostId = Target.bDocked ? Target.DockHost : Target.Id;
	const FAcUiPanelState* Host = Find(HostId);
	if (Host == nullptr || !Host->bVisible || !Host->bHasRect)
	{
		return;
	}
	FSlateRect Union = Host->AbsoluteRect;
	int32 Docked = 0;
	for (const FName GuestId : Host->DockGuests)
	{
		const FAcUiPanelState* Guest = Find(GuestId);
		if (Guest != nullptr && Guest->bDocked && Guest->bVisible && Guest->bHasRect)
		{
			Union = Union.Expand(Guest->AbsoluteRect);
			++Docked;
		}
	}
	const FIntPoint FrameSize(Frame.SizeX, Frame.SizeY);
	const AcPanelCapture::FPixelCrop Crop =
		AcPanelCapture::OffsetAbsoluteToFrame(Union, FrameOriginAbsolute, FrameSize, PaddingPx);
	TArray<FColor> Pixels;
	if (Docked == 0 || !AcPanelCapture::CropPixels(Frame.AsBGRA8(), FrameSize, Crop.Rect, Pixels))
	{
		return;
	}
	const FString File = AcScreenshot::SanitizeFileStem(Target.Id.ToString()) + TEXT("_pair.png");
	if (!FImageUtils::SaveImageByExtension(*(Dir / File), FImageView(Pixels.GetData(), Crop.Rect.Width(), Crop.Rect.Height())))
	{
		return;
	}
	AcPanelCapture::FManifestPair Pair;
	Pair.Id = Target.Id;
	Pair.Host = HostId;
	Pair.File = File;
	Pair.RectPx = Crop.Rect;
	InOutManifest.Pairs.Add(MoveTemp(Pair));
}

/** Write the manifest last, through a temp file, so its existence means the capture is done. */
static bool WritePanelCaptureManifest(const FString& Dir, const FString& Json, FString& OutError)
{
	const FString Path = Dir / GAcPanelCaptureManifest;
	if (!WritePanelCaptureFileAtomically(Path, Json))
	{
		OutError = FString::Printf(TEXT("could not write %s"), *Path);
		return false;
	}
	return true;
}

/** Read the game viewport's frame, then the crops, then the manifest. */
static bool CompletePanelCapture(const FPanelCaptureSession& Session, AcPanelCapture::FManifest& OutManifest,
	FString& OutJson, FString& OutError)
{
	UWorld* World = Session.World.Get();
	if (!World || World->bIsTearingDown)
	{
		OutError = TEXT("no game world: the game world ended before the frame was captured");
		return false;
	}
	// #2252: the session world's own game viewport (PIE's in the editor), read now; never a queued engine
	// request, which the level editor's viewport could serve first with its own frame.
	FString FramePath;
	if (!AcScreenshot::CaptureGameViewport(World->GetGameViewport(), *AcScreenshot::FindMode(AcScreenshot::DefaultModeName),
		Session.FramePath, FramePath, OutError))
	{
		return false;
	}
	// Read in the frame just painted for the capture: the geometry matches the pixels.
	FAcUiSnapshot Snapshot;
	AcPanelCapture::FFrameOrigin Frame;
	float HostScale = 1.0f;
	if (!AcUiPanels::Snapshot(*World, Snapshot) || !ReadPanelCaptureFrame(*World, Frame, HostScale))
	{
		OutError = TEXT("the game world has no game viewport");
		return false;
	}
	FImage Image;
	if (!FImageUtils::LoadImage(*FramePath, Image))
	{
		OutError = FString::Printf(TEXT("could not read %s"), *FramePath);
		return false;
	}
	Image.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	// A frame of another size (the window, not the viewport) must never be cropped as the game's.
	if (FMath::Abs(Image.SizeX - Frame.ExpectedSize.X) > 1 || FMath::Abs(Image.SizeY - Frame.ExpectedSize.Y) > 1)
	{
		OutError = FString::Printf(TEXT("frame does not match the game viewport (frame %dx%d, viewport %dx%d)"),
			Image.SizeX, Image.SizeY, Frame.ExpectedSize.X, Frame.ExpectedSize.Y);
		return false;
	}
	OutManifest.Name = Session.Name;
	OutManifest.Dir = Session.Dir;
	OutManifest.Frame = FString(GAcPanelCaptureFrameStem) + TEXT(".png");
	OutManifest.FramePx = FIntPoint(Image.SizeX, Image.SizeY);
	OutManifest.World = World->WorldType == EWorldType::PIE ? TEXT("PIE") : TEXT("Game");
	const float PaddingPx = static_cast<float>(Session.PaddingUnits) * HostScale;
	for (const FAcUiPanelState& State : Snapshot.Panels)
	{
		const bool bTarget = Session.PanelId.IsNone()
			? State.bRegistered && State.bVisible
			: State.Id == Session.PanelId;
		if (bTarget)
		{
			CropPanelIntoManifest(State, Image, Frame.OriginAbsolute, PaddingPx, Session.Dir, OutManifest);
			if (!Session.PanelId.IsNone())
			{
				CropDockPairIntoManifest(Snapshot, State, Image, Frame.OriginAbsolute, PaddingPx, Session.Dir, OutManifest);
			}
		}
	}
	OutJson = AcPanelCapture::ManifestToJson(OutManifest);
	return WritePanelCaptureManifest(Session.Dir, OutJson, OutError);
}

/**
 * End the session in flight: with no Failure, capture its frame and crop it now; else fail it so. Called only
 * from the watchdog ticker, which then returns false to unregister itself.
 */
static void EndPanelCapture(const FString& Failure)
{
	FPanelCaptureSession Session = MoveTemp(GAcPanelCaptureSession.GetValue());
	GAcPanelCaptureSession.Reset();
	GAcPanelCaptureWatchdog.Reset();
	AcPanelCapture::FManifest Manifest;
	FString Json;
	FString Error = Failure;
	if (Error.IsEmpty() && CompletePanelCapture(Session, Manifest, Json, Error))
	{
		FinishPanelCapture(Session, true, Json, Manifest.Panels.Num(), Manifest.Skipped.Num());
		return;
	}
	FinishPanelCapture(Session, false, Error, 0, 0);
}

/**
 * Each frame after Begin: capture once the game viewport shows the game, fail promptly when the world
 * ends (PIE stopped), and never strand past the timeout.
 */
static bool TickPanelCaptureWatchdog(float)
{
	if (!GAcPanelCaptureSession.IsSet())
	{
		GAcPanelCaptureWatchdog.Reset();
		return false;
	}
	UWorld* World = GAcPanelCaptureSession->World.Get();
	if (!World || World->bIsTearingDown)
	{
		EndPanelCapture(TEXT("no game world: the game world ended before the frame was captured"));
		return false;
	}
	const TCHAR* Refusal = AcScreenshot::FindGameCaptureRefusal(World->GetGameViewport());
	// A level viewport shows PIE's only once PIE has taken it over (PIE starting): wait for that.
	const bool bWaiting = GFrameCounter == GAcPanelCaptureSession->ArmedFrame ||
		(Refusal != nullptr && FCString::Strcmp(Refusal, TEXT("game_viewport_not_shown")) == 0);
	if (!bWaiting)
	{
		EndPanelCapture(FString());
		return false;
	}
	if (FPlatformTime::Seconds() - GAcPanelCaptureSession->StartedAt > GAcPanelCaptureTimeoutSeconds)
	{
		EndPanelCapture(FString::Printf(TEXT("timed out after %.0fs waiting for the game viewport to show the game"),
			GAcPanelCaptureTimeoutSeconds));
		return false;
	}
	return true;
}

/** Remove the stale outputs a later check could mistake for this capture's. False if one stays. */
static bool ClearStalePanelCapture(const FString& Dir, const FString& FramePath)
{
	IFileManager& Files = IFileManager::Get();
	TArray<FString> StaleImages;
	Files.FindFiles(StaleImages, *(Dir / TEXT("*.png")), /*Files*/ true, /*Directories*/ false);
	for (const FString& Stale : StaleImages)
	{
		Files.Delete(*(Dir / Stale), /*bRequireExists*/ false, /*bEvenReadOnly*/ true);
	}
	const FString ManifestPath = Dir / GAcPanelCaptureManifest;
	Files.Delete(*ManifestPath, /*bRequireExists*/ false, /*bEvenReadOnly*/ true);
	Files.Delete(*(ManifestPath + TEXT(".tmp")), /*bRequireExists*/ false, /*bEvenReadOnly*/ true);
	const FString FailurePath = Dir / GAcPanelCaptureFailure;
	Files.Delete(*FailurePath, /*bRequireExists*/ false, /*bEvenReadOnly*/ true);
	Files.Delete(*(FailurePath + TEXT(".tmp")), /*bRequireExists*/ false, /*bEvenReadOnly*/ true);
	return !Files.FileExists(*FramePath) && !Files.FileExists(*ManifestPath) && !Files.FileExists(*FailurePath);
}

bool AcPanelCapture::Begin(UWorld& World, FName PanelId, const FString& Name, int32 PaddingUnits,
	FOnFinished OnFinished, FString& OutManifestPath, FString& OutError)
{
	OutManifestPath.Reset();
	OutError.Reset();
	if (GAcPanelCaptureSession.IsSet())
	{
		OutError = TEXT("a panel capture is already in flight; retry once it completes");
		return false;
	}
	if (!World.IsGameWorld() || !World.GetGameViewport())
	{
		OutError = TEXT("no game world: start PIE or -game");
		return false;
	}
	// A minimized editor never draws the PIE viewport, so the frame would never be written
	// (and restoring the window mid-capture has crashed the renderer): refuse up front.
	FAcUiSnapshot Snapshot;
	if (!AcUiPanels::Snapshot(World, Snapshot) || !Snapshot.bViewportDrawing)
	{
		OutError = TEXT("the game viewport is not being drawn (editor minimized?); restore it and retry");
		return false;
	}
	const FString Stem = AcScreenshot::SanitizeFileStem(Name);
	if (Stem.IsEmpty())
	{
		OutError = TEXT("name must not be empty");
		return false;
	}
	if (!PanelId.IsNone())
	{
		FAcUiPanelState State;
		if (!AcUiPanels::DescribePanel(World, PanelId, State) || !State.bVisible)
		{
			OutError = FString::Printf(TEXT("%s is not visible; open it first"), *PanelId.ToString());
			return false;
		}
	}
	const FString Dir = FPaths::ConvertRelativePathToFull(GetDefault<UEngine>()->GameScreenshotSaveDirectory.Path)
		/ TEXT("panels") / Stem;
	if (!IFileManager::Get().MakeDirectory(*Dir, /*Tree*/ true))
	{
		OutError = FString::Printf(TEXT("could not create %s"), *Dir);
		return false;
	}
	// Clear the earlier run's files first: only this capture's own write can satisfy the checks that follow.
	const FString FramePath = Dir / (FString(GAcPanelCaptureFrameStem) + TEXT(".png"));
	if (!ClearStalePanelCapture(Dir, FramePath))
	{
		OutError = FString::Printf(TEXT("could not remove the stale capture in %s"), *Dir);
		return false;
	}
	FPanelCaptureSession Session;
	Session.World = &World;
	Session.PanelId = PanelId;
	Session.Name = Stem;
	Session.Dir = Dir;
	Session.FramePath = FramePath;
	Session.PaddingUnits = PaddingUnits;
	Session.StartedAt = FPlatformTime::Seconds();
	Session.ArmedFrame = GFrameCounter;
	Session.OnFinished = MoveTemp(OnFinished);
	GAcPanelCaptureSession = MoveTemp(Session);
	GAcPanelCaptureWatchdog = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateStatic(&TickPanelCaptureWatchdog), 0.0f);
	OutManifestPath = Dir / GAcPanelCaptureManifest;
	return true;
}

void AcPanelCapture::Cancel()
{
	ClearPanelCaptureWatchdog();
	GAcPanelCaptureSession.Reset();
}

void AcPanelCapture::Shutdown()
{
	Cancel();
}

#endif // !UE_BUILD_SHIPPING
