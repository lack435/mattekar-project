#if WITH_DEV_AUTOMATION_TESTS
#include "AcLobbyDomain.h"
#include "AcLobbyNativeServerData.h"
#include "AcLobbyNativeSession.h"
#include "AcServerDataTestWorld.h"

#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"

// Written and signed by tools/server_data_list.py with a key made for these tests.
static const TCHAR* const LobbyServerDataTestKey = TEXT("MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEX4q1GnH7VnBMK7DFg0Dpm/mrlstWqLH5vSCSTQ1VULuxfJsv5W62W9VRh9Hdhy3Em1MXwUyf7yKz2zb1i5N8BQ==");
static const ANSICHAR LobbyServerDataOlderList[] =
	"MATTEKAR-SERVER-DATA 1\n"
	"NUMBER 6\n"
	"DATE 2026-12-27\n"
	"SERVER play.example.org:9000 https://old.example.org/x\n"
	"SIG MEUCIHWqBrxRP+Qith0mIrwKnLX/9/KzWcCFoSLfUB3RiMn0AiEAqYDaaFxEB46sJCevy6jxfc3eBoo01dKc927tJp1JJrc=\n";
static const ANSICHAR LobbyServerDataList[] =
	"MATTEKAR-SERVER-DATA 1\n"
	"NUMBER 7\n"
	"DATE 2026-12-28\n"
	"SERVER play.example.org:9000 https://data.example.org/overlay\n"
	"SERVER second.example:9010 https://two.example/x\n"
	"SIG MEQCIFkP+kzwm0HhqFgPHlxxweZ6wLYXsD50bu23mq/JRvxmAiBfETKXGTcX3GirUG/5/78XeIN+larWtCIweYd0ZY6aqg==\n";
static const ANSICHAR LobbyServerDataEmptyList[] =
	"MATTEKAR-SERVER-DATA 1\n"
	"NUMBER 8\n"
	"DATE 2026-12-29\n"
	"SIG MEUCIQDQ2HLyr2QwJsLJmuNNyoojZ49fNV07f30nz0Bzu9vrVQIgF5GFawWLYfafTW3z690P/VzOi7OiUkR5Y/XHzEX0Vkw=\n";

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyServerDataSourceTest, "Mattekar.Lobby.ServerData.ListInUse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyServerDataSourceTest::RunTest(const FString&)
{
	FAcLobbyServerDataSource Source;
	Source.PublicKey = LobbyServerDataTestKey;
	const auto Accepts = [&Source](const ANSICHAR* Text)
	{
		return Source.Accept(MakeArrayView(reinterpret_cast<const uint8*>(Text), FCStringAnsi::Strlen(Text)));
	};
	const auto Finds = [&Source] { return Source.Find(TEXT("play.example.org"), 9000); };
	TestTrue(TEXT("a list"), Accepts(LobbyServerDataList) && Finds());
	TestFalse(TEXT("an older one does not replace it"), Accepts(LobbyServerDataOlderList));
	TestFalse(TEXT("nor a bad one"), Accepts("<html>404</html>"));
	TestTrue(TEXT("it stays"), Finds() && Finds()->BaseUrl == TEXT("https://data.example.org/overlay"));
	TestTrue(TEXT("a newer one takes every server away"), Accepts(LobbyServerDataEmptyList) && !Finds());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyServerDataDefaultTest, "Mattekar.Lobby.ServerData.OnForTestOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyServerDataDefaultTest::RunTest(const FString&)
{
	const TCHAR* const Name = TEXT("Mattekar.Test.ServerData");
	for (const TCHAR* Channel : {TEXT("test"), TEXT("beta"), TEXT("stable")})
	{
		IConsoleVariable* Fresh = IConsoleManager::Get().RegisterConsoleVariable(Name, 0, TEXT("test only"), ECVF_Default);
		AcLobbyServerData::ApplyChannelDefault(*Fresh, Channel);
		TestEqual(Channel, Fresh->GetInt() != 0, FCString::Strcmp(Channel, TEXT("test")) == 0);
		IConsoleManager::Get().UnregisterConsoleObject(Name, false);
	}
	return true;
}

// Setup carries the saved passwords along when it moves an install (LoginCredentials.PrefixFor in wizard/, whose test
// pins the same value), so both must make the same name from the install's folder.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyCredentialNameTest, "Mattekar.Lobby.Credentials.NameFollowsTheInstallFolder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyCredentialNameTest::RunTest(const FString&)
{
	const TCHAR* const RootName = TEXT("MATTEKAR_INSTALL_ROOT");
	const FString PreviousRoot = FPlatformMisc::GetEnvironmentVariable(RootName);
	FPlatformMisc::SetEnvironmentVar(RootName, TEXT("D:\\Games\\Mattekar-Beta"));
	ON_SCOPE_EXIT { FPlatformMisc::SetEnvironmentVar(RootName, *PreviousRoot); };
	TestEqual(TEXT("a chosen folder's name"), AcLobbyCredentials::TargetName(TEXT("account-1")),
		FString(TEXT("Mattekar/Login/16ABA7C7F0B07176DBA35CB16C7B4F404F381B11/account-1")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyServerDataLoginTest, "Mattekar.Lobby.ServerData.Login",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyServerDataLoginTest::RunTest(const FString&)
{
	FAcServerDataTestWorld World;
	const TCHAR* const RootName = TEXT("MATTEKAR_INSTALL_ROOT");
	const FString PreviousRoot = FPlatformMisc::GetEnvironmentVariable(RootName);
	FPlatformMisc::SetEnvironmentVar(RootName, *World.Root);
	ON_SCOPE_EXIT { FPlatformMisc::SetEnvironmentVar(RootName, *PreviousRoot); };

	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Lobby->InitializeForTests(World.Root / TEXT("lobby"));
	Lobby->Native = MakeShared<FAcNativeLobbySession>();
	FAcNativeLobbySession& Native = *Lobby->Native;
	ON_SCOPE_EXIT { Lobby->Native.Reset(); };
	Native.ServerDataTransport = World.Web;
	Native.ServerDataSource = MakeShared<FAcLobbyServerDataSource>();
	Native.ServerDataSource->List.Number = 1;
	Native.ServerDataSource->List.Servers.Add({TEXT("127.0.0.1"), 9, TEXT("web:")});
	const auto Play = [Lobby, &Native, &World](uint16 Port)
	{
		Native.PendingLogin = MakeUnique<FAcNativeLogin>();
		Native.PendingLogin->Host = Lobby->LoginServerHost = TEXT("127.0.0.1");
		Native.PendingLogin->Port = Port;
		Lobby->LoginServerPort = Port;
		Native.PendingLogin->Account = TEXT("nobody");
		Native.PendingLogin->Password = TEXT("nothing");
		Native.PendingLogin->DatDirectory = World.Plan.DatDirectory;
		Lobby->Phase = EAcLobbyPhase::LoggingIn;
		return Lobby->BeginServerDataFetch();
	};
	const auto Settle = [Lobby, &Native]
	{
		for (int32 Tick = 0; Tick < 2000 && Native.PendingLogin; ++Tick)
		{
			Lobby->TickServerData();
			FPlatformProcess::Sleep(0.005f);
		}
	};
	TestFalse(TEXT("another server is not fetched for"), Play(10));
	{
		IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
		const FString Folder = World.Root / TEXT("cache/dat-overlay/127.0.0.1_10");
		const FString Lock = Folder / TEXT("server-records.lock");
		Files.CreateDirectoryTree(*Folder);
		TUniquePtr<IFileHandle> Change(Files.OpenWrite(*Lock));
		TestTrue(TEXT("it stops while another Mattekar changes the server's set"), !Lobby->BeginNativeSession() &&
			!Native.Session && Lobby->Phase == EAcLobbyPhase::Idle && Lobby->StatusTone == EAcUiTone::Negative);
		Change.Reset();
		Play(10);
		TestTrue(TEXT("else it plays"), Lobby->BeginNativeSession() && Native.Session);
		Change.Reset(Files.OpenWrite(*Lock));
		TestFalse(TEXT("and nobody changes the set meanwhile"), Change.IsValid());
		Native.Session.Reset();
		Native.ServerDataInUse.Reset();
	}

	World.Web->bDown = true;
	TestTrue(TEXT("a listed one is"), Play(9));
	Settle();
	TestTrue(TEXT("no answer and no set: the login stops"), Lobby->Phase == EAcLobbyPhase::Idle && !Native.Session &&
		!Lobby->StatusMessage.Headline.IsEmpty() && Lobby->StatusTone == EAcUiTone::Negative);
	TestEqual(TEXT("an unsaved server cannot be tried again by its button"), Lobby->StatusMessage.Action, EAcLobbyStatusAction::None);
	FAcLobbyServer& Saved = Lobby->State.Servers.AddDefaulted_GetRef();
	Saved.Id = TEXT("saved");
	Saved.Host = TEXT("127.0.0.1");
	Saved.Port = 9;
	Play(9);
	Settle();
	TestEqual(TEXT("a saved one can"), Lobby->StatusMessage.Action, EAcLobbyStatusAction::TryAgain);

	World.Web->bDown = false;
	World.Web->Publish(FAcServerDataTestWorld::MakeRecords(1));
	World.Web->bHangs = true;
	Play(9);
	Lobby->TickServerData();
	TestTrue(TEXT("the player sees it checking"), Lobby->StatusMessage == AcLobbyServerData::DescribeProgress({}));
	TestTrue(TEXT("Cancel is taken"), Lobby->CloseNative() && Lobby->Phase == EAcLobbyPhase::ClientEnding);
	Settle();
	TestTrue(TEXT("and ends the login without a word"), Lobby->Phase == EAcLobbyPhase::Idle && Lobby->StatusMessage.IsEmpty());

	World.Web->bHangs = false;
	Play(9);
	Settle();
	TestTrue(TEXT("whole, the session starts and holds the folder"), Native.Session && Native.ServerDataInUse &&
		Lobby->Phase == EAcLobbyPhase::LoggingIn);
	TestTrue(TEXT("the set is in the folder the session reads"), IFileManager::Get().FileExists(
		*(World.Root / TEXT("cache/dat-overlay/127.0.0.1_9/server-records"))));
	if (Native.Session)
	{
		Native.Session->RequestQuitClose();
	}
	return true;
}

#endif
