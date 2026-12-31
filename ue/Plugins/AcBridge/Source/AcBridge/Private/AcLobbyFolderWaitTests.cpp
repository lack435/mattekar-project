#if WITH_DEV_AUTOMATION_TESTS

#include "AcLobbyDomain.h"
#include "AcLobbyNativeServerData.h"
#include "AcLobbyNativeSession.h"
#include "AcLobbyScreen.h"
#include "AcPreWorldScreenTestFixture.h"
#include "AcQuietWorkPace.h"
#include "AcServerDataTestWorld.h"
#include "AcUiPresentation.h"
#include "AcUiSlateTestHost.h"
#include "AcWaitingFolders.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiListRow.h"
#include "Util/AcConsoleVariableOverride.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/TextBlock.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

// #10296: the game's side of the folders Setup prepares after the player is let in.

/** An install of its own with one folder and Setup's list, as Setup writes it. */
struct FAcFolderWaitTestInstall
{
	FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir()) / TEXT("Automation") / FGuid::NewGuid().ToString();
	FString Version = Root / TEXT("versions/1.0");
	FString Folder = Root / TEXT("dats/custom");

	~FAcFolderWaitTestInstall() { IFileManager::Get().DeleteDirectory(*Root, false, true); }

	void Write(const FString& Text) const { FFileHelper::SaveStringToFile(Text, *(Version / TEXT("prepare-folders.json"))); }
	void WriteReady() const { Write(TEXT("{\"schema\":1,\"folders\":[]}")); }
	void WriteState(const TCHAR* State, int32 Percent = 0, const TCHAR* Reason = TEXT(""), const TCHAR* FailedAt = TEXT("")) const
	{
		// Setup writes Windows paths, in whatever case the player chose.
		Write(FString::Printf(TEXT("{\"schema\":1,\"folders\":[{\"path\":\"%s\",\"state\":\"%s\",\"percent\":%d,"
			"\"step\":\"Building models\",\"reason\":\"%s\",\"failed_at\":\"%s\"}]}"),
			*Folder.ToUpper().Replace(TEXT("/"), TEXT("\\\\")), State, Percent, Reason, FailedAt));
	}
	bool IsWantedThere() const { return IFileManager::Get().FileExists(*(Root / TEXT("prepare-folders.wanted"))); }
	void TakeWanted() const { IFileManager::Get().Delete(*(Root / TEXT("prepare-folders.wanted"))); }
	TUniquePtr<FAcWaitingFolders> MakeReader() const { return MakeUnique<FAcWaitingFolders>(Root, Version, FString()); }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaitingFoldersReaderTest, "Mattekar.Lobby.Folders.Reader",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWaitingFoldersReaderTest::RunTest(const FString&)
{
	const FAcFolderWaitTestInstall Install;
	const TUniquePtr<FAcWaitingFolders> Setup = Install.MakeReader();
	const auto StateOf = [&](bool bHasSlot) { return Setup->FindStatus(Install.Folder, bHasSlot).State; };
	TestFalse(TEXT("no file: every folder was prepared before play"), Setup->IsOn());

	Install.WriteState(TEXT("preparing"), 42);
	TestTrue(TEXT("a file switches it on"), Setup->Refresh() && Setup->IsOn());
	TestFalse(TEXT("the same again is no news"), Setup->Refresh());
	const FAcFolderStatus Working = Setup->FindStatus(Install.Folder, true);
	TestTrue(TEXT("listed: not ready, even with content there"), Working.State == EAcFolderState::Preparing);
	TestTrue(TEXT("with how far it is"), Working.Percent == 42 && Working.Step == TEXT("Building models"));
	Install.WriteState(TEXT("failed"), 0, TEXT("The disk is full."));
	Setup->Refresh();
	TestTrue(TEXT("failed, with the reason"), StateOf(true) == EAcFolderState::Failed &&
		Setup->FindStatus(Install.Folder, true).Reason == TEXT("The disk is full."));
	Install.WriteState(TEXT("a later word"), 900);
	Setup->Refresh();
	TestTrue(TEXT("an unknown state is never ready"), StateOf(true) == EAcFolderState::Waiting);
	TestEqual(TEXT("a wild percent is held"), Setup->FindStatus(Install.Folder, true).Percent, 100);
	Install.WriteReady();
	Setup->Refresh();
	TestTrue(TEXT("not listed and there: ready"), StateOf(true) == EAcFolderState::Ready);
	TestTrue(TEXT("not listed and not there: not ready"), StateOf(false) == EAcFolderState::Waiting);

	Install.WriteState(TEXT("waiting"));
	Setup->Refresh();
	IFileManager::Get().Delete(*(Install.Version / TEXT("prepare-folders.json")));
	Setup->Refresh();
	TestTrue(TEXT("lost: still waiting"), StateOf(true) == EAcFolderState::Waiting);
	Install.WriteReady();
	Setup->Refresh();
	IFileManager::Get().Delete(*(Install.Version / TEXT("prepare-folders.json")));
	TestTrue(TEXT("lost after everything was ready: nothing is"), Setup->Refresh() && StateOf(true) == EAcFolderState::Waiting);
	TestFalse(TEXT("which is news once"), Setup->Refresh());
	Install.Write(TEXT("{\"schema\":1,\"folders\":[{\"state\":\"waiting\"}]}"));
	Setup->Refresh();
	TestTrue(TEXT("an entry without its folder makes nothing ready"), StateOf(true) == EAcFolderState::Waiting);
	Install.Write(TEXT("{\"schema\":1,\"fol"));
	Setup->Refresh();
	TestTrue(TEXT("a damaged one makes nothing ready"), StateOf(true) == EAcFolderState::Waiting &&
		Setup->FindStatus(Install.Root / TEXT("dats/other"), true).State == EAcFolderState::Waiting);
	Install.WriteReady();
	Setup->Refresh();
	TestTrue(TEXT("until Setup wrote it anew"), StateOf(true) == EAcFolderState::Ready);
	Install.Write(FString());
	const TUniquePtr<FAcWaitingFolders> Unread = Install.MakeReader();
	TestTrue(TEXT("a file that cannot be read makes nothing ready"), Unread->IsOn() &&
		Unread->FindStatus(Install.Folder, true).State == EAcFolderState::Waiting);

	TestTrue(TEXT("a request is written"), Setup->Want(Install.Folder) && Setup->IsWanted());
	FString Wanted;
	FFileHelper::LoadFileToString(Wanted, *(Install.Root / TEXT("prepare-folders.wanted")));
	TestEqual(TEXT("as a Windows path"), Wanted, Install.Folder.Replace(TEXT("/"), TEXT("\\")));
	Setup->ForgetWanted(Install.Root / TEXT("dats/other"));
	TestTrue(TEXT("another game's request stays"), Install.IsWantedThere());
	Setup->ForgetWanted(Install.Folder);
	TestFalse(TEXT("and taken back"), Install.IsWantedThere());

	TestFalse(TEXT("no worker"), Setup->IsAnyWorkerRunning());
	{
		const TUniquePtr<IFileHandle> Lock(IPlatformFile::GetPlatformPhysical().OpenWrite(*(Install.Root / TEXT("prepare-folders.lock"))));
		TestTrue(TEXT("a worker of an earlier game is seen by its lock"), Setup->IsAnyWorkerRunning());
	}
	TestFalse(TEXT("a lock left behind is no worker"), Setup->IsAnyWorkerRunning());
	// The same value as in Setup's own tests.
	TestEqual(TEXT("Setup listens under this name"), FAcWaitingFolders::FindEventSuffix(TEXT("C:/Test/Mattekar-test/")),
		FString(TEXT("be4a8c1d1ec98700")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcQuietWorkPaceTest, "Mattekar.Lobby.Folders.PaceBesidePlay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcQuietWorkPaceTest::RunTest(const FString&)
{
	FAcQuietWorkPace Pace;
	double Now = 1000.0;
	double BusyShare = 0.5;
	// Frames of a length with Setup's work and another without; returns how long Setup could work.
	const auto Play = [&](double Seconds, double FrameWithWork, double FrameWithout, bool bCalm = true, bool bWorking = true)
	{
		double Worked = 0.0;
		for (const double End = Now + Seconds; Now < End;)
		{
			const double Frame = Pace.MayWork() ? FrameWithWork : FrameWithout;
			Worked += Pace.MayWork() ? Frame : 0.0;
			Now += Frame;
			Pace.Tick(Now, bCalm, bWorking, Frame * BusyShare);
		}
		return Worked;
	};
	const double Frame = 1.0 / 60.0;
	TestEqual(TEXT("no work at a login or in portal space"), Play(300.0, Frame, Frame, false), 0.0);
	TestEqual(TEXT("nor in the first minutes at a place"), Play(FAcQuietWorkPace::SettleSeconds - 1.0, Frame, Frame), 0.0);
	Play(2.0, Frame, Frame);
	TestTrue(TEXT("then Setup may work"), Pace.MayWork());
	const double Free = Play(600.0, Frame, Frame);
	TestTrue(FString::Printf(TEXT("most of the time while it costs nothing (%.0f of 600 s)"), Free), Free > 450.0 && Free < 540.0);
	BusyShare = 0.99;
	const double Bound = Play(600.0, Frame, Frame);
	TestTrue(FString::Printf(TEXT("a fifth of it where each frame waits for the game's threads (%.0f of 600 s)"), Bound), Bound > 90.0 && Bound < 150.0);
	BusyShare = 0.5;
	Play(30.0, Frame, Frame);
	Play(0.1, Frame, Frame, false);
	TestFalse(TEXT("a portal ends it at once"), Pace.MayWork());
	TestEqual(TEXT("and the place after it is a new one"), Play(FAcQuietWorkPace::SettleSeconds - 1.0, Frame, Frame), 0.0);

	Pace.Reset();
	Play(FAcQuietWorkPace::SettleSeconds + 1.0, Frame, Frame);
	const double Cost = Play(300.0, Frame * 1.2, Frame);
	TestTrue(FString::Printf(TEXT("work that costs frames ends (%.0f s)"), Cost), Cost > 40.0 && Cost < 120.0);
	TestFalse(TEXT("for a while"), Pace.MayWork());
	Play(FAcQuietWorkPace::RestSeconds, Frame, Frame);
	TestTrue(TEXT("then it is tried again"), Pace.MayWork());
	Play(300.0, Frame * 1.2, Frame);
	TestEqual(TEXT("still costly: no more until the player was at the server list"), Play(3600.0, Frame, Frame), 0.0);
	Pace.Reset();
	Play(FAcQuietWorkPace::SettleSeconds + 1.0, Frame, Frame);
	TestTrue(TEXT("which starts anew"), Pace.MayWork());

	// The player walks from a light place to a heavy one and back, whatever Setup does.
	double Worked = 0.0;
	for (int32 Scene = 0; Scene < 20; ++Scene)
	{
		const double Length = (Scene % 2) != 0 ? Frame * 1.5 : Frame;
		Worked += Play(37.0, Length, Length);
	}
	TestTrue(FString::Printf(TEXT("a change of scene is not its cost (%.0f of 740 s)"), Worked), Worked > 500.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaitingFoldersSignTest, "Mattekar.Lobby.Folders.TellsSetup",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWaitingFoldersSignTest::RunTest(const FString&)
{
#if PLATFORM_WINDOWS
	const FAcFolderWaitTestInstall Install;
	Install.WriteState(TEXT("waiting"));
	const auto Shown = [&Install]
	{
		FString Names;
		for (const TCHAR* const Name : {TEXT("LoginWaits"), TEXT("Hold"), TEXT("Playing")})
		{
			// As Setup looks (QuietWork.cs).
			const FString Full = FString::Printf(TEXT("Local\\MattekarBg%s-%s"), Name, *FAcWaitingFolders::FindEventSuffix(Install.Root));
			if (const HANDLE Event = ::OpenEventW(SYNCHRONIZE, 0, *Full))
			{
				::CloseHandle(Event);
				Names += FString(Names.IsEmpty() ? TEXT("") : TEXT(" ")) + Name;
			}
		}
		return Names;
	};
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Lobby->Folders = MakeShared<FAcLobbyFolders>();
	Lobby->Folders->Setup = Install.MakeReader();
	Lobby->Folders->HasSlot = [](const FString&) { return false; };
	Lobby->Folders->FindConfigured = [&Install] { return TArray<FString>{Install.Folder}; };
	Lobby->Phase = EAcLobbyPhase::Idle;
	Lobby->TickFolders();
	TestEqual(TEXT("at the server list Setup hears nothing"), Shown(), FString());
	Lobby->Phase = EAcLobbyPhase::LoggingIn;
	Lobby->TickFolders();
	TestEqual(TEXT("from the login on it stands still"), Shown(), FString(TEXT("Hold Playing")));
	FAcFolderWait& Wait = Lobby->Folders->Wait.Emplace();
	Wait.Directory = Install.Folder;
	Wait.LastSignSeconds = FPlatformTime::Seconds();
	Lobby->TickFolders();
	TestEqual(TEXT("unless the login waits for it"), Shown(), FString(TEXT("LoginWaits")));
	Lobby->Folders->Wait.Reset();
	Lobby->Phase = EAcLobbyPhase::Ready;
	Lobby->TickFolders(true);
	{
		// A second game of the same install.
		const TUniquePtr<FAcWaitingFolders> Second = Install.MakeReader();
		Second->Say(FAcWaitingFolders::ESays::Playing);
		Lobby->Phase = EAcLobbyPhase::Idle;
		Lobby->TickFolders();
		TestEqual(TEXT("one game back at its list, the other one plays"), Shown(), FString(TEXT("Playing")));
	}
	TestEqual(TEXT("a closed game says nothing any more"), Shown(), FString());
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyFolderWaitTest, "Mattekar.Lobby.Folders.LoginWaits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyFolderWaitTest::RunTest(const FString&)
{
	FAcServerDataTestWorld World;
	const FAcFolderWaitTestInstall Install;
	const TCHAR* const RootName = TEXT("MATTEKAR_INSTALL_ROOT");
	const FString PreviousRoot = FPlatformMisc::GetEnvironmentVariable(RootName);
	FPlatformMisc::SetEnvironmentVar(RootName, *World.Root);
	ON_SCOPE_EXIT { FPlatformMisc::SetEnvironmentVar(RootName, *PreviousRoot); };

	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Lobby->InitializeForTests(World.Root / TEXT("lobby"));
	Lobby->Native = MakeShared<FAcNativeLobbySession>();
	FAcNativeLobbySession& Native = *Lobby->Native;
	ON_SCOPE_EXIT { Lobby->Native.Reset(); };
	// The step after the folder is a fetch that never ends, so no real session starts here.
	World.Web->Publish(FAcServerDataTestWorld::MakeRecords(1));
	World.Web->bHangs = true;
	Native.ServerDataTransport = World.Web;
	Native.ServerDataSource = MakeShared<FAcLobbyServerDataSource>();
	Native.ServerDataSource->List.Number = 1;
	Native.ServerDataSource->List.Servers.Add({TEXT("127.0.0.1"), 9, TEXT("web:")});
	bool bHasSlot = false;
	const auto SetUp = [&]
	{
		Lobby->Folders = MakeShared<FAcLobbyFolders>();
		Lobby->Folders->Setup = Install.MakeReader();
		Lobby->Folders->HasSlot = [&bHasSlot](const FString&) { return bHasSlot; };
		Lobby->Folders->FindConfigured = [&Install] { return TArray<FString>{Install.Folder}; };
	};
	const auto Login = [&]
	{
		Native.PendingLogin = MakeUnique<FAcNativeLogin>();
		Native.PendingLogin->Host = Lobby->LoginServerHost = TEXT("127.0.0.1");
		Native.PendingLogin->Port = 9;
		Lobby->LoginServerPort = 9;
		Native.PendingLogin->Account = TEXT("nobody");
		Native.PendingLogin->Password = TEXT("nothing");
		Native.PendingLogin->DatDirectory = World.Plan.DatDirectory;
		return Lobby->BeginFolderWait(Install.Folder, TEXT("Arwic"));
	};
	const auto Tick = [&]
	{
		Lobby->Folders->NextPollSeconds = 0.0;
		Lobby->TickFolders();
		Lobby->TickServerData();
	};
	const auto IsWaiting = [&] { return Lobby->GetFolderWait() && Native.PendingLogin && !Native.ServerDataFetch && !Native.Session; };
	const auto StateOf = [&] { return Lobby->GetFolderWait() ? Lobby->GetFolderWait()->Status.State : EAcFolderState::Ready; };

	SetUp();
	TestFalse(TEXT("folders prepared before play (beta): no login waits"), Login());
	Native.PendingLogin.Reset();
	Install.WriteReady();
	bHasSlot = true;
	SetUp();
	TestFalse(TEXT("nor for a ready folder"), Login());
	Native.PendingLogin.Reset();
	for (const TCHAR* const Path : {TEXT("dats/custom"), TEXT("C:/Test/elsewhere")})
	{
		Install.Write(FString::Printf(TEXT("{\"schema\":1,\"folders\":[{\"path\":\"%s\",\"state\":\"waiting\"}]}"), Path));
		SetUp();
		TestTrue(TEXT("a list that names no folder of the player's makes nothing ready"), Login() && IsWaiting());
		Lobby->CloseNative();
		Install.TakeWanted();
	}

	// A failure from an hour ago is not the answer to this login.
	bHasSlot = false;
	Install.WriteState(TEXT("failed"), 0, TEXT("An old reason."), TEXT("one"));
	SetUp();
	TestTrue(TEXT("a login waits for a folder that is not ready"), Login() && IsWaiting() && Lobby->Phase == EAcLobbyPhase::LoggingIn);
	TestTrue(TEXT("and asks for it"), Install.IsWantedThere());
	Tick();
	TestTrue(TEXT("an old failure is not shown"), IsWaiting() && StateOf() == EAcFolderState::Preparing);
	Install.WriteState(TEXT("preparing"), 60);
	Tick();
	TestTrue(TEXT("progress is"), IsWaiting() && Lobby->GetFolderWait()->Status.Percent == 60);
	Install.TakeWanted();
	Tick();
	TestTrue(TEXT("a request another game's took the place of is made again"), IsWaiting() && Install.IsWantedThere());
	bHasSlot = true;
	Tick();
	TestTrue(TEXT("content there, yet Setup still lists it: it waits"), IsWaiting());
	bHasSlot = false;
	Install.WriteReady();
	Tick();
	TestTrue(TEXT("Setup lists nothing, yet no content: it waits"), IsWaiting());
	bHasSlot = true;
	Tick();
	TestTrue(TEXT("ready, the login goes on by itself"), !Lobby->GetFolderWait() && Native.ServerDataFetch && Native.PendingLogin);
	TestFalse(TEXT("nothing is asked any more"), Install.IsWantedThere());
	Lobby->CloseNative();
	for (int32 Step = 0; Step < 2000 && Native.PendingLogin; ++Step)
	{
		Lobby->TickServerData();
		FPlatformProcess::Sleep(0.005f);
	}

	Install.WriteState(TEXT("preparing"), 10);
	SetUp();
	Login();
	TestTrue(TEXT("Cancel ends the login without a word"), Lobby->CloseNative() && !Native.PendingLogin &&
		!Lobby->GetFolderWait() && Lobby->Phase == EAcLobbyPhase::Idle && Lobby->StatusMessage.IsEmpty());
	TestTrue(TEXT("and the folder stays first in line"), Install.IsWantedThere());
	Install.WriteReady();
	Tick();
	TestTrue(TEXT("ready later, nobody is sent in"), !Native.PendingLogin && !Native.ServerDataFetch && !Native.Session);

	Install.WriteState(TEXT("waiting"));
	SetUp();
	Login();
	Install.WriteState(TEXT("failed"), 0, TEXT("The disk is full."), TEXT("two"));
	TestTrue(TEXT("while another game's request is out"), Install.IsWantedThere());
	AddExpectedMessage(TEXT("game data folder could not be prepared"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 2, false);
	Tick();
	TestTrue(TEXT("a failure is told with its reason"), IsWaiting() && StateOf() == EAcFolderState::Failed &&
		Lobby->GetFolderWait()->Status.Reason == TEXT("The disk is full."));
	TestTrue(TEXT("Try Again asks again"), Lobby->RetryFolderWait() && StateOf() == EAcFolderState::Preparing && Install.IsWantedThere());
	Tick();
	TestTrue(TEXT("and that failure is old now"), StateOf() == EAcFolderState::Preparing);
	Install.TakeWanted();
	Tick();
	TestTrue(TEXT("also when another game's request took the place: it asks again"),
		StateOf() == EAcFolderState::Preparing && Install.IsWantedThere());
	TestFalse(TEXT("only a failure is tried again"), Lobby->RetryFolderWait());
	Lobby->Folders->Wait->LastSignSeconds -= 60.0;
	Tick();
	TestTrue(TEXT("with no Setup at work it says so"), StateOf() == EAcFolderState::Failed &&
		!Lobby->GetFolderWait()->Status.Reason.IsEmpty());
	Lobby->CancelFolderWait();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyFolderDialogTest, "Mattekar.UI.Lobby.FolderDialog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyFolderDialogTest::RunTest(const FString&)
{
	AcPreWorldScreenTests::ExpectNoPlayerFocus(*this);
	FAcConsoleVariableOverride Switch;
	const TOptional<float> PriorTextScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetTextScaleOverride(PriorTextScale);
		Switch.Restore();
	};
	struct FCase
	{
		const TCHAR* Name;
		const TCHAR* Screens;
		FVector2D View;
		float TextScale;
	};
	for (const FCase& Case : {FCase{TEXT("over the scene"), TEXT("1"), FVector2D(1920.0, 1080.0), 1.0f},
		FCase{TEXT("small, largest text"), TEXT("1"), FVector2D(1280.0, 720.0), 1.5f},
		FCase{TEXT("the old screens"), TEXT("0"), FVector2D(1280.0, 720.0), 1.5f}})
	{
		Switch.Apply(TEXT("ac.CharacterScreens"), Case.Screens);
		AcUiPresentation::SetTextScaleOverride(Case.TextScale);
		const auto Say = [&Case](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), Case.Name, What); };
		FHudLayoutTestViewport Viewport;
		UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
		const FString Store = FPaths::ProjectSavedDir() / TEXT("Automation") / FGuid::NewGuid().ToString();
		Lobby->InitializeForTests(Store);
		// The preview, which poses the states, is for an editor without the launcher.
		Lobby->PipeName.Reset();
		UAcLobbyScreen* Screen = CreateWidget<UAcLobbyScreen>(Viewport.World, UAcLobbyScreen::StaticClass());
		Screen->NativeOnInitialized();
		ON_SCOPE_EXIT
		{
			Screen->SetLobbyDomain(nullptr);
			static_cast<UWidget*>(Screen)->ReleaseSlateResources(true);
			IFileManager::Get().DeleteDirectory(*Store, false, true);
		};
		Screen->SetLobbyDomain(Lobby);
		FAcUiSlateTestHost Host(Screen->TakeWidget(), Case.View);
		const auto Show = [&]
		{
			for (int32 Frame = 0; Frame < 3; ++Frame)
			{
				Screen->PresentFolderWait(static_cast<float>(Case.View.X));
				if (Screen->bFocusPending)
				{
					Screen->bFocusPending = false;
					Screen->FocusPage();
				}
				Host.Prepass();
				Host.Paint(Case.View);
			}
		};
		const auto TextOf = [Screen](const TCHAR* Name)
		{
			return CastChecked<UTextBlock>(Screen->WidgetTree->FindWidget(Name))->GetText().ToString();
		};
		const auto CheckFits = [&]
		{
			const FSlateRect View(-0.5f, -0.5f, Case.View.X + 0.5f, Case.View.Y + 0.5f);
			for (const UWidget* Part : {static_cast<const UWidget*>(Screen->FolderWaitPanel.Get()),
				static_cast<const UWidget*>(Screen->FolderWaitTitle.Get()), static_cast<const UWidget*>(Screen->FolderWaitText.Get()),
				static_cast<const UWidget*>(Screen->FolderWaitClose.Get())})
			{
				const TSharedPtr<SWidget> Slate = Part->GetCachedWidget();
				const FSlateRect Rect = Slate ? FSlateRect(Slate->GetPaintSpaceGeometry().GetLayoutBoundingRect()) : FSlateRect();
				TestTrue(FString::Printf(TEXT("%s: %s is within the view (%s)"), Case.Name, *Part->GetName(), *Rect.ToString()),
					Rect.GetSize().X > 1.0f && FSlateRect::IsRectangleContained(View, Rect));
			}
			return Screen->FolderWaitPanel->GetCachedGeometry().GetLocalSize();
		};

		Lobby->PoseFolders(true, false);
		if (!TestNotNull(*Say(TEXT("a waiting login")), Lobby->GetFolderWait()))
		{
			return false;
		}
		Show();
		TestTrue(Say(TEXT("the dialog is up")), Screen->FolderWaitLayer->IsVisible() && Screen->FolderWaitProgress->IsVisible());
		TestEqual(Say(TEXT("it names the server")), TextOf(TEXT("LobbyWaitHeadingTitle")),
			TEXT("Preparing ") + Lobby->GetFolderWait()->ServerName);
		TestEqual(Say(TEXT("how far")), TextOf(TEXT("LobbyWaitPercent")), FString(TEXT("42%")));
		TestTrue(Say(TEXT("Cancel has the keyboard")), Screen->FolderWaitClose->HasKeyboardFocus());
		const FVector2D Working = CheckFits();
		TArray<FString> Notes;
		for (const TObjectPtr<UAcUiListRow>& Row : Screen->PlayRows)
		{
			if (Row->IsVisible())
			{
				Notes.Add(Row->GetNote().ToString());
			}
		}
		TestTrue(Say(TEXT("the list says it of each server")), Notes.Contains(TEXT("Preparing")) &&
			Notes.Contains(TEXT("Not prepared yet")) && Notes.Contains(TEXT("Couldn't be prepared")) && Notes.Contains(FString()));
		const EAcLobbyPage Page = Screen->GetPage();
		FAcUiSlateTestHost::PressKey(EKeys::PageDown);
		FAcUiSlateTestHost::PressKey(EKeys::Down);
		TestTrue(Say(TEXT("nothing behind it hears a key")), Screen->GetPage() == Page && Screen->FolderWaitClose->HasKeyboardFocus());
		FAcUiSlateTestHost::PressKey(EKeys::Escape);
		TestNull(*Say(TEXT("Escape is Cancel")), Lobby->GetFolderWait());
		Show();
		TestFalse(Say(TEXT("and the dialog goes")), Screen->FolderWaitLayer->IsVisible());

		Lobby->PoseFolders(true, true);
		Show();
		TestTrue(Say(TEXT("a failure names the server")), TextOf(TEXT("LobbyWaitHeadingTitle")).StartsWith(TEXT("Couldn't Prepare ")));
		TestTrue(Say(TEXT("and says why")), TextOf(TEXT("LobbyWaitText")).StartsWith(Lobby->GetFolderWait()->Status.Reason));
		TestTrue(Say(TEXT("Try Again has the keyboard")), Screen->FolderWaitRetry->HasKeyboardFocus());
		TestTrue(Say(TEXT("the dialog keeps its size")), CheckFits().Equals(Working, 1.0));
		FAcUiSlateTestHost::PressKey(EKeys::Left);
		TestTrue(Say(TEXT("the arrows lead to Close")), Screen->FolderWaitClose->HasKeyboardFocus());
		FAcUiSlateTestHost::PressKey(EKeys::Tab);
		TestTrue(Say(TEXT("and Tab back")), Screen->FolderWaitRetry->HasKeyboardFocus());
		FAcUiSlateTestHost::PressEnter();
		Show();
		TestTrue(Say(TEXT("Enter tries again")), Lobby->GetFolderWait() &&
			Lobby->GetFolderWait()->Status.State == EAcFolderState::Preparing && Screen->FolderWaitClose->HasKeyboardFocus());
		Lobby->CancelFolderWait();
		Show();
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
