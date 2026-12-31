#include "AcEditorWindowPlacement.h"

#include "AcBridgeEditorLog.h"

#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "GenericPlatform/GenericApplication.h"
#include "GenericPlatform/GenericWindow.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IMainFrameModule.h"
#include "LevelEditor.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "RHIGlobals.h"
#include "Widgets/SWindow.h"

#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

static const TCHAR* const WindowSection = TEXT("Mattekar.EditorWindow");
static constexpr float SaveCheckSeconds = 1.0f;

static int64 OverlapArea(const FIntRect& A, const FIntRect& B)
{
	const int64 Width = FMath::Min(A.Max.X, B.Max.X) - FMath::Max(A.Min.X, B.Min.X);
	const int64 Height = FMath::Min(A.Max.Y, B.Max.Y) - FMath::Max(A.Min.Y, B.Min.Y);
	return Width > 0 && Height > 0 ? Width * Height : 0;
}

/** The work area Rect shows most on, else the one nearest its middle. */
static FIntRect FindWorkArea(const FIntRect& Rect, TConstArrayView<FIntRect> WorkAreas)
{
	const FIntPoint Middle = (Rect.Min + Rect.Max) / 2;
	FIntRect Best = WorkAreas[0];
	int64 BestOverlap = -1;
	double BestDistance = 0.0;
	for (const FIntRect& Area : WorkAreas)
	{
		const int64 Overlap = OverlapArea(Rect, Area);
		const FIntPoint Nearest(FMath::Clamp(Middle.X, Area.Min.X, Area.Max.X), FMath::Clamp(Middle.Y, Area.Min.Y, Area.Max.Y));
		const double Distance = FVector2D(Nearest - Middle).Size();
		if (Overlap > BestOverlap || (Overlap == BestOverlap && Distance < BestDistance))
		{
			Best = Area;
			BestOverlap = Overlap;
			BestDistance = Distance;
		}
	}
	return Best;
}

FIntRect AcEditorWindowPlacement::KeepVisible(const FIntRect& Rect, TConstArrayView<FIntRect> WorkAreas)
{
	constexpr int32 TitleBarHeight = 32;
	constexpr int32 MinTitleBarWidth = 200;
	const FIntRect TitleBar(Rect.Min, FIntPoint(Rect.Max.X, Rect.Min.Y + TitleBarHeight));
	int64 Visible = 0;
	bool bTitleBarReachable = false;
	for (const FIntRect& Area : WorkAreas)
	{
		Visible += OverlapArea(Rect, Area);
		bTitleBarReachable |= OverlapArea(TitleBar, Area) >= MinTitleBarWidth * TitleBarHeight / 2;
	}
	if (bTitleBarReachable && Visible * 2 >= static_cast<int64>(Rect.Width()) * Rect.Height())
	{
		return Rect;
	}
	const FIntRect Area = FindWorkArea(Rect, WorkAreas);
	const FIntPoint Size(FMath::Min(Rect.Width(), Area.Width()), FMath::Min(Rect.Height(), Area.Height()));
	const FIntPoint Corner(
		FMath::Clamp(Rect.Min.X, Area.Min.X, Area.Max.X - Size.X), FMath::Clamp(Rect.Min.Y, Area.Min.Y, Area.Max.Y - Size.Y));
	return FIntRect(Corner, Corner + Size);
}

FIntRect AcEditorWindowPlacement::StepClear(
	const FIntRect& Rect, TConstArrayView<FIntRect> Others, TConstArrayView<FIntRect> WorkAreas, int32 Step)
{
	const FIntRect Area = FindWorkArea(Rect, WorkAreas);
	const auto IsClear = [&Others, Step](const FIntPoint& Corner)
	{
		return !Others.ContainsByPredicate([&Corner, Step](const FIntRect& Other)
		{
			return FMath::Abs(Other.Min.X - Corner.X) < Step && FMath::Abs(Other.Min.Y - Corner.Y) < Step;
		});
	};
	FIntPoint Corner = Rect.Min;
	// Each other window can block at most a few steps, so this always ends on a clear corner unless the area is full.
	for (int32 Try = 0; Try < 4 * (Others.Num() + 1) && !IsClear(Corner); ++Try)
	{
		Corner += FIntPoint(Step, Step);
		if (Corner.X > Area.Min.X + Area.Width() / 2 || Corner.Y > Area.Min.Y + Area.Height() / 2)
		{
			Corner = Area.Min; // no room further down: start again from the work area's own corner
		}
	}
	if (Corner == Rect.Min)
	{
		return Rect;
	}
	// Shrink rather than shift back, which could put the corner on another window's again.
	return FIntRect(Corner, FIntPoint(
		FMath::Min(Corner.X + Rect.Width(), Area.Max.X), FMath::Min(Corner.Y + Rect.Height(), Area.Max.Y)));
}

FString AcEditorWindowPlacement::CheckoutName(const FString& ProjectDir)
{
	FString Folder = FPaths::ConvertRelativePathToFull(ProjectDir);
	FPaths::NormalizeDirectoryName(Folder);
	return FPaths::GetCleanFilename(FPaths::GetPath(Folder));
}

static float ScaleAt(const FIntPoint& Point)
{
	return FPlatformApplicationMisc::GetDPIScaleFactorAtPoint(static_cast<float>(Point.X), static_cast<float>(Point.Y));
}

static FIntPoint RoundToPoint(const FVector2D& Value)
{
	return FIntPoint(FMath::RoundToInt32(Value.X), FMath::RoundToInt32(Value.Y));
}

/** The work areas of the monitors attached now, the primary one first. */
static TArray<FIntRect> GetWorkAreas()
{
	FDisplayMetrics Metrics;
	FDisplayMetrics::RebuildDisplayMetrics(Metrics);
	TArray<FIntRect> Areas;
	for (const FMonitorInfo& Monitor : Metrics.MonitorInfo)
	{
		const FIntRect Area(Monitor.WorkArea.Left, Monitor.WorkArea.Top, Monitor.WorkArea.Right, Monitor.WorkArea.Bottom);
		if (Area.Width() > 0 && Area.Height() > 0)
		{
			Areas.Insert(Area, Monitor.bIsPrimary ? 0 : Areas.Num());
		}
	}
	return Areas;
}

/** The main windows of the other Unreal editors that are open, whatever their project or engine. */
static TArray<FIntRect> GetOtherEditorWindows()
{
	TArray<FIntRect> Windows;
	::EnumWindows([](HWND Window, LPARAM Param) -> BOOL
	{
		DWORD ProcessId = 0;
		::GetWindowThreadProcessId(Window, &ProcessId);
		WCHAR ClassName[64] = {};
		::GetClassNameW(Window, ClassName, UE_ARRAY_COUNT(ClassName));
		RECT Rect = {};
		if (ProcessId != ::GetCurrentProcessId() && ::IsWindowVisible(Window) && !::IsIconic(Window) &&
			!::GetWindow(Window, GW_OWNER) && FCStringWide::Strcmp(ClassName, L"UnrealWindow") == 0 &&
			::GetWindowRect(Window, &Rect) &&
			FPaths::GetBaseFilename(FPlatformProcess::GetApplicationName(ProcessId)).StartsWith(TEXT("UnrealEditor")))
		{
			reinterpret_cast<TArray<FIntRect>*>(Param)->Emplace(Rect.left, Rect.top, Rect.right, Rect.bottom);
		}
		return 1;
	}, reinterpret_cast<LPARAM>(&Windows));
	return Windows;
}

static TOptional<FAcEditorWindowState> ReadSaved()
{
	FString PositionText;
	FString SizeText;
	FVector2D Position{FVector2D::ZeroVector};
	FAcEditorWindowState State;
	if (!GConfig->GetString(WindowSection, TEXT("Position"), PositionText, GEditorPerProjectIni) ||
		!GConfig->GetString(WindowSection, TEXT("Size"), SizeText, GEditorPerProjectIni) ||
		!Position.InitFromString(PositionText) || !State.Size.InitFromString(SizeText) || State.Size.GetMin() < 1.0)
	{
		return {};
	}
	State.Position = RoundToPoint(Position);
	GConfig->GetBool(WindowSection, TEXT("bMaximized"), State.bMaximized, GEditorPerProjectIni);
	return State;
}

static FIntRect ToRect(const FSlateRect& Rect)
{
	return FIntRect(RoundToPoint(FVector2D(Rect.Left, Rect.Top)), RoundToPoint(FVector2D(Rect.Right, Rect.Bottom)));
}

/** The main window's place, or nothing while it is hidden, minimized or full screen. */
static TOptional<FAcEditorWindowState> ReadMainWindow()
{
	const TSharedPtr<SWindow> Window = FGlobalTabmanager::Get()->GetRootWindow();
	if (!Window || !Window->IsVisible() || Window->IsWindowMinimized() || Window->GetWindowMode() != EWindowMode::Windowed)
	{
		return {};
	}
	FAcEditorWindowState State;
	State.bMaximized = Window->IsWindowMaximized();
	// A snapped window is not maximized, and its non-maximized rectangle is the one it had before the snap.
	const FIntRect Rect = ToRect(State.bMaximized ? Window->GetNonMaximizedRectInScreen() : Window->GetRectInScreen());
	State.Position = Rect.Min;
	State.Size = FVector2D(Rect.Size()) / ScaleAt(Rect.Min);
	return Rect.Width() > 0 && Rect.Height() > 0 ? State : TOptional<FAcEditorWindowState>();
}

/** Sets what a maximized window restores to, leaving it maximized and not activating it. The engine's background start shows
 *  the window maximized in a way that makes Windows forget this. */
static void SetRestoreRect(const SWindow& Window, const FIntRect& Rect)
{
	const TSharedPtr<const FGenericWindow> Native = Window.GetNativeWindow();
	const HWND Handle = Native ? static_cast<HWND>(Native->GetOSWindowHandle()) : nullptr;
	WINDOWPLACEMENT Placement = {};
	Placement.length = sizeof(Placement);
	MONITORINFO Monitor = {};
	Monitor.cbSize = sizeof(Monitor);
	if (!Handle || !::GetWindowPlacement(Handle, &Placement) ||
		!::GetMonitorInfoW(::MonitorFromWindow(Handle, MONITOR_DEFAULTTONEAREST), &Monitor))
	{
		return;
	}
	// The placement counts from the work area's corner, not the monitor's.
	const FIntPoint Offset(Monitor.rcWork.left - Monitor.rcMonitor.left, Monitor.rcWork.top - Monitor.rcMonitor.top);
	Placement.rcNormalPosition = {Rect.Min.X - Offset.X, Rect.Min.Y - Offset.Y, Rect.Max.X - Offset.X, Rect.Max.Y - Offset.Y};
	Placement.showCmd = SW_SHOWNA;
	Placement.flags = 0;
	::SetWindowPlacement(Handle, &Placement);
}

FAcEditorWindowPlacement::FAcEditorWindowPlacement()
{
	IMainFrameModule& MainFrame = FModuleManager::LoadModuleChecked<IMainFrameModule>(TEXT("MainFrame"));
	MainFrame.SetApplicationTitleOverride(FText::FromString(FString::Printf(TEXT("%s (%s) - Unreal Editor"),
		FApp::GetProjectName(), *AcEditorWindowPlacement::CheckoutName(FPaths::ProjectDir()))));
	if (GUsingNullRHI || !FSlateApplication::IsInitialized() || FSlateApplication::Get().IsRenderingOffScreen())
	{
		return; // no real window to place
	}
	LevelEditorCreatedHandle = FModuleManager::LoadModuleChecked<FLevelEditorModule>(TEXT("LevelEditor")).OnLevelEditorCreated()
		.AddLambda([this](TSharedPtr<ILevelEditor>) { PlaceMainWindow(); });
	ShutdownHandle = FEditorDelegates::OnShutdownPostPackagesSaved.AddRaw(this, &FAcEditorWindowPlacement::SaveNow);
	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateRaw(this, &FAcEditorWindowPlacement::Tick), SaveCheckSeconds);
}

FAcEditorWindowPlacement::~FAcEditorWindowPlacement()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
	}
	FEditorDelegates::OnShutdownPostPackagesSaved.Remove(ShutdownHandle);
	if (FLevelEditorModule* LevelEditor = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor")))
	{
		LevelEditor->OnLevelEditorCreated().Remove(LevelEditorCreatedHandle);
	}
}

/** Runs as the level editor is created: the layout has placed the main window by then, and it is not shown yet. */
void FAcEditorWindowPlacement::PlaceMainWindow()
{
	const TSharedPtr<SWindow> Window = FGlobalTabmanager::Get()->GetRootWindow();
	const TArray<FIntRect> WorkAreas = GetWorkAreas();
	if (bPlaced || !Window || Window->IsVisible() || WorkAreas.IsEmpty())
	{
		return; // a layout the user loaded later, or no monitor (a disconnected remote session)
	}
	bPlaced = true;

	const TOptional<FAcEditorWindowState> Saved = ReadSaved();
	const FIntRect Current = ToRect(Window->GetRectInScreen());
	FIntRect Rect = Current;
	if (Saved)
	{
		Rect = AcEditorWindowPlacement::KeepVisible(
			FIntRect(Saved->Position, Saved->Position + RoundToPoint(Saved->Size * ScaleAt(Saved->Position))), WorkAreas);
	}
	else
	{
		const TArray<FIntRect> Others = GetOtherEditorWindows();
		if (Others.IsEmpty())
		{
			return; // the engine's own place, maximized on a new machine
		}
		Rect = AcEditorWindowPlacement::StepClear(AcEditorWindowPlacement::KeepVisible(Current, WorkAreas), Others, WorkAreas,
			FMath::RoundToInt32(40.0f * ScaleAt(Current.Min)));
	}

	Window->MoveWindowTo(FVector2D(Rect.Min)); // first, so that a monitor with another DPI scale does not resize it after
	Window->ReshapeWindow(FVector2D(Rect.Min), FVector2D(Rect.Size()));
	if (Saved && Saved->bMaximized)
	{
		Window->Maximize();
		PendingRestoreRect = Rect;
	}
	else
	{
		Window->Restore(); // also on a first start beside other editors, which a maximized window would cover
	}
	UE_LOG(LogAcBridgeEditor, Display, TEXT("Editor window placed at %s (%s); the layout had %s"), *Rect.ToString(),
		Saved ? TEXT("saved") : TEXT("clear of other editors"), *Current.ToString());
}

bool FAcEditorWindowPlacement::Tick(float DeltaTime)
{
	const TSharedPtr<SWindow> Window = FGlobalTabmanager::Get()->GetRootWindow();
	if (PendingRestoreRect && Window && Window->IsVisible())
	{
		if (Window->IsWindowMaximized())
		{
			SetRestoreRect(*Window, *PendingRestoreRect);
		}
		PendingRestoreRect.Reset();
	}
	// Save once the window has stood still for one interval, so a drag is one write.
	const TOptional<FAcEditorWindowState> Now = ReadMainWindow();
	if (Now && Now == LastSeen && Now != LastSaved)
	{
		Save(*Now);
	}
	LastSeen = Now;
	return true;
}

void FAcEditorWindowPlacement::SaveNow()
{
	if (const TOptional<FAcEditorWindowState> Now = ReadMainWindow())
	{
		Save(*Now);
	}
}

void FAcEditorWindowPlacement::Save(const FAcEditorWindowState& State)
{
	GConfig->SetString(WindowSection, TEXT("Position"), *FVector2D(State.Position).ToString(), GEditorPerProjectIni);
	GConfig->SetString(WindowSection, TEXT("Size"), *State.Size.ToString(), GEditorPerProjectIni);
	GConfig->SetBool(WindowSection, TEXT("bMaximized"), State.bMaximized, GEditorPerProjectIni);
	GConfig->Flush(false, GEditorPerProjectIni);
	LastSaved = State;
}
