#include "AcRetailUiLayout.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcOriginalViewRetailArt.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiLayoutTest,
	"Mattekar.UI.OriginalView.RetailUiHost.SavedLayout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiLayoutTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// A preferences folder of the test's own, as the retail client's Documents\Asheron's Call.
	const FString Directory = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("RetailUiLayout"),
		FGuid::NewGuid().ToString());
	IFileManager::Get().MakeDirectory(*Directory, true);
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};
	// The toolbar and the radar at their 1024 x 768 boxes, and the panels window, hidden.
	const TArray<FAcOriginalViewWindowPlacement> Defaults = {
		{0x10000603u, 0x0A, FIntRect(714, 668, 1024, 768), true},
		{0x100006D2u, 0x0E, FIntRect(904, 0, 1024, 140), true},
		{0x100005FFu, 0x09, FIntRect(714, 296, 1024, 668), false},
	};
	const FIntPoint Screen(1024, 768);
	const auto Box = [](const FAcRetailUiLayout& Layout, uint32 ElementId)
	{
		for (const FAcOriginalViewWindowPlacement& Placement : Layout.GetPlacements())
		{
			if (Placement.ElementId == ElementId)
			{
				return Placement;
			}
		}
		return FAcOriginalViewWindowPlacement{};
	};

	FAcRetailUiLayout Layout;
	FAcRetailUiLayout::FSource Source;
	Source.PlayerId = 0x50000092u;
	Source.World = "ACEmulator";
	Source.Character = "+Futigofe";
	// Before the PlayerDescription: the gameplay layout's own boxes, no file read.
	TestTrue(TEXT("the defaults place the windows"), Layout.Update(Source, Screen, Defaults, Directory));
	TestEqual(TEXT("the toolbar starts at its default box"), Box(Layout, 0x10000603u).Box.Min, FIntPoint(714, 668));

	const FString AutoFile = FPaths::Combine(Directory, TEXT("UI-ACEmulator-+Futigofe-1024-768.txt"));
	FFileHelper::SaveStringToFile(FString(TEXT("<TBAR> X:714 Y: 598 W: 310 H: 132\r\n")), *AutoFile);

	// A PlayerDescription without a gameplay options archive still reads the automatic layout.
	Source.bHasDescription = true;
	Source.DescriptionRevision = 1;
	TestTrue(TEXT("the PlayerDescription moves windows"), Layout.Update(Source, Screen, Defaults, Directory));
	TestEqual(TEXT("the automatic layout file places the toolbar"), Box(Layout, 0x10000603u).Box,
		FIntRect(714, 598, 1024, 730));
	TestEqual(TEXT("each PlayerDescription is one read of the saved visibility"), Layout.GetDescriptionLoads(), 1u);
	const TArray<FAcOriginalViewWindowPlacement> Imported = Layout.GetPendingFilePlacements();
	if (TestEqual(TEXT("only the file's toolbar needs writeback"), Imported.Num(), 1))
	{
		TestEqual(TEXT("writeback uses the module's window id"), Imported[0].WindowId, 0x0Au);
		TestEqual(TEXT("writeback uses the placed box"), Imported[0].Box, FIntRect(714, 598, 1024, 730));
	}
	Layout.ClearPendingFilePlacements();
	TestTrue(TEXT("admitted imports are not repeated"), Layout.GetPendingFilePlacements().IsEmpty());

	// The next one carries saved options (the radar elsewhere) and the UI lock. The automatic file opened, so no window
	// reads its saved position: the radar, which the file leaves out, keeps its default box.
	AcCore::FPlayerDescriptionGameplayOptions Saved;
	AcCore::SetUiWindowPosition(Saved, 0x0E, 880, 10);
	Source.Saved = &Saved;
	Source.DescriptionRevision = 2;
	Source.bLocked = true;
	Layout.Update(Source, Screen, Defaults, Directory);
	TestEqual(TEXT("the file still places the toolbar"), Box(Layout, 0x10000603u).Box.Min, FIntPoint(714, 598));
	TestEqual(TEXT("a window the opened file leaves out keeps its default box"), Box(Layout, 0x100006D2u).Box.Min,
		FIntPoint(904, 0));
	TestTrue(TEXT("the lock follows the player option"), Layout.IsLocked());
	TestFalse(TEXT("the same state again changes nothing"), Layout.Update(Source, Screen, Defaults, Directory));

	// Another screen size has no automatic file: the last size's file no longer applies, and the windows take the
	// gameplay layout's boxes for the new size; the saved position waits for the next PlayerDescription.
	Layout.Update(Source, FIntPoint(1280, 720), Defaults, Directory);
	TestEqual(TEXT("without this size's file the radar takes its layout box"), Box(Layout, 0x100006D2u).Box.Min,
		FIntPoint(904, 0));
	TestEqual(TEXT("the toolbar's layout box fits the shorter screen"), Box(Layout, 0x10000603u).Box.Min,
		FIntPoint(714, 620));
	Layout.Update(Source, Screen, Defaults, Directory);
	TestEqual(TEXT("back at the file's size, the file applies again"), Box(Layout, 0x100006D2u).Box.Min,
		FIntPoint(904, 0));

	// @saveui writes every window's box; @loadui of another file moves the windows it names and leaves the rest.
	Layout.ClearPendingFilePlacements();
	TestTrue(TEXT("@saveui writes a named file"), Layout.SaveFile(TEXT("raid"), Directory));
	FString Written;
	FFileHelper::LoadFileToString(Written, *FPaths::Combine(Directory, TEXT("raid.txt")));
	TestEqual(TEXT("the saved file has the windows' boxes in retail's order"), Written,
		FString(TEXT("<PANS> X:714 Y: 296 W: 310 H: 372\r\n<TBAR> X:714 Y: 598 W: 310 H: 132\r\n")
			TEXT("<RADA> X:904 Y: 0 W: 120 H: 140\r\n")));
	FFileHelper::SaveStringToFile(FString(TEXT("<RADA> X:0 Y: 300 W: 120 H: 140\r\n")),
		*FPaths::Combine(Directory, TEXT("left.txt")));
	TestTrue(TEXT("@loadui reads a named file"), Layout.LoadFile(TEXT("left"), Directory));
	TestEqual(TEXT("the loaded file moves the radar"), Box(Layout, 0x100006D2u).Box.Min, FIntPoint(0, 300));
	TestEqual(TEXT("a window it leaves out stays where it was"), Box(Layout, 0x10000603u).Box.Min, FIntPoint(714, 598));
	TestEqual(TEXT("a named import awaits writeback too"), Layout.GetPendingFilePlacements().Num(), 1);
	Source.OptionsRevision = 1;
	Layout.Update(Source, Screen, Defaults, Directory);
	TestEqual(TEXT("an unadmitted import survives an options refresh"), Layout.GetPendingFilePlacements().Num(), 1);
	TestFalse(TEXT("a missing file loads nothing"), Layout.LoadFile(TEXT("missing"), Directory));

	// Without the automatic file, the next PlayerDescription's saved options place the windows.
	IFileManager::Get().Delete(*AutoFile);
	Source.DescriptionRevision = 3;
	Layout.Update(Source, Screen, Defaults, Directory);
	TestTrue(TEXT("a new description discards the old import"), Layout.GetPendingFilePlacements().IsEmpty());
	TestEqual(TEXT("the saved position places the radar"), Box(Layout, 0x100006D2u).Box.Min, FIntPoint(880, 10));
	TestEqual(TEXT("the toolbar is back at its default box"), Box(Layout, 0x10000603u).Box.Min, FIntPoint(714, 668));

	TArray<FAcOriginalViewWindowPlacement> NewDefaults = Defaults;
	NewDefaults[0].Box = FIntRect(0, 668, 310, 768);
	NewDefaults[1].Box = FIntRect(0, 0, 120, 140);
	TestTrue(TEXT("new DAT defaults place windows again"), Layout.Update(Source, Screen, NewDefaults, Directory, true));
	TestEqual(TEXT("a new DAT layout moves a window using its default"), Box(Layout, 0x10000603u).Box.Min,
		FIntPoint(0, 668));
	TestEqual(TEXT("a new DAT layout keeps the saved window position"), Box(Layout, 0x100006D2u).Box.Min,
		FIntPoint(880, 10));

	// Leaving the world drops the module: the defaults again.
	Source.bHasDescription = false;
	Source.Saved = nullptr;
	TestTrue(TEXT("logging off returns the defaults"), Layout.Update(Source, Screen, Defaults, Directory));
	TestEqual(TEXT("the radar is back at its default box"), Box(Layout, 0x100006D2u).Box.Min, FIntPoint(904, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiLayoutScreenBoundsTest,
	"Mattekar.UI.OriginalView.RetailUiHost.WindowScreenBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiLayoutScreenBoundsTest::RunTest(const FString&)
{
	const FString Directory = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("RetailUiLayoutBounds"),
		FGuid::NewGuid().ToString());
	IFileManager::Get().MakeDirectory(*Directory, true);
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};
	const FIntPoint Screen(1024, 768);
	const TArray<FAcOriginalViewWindowPlacement> Defaults = {
		{0x100006D2u, 0x0Eu, FIntRect(904, 0, 1024, 140), true},
		{0x10000603u, 0x0Au, FIntRect(714, 668, 1024, 768), true},
		{0x100005F7u, 0x07u, FIntRect(404, 296, 714, 696), false},
		{0x100005FFu, 0x09u, FIntRect(714, 296, 1024, 668), false},
	};
	AcCore::FPlayerDescriptionGameplayOptions Saved;
	for (const FAcOriginalViewWindowPlacement& Window : Defaults)
	{
		AcCore::SetUiWindowPosition(Saved, Window.WindowId, 1700, Window.Box.Min.Y);
	}
	FAcRetailUiLayout Layout;
	FAcRetailUiLayout::FSource Source;
	Source.bHasDescription = true;
	Source.DescriptionRevision = 1;
	Source.Saved = &Saved;
	Layout.Update(Source, Screen, Defaults, Directory);
	if (!TestEqual(TEXT("all four windows are placed"), Layout.GetPlacements().Num(), 4))
	{
		return false;
	}
	TestEqual(TEXT("the saved radar stays at the right edge"), Layout.GetPlacements()[0].Box.Min, FIntPoint(904, 0));
	TestEqual(TEXT("the saved toolbar stays at the right edge"), Layout.GetPlacements()[1].Box.Min, FIntPoint(714, 668));
	TestEqual(TEXT("the saved Examine box stays at the right edge"), Layout.GetPlacements()[2].Box.Min, FIntPoint(714, 296));
	TestEqual(TEXT("the saved panel frame stays at the right edge"), Layout.GetPlacements()[3].Box.Min, FIntPoint(714, 296));
	TestFalse(TEXT("placement leaves Examine hidden until requested"), Layout.GetPlacements()[2].bShown);
	TestFalse(TEXT("placement leaves the panel frame hidden until requested"), Layout.GetPlacements()[3].bShown);

	const FString File = FPaths::Combine(Directory, TEXT("out-of-bounds.txt"));
	if (!TestTrue(TEXT("write the measured layout fixture"), FFileHelper::SaveStringToFile(
		TEXT("<RADA> X:-1700 Y:1700 W:120 H:140\r\n<TBAR> X:-1700 Y:1700 W:310 H:100\r\n")
		TEXT("<EXAM> X:-1700 Y:1700 W:310 H:400\r\n<PANS> X:1700 Y:1700 W:310 H:372\r\n"), *File)) ||
		!TestTrue(TEXT("load the measured layout fixture"), Layout.LoadFile(TEXT("out-of-bounds"), Directory)))
	{
		return false;
	}
	TestEqual(TEXT("the loaded radar sits inside the bottom left"), Layout.GetPlacements()[0].Box,
		FIntRect(0, 628, 120, 768));
	TestEqual(TEXT("the loaded toolbar sits inside the bottom left"), Layout.GetPlacements()[1].Box,
		FIntRect(0, 668, 310, 768));
	TestEqual(TEXT("the loaded Examine box sits inside the bottom left"), Layout.GetPlacements()[2].Box,
		FIntRect(0, 368, 310, 768));
	TestEqual(TEXT("the loaded panels box sits inside the bottom right"), Layout.GetPlacements()[3].Box,
		FIntRect(714, 396, 1024, 768));
	const TArray<FAcOriginalViewWindowPlacement> Imported = Layout.GetPendingFilePlacements();
	if (TestEqual(TEXT("the four named windows await writeback"), Imported.Num(), 4))
	{
		for (int32 Index = 0; Index < Imported.Num(); ++Index)
		{
			TestEqual(TEXT("writeback uses each clamped box"), Imported[Index].Box, Layout.GetPlacements()[Index].Box);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiLayoutViewportResizeTest,
	"Mattekar.UI.OriginalView.RetailUiHost.WindowViewportResize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiLayoutViewportResizeTest::RunTest(const FString&)
{
	const FString Directory = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("RetailUiViewportResize"),
		FGuid::NewGuid().ToString());
	IFileManager::Get().MakeDirectory(*Directory, true);
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};
	FAcRetailWindowLimits ChatLimits;
	ChatLimits.MinWidth = 300;
	ChatLimits.MaxWidth = 2000;
	ChatLimits.MinHeight = 100;
	ChatLimits.MaxHeight = 2000;
	// The gameplay layout's boxes at each size: the 3D view fills the screen and the main chat sits at its bottom left;
	// the floating chat's edges never move.
	const FIntPoint Fullscreen(3840, 2160);
	const FIntPoint Windowed(1920, 1080);
	const auto LayoutBoxes = [&ChatLimits](const FIntPoint& Size)
	{
		return TArray<FAcOriginalViewWindowPlacement>{
			{AcRetailUiWindow::SmartBox, 0x10u, FIntRect(FIntPoint::ZeroValue, Size), true},
			{AcRetailUiWindow::MainChat, 0x08u, FIntRect(0, Size.Y - 100, 410, Size.Y), true, ChatLimits},
			{AcRetailUiWindow::FloatingChat[0], 0x02u, FIntRect(0, 35, 250, 139), false},
		};
	};
	// The module as a windowed session left it: every box stored at 1920 x 1080 (an automatic layout file there stores
	// the 3D view's too), and a floating chat sized on a larger screen.
	AcCore::FPlayerDescriptionGameplayOptions Saved;
	AcCore::SetUiWindowPosition(Saved, 0x10u, 0, 0);
	AcCore::SetUiWindowSize(Saved, 0x10u, 1920, 1080);
	AcCore::SetUiWindowPosition(Saved, 0x08u, 600, 900);
	AcCore::SetUiWindowPosition(Saved, 0x02u, 50, 50);
	AcCore::SetUiWindowSize(Saved, 0x02u, 2400, 1500);
	AcCore::SetUiWindowVisibility(Saved, 0x02u, true);
	FAcRetailUiLayout::FSource Source;
	Source.bHasDescription = true;
	Source.DescriptionRevision = 1;
	Source.Saved = &Saved;

	FAcRetailUiLayout Layout;
	Layout.Update(Source, Windowed, LayoutBoxes(Windowed), Directory);
	if (!TestEqual(TEXT("every window receives a placement"), Layout.GetPlacements().Num(), 3))
	{
		return false;
	}
	TestEqual(TEXT("login places the main chat at its saved box"), Layout.GetPlacements()[1].Box,
		FIntRect(600, 900, 1010, 1000));
	TestEqual(TEXT("login fits the larger floating chat to the screen"), Layout.GetPlacements()[2].Box,
		FIntRect(0, 0, 1920, 1080));

	// #7091: the viewport goes fullscreen. The windows re-anchor for the new size, so the 3D view's frame follows the
	// screen's edges and the main chat its bottom; the floating chat keeps its box, as placed before the fit.
	Layout.Update(Source, Fullscreen, LayoutBoxes(Fullscreen), Directory);
	TestEqual(TEXT("fullscreen: the 3D view fills the screen"), Layout.GetSmartBoxFrameBox(),
		FIntRect(FIntPoint::ZeroValue, Fullscreen));
	TestEqual(TEXT("fullscreen: the main chat takes its layout box"), Layout.GetPlacements()[1].Box,
		FIntRect(0, 2060, 410, 2160));
	const FIntRect FloatingChatBox(50, 50, 2450, 1550);
	TestEqual(TEXT("fullscreen: the floating chat keeps its box"), Layout.GetPlacements()[2].Box, FloatingChatBox);
	TestTrue(TEXT("the floating chat stays shown"), Layout.GetPlacements()[2].bShown);
	TestTrue(TEXT("a viewport resize alone queues no layout writeback"), Layout.GetPendingFilePlacements().IsEmpty());

	// Within the session the windows do not read the module again: a moved window stays moved, and new options alone
	// leave the layout boxes in place.
	Layout.MoveWindow(AcRetailUiWindow::MainChat, 100, 1500);
	++Source.OptionsRevision;
	Layout.Update(Source, Fullscreen, LayoutBoxes(Fullscreen), Directory);
	TestEqual(TEXT("a move after the resize stands"), Layout.GetPlacements()[1].Box.Min, FIntPoint(100, 1500));
	TestEqual(TEXT("new options leave the 3D view filling the screen"), Layout.GetSmartBoxFrameBox(),
		FIntRect(FIntPoint::ZeroValue, Fullscreen));

	// Back to the window: re-anchored again, to the smaller size.
	Layout.Update(Source, Windowed, LayoutBoxes(Windowed), Directory);
	TestEqual(TEXT("windowed: the 3D view fills the smaller screen"), Layout.GetSmartBoxFrameBox(),
		FIntRect(FIntPoint::ZeroValue, Windowed));
	TestEqual(TEXT("windowed: the main chat takes its layout box"), Layout.GetPlacements()[1].Box,
		FIntRect(0, 980, 410, 1080));
	TestEqual(TEXT("windowed: the floating chat fits the smaller screen"), Layout.GetPlacements()[2].Box,
		FIntRect(0, 0, 1920, 1080));
	Layout.Update(Source, Fullscreen, LayoutBoxes(Fullscreen), Directory);
	TestEqual(TEXT("fullscreen again: the smaller screen did not shrink the floating chat"), Layout.GetPlacements()[2].Box,
		FloatingChatBox);
	// Moving the floating chat while it is fitted to the smaller screen keeps its size.
	Layout.Update(Source, Windowed, LayoutBoxes(Windowed), Directory);
	Layout.MoveWindow(AcRetailUiWindow::FloatingChat[0], 10, 20);
	Layout.Update(Source, Fullscreen, LayoutBoxes(Fullscreen), Directory);
	TestEqual(TEXT("a move while fitted keeps the floating chat's size"), Layout.GetPlacements()[2].Box,
		FIntRect(10, 20, 2410, 1520));

	// The next PlayerDescription reads the module again, fitted to the screen.
	Source.DescriptionRevision = 2;
	Layout.Update(Source, Fullscreen, LayoutBoxes(Fullscreen), Directory);
	TestEqual(TEXT("the next description places the main chat at its saved box"), Layout.GetPlacements()[1].Box,
		FIntRect(600, 900, 1010, 1000));

	const FIntPoint Wide(3202, 1550);
	const TArray<FAcOriginalViewWindowPlacement> Defaults = LayoutBoxes(Fullscreen);
	Layout.Update(Source, Wide, Defaults, Directory);
	if (TestTrue(TEXT("write a layout file from a larger viewport"), FFileHelper::SaveStringToFile(
		TEXT("<CHAT> X:3350 Y:-100 W:460 H:120\r\n"), *FPaths::Combine(Directory, TEXT("large.txt")))) &&
		TestTrue(TEXT("load the layout file"), Layout.LoadFile(TEXT("large"), Directory)))
	{
		const FIntRect ImportedChat(2742, 0, 3202, 120);
		TestEqual(TEXT("the imported chat fits the current viewport"), Layout.GetPlacements()[1].Box, ImportedChat);
		const TArray<FAcOriginalViewWindowPlacement> Imported = Layout.GetPendingFilePlacements();
		if (TestEqual(TEXT("only the imported chat is queued for writeback"), Imported.Num(), 1))
		{
			TestEqual(TEXT("writeback uses the fitted chat box"), Imported[0].Box, ImportedChat);
		}
	}
	Layout.Update(Source, Fullscreen, Defaults, Directory);
	if (TestTrue(TEXT("write a layout beyond the chat root's limits"), FFileHelper::SaveStringToFile(
		TEXT("<CHAT> X:3300 Y:2100 W:3000 H:40\r\n"), *FPaths::Combine(Directory, TEXT("limits.txt")))) &&
		TestTrue(TEXT("load the oversized chat layout"), Layout.LoadFile(TEXT("limits"), Directory)))
	{
		const FIntRect FittedChat(1840, 2060, 3840, 2160);
		TestEqual(TEXT("placement fits the position using the renderable size"), Layout.GetPlacements()[1].Box, FittedChat);
		const TArray<FAcOriginalViewWindowPlacement> Imported = Layout.GetPendingFilePlacements();
		if (TestEqual(TEXT("the oversized chat import is queued"), Imported.Num(), 1))
		{
			TestEqual(TEXT("writeback uses the renderable size and fitted position"), Imported[0].Box, FittedChat);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiLayoutResolutionImportTest,
	"Mattekar.UI.OriginalView.RetailUiHost.ResolutionFileWriteback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiLayoutResolutionImportTest::RunTest(const FString&)
{
	const FString Directory = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("RetailUiResolution"),
		FGuid::NewGuid().ToString());
	IFileManager::Get().MakeDirectory(*Directory, true);
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};
	FAcRetailUiLayout Layout;
	FAcRetailUiLayout::FSource Source;
	Source.PlayerId = 0x50000092u;
	Source.World = "ACEmulator";
	Source.Character = "+Futigofe";
	Source.bHasDescription = true;
	Source.DescriptionRevision = 1;
	const TArray<FAcOriginalViewWindowPlacement> Defaults = {
		{0x100006D2u, 0x0Eu, FIntRect(904, 0, 1024, 140), true},
		{0x100005FFu, 0x09u, FIntRect(714, 296, 1024, 668), false},
	};
	FFileHelper::SaveStringToFile(TEXT("<RADA> X:100 Y:40 W:120 H:140\r\n<PANS> X:700 Y:200 W:310 H:372\r\n"),
		*FPaths::Combine(Directory, TEXT("UI-ACEmulator-+Futigofe-1024-768.txt")));
	FFileHelper::SaveStringToFile(TEXT("<RADA> X:200 Y:60 W:120 H:140\r\n"),
		*FPaths::Combine(Directory, TEXT("UI-ACEmulator-+Futigofe-1280-720.txt")));
	Layout.Update(Source, FIntPoint(1024, 768), Defaults, Directory);
	TestEqual(TEXT("the first file has two unadmitted windows"), Layout.GetPendingFilePlacements().Num(), 2);
	// Admission was refused; changing file identity must discard the old file's pending panel.
	Layout.Update(Source, FIntPoint(1280, 720), Defaults, Directory);
	TArray<FAcOriginalViewWindowPlacement> Imported = Layout.GetPendingFilePlacements();
	if (TestEqual(TEXT("the new resolution imports only its named window"), Imported.Num(), 1))
	{
		TestEqual(TEXT("the second size's file supplies writeback"), Imported[0].Box.Min, FIntPoint(200, 60));
	}
	// A second load before admission coalesces by window, with the last line winning.
	FFileHelper::SaveStringToFile(TEXT("<RADA> X:300 Y:80 W:120 H:140\r\n<RADA> X:400 Y:90 W:120 H:140\r\n"),
		*FPaths::Combine(Directory, TEXT("last.txt")));
	Layout.LoadFile(TEXT("last"), Directory);
	Imported = Layout.GetPendingFilePlacements();
	if (TestEqual(TEXT("duplicate lines produce one writeback"), Imported.Num(), 1))
	{
		TestEqual(TEXT("the final line wins"), Imported[0].Box.Min, FIntPoint(400, 90));
	}
	Layout.ClearPendingFilePlacements();
	Layout.Update(Source, FIntPoint(1024, 768), Defaults, Directory);
	Imported = Layout.GetPendingFilePlacements();
	if (TestEqual(TEXT("returning to the first resolution imports again"), Imported.Num(), 2))
	{
		TestEqual(TEXT("the first size's file wins again"), Imported[0].Box.Min, FIntPoint(100, 40));
	}
	Source.Character = "+Another Fixture";
	Layout.Update(Source, FIntPoint(1024, 768), Defaults, Directory);
	TestTrue(TEXT("a character filename change drops the old pending import"), Layout.GetPendingFilePlacements().IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiLayoutMoveTest,
	"Mattekar.UI.OriginalView.RetailUiHost.MovedWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiLayoutMoveTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// No automatic layout file: an empty folder of the test's own.
	const FString Directory = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("RetailUiLayoutMove"),
		FGuid::NewGuid().ToString());
	IFileManager::Get().MakeDirectory(*Directory, true);
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};
	const TArray<FAcOriginalViewWindowPlacement> Defaults = {
		{0x10000603u, 0x0A, FIntRect(714, 668, 1024, 768), true},
		{0x100006D2u, 0x0E, FIntRect(904, 0, 1024, 140), true},
	};
	const FIntPoint Screen(1024, 768);
	const auto Corner = [](const FAcRetailUiLayout& Layout, uint32 ElementId)
	{
		for (const FAcOriginalViewWindowPlacement& Placement : Layout.GetPlacements())
		{
			if (Placement.ElementId == ElementId)
			{
				return Placement.Box.Min;
			}
		}
		return FIntPoint(-1, -1);
	};

	AcCore::FPlayerDescriptionGameplayOptions Saved;
	AcCore::SetUiWindowPosition(Saved, 0x0E, 880, 10);
	FAcRetailUiLayout Layout;
	FAcRetailUiLayout::FSource Source;
	Source.PlayerId = 0x50000092u;
	Source.World = "ACEmulator";
	Source.Character = "+Futigofe";
	Source.bHasDescription = true;
	Source.DescriptionRevision = 1;
	Source.Saved = &Saved;
	Layout.Update(Source, Screen, Defaults, Directory);
	TestEqual(TEXT("the saved position places the radar"), Corner(Layout, 0x100006D2u), FIntPoint(880, 10));

	// A drag by the radar's own bar: placed there at once, and named by its window id for the store.
	TestEqual(TEXT("a move names the window's id"), Layout.MoveWindow(0x100006D2u, 500, 200), 0x0Eu);
	TestEqual(TEXT("the moved radar stands where it was dropped"), Corner(Layout, 0x100006D2u), FIntPoint(500, 200));
	TestEqual(TEXT("a window the layout does not place moves nothing"), Layout.MoveWindow(0x10000611u, 1, 1), 0u);

	// The client's options change within the session (another window stored): read again, without another read of
	// the automatic layout, and the moved radar keeps its box until the module carries it.
	AcCore::SetUiWindowPosition(Saved, 0x0A, 100, 100);
	Source.OptionsRevision = 1;
	TestTrue(TEXT("new options place the windows again"), Layout.Update(Source, Screen, Defaults, Directory));
	TestEqual(TEXT("the toolbar takes its stored position"), Corner(Layout, 0x10000603u), FIntPoint(100, 100));
	TestEqual(TEXT("the moved radar keeps its box"), Corner(Layout, 0x100006D2u), FIntPoint(500, 200));
	TestEqual(TEXT("new options are not a PlayerDescription"), Layout.GetDescriptionLoads(), 1u);
	TestFalse(TEXT("the same revision again changes nothing"), Layout.Update(Source, Screen, Defaults, Directory));

	// The next PlayerDescription reads the module as the server keeps it.
	Source.DescriptionRevision = 2;
	Layout.Update(Source, Screen, Defaults, Directory);
	TestEqual(TEXT("a new PlayerDescription places the radar from the module"), Corner(Layout, 0x100006D2u),
		FIntPoint(880, 10));

	// A logoff and login: the next native session counts its descriptions from the start, so the same player and
	// revision in a new session is a new PlayerDescription, read with its saved visibility.
	const uint32 LoadsBefore = Layout.GetDescriptionLoads();
	Source.Session = 7;
	Layout.Update(Source, Screen, Defaults, Directory);
	TestEqual(TEXT("a new session's description is read again"), Layout.GetDescriptionLoads(), LoadsBefore + 1u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailMainChatSizeBoxTest,
	"Mattekar.UI.OriginalView.RetailUiHost.MainChatSizeBox",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailMainChatSizeBoxTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Directory = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("RetailMainChatSizeBox"),
		FGuid::NewGuid().ToString());
	IFileManager::Get().MakeDirectory(*Directory, true);
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};

	constexpr uint32 MainChatWindowId = 0x08;
	const FIntPoint Screen(1024, 768);
	const FIntRect DefaultBox(0, 668, 410, 768);
	FAcRetailWindowLimits Limits;
	Limits.MinHeight = 100;
	const TArray<FAcOriginalViewWindowPlacement> Defaults = {
		{AcRetailUiWindow::MainChat, MainChatWindowId, DefaultBox, true, Limits},
	};
	FAcRetailUiLayout Layout;
	AcCore::FPlayerDescriptionGameplayOptions Saved;
	FAcRetailUiLayout::FSource Source;
	Source.bHasDescription = true;
	Source.PlayerId = 0x50000092u;
	Source.Session = 1;
	Source.DescriptionRevision = 1;
	Source.Saved = &Saved;
	const auto DisplayedBox = [&Layout]
	{
		return Layout.GetDisplayedBox(Layout.GetPlacements()[0]);
	};

	if (!TestTrue(TEXT("login places the Main Chat"), Layout.Update(Source, Screen, Defaults, Directory)))
	{
		return false;
	}
	TestEqual(TEXT("empty options use the 100 px default"), DisplayedBox(), DefaultBox);
	TestTrue(TEXT("the size box expands the live chat"), Layout.ToggleMainChatSizeBox(Limits));
	TestTrue(TEXT("the size box is marked expanded"), Layout.IsMainChatExpanded());
	const FIntRect ExpandedBox(0, 284, 410, 768);
	TestEqual(TEXT("the live chat matches the 484 px stock expansion"), DisplayedBox(), ExpandedBox);
	TestEqual(TEXT("expansion leaves the ordinary box intact"), Layout.GetPlacements()[0].Box, DefaultBox);
	TestTrue(TEXT("expansion queues no layout import"), Layout.GetPendingFilePlacements().IsEmpty());
	++Source.OptionsRevision;
	Layout.Update(Source, Screen, Defaults, Directory);
	TestEqual(TEXT("an options refresh leaves the live chat expanded"), DisplayedBox(), ExpandedBox);
	TestTrue(TEXT("an explicit layout save captures the expanded view"), Layout.SaveFile(TEXT("expanded"), Directory));

	// Native resets the description count on relog. The player and description revision can remain equal.
	++Source.Session;
	Layout.Update(Source, Screen, Defaults, Directory);
	TestEqual(TEXT("relog while expanded restores the 100 px default"), DisplayedBox(), DefaultBox);
	TestFalse(TEXT("the size box is restored on relog"), Layout.IsMainChatExpanded());

	Layout.ToggleMainChatSizeBox(Limits);
	TestEqual(TEXT("moving an expanded chat names the window to store"),
		Layout.MoveWindow(AcRetailUiWindow::MainChat, 30, 180), MainChatWindowId);
	TestEqual(TEXT("moving keeps the expanded height"), DisplayedBox(), FIntRect(30, 180, 440, 664));
	Layout.ToggleMainChatSizeBox(Limits);
	TestEqual(TEXT("restore keeps the deliberate move"), DisplayedBox(), FIntRect(30, 180, 440, 280));

	TestTrue(TEXT("the explicit file can load the expanded box as ordinary geometry"),
		Layout.LoadFile(TEXT("expanded"), Directory));
	TestEqual(TEXT("the named file has the captured box"), DisplayedBox(), ExpandedBox);

	// The host stores the window ID and geometry from a deliberate move or resize in the player module.
	const FIntRect ResizedBox(20, 150, 480, 701);
	Layout.ToggleMainChatSizeBox(Limits);
	TestEqual(TEXT("manual resize names the window to store"),
		Layout.ResizeWindow(AcRetailUiWindow::MainChat, ResizedBox), MainChatWindowId);
	TestFalse(TEXT("a deliberate resize ends the temporary expansion"), Layout.IsMainChatExpanded());
	TestEqual(TEXT("the manual size becomes the displayed box"), DisplayedBox(), ResizedBox);
	AcCore::SetUiWindowSize(Saved, MainChatWindowId, ResizedBox.Width(), ResizedBox.Height());
	AcCore::SetUiWindowPosition(Saved, MainChatWindowId, ResizedBox.Min.X, ResizedBox.Min.Y);
	Layout.ToggleMainChatSizeBox(Limits);
	TestTrue(TEXT("the first toggle after manual resize expands"), Layout.IsMainChatExpanded());
	TestEqual(TEXT("expanding the manually resized window leaves its saved layout intact"),
		Layout.GetPlacements()[0].Box, ResizedBox);
	++Source.Session;
	Layout.Update(Source, Screen, Defaults, Directory);
	TestEqual(TEXT("a deliberate 551 px resize persists across relog"), DisplayedBox(), ResizedBox);
	TestFalse(TEXT("a tall saved chat also opens with a restored size box"), Layout.IsMainChatExpanded());
	Layout.ToggleMainChatSizeBox(Limits);
	Layout.ToggleMainChatSizeBox(Limits);
	TestEqual(TEXT("the size box restores the deliberately resized geometry"), DisplayedBox(), ResizedBox);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiLayoutVitalsOptionTest,
	"Mattekar.UI.OriginalView.RetailUiHost.SideBySideVitals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiLayoutVitalsOptionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Directory = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("RetailUiLayoutVitals"),
		FGuid::NewGuid().ToString());
	IFileManager::Get().MakeDirectory(*Directory, true);
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};
	// The two vitals windows at their 1024 x 768 boxes; the stacked one marked hidden, which the option overrides.
	const TArray<FAcOriginalViewWindowPlacement> Defaults = {
		{0x100005FAu, 0x0B, FIntRect(432, 0, 592, 58), false},
		{0x100006D5u, 0x11, FIntRect(282, 0, 742, 26), true},
	};
	const FIntPoint Screen(1024, 768);
	const auto Shown = [](const FAcRetailUiLayout& Layout, uint32 ElementId)
	{
		const FAcOriginalViewWindowPlacement* Found = Layout.GetPlacements().FindByPredicate(
			[ElementId](const FAcOriginalViewWindowPlacement& Placement) { return Placement.ElementId == ElementId; });
		return Found && Found->bShown;
	};

	AcCore::FPlayerDescriptionGameplayOptions Saved;
	AcCore::SetUiWindowPosition(Saved, 0x11, 100, 40);
	FAcRetailUiLayout Layout;
	FAcRetailUiLayout::FSource Source;
	Source.PlayerId = 0x50000092u;
	Source.bHasDescription = true;
	Source.DescriptionRevision = 1;
	Source.Saved = &Saved;
	Layout.Update(Source, Screen, Defaults, Directory);
	// Option 19 off (retail's default): only the stacked window shows, whatever its visibility field says.
	TestFalse(TEXT("off: not side by side"), Layout.IsSideBySideVitals());
	TestTrue(TEXT("off: the stacked window shows"), Shown(Layout, 0x100005FAu));
	TestFalse(TEXT("off: the side-by-side window hides"), Shown(Layout, 0x100006D5u));

	// Turned on in the world, with nothing else changed: the windows are placed again, the other one shown.
	Source.bSideBySideVitals = true;
	TestTrue(TEXT("a flip alone places the windows again"), Layout.Update(Source, Screen, Defaults, Directory));
	TestTrue(TEXT("on: side by side"), Layout.IsSideBySideVitals());
	TestFalse(TEXT("on: the stacked window hides"), Shown(Layout, 0x100005FAu));
	TestTrue(TEXT("on: the side-by-side window shows"), Shown(Layout, 0x100006D5u));
	const FAcOriginalViewWindowPlacement* Side = Layout.GetPlacements().FindByPredicate(
		[](const FAcOriginalViewWindowPlacement& Placement) { return Placement.ElementId == 0x100006D5u; });
	TestTrue(TEXT("it keeps its own saved position"), Side && Side->Box == FIntRect(100, 40, 560, 66));
	TestFalse(TEXT("the same option again changes nothing"), Layout.Update(Source, Screen, Defaults, Directory));

	Source.bSideBySideVitals = false;
	TestTrue(TEXT("off again places them again"), Layout.Update(Source, Screen, Defaults, Directory));
	TestTrue(TEXT("off again: the stacked window shows"), Shown(Layout, 0x100005FAu));
	TestFalse(TEXT("off again: the side-by-side window hides"), Shown(Layout, 0x100006D5u));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiLayoutChatOpacityTest,
	"Mattekar.UI.OriginalView.RetailUiHost.ChatOpacityAtLogin",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiLayoutChatOpacityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Directory = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("RetailUiLayoutChatOpacity"),
		FGuid::NewGuid().ToString());
	IFileManager::Get().MakeDirectory(*Directory, true);
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};
	const TArray<FAcOriginalViewWindowPlacement> Defaults = {
		{0x10000601u, 0x08, FIntRect(0, 668, 410, 768), true},
	};
	const FIntPoint Screen(1024, 768);

	// The Chat page's global opacities in the module the PlayerDescription carries.
	AcCore::FPlayerDescriptionGameplayOptions Saved;
	AcCore::SetUiChatOpacity(Saved, 0.4f, 0.8f);
	FAcRetailUiLayout Layout;
	FAcRetailUiLayout::FSource Source;
	Source.PlayerId = 0x50000092u;
	TestFalse(TEXT("nothing is read before the PlayerDescription"), Layout.GetChatOpacity().Resting.has_value());
	Source.bHasDescription = true;
	Source.DescriptionRevision = 1;
	Source.Saved = &Saved;
	Layout.Update(Source, Screen, Defaults, Directory);
	TestTrue(TEXT("the login reads both opacities"),
		Layout.GetChatOpacity().Resting == 0.4f && Layout.GetChatOpacity().Active == 0.8f);

	// The page writes again within the session: the windows keep what they read at login.
	AcCore::SetUiChatOpacity(Saved, 0.1f, 0.2f);
	Source.OptionsRevision = 1;
	Layout.Update(Source, Screen, Defaults, Directory);
	TestTrue(TEXT("a change within the session waits for the next login"), Layout.GetChatOpacity().Resting == 0.4f);

	// The next login's PlayerDescription carries the new values.
	Source.Session = 2;
	Layout.Update(Source, Screen, Defaults, Directory);
	TestTrue(TEXT("the next login reads the new values"),
		Layout.GetChatOpacity().Resting == 0.1f && Layout.GetChatOpacity().Active == 0.2f);

	// Out of world the read goes with the description; a module without them leaves the built-in values.
	Source.bHasDescription = false;
	Source.Saved = nullptr;
	Layout.Update(Source, Screen, Defaults, Directory);
	TestFalse(TEXT("logging off drops them"), Layout.GetChatOpacity().Active.has_value());
	AcCore::FPlayerDescriptionGameplayOptions Plain;
	AcCore::SetUiWindowPosition(Plain, 0x08, 0, 600);
	Source.bHasDescription = true;
	Source.Saved = &Plain;
	Source.Session = 3;
	Layout.Update(Source, Screen, Defaults, Directory);
	TestFalse(TEXT("a module without them reads none"), Layout.GetChatOpacity().Resting.has_value());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiCommandTest,
	"Mattekar.UI.OriginalView.RetailUiHost.LayoutCommands",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiCommandTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const auto Expect = [this](const TCHAR* Text, EAcRetailUiCommand Kind, const TCHAR* FileName, const TCHAR* Usage)
	{
		const FAcRetailUiCommand Command = AcParseRetailUiCommand(Text);
		TestEqual(FString::Printf(TEXT("%s: kind"), Text), static_cast<int32>(Command.Kind), static_cast<int32>(Kind));
		TestEqual(FString::Printf(TEXT("%s: file"), Text), Command.FileName, FString(FileName));
		TestEqual(FString::Printf(TEXT("%s: usage"), Text), Command.Usage, FString(Usage));
	};
	using Kind = EAcRetailUiCommand;
	// Not one of them: the line goes on.
	Expect(TEXT("saveui raid"), Kind::None, TEXT(""), TEXT(""));
	Expect(TEXT("/tell Bob, saveui"), Kind::None, TEXT(""), TEXT(""));
	Expect(TEXT("@"), Kind::None, TEXT(""), TEXT(""));
	Expect(TEXT("/ lockui"), Kind::None, TEXT(""), TEXT(""));
	Expect(TEXT("@ saveui raid"), Kind::None, TEXT(""), TEXT(""));

	// @saveui and @loadui: one name at most, of at most 15 characters; either prefix, any case.
	Expect(TEXT("@saveui"), Kind::SaveLayout, TEXT(""), TEXT(""));
	Expect(TEXT(" /SaveUI raid "), Kind::SaveLayout, TEXT("raid"), TEXT(""));
	Expect(TEXT("@loadui #auto"), Kind::LoadLayout, TEXT("#auto"), TEXT(""));
	Expect(TEXT("/loadui abcdefghijklmno"), Kind::LoadLayout, TEXT("abcdefghijklmno"), TEXT(""));
	Expect(TEXT("/saveui abcdefghijklmnop"), Kind::Refused, TEXT(""),
		TEXT("The file name must be 16 characters or less."));
	Expect(TEXT("/saveui two words"), Kind::Refused, TEXT(""), TEXT("Please use @help saveui for proper usage."));
	Expect(TEXT("@LOADUI a b"), Kind::Refused, TEXT(""), TEXT("Please use @help loadui for proper usage."));

	// @saveautoui, @loadautoui and @lockui take no arguments.
	Expect(TEXT("/saveautoui"), Kind::SaveLayout, TEXT("#auto"), TEXT(""));
	Expect(TEXT("@loadautoui"), Kind::LoadLayout, TEXT("#auto"), TEXT(""));
	Expect(TEXT("/lockui"), Kind::ToggleLock, TEXT(""), TEXT(""));
	Expect(TEXT("/saveautoui x"), Kind::Refused, TEXT(""), TEXT("Please use @help saveautoui for proper usage."));
	Expect(TEXT("/loadautoui x"), Kind::Refused, TEXT(""), TEXT("Please use @help loadautoui for proper usage."));
	Expect(TEXT("@lockui on"), Kind::Refused, TEXT(""), TEXT("Please use @help lockui for proper usage."));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiUltrawideSmartBoxTest,
	"Mattekar.UI.OriginalView.RetailUiHost.UltrawideSmartBox",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiUltrawideSmartBoxTest::RunTest(const FString&)
{
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the ultrawide 3D view is not checked"));
		return true;
	}
	// #7091: an ultrawide fullscreen viewport, wider than the SmartBox's DAT maximum (3000). The 3D view still fills it.
	const FIntPoint Ultrawide(3440, 1440);
	FAcRetailUiLayout Layout;
	FAcRetailUiLayout::FSource Source;
	Source.bHasDescription = true;
	Layout.Update(Source, Ultrawide, Retail->FindGameplayWindows(Ultrawide), FString());
	TestEqual(TEXT("the frame reaches the screen's right and bottom edges"), Layout.GetSmartBoxFrameBox().Max, Ultrawide);
	const FAcOriginalViewWindowPlacement* SmartBox =
		Layout.GetPlacements().FindByPredicate([](const FAcOriginalViewWindowPlacement& Placement)
		{
			return Placement.ElementId == AcRetailUiWindow::SmartBox;
		});
	TestTrue(TEXT("the 3D view's placement fills the screen"),
		SmartBox && SmartBox->Box == FIntRect(FIntPoint::ZeroValue, Ultrawide));
	const FIntPoint Resized(3300, 1350);
	const FIntPoint Moved(170, 120);
	TestNotEqual(TEXT("the SmartBox is editable"),
		Layout.ResizeWindow(AcRetailUiWindow::SmartBox, FIntRect(FIntPoint::ZeroValue, Resized)), 0u);
	TestNotEqual(TEXT("the SmartBox move reaches its saved window"),
		Layout.MoveWindow(AcRetailUiWindow::SmartBox, Moved.X, Moved.Y), 0u);
	TestEqual(TEXT("Decal reads the full edited layout box"),
		Layout.GetSmartBoxLayoutBox(), FIntRect(Moved, Moved + Resized));
	TestEqual(TEXT("the visible frame remains fitted to the viewport"),
		Layout.GetSmartBoxFrameBox(), FIntRect(Ultrawide - Resized, Ultrawide));
	return true;
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FAcRetailUiSmartBoxFrameViewportTest,
	"Mattekar.UI.OriginalView.RetailUiHost.SmartBoxFrameViewport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FAcRetailUiSmartBoxFrameViewportTest::GetTests(TArray<FString>& OutBeautifiedNames,
	TArray<FString>& OutTestCommands) const
{
	for (const FIntPoint Size : {FIntPoint(1024, 768), FIntPoint(3440, 1440), FIntPoint(3840, 2160)})
	{
		OutBeautifiedNames.Add(FString::Printf(TEXT("%dx%d"), Size.X, Size.Y));
		OutTestCommands.Add(Size.ToString());
	}
}

bool FAcRetailUiSmartBoxFrameViewportTest::RunTest(const FString& Parameters)
{
	FIntPoint Screen = FIntPoint::ZeroValue;
	if (!TestTrue(TEXT("valid viewport parameter"), Screen.InitFromString(Parameters) && Screen.X > 0 && Screen.Y > 0))
	{
		return false;
	}
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(FString::Printf(TEXT("No player DATs: the %dx%d 3D view frame is not checked"), Screen.X, Screen.Y));
		return true;
	}
	// #7091: the frame box and border must reach the view's edges even beyond the DAT maximum (3000 x 2000).
	FAcRetailUiLayout Layout;
	FAcRetailUiLayout::FSource Source;
	Source.bHasDescription = true;
	Layout.Update(Source, Screen, Retail->FindGameplayWindows(Screen), FString());
	const FIntRect Box = Layout.GetSmartBoxFrameBox();
	TestEqual(TEXT("the frame box fills the screen"), Box, FIntRect(FIntPoint::ZeroValue, Screen));
	const auto CheckBorder = [this, &Retail](const TCHAR* What, const FIntPoint& Size)
	{
		const TSharedPtr<IAcOriginalViewRetailWindow> Frame =
			Retail->CreateSmartBoxFrame(Size, FIntRect(FIntPoint::ZeroValue, Size));
		if (!TestTrue(FString::Printf(TEXT("%s: the frame builds"), What), Frame.IsValid()))
		{
			return;
		}
		// The brush draws the frame's pixels.
		Frame->GetBrush();
		const AcCore::FUiCanvas& Canvas = static_cast<const FAcRetailWindow&>(*Frame).GetCanvas();
		if (!TestEqual(FString::Printf(TEXT("%s: the border raster takes the 3D view's size"), What),
			FIntPoint(Canvas.Width, Canvas.Height), Size))
		{
			return;
		}
		const auto IsPainted = [&Canvas](int32 X, int32 Y)
		{
			return (Canvas.Pixels[static_cast<size_t>(Y) * Canvas.Width + X] & 0xFF000000u) != 0;
		};
		TestTrue(FString::Printf(TEXT("%s: the right border draws at the right edge"), What), IsPainted(Size.X - 2, 100));
		TestTrue(FString::Printf(TEXT("%s: the bottom border draws at the bottom edge"), What), IsPainted(100, Size.Y - 2));
		if (Size.X > 3000 && Size.Y > 2000)
		{
			TestFalse(FString::Printf(TEXT("%s: nothing draws at the DAT maximum"), What), IsPainted(2998, 1998));
		}
	};
	CheckBorder(TEXT("fullscreen"), Box.Size());
	// Pull both bars inward. The 4K drag still exceeds the DAT maximum on both axes.
	const FIntPoint Resized = Screen - FIntPoint(Screen.X / 12, Screen.Y / 36);
	const FIntRect ResizedBox(FIntPoint::ZeroValue, Resized);
	TestNotEqual(TEXT("the SmartBox accepts the drag"), Layout.ResizeWindow(AcRetailUiWindow::SmartBox, ResizedBox), 0u);
	TestEqual(TEXT("the frame box follows the drag"), Layout.GetSmartBoxFrameBox(), ResizedBox);
	CheckBorder(TEXT("dragged"), Layout.GetSmartBoxFrameBox().Size());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiSmartBoxResizeTest,
	"Mattekar.UI.OriginalView.RetailUiHost.SmartBoxResize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiSmartBoxResizeTest::RunTest(const FString&)
{
	const FString Directory = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("RetailUiSmartBoxResize"),
		FGuid::NewGuid().ToString());
	IFileManager::Get().MakeDirectory(*Directory, true);
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};
	const FIntPoint Screen(1920, 1080);
	const FIntRect Full(FIntPoint::ZeroValue, Screen);
	const TArray<FAcOriginalViewWindowPlacement> Defaults = {{AcRetailUiWindow::SmartBox, 0x10u, Full, true}};
	FAcRetailUiLayout::FSource Source;
	Source.bHasDescription = true;
	Source.DescriptionRevision = 1;
	FAcRetailUiLayout Layout;
	Layout.Update(Source, Screen, Defaults, Directory);
	TestEqual(TEXT("the 3D view starts filling the screen"), Layout.GetSmartBoxFrameBox(), Full);

	// #7145: its right and bottom bars pull it in. The box lasts the session and writes nothing to the module.
	const FIntRect Resized(0, 0, 1400, 800);
	TestEqual(TEXT("the resize is the 3D view's"), Layout.ResizeWindow(AcRetailUiWindow::SmartBox, Resized), 0x10u);
	TestEqual(TEXT("the frame takes the resized box"), Layout.GetSmartBoxFrameBox(), Resized);
	TestTrue(TEXT("nothing is queued for the module"), Layout.GetPendingFilePlacements().IsEmpty());
	++Source.OptionsRevision;
	Layout.Update(Source, Screen, Defaults, Directory);
	TestEqual(TEXT("new options keep the session's box"), Layout.GetSmartBoxFrameBox(), Resized);

	// @saveui writes its line; the next PlayerDescription returns the layout box, and @loadui the saved one.
	TestTrue(TEXT("save the layout"), Layout.SaveFile(TEXT("view"), Directory));
	Source.DescriptionRevision = 2;
	Layout.Update(Source, Screen, Defaults, Directory);
	TestEqual(TEXT("the next description returns the layout box"), Layout.GetSmartBoxFrameBox(), Full);
	TestTrue(TEXT("load the layout"), Layout.LoadFile(TEXT("view"), Directory));
	TestEqual(TEXT("the loaded file restores the box"), Layout.GetSmartBoxFrameBox(), Resized);
	TestTrue(TEXT("a loaded 3D view box is not written to the module"), Layout.GetPendingFilePlacements().IsEmpty());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
