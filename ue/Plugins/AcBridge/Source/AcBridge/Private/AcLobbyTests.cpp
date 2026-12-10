#include "AcLobbyDirectory.h"
#include "AcLobbyDomain.h"
#include "AcLobbyLink.h"
#include "AcLobbyStore.h"
#include "AcLocalSettingsScope.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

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
	TestTrue(TEXT("a missing file is an empty lobby"), AcLobbyStore::Load(Path, Loaded, Diagnostic));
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

	TestTrue(TEXT("and loads"), AcLobbyStore::Load(Path, Loaded, Diagnostic));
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
	TestTrue(TEXT("a newer file loads"), AcLobbyStore::Load(Path, Loaded, Diagnostic));
	TestEqual(TEXT("only its valid server"), Loaded.Servers.Num(), 1);
	TestTrue(TEXT("a server from an earlier lobby uses the default folder"),
		Loaded.Servers.Num() == 1 && Loaded.Servers[0].DatFolderId.IsEmpty());
	TestTrue(TEXT("an account without a user name is dropped"), Loaded.Accounts.IsEmpty());
	TestTrue(TEXT("a last server that is gone is forgotten"), Loaded.LastServerId.IsEmpty());
	TestFalse(TEXT("a file without Load Decal leaves it off"), Loaded.bLoadDecal);
	TestFalse(TEXT("a file without Load RynthCore leaves it off"), Loaded.bLoadRynthCore);

	FFileHelper::SaveStringToFile(TEXT("{ this is not json"), *Path);
	TestFalse(TEXT("a corrupt file reports"), AcLobbyStore::Load(Path, Loaded, Diagnostic));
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

#endif
