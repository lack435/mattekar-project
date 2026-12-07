// ac.Capture.MinimizeEditor: minimize (or restore) the editor's main window around a capture.
//
// While a floating PIE window is recorded (docs/marketing-capture-plan.md), Slate still lays out and paints the main
// editor window behind it every frame, although nothing of it is recorded. A minimized window is skipped. Measured at
// Shoushi, 4K floating PIE, Development editor: game thread 19.9 -> 15.0 ms, Slate UI 5.8 -> 1.0 ms (layout prepass
// 2.6 -> 0.2 ms); the floating PIE window keeps drawing, and an OBS window capture of it is unchanged. The run_shot
// director minimizes it for OBS takes and restores it after.

#include "AcBridgeEditorLog.h"

#include "Framework/Docking/TabManager.h"
#include "HAL/IConsoleManager.h"
#include "Widgets/SWindow.h"

static void MinimizeEditor(const TArray<FString>& Args)
{
	const bool bMinimize = Args.Num() == 0 || Args[0] != TEXT("0");
	const TSharedPtr<SWindow> Root = FGlobalTabmanager::Get()->GetRootWindow();
	if (!Root)
	{
		UE_LOG(LogAcBridgeEditor, Warning, TEXT("ac.Capture.MinimizeEditor: the editor has no main window"));
		return;
	}
	if (bMinimize)
	{
		Root->Minimize();
	}
	else if (Root->IsWindowMinimized())
	{
		Root->Restore();
	}
	UE_LOG(LogAcBridgeEditor, Display, TEXT("ac.Capture.MinimizeEditor: main window %s"),
		Root->IsWindowMinimized() ? TEXT("minimized") : TEXT("shown"));
}

static FAutoConsoleCommand GAcCaptureMinimizeEditorCommand(
	TEXT("ac.Capture.MinimizeEditor"),
	TEXT("ac.Capture.MinimizeEditor [1|0] -- minimize the editor's main window (1, the default) or restore it (0). "
		"Slate skips a minimized window, so a floating PIE window records with about 5 ms less game-thread time at 4K."),
	FConsoleCommandWithArgsDelegate::CreateStatic(&MinimizeEditor));
