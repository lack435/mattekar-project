#include "AcLobbyDirectory.h"
#include "AcLobbyDomain.h"
#include "AcLobbyLink.h"
#include "AcLobbyStore.h"
#include "AcLocalSettingsScope.h"
#include "AcNativeSessionTypes.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Util/AcExclusiveFileLockForTests.h"

THIRD_PARTY_INCLUDES_START
#include "ac_lobby_link.h"
THIRD_PARTY_INCLUDES_END

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	/** A folder of its own under Saved/Automation for one test, removed after it. */
	class FLobbyTestFolder
	{
	public:
		FLobbyTestFolder()
			: Path(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"),
				TEXT("Lobby-") + FGuid::NewGuid().ToString(EGuidFormats::Digits)))
		{
			IFileManager::Get().MakeDirectory(*Path, true);
		}
		~FLobbyTestFolder()
		{
			IFileManager::Get().DeleteDirectory(*Path, false, true);
		}
		const FString Path;
	};

	/** A host -> UE frame, as the host writes it (shared/include/ac_lobby_link.h), with an optional unknown field. */
	TArray<uint8> LobbyTestFrame(uint8 Kind, uint8 Key, const char* Value, bool bUnknownField = false)
	{
		TArray<uint8> Frame;
		Frame.SetNumZeroed(AC_LOBBY_MAX_BODY + 4u);
		AcLobbyWriter Writer;
		AcLobby_Begin(&Writer, Frame.GetData(), static_cast<uint32>(Frame.Num()), Kind);
		if (bUnknownField)
		{
			AcLobby_AddText(&Writer, 99u, "from a newer host");
		}
		if (Value)
		{
			AcLobby_AddText(&Writer, Key, Value);
		}
		Frame.SetNum(static_cast<int32>(AcLobby_Finish(&Writer)));
		return Frame;
	}

	const TCHAR* LobbyTestDirectory = TEXT(
		"<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
		"<ArrayOfServerItem>\n"
		"  <ServerItem>\n"
		"    <id>1</id><name>Alpha &amp; Omega</name><description>Fine &lt;PvE&gt;</description><emu>ACE</emu>\n"
		"    <server_host>alpha.example.org</server_host><server_port>9000</server_port><type>PvE</type>\n"
		"    <status>Stable</status><website_url>https://alpha.example.org</website_url>\n"
		"    <discord_url>javascript:alert(1)</discord_url>\n"
		"  </ServerItem>\n"
		"  <ServerItem>\n"
		"    <id>2</id><name>Beta</name><description></description><emu>GDL</emu>\n"
		"    <server_host>beta.example.org</server_host><server_port>9060</server_port><type>PvP</type>\n"
		"    <status>Stable</status><website_url>file:///c:/windows</website_url><discord_url>http://discord.gg/x</discord_url>\n"
		"  </ServerItem>\n"
		"  <ServerItem>\n"
		"    <id>3</id><name>Alpha again</name><description></description><emu>ACE</emu>\n"
		"    <server_host>ALPHA.example.org</server_host><server_port>9000</server_port><type></type>\n"
		"    <status></status><website_url></website_url><discord_url></discord_url>\n"
		"  </ServerItem>\n"
		"  <ServerItem>\n"
		"    <id>4</id><name>Unknown emulator</name><description></description><emu>XYZ</emu>\n"
		"    <server_host>gamma.example.org</server_host><server_port>9000</server_port><type></type>\n"
		"    <status></status><website_url></website_url><discord_url></discord_url>\n"
		"  </ServerItem>\n"
		"  <ServerItem>\n"
		"    <id>5</id><name>Bad port</name><description></description><emu>ACE</emu>\n"
		"    <server_host>delta.example.org</server_host><server_port>70000</server_port><type></type>\n"
		"    <status></status><website_url></website_url><discord_url></discord_url>\n"
		"  </ServerItem>\n"
		"  <ServerItem>\n"
		"    <id>6</id><name>Bad host</name><description></description><emu>GDLE</emu>\n"
		"    <server_host>evil host;rm</server_host><server_port>9000</server_port><type></type>\n"
		"    <status></status><website_url></website_url><discord_url></discord_url>\n"
		"  </ServerItem>\n"
		"</ArrayOfServerItem>\n");
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyDirectoryParseTest,
	"Mattekar.Lobby.Directory.ParseValidates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyDirectoryParseTest::RunTest(const FString& Parameters)
{
	TArray<FAcLobbyDirectoryEntry> Entries;
	FString Error;
	TestTrue(TEXT("a directory document parses"), AcLobbyDirectory::Parse(LobbyTestDirectory, Entries, Error));
	if (!TestEqual(TEXT("unknown emulators, bad endpoints and a repeated endpoint are dropped"), Entries.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("entities are decoded"), Entries[0].Name, FString(TEXT("Alpha & Omega")));
	TestEqual(TEXT("entities are decoded in the description"), Entries[0].Description, FString(TEXT("Fine <PvE>")));
	TestEqual(TEXT("an https website is offered"), Entries[0].WebsiteUrl, FString(TEXT("https://alpha.example.org")));
	TestTrue(TEXT("a javascript link is not"), Entries[0].DiscordUrl.IsEmpty());
	TestTrue(TEXT("GDL is GDLE"), Entries[1].Emulator == EAcLobbyEmulator::Gdle);
	TestEqual(TEXT("its port"), Entries[1].Port, 9060);
	TestTrue(TEXT("a file link is not offered"), Entries[1].WebsiteUrl.IsEmpty());
	TestEqual(TEXT("an http link is"), Entries[1].DiscordUrl, FString(TEXT("http://discord.gg/x")));

	const FAcLobbyServer Saved = AcLobbyDirectory::ToSavedServer(Entries[1]);
	TestTrue(TEXT("a saved copy gets its own id"), AcLobbyStore::IsValidId(Saved.Id));
	TestEqual(TEXT("and the entry's endpoint"), Saved.Host, Entries[1].Host);

	TestFalse(TEXT("a malformed document is refused"),
		AcLobbyDirectory::Parse(TEXT("<ArrayOfServerItem><ServerItem><name>x</ServerItem>"), Entries, Error));
	TestTrue(TEXT("and leaves no entries"), Entries.IsEmpty());
	TestFalse(TEXT("another document is refused"),
		AcLobbyDirectory::Parse(TEXT("<html><body>Not found</body></html>"), Entries, Error));
	TestFalse(TEXT("an empty body is refused"), AcLobbyDirectory::Parse(FString(), Entries, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyStoreRoundTripTest,
	"Mattekar.Lobby.Store.RoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyStoreRoundTripTest::RunTest(const FString& Parameters)
{
	const FLobbyTestFolder Folder;
	const FString Path = AcLobbyStore::StatePath(Folder.Path);
	FAcLobbyState Loaded;
	FString Diagnostic;
	TestTrue(TEXT("a missing file is an empty lobby"),
		AcLobbyStore::Load(Path, Loaded, Diagnostic) == EAcLobbyLoadResult::Loaded);
	TestTrue(TEXT("with nothing in it"), Loaded.Servers.IsEmpty() && Loaded.Accounts.IsEmpty());

	FAcLobbyState State;
	FAcLobbyServer Server;
	Server.Id = AcLobbyStore::NewId();
	Server.Name = TEXT("Local");
	Server.Host = TEXT("127.0.0.1");
	Server.Port = 9000;
	Server.Emulator = EAcLobbyEmulator::Gdle;
	Server.Description = TEXT("Mine \"quoted\"");
	Server.WebsiteUrl = TEXT("https://example.org/");
	Server.DatFolderId = TEXT("custom-drop");
	State.Servers.Add(Server);
	FAcLobbyAccount Account;
	Account.Id = AcLobbyStore::NewId();
	Account.Alias = TEXT("Main");
	Account.UserName = TEXT("tester");
	State.Accounts.Add(Account);
	FAcLobbyAccount Second = Account;
	Second.Id = AcLobbyStore::NewId();
	Second.Alias.Reset();
	State.Accounts.Add(Second);
	State.LastServerId = Server.Id;
	State.LastAccountId = Second.Id;
	State.bLoadDecal = true;
	State.bLoadRynthCore = true;
	TestTrue(TEXT("the lobby saves"), AcLobbyStore::Save(Path, State, Diagnostic));
	FString Written;
	FFileHelper::LoadFileToString(Written, *Path);
	TestFalse(TEXT("no password field is written"), Written.Contains(TEXT("password")));

	TestTrue(TEXT("and loads"), AcLobbyStore::Load(Path, Loaded, Diagnostic) == EAcLobbyLoadResult::Loaded);
	if (TestEqual(TEXT("its server"), Loaded.Servers.Num(), 1) && TestEqual(TEXT("both accounts, one user name"),
		Loaded.Accounts.Num(), 2))
	{
		TestEqual(TEXT("server id"), Loaded.Servers[0].Id, Server.Id);
		TestEqual(TEXT("host"), Loaded.Servers[0].Host, Server.Host);
		TestEqual(TEXT("port"), Loaded.Servers[0].Port, 9000);
		TestTrue(TEXT("emulator"), Loaded.Servers[0].Emulator == EAcLobbyEmulator::Gdle);
		TestEqual(TEXT("description"), Loaded.Servers[0].Description, Server.Description);
		TestEqual(TEXT("website"), Loaded.Servers[0].WebsiteUrl, Server.WebsiteUrl);
		TestEqual(TEXT("named DAT folder"), Loaded.Servers[0].DatFolderId, Server.DatFolderId);
		const FAcLobbyServer* Match = Loaded.FindServerAt(TEXT("127.0.0.1"), 9000);
		TestTrue(TEXT("launcher endpoint finds the saved mapping"), Match && Match->DatFolderId == Server.DatFolderId);
		TestEqual(TEXT("alias"), Loaded.Accounts[0].Alias, FString(TEXT("Main")));
		TestEqual(TEXT("the last account"), Loaded.LastAccountId, Second.Id);
		TestEqual(TEXT("the last server"), Loaded.LastServerId, Server.Id);
	}
	TestTrue(TEXT("Load Decal is kept"), Loaded.bLoadDecal);
	TestTrue(TEXT("Load RynthCore is kept"), Loaded.bLoadRynthCore);

	// Entries that do not validate are dropped, unknown fields are ignored, and the rest stays.
	FFileHelper::SaveStringToFile(FString::Printf(TEXT(
		"{\"version\":2,\"future\":true,\"servers\":["
		"{\"id\":\"%s\",\"name\":\"Ok\",\"host\":\"a.example.org\",\"port\":9000,\"emulator\":\"ACE\",\"new\":1},"
		"{\"id\":\"not-a-guid\",\"name\":\"Bad id\",\"host\":\"b.example.org\",\"port\":9000,\"emulator\":\"ACE\"},"
		"{\"id\":\"%s\",\"name\":\"Bad port\",\"host\":\"c.example.org\",\"port\":0,\"emulator\":\"ACE\"}],"
		"\"accounts\":[{\"id\":\"%s\",\"user_name\":\"\"}],\"last_server_id\":\"gone\"}"),
		*AcLobbyStore::NewId(), *AcLobbyStore::NewId(), *AcLobbyStore::NewId()), *Path);
	TestTrue(TEXT("a newer file loads"), AcLobbyStore::Load(Path, Loaded, Diagnostic) == EAcLobbyLoadResult::Loaded);
	TestEqual(TEXT("only its valid server"), Loaded.Servers.Num(), 1);
	TestTrue(TEXT("a server from an earlier lobby uses the default folder"),
		Loaded.Servers.Num() == 1 && Loaded.Servers[0].DatFolderId.IsEmpty());
	TestTrue(TEXT("an account without a user name is dropped"), Loaded.Accounts.IsEmpty());
	TestTrue(TEXT("a last server that is gone is forgotten"), Loaded.LastServerId.IsEmpty());
	TestFalse(TEXT("a file without Load Decal leaves it off"), Loaded.bLoadDecal);
	TestFalse(TEXT("a file without Load RynthCore leaves it off"), Loaded.bLoadRynthCore);

	FFileHelper::SaveStringToFile(TEXT("{ this is not json"), *Path);
	TestTrue(TEXT("a corrupt file reports"),
		AcLobbyStore::Load(Path, Loaded, Diagnostic) == EAcLobbyLoadResult::SetAside);
	TestTrue(TEXT("as an empty lobby"), Loaded.Servers.IsEmpty() && Loaded.Accounts.IsEmpty());
	TestTrue(TEXT("and is kept aside"), FPaths::FileExists(Path + TEXT(".unreadable")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyLinkDecodeTest,
	"Mattekar.Lobby.Link.Decode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyLinkDecodeTest::RunTest(const FString& Parameters)
{
	TArray<uint8> Stream = LobbyTestFrame(AC_LOBBY_HELLO, AC_LOBBY_FIELD_VERSION, "1", true);
	const TArray<uint8> Failed = LobbyTestFrame(AC_LOBBY_FAILED, AC_LOBBY_FIELD_TEXT, "The server refused the login.");
	// The FAILED frame arrives in two reads: the first ends inside its body.
	const int32 Split = 7;
	Stream.Append(Failed.GetData(), Split);
	TArray<FAcLobbyMessage> Messages;
	TestTrue(TEXT("a HELLO and part of a frame decode"), AcLobbyLinkCodec::TakeFrames(Stream, Messages));
	if (TestEqual(TEXT("one whole frame so far"), Messages.Num(), 1))
	{
		TestTrue(TEXT("HELLO"), Messages[0].Kind == EAcLobbyMessageKind::Hello);
		TestEqual(TEXT("its version, past an unknown field"), Messages[0].Version, 1u);
	}
	TestEqual(TEXT("the partial frame waits"), Stream.Num(), Split);
	Stream.Append(Failed.GetData() + Split, Failed.Num() - Split);
	Messages.Reset();
	TestTrue(TEXT("the rest arrives"), AcLobbyLinkCodec::TakeFrames(Stream, Messages));
	if (TestEqual(TEXT("the FAILED frame"), Messages.Num(), 1))
	{
		TestTrue(TEXT("FAILED"), Messages[0].Kind == EAcLobbyMessageKind::Failed);
		TestEqual(TEXT("its sentence"), Messages[0].Text, FString(TEXT("The server refused the login.")));
	}
	TestTrue(TEXT("nothing is left"), Stream.IsEmpty());

	TArray<uint8> Broken = LobbyTestFrame(AC_LOBBY_STATUS, AC_LOBBY_FIELD_TEXT, "Starting");
	Broken[6] = 0xFF; // the field's length now runs past the body
	TestFalse(TEXT("a malformed body breaks the link"), AcLobbyLinkCodec::TakeFrames(Broken, Messages));
	TArray<uint8> Oversized = {0xFF, 0xFF, 0x00, 0x00, AC_LOBBY_HELLO};
	TestFalse(TEXT("an oversized body breaks the link"), AcLobbyLinkCodec::TakeFrames(Oversized, Messages));

	FAcLobbyLoginRequest Request;
	Request.ServerName = TEXT("Local");
	Request.Host = TEXT("127.0.0.1");
	Request.Port = 9000;
	Request.Emulator = EAcLobbyEmulator::Gdle;
	Request.Account = TEXT("tester");
	Request.Password = TEXT("pa:ss");
	TArray<uint8> Login;
	TestTrue(TEXT("a login encodes"), AcLobbyLinkCodec::EncodeLogin(Request, Login));
	const uint32 Body = AcLobby_BodyLength(Login.GetData());
	TestEqual(TEXT("its prefix frames the whole body"), static_cast<int32>(Body) + 4, Login.Num());
	TestEqual(TEXT("as a LOGIN"), static_cast<int32>(AcLobby_Kind(Login.GetData() + 4, Body)),
		static_cast<int32>(AC_LOBBY_LOGIN));
	auto Field = [&Login, Body](uint8 Key)
	{
		const char* Value = nullptr;
		uint32 Length = 0u;
		return AcLobby_FindField(Login.GetData() + 4, Body, Key, &Value, &Length)
			? FString(FUTF8ToTCHAR(Value, static_cast<int32>(Length)).Length(), FUTF8ToTCHAR(Value, static_cast<int32>(Length)).Get())
			: FString();
	};
	TestEqual(TEXT("host"), Field(AC_LOBBY_FIELD_HOST), FString(TEXT("127.0.0.1")));
	TestEqual(TEXT("port"), Field(AC_LOBBY_FIELD_PORT), FString(TEXT("9000")));
	TestEqual(TEXT("emulator"), Field(AC_LOBBY_FIELD_EMULATOR), FString(TEXT("GDLE")));
	TestEqual(TEXT("account"), Field(AC_LOBBY_FIELD_ACCOUNT), FString(TEXT("tester")));
	TestEqual(TEXT("password"), Field(AC_LOBBY_FIELD_PASSWORD), FString(TEXT("pa:ss")));
	TestTrue(TEXT("no DECAL field unless Load Decal is on"), Field(AC_LOBBY_FIELD_DECAL).IsEmpty());
	Request.bLoadDecal = true;
	TArray<uint8> DecalLogin;
	TestTrue(TEXT("a login with Load Decal encodes"), AcLobbyLinkCodec::EncodeLogin(Request, DecalLogin));
	const char* DecalValue = nullptr;
	uint32 DecalLength = 0u;
	TestTrue(TEXT("its DECAL field asks for Decal"), AcLobby_FindField(DecalLogin.GetData() + 4,
		AcLobby_BodyLength(DecalLogin.GetData()), AC_LOBBY_FIELD_DECAL, &DecalValue, &DecalLength) &&
		DecalLength == 1u && DecalValue[0] == '1');

	TestTrue(TEXT("the host's pipe name is accepted"),
		AcLobbyLinkCodec::IsLobbyPipeName(TEXT("\\\\.\\pipe\\Mattekar.Lobby.4242")));
	TestFalse(TEXT("another pipe is not"), AcLobbyLinkCodec::IsLobbyPipeName(TEXT("\\\\.\\pipe\\Other.4242")));
	TestFalse(TEXT("nor a path"), AcLobbyLinkCodec::IsLobbyPipeName(TEXT("\\\\.\\pipe\\Mattekar.Lobby.1\\..\\x")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyDomainReadyTest,
	"Mattekar.Lobby.Domain.ReadySetsAccountScope",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyDomainReadyTest::RunTest(const FString& Parameters)
{
	const FLobbyTestFolder Folder;
	const FString Previous = FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_ACCOUNT_SCOPE"));
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Lobby->InitializeForTests(Folder.Path);
	TestFalse(TEXT("the bridge waits for a login"), Lobby->AllowsBridgeConnect());

	FAcLobbyMessage Hello;
	Hello.Kind = EAcLobbyMessageKind::Hello;
	Hello.Version = AC_LOBBY_LINK_VERSION;
	Lobby->HandleMessageForTests(Hello);
	TestTrue(TEXT("HELLO readies the lobby"), Lobby->GetPhase() == EAcLobbyPhase::Idle);

	int32 ScopeChanges = 0;
	const FDelegateHandle Handle = AcLocalSettingsScope::OnAccountScopeChanged().AddLambda(
		[&ScopeChanges]() { ++ScopeChanges; });
	FAcLobbyMessage Ready;
	Ready.Kind = EAcLobbyMessageKind::Ready;
	Ready.AccountScope = TEXT("v1-00000000a70f1054");
	Lobby->HandleMessageForTests(Ready);
	AcLocalSettingsScope::OnAccountScopeChanged().Remove(Handle);
	TestEqual(TEXT("READY sets the account scope"), AcLocalSettingsScope::ResolveAccountScope().Token,
		FString(TEXT("v1-00000000a70f1054")));
	TestEqual(TEXT("and tells the stores"), ScopeChanges, 1);
	TestTrue(TEXT("the bridge may connect"), Lobby->AllowsBridgeConnect());

	FAcLobbyMessage Failed;
	Failed.Kind = EAcLobbyMessageKind::Failed;
	Failed.Text = TEXT("The server refused the login.");
	Lobby->HandleMessageForTests(Failed);
	TestTrue(TEXT("FAILED returns to the lobby"), Lobby->GetPhase() == EAcLobbyPhase::Idle);
	TestTrue(TEXT("with its sentence as an error"), Lobby->GetStatusTone() == EAcUiTone::Negative &&
		Lobby->GetStatusText().ToString() == Failed.Text);
	TestFalse(TEXT("and the bridge waits again"), Lobby->AllowsBridgeConnect());

	AddExpectedMessagePlain(TEXT("Lobby: the host"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
	FAcLobbyMessage OldHost = Hello;
	OldHost.Version = AC_LOBBY_LINK_VERSION + 1u;
	Lobby->HandleMessageForTests(OldHost);
	TestTrue(TEXT("another link version cannot log in"), Lobby->GetPhase() == EAcLobbyPhase::HostLost);

	FPlatformMisc::SetEnvironmentVar(TEXT("MATTEKAR_ACCOUNT_SCOPE"), *Previous);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyDomainSaveFailureTest,
	"Mattekar.Lobby.Domain.FailedSaveChangesNothing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyDomainSaveFailureTest::RunTest(const FString& Parameters)
{
	// A store folder under a regular file: every write of lobby.json fails.
	const FLobbyTestFolder Folder;
	const FString Blocker = FPaths::Combine(Folder.Path, TEXT("not-a-folder"));
	FFileHelper::SaveStringToFile(TEXT("x"), *Blocker);
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	AddExpectedMessagePlain(TEXT("Lobby:"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
	Lobby->InitializeForTests(FPaths::Combine(Blocker, TEXT("Login")));

	FAcLobbyServer Server;
	Server.Name = TEXT("Unsaved");
	Server.Host = TEXT("example.org");
	Server.Port = 9000;
	FText Error;
	TestTrue(TEXT("an unsaved server is not reported added"), Lobby->SaveServer(Server, Error).IsEmpty());
	TestFalse(TEXT("the player is told why"), Error.IsEmpty());
	TestEqual(TEXT("and the lobby is as it was"), Lobby->GetState().Servers.Num(), 0);
	TestFalse(TEXT("an unsaved Load Decal is not reported saved"), Lobby->SetLoadDecal(true));
	TestFalse(TEXT("and stays off"), Lobby->IsLoadDecalChosen());
	TestFalse(TEXT("an unsaved Load RynthCore is not reported saved"), Lobby->SetLoadRynthCore(true));
	TestFalse(TEXT("Load RynthCore stays off"), Lobby->GetState().bLoadRynthCore);
	TestFalse(TEXT("the player is told why"), Lobby->GetStatusText().IsEmpty());
	return true;
}

#if PLATFORM_WINDOWS
// #9059: a lobby.json that exists but cannot be read (antivirus holding it, another account's ACL) must never
// be taken for an empty lobby and then saved over, wiping the player's servers and accounts.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyDomainUnreadableStoreTest,
	"Mattekar.Lobby.Domain.UnreadableStoreIsNotOverwritten",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyDomainUnreadableStoreTest::RunTest(const FString& Parameters)
{
	const FLobbyTestFolder Folder;
	const FString Path = AcLobbyStore::StatePath(Folder.Path);
	FAcLobbyState Saved;
	FAcLobbyServer Server;
	Server.Id = AcLobbyStore::NewId();
	Server.Name = TEXT("Kept");
	Server.Host = TEXT("kept.example.org");
	Server.Port = 9000;
	Saved.Servers.Add(Server);
	FString Diagnostic;
	TestTrue(TEXT("the player's lobby is saved"), AcLobbyStore::Save(Path, Saved, Diagnostic));
	FString Before;
	FFileHelper::LoadFileToString(Before, *Path);

	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	{
		const FAcExclusiveFileLockForTests Lock(Path);
		if (!TestTrue(TEXT("lobby.json is held"), Lock.IsLocked()))
		{
			return false;
		}
		FAcLobbyState Loaded;
		TestTrue(TEXT("a held file is unreadable, not empty"),
			AcLobbyStore::Load(Path, Loaded, Diagnostic) == EAcLobbyLoadResult::Unreadable);
		AddExpectedMessagePlain(TEXT("Lobby:"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
		Lobby->InitializeForTests(Folder.Path);
	}

	// The lock is gone; an edit now must still not publish the empty state the domain was left with.
	FAcLobbyServer Added;
	Added.Name = TEXT("New");
	Added.Host = TEXT("new.example.org");
	Added.Port = 9000;
	FText Error;
	TestTrue(TEXT("the edit is refused"), Lobby->SaveServer(Added, Error).IsEmpty());
	TestFalse(TEXT("the player is told why"), Error.IsEmpty());
	TestFalse(TEXT("Load Decal is not saved either"), Lobby->SetLoadDecal(true));
	FString After;
	FFileHelper::LoadFileToString(After, *Path);
	TestEqual(TEXT("lobby.json is untouched"), After, Before);
	FAcLobbyState Reloaded;
	AcLobbyStore::Load(Path, Reloaded, Diagnostic);
	TestTrue(TEXT("and still holds the saved server"),
		Reloaded.Servers.Num() == 1 && Reloaded.Servers[0].Id == Server.Id);
	return true;
}
#endif

// #8020: a DAT folder with no prepared content offers Prepare now; Setup's exit decides what follows: Play once it
// prepared the folder, the offer again when it did not. The game never prepares content itself.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyDomainPrepareDatFolderTest,
	"Mattekar.Lobby.Domain.PrepareDatFolderHandsOffToSetup",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyDomainPrepareDatFolderTest::RunTest(const FString& Parameters)
{
	const FLobbyTestFolder Folder;
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Lobby->InitializeForTests(Folder.Path);
	FAcLobbyMessage Hello;
	Hello.Kind = EAcLobbyMessageKind::Hello;
	Hello.Version = AC_LOBBY_LINK_VERSION;
	Lobby->HandleMessageForTests(Hello);
	TestFalse(TEXT("nothing to prepare at first"), Lobby->CanPrepareDatFolder());

	const FString Dat = FPaths::Combine(Folder.Path, TEXT("DarkDestiny"));
	Lobby->OfferPrepareDatFolderForTests(Dat);
	TestTrue(TEXT("a folder with no prepared content offers Prepare now"), Lobby->CanPrepareDatFolder());
	TestTrue(TEXT("and says so"), Lobby->GetStatusText().ToString().Contains(TEXT("Prepare Now")));
	TestFalse(TEXT("an editor has no installed Setup to hand it to"), Lobby->PrepareDatFolder());

	Lobby->FinishPrepareDatFolderForTests(Dat, false);
	TestTrue(TEXT("a cancelled or failed Setup offers it again"), Lobby->CanPrepareDatFolder());
	TestTrue(TEXT("as a problem"), Lobby->GetStatusTone() == EAcUiTone::Negative);

	Lobby->FinishPrepareDatFolderForTests(Dat, true);
	TestFalse(TEXT("a prepared folder offers nothing more"), Lobby->CanPrepareDatFolder());
	TestTrue(TEXT("and says Play is ready"), Lobby->GetStatusTone() == EAcUiTone::Positive &&
		Lobby->GetStatusText().ToString().Contains(TEXT("Press Play")));
	return true;
}

// #8201: the lobby names a newer release the player chose to skip at the launch-time prompt, so they know why they
// are behind; a skip they have since updated past, or a damaged record, shows nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyDomainSkippedUpdateTest,
	"Mattekar.Lobby.Domain.SkippedUpdateLine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyDomainSkippedUpdateTest::RunTest(const FString& Parameters)
{
	const FString Installed = TEXT("2026.12.13.3");
	const auto Skipped = [&Installed](const FString& Json)
	{
		return UAcLobbyDomain::FindSkippedUpdateVersionForTests(Json, Installed);
	};
	TestEqual(TEXT("a newer skipped release is named"),
		Skipped(TEXT("{\"checks\": true, \"skipped_version\": \"2026.12.13.10\"}")), FString(TEXT("2026.12.13.10")));
	TestEqual(TEXT("no skip"), Skipped(TEXT("{\"skipped_version\": null}")), FString());
	TestEqual(TEXT("a skip the install has passed"), Skipped(TEXT("{\"skipped_version\": \"2026.12.13.3\"}")), FString());
	TestEqual(TEXT("an older skip"), Skipped(TEXT("{\"skipped_version\": \"2026.12.1.9\"}")), FString());
	TestEqual(TEXT("not a version"), Skipped(TEXT("{\"skipped_version\": \"latest\"}")), FString());
	TestEqual(TEXT("damaged update.json"), Skipped(TEXT("{\"skipped_version\": ")), FString());

	const FLobbyTestFolder Folder;
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Lobby->InitializeForTests(Folder.Path);
	TestFalse(TEXT("an editor has no installed Setup to check for updates"), Lobby->CanCheckForUpdates());
	TestTrue(TEXT("and names no skip"), Lobby->GetSkippedUpdateVersion().IsEmpty());
	return true;
}

// #10007: ac.Native.Login accepts an optional emulator type for unsaved servers, uses a status-checked GDL type when
// known, logs where the type came from, and hints about GDLE when an unsaved default-ACE login times out.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyDeveloperLoginEmulatorTest,
	"Mattekar.Lobby.Domain.DeveloperLoginEmulator",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyDeveloperLoginEmulatorTest::RunTest(const FString& Parameters)
{
	UAcLobbyDomain::FAcDeveloperLoginArgs Parsed;
	TestTrue(TEXT("empty args parse"), UAcLobbyDomain::ParseDeveloperLoginArgs({}, Parsed));
	TestTrue(TEXT("empty args have no profile"), Parsed.Profile.IsEmpty());
	TestFalse(TEXT("empty args do not enter"), Parsed.bEnterCharacter);
	TestFalse(TEXT("empty args have no explicit emulator"), Parsed.ExplicitEmulator.IsSet());

	TestTrue(TEXT("profile + enter + gdle"),
		UAcLobbyDomain::ParseDeveloperLoginArgs({TEXT("gdle1"), TEXT("enter"), TEXT("gdle")}, Parsed));
	TestEqual(TEXT("profile kept"), Parsed.Profile, FString(TEXT("gdle1")));
	TestTrue(TEXT("enter kept"), Parsed.bEnterCharacter);
	TestTrue(TEXT("gdle parsed"), Parsed.ExplicitEmulator.IsSet() && Parsed.ExplicitEmulator.GetValue() == EAcLobbyEmulator::Gdle);

	TestTrue(TEXT("profile + GDL uppercase"),
		UAcLobbyDomain::ParseDeveloperLoginArgs({TEXT("gdle1"), TEXT("GDL")}, Parsed));
	TestEqual(TEXT("profile kept without enter"), Parsed.Profile, FString(TEXT("gdle1")));
	TestFalse(TEXT("enter false"), Parsed.bEnterCharacter);
	TestTrue(TEXT("GDL parsed as GDLE"), Parsed.ExplicitEmulator.IsSet() && Parsed.ExplicitEmulator.GetValue() == EAcLobbyEmulator::Gdle);

	TestTrue(TEXT("enter + ace without profile"),
		UAcLobbyDomain::ParseDeveloperLoginArgs({TEXT("enter"), TEXT("ace")}, Parsed));
	TestTrue(TEXT("no profile"), Parsed.Profile.IsEmpty());
	TestTrue(TEXT("enter true"), Parsed.bEnterCharacter);
	TestTrue(TEXT("ace parsed"), Parsed.ExplicitEmulator.IsSet() && Parsed.ExplicitEmulator.GetValue() == EAcLobbyEmulator::Ace);

	TestTrue(TEXT("bare gdle uses active profile with GDLE"),
		UAcLobbyDomain::ParseDeveloperLoginArgs({TEXT("gdle")}, Parsed));
	TestTrue(TEXT("bare gdle leaves profile empty"), Parsed.Profile.IsEmpty());
	TestFalse(TEXT("bare gdle does not enter"), Parsed.bEnterCharacter);
	TestTrue(TEXT("bare gdle sets GDLE"), Parsed.ExplicitEmulator.IsSet() && Parsed.ExplicitEmulator.GetValue() == EAcLobbyEmulator::Gdle);

	TestTrue(TEXT("profile literally named gdle with enter stays a profile"),
		UAcLobbyDomain::ParseDeveloperLoginArgs({TEXT("gdle"), TEXT("enter")}, Parsed));
	TestEqual(TEXT("profile named gdle preserved"), Parsed.Profile, FString(TEXT("gdle")));
	TestTrue(TEXT("enter preserved"), Parsed.bEnterCharacter);
	TestFalse(TEXT("no explicit emulator"), Parsed.ExplicitEmulator.IsSet());

	TestFalse(TEXT("extra trailing arg refused"),
		UAcLobbyDomain::ParseDeveloperLoginArgs({TEXT("gdle1"), TEXT("enter"), TEXT("bogus")}, Parsed));
	TestFalse(TEXT("two profiles refused"),
		UAcLobbyDomain::ParseDeveloperLoginArgs({TEXT("a"), TEXT("b"), TEXT("gdle")}, Parsed));

	FAcLobbyServer SavedGdle;
	SavedGdle.Emulator = EAcLobbyEmulator::Gdle;
	FAcLobbyServer SavedAce;
	SavedAce.Emulator = EAcLobbyEmulator::Ace;

	const auto ExplicitOverSaved = UAcLobbyDomain::ResolveDeveloperLoginEmulator(EAcLobbyEmulator::Ace, &SavedGdle, true);
	TestEqual(TEXT("explicit argument wins over saved server"), ExplicitOverSaved.Emulator, EAcLobbyEmulator::Ace);
	TestFalse(TEXT("explicit is not unsaved default"), ExplicitOverSaved.bUnsavedDefaultAce);
	TestTrue(TEXT("explicit source named"), FString(ExplicitOverSaved.Source).Contains(TEXT("explicit")));

	const auto Saved = UAcLobbyDomain::ResolveDeveloperLoginEmulator(TOptional<EAcLobbyEmulator>(), &SavedGdle, false);
	TestEqual(TEXT("saved lobby entry used"), Saved.Emulator, EAcLobbyEmulator::Gdle);
	TestFalse(TEXT("saved entry is not unsaved default"), Saved.bUnsavedDefaultAce);
	TestTrue(TEXT("saved source named"), FString(Saved.Source).Contains(TEXT("saved")));

	const auto SavedAceRes = UAcLobbyDomain::ResolveDeveloperLoginEmulator(TOptional<EAcLobbyEmulator>(), &SavedAce, true);
	TestEqual(TEXT("saved ACE beats status check"), SavedAceRes.Emulator, EAcLobbyEmulator::Ace);

	const auto StatusGdl = UAcLobbyDomain::ResolveDeveloperLoginEmulator(TOptional<EAcLobbyEmulator>(), nullptr, true);
	TestEqual(TEXT("status check picks GDLE for unsaved server"), StatusGdl.Emulator, EAcLobbyEmulator::Gdle);
	TestFalse(TEXT("status check GDLE is not unsaved default ACE"), StatusGdl.bUnsavedDefaultAce);
	TestTrue(TEXT("status source named"), FString(StatusGdl.Source).Contains(TEXT("status")));

	const auto UnsavedFallback = UAcLobbyDomain::ResolveDeveloperLoginEmulator(TOptional<EAcLobbyEmulator>(), nullptr, false);
	TestEqual(TEXT("unsaved unknown defaults to ACE"), UnsavedFallback.Emulator, EAcLobbyEmulator::Ace);
	TestTrue(TEXT("unsaved fallback flagged for timeout hint"), UnsavedFallback.bUnsavedDefaultAce);
	TestTrue(TEXT("unsaved source named"), FString(UnsavedFallback.Source).Contains(TEXT("not saved")));

	const FString NoReplyHint(UAcLobbyDomain::DescribeUnsavedLoginTimeoutHint(
		true, true, EAcNativeSessionError::NoServerResponse));
	TestTrue(TEXT("error 12 on unsaved default-ACE mentions GDLE"), NoReplyHint.Contains(TEXT("GDLE")));
	const FString LoginTimeoutHint(UAcLobbyDomain::DescribeUnsavedLoginTimeoutHint(
		true, true, EAcNativeSessionError::LoginTimeout));
	TestTrue(TEXT("login timeout on unsaved default-ACE mentions GDLE"), LoginTimeoutHint.Contains(TEXT("GDLE")));
	TestTrue(TEXT("saved server error 12 stays quiet"),
		FString(UAcLobbyDomain::DescribeUnsavedLoginTimeoutHint(true, false, EAcNativeSessionError::NoServerResponse)).IsEmpty());
	TestTrue(TEXT("auth error on unsaved server stays quiet"),
		FString(UAcLobbyDomain::DescribeUnsavedLoginTimeoutHint(true, true, EAcNativeSessionError::Authentication)).IsEmpty());
	TestTrue(TEXT("clean close stays quiet"),
		FString(UAcLobbyDomain::DescribeUnsavedLoginTimeoutHint(false, true, EAcNativeSessionError::NoServerResponse)).IsEmpty());
	return true;
}

#endif
