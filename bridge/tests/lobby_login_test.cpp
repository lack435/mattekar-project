// The lobby login (ADR 0054): which launches are lobby launches, the checks a login request
// passes, the client arguments it becomes, and the lobby link's frame round trip.
#include "../tools/lobby_login.h"
#include "../tools/retail_dat_directory.h"
#include "ac_lobby_link.h"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include <shellapi.h>

#pragma comment(lib, "shell32.lib")

// What the client's CommandLineToArgvW sees for an argument string.
static std::vector<std::wstring> Tokens(const std::wstring& Line) {
	int Count = 0;
	const std::wstring WithExe = L"acclient.exe " + Line;
	wchar_t** Arguments = CommandLineToArgvW(WithExe.c_str(), &Count);
	std::vector<std::wstring> Out;
	for (int Index = 1; Index < Count; ++Index) {
		Out.emplace_back(Arguments[Index]);
	}
	LocalFree(Arguments);
	return Out;
}

static lobby_login::Request AceRequest() {
	lobby_login::Request Request;
	Request.Host = L"play.example.org";
	Request.Port = L"9000";
	Request.Emulator = L"ACE";
	Request.Account = L"tester";
	Request.Password = L"pa ss\"wo\\rd\\";
	return Request;
}

static std::wstring Check(const lobby_login::Request& Request) {
	lobby_login::Login Login;
	return lobby_login::Validate(Request, Login);
}

static void TestLauncherDetection() {
	using lobby_login::HasLauncherLogin;
	assert(!HasLauncherLogin({}));
	assert(!HasLauncherLogin({L"-nomods"}));
	assert(HasLauncherLogin({L"-a", L"acct", L"-v", L"pw", L"-h", L"host:9000"}));
	assert(HasLauncherLogin({L"-H", L"host"}));
	assert(HasLauncherLogin({L"-rodat", L"off", L"-a", L"acct"}));
	// A trailing -a with no value is still a launcher's (broken) login, not a lobby launch.
	assert(HasLauncherLogin({L"-a"}));
	// An option's value is the client's: a -user named "-a" does not make a login.
	assert(!HasLauncherLogin({L"-user", L"-a"}));
}

// #3778: a launcher's GDLE login gives the same identity as its ACE shape and as a lobby login,
// and never carries the password.
static void TestLauncherIdentity() {
	using lobby_login::ReadLauncherIdentity;
	const lobby_login::LauncherIdentity Ace = ReadLauncherIdentity(
		{L"-a", L"acct", L"-v", L"pw", L"-h", L"host:9050", L"-user", L"Hero"});
	assert(Ace.Account == L"acct" && Ace.Endpoint == L"host:9050" && Ace.Character == L"Hero");
	const lobby_login::LauncherIdentity Gdle = ReadLauncherIdentity(
		{L"-h", L"host", L"-p", L"9050", L"-a", L"acct:pa:ss", L"-rodat", L"on"});
	assert(Gdle.Account == L"acct" && Gdle.Endpoint == Ace.Endpoint && Gdle.Character.empty());
	lobby_login::Login Lobby;
	lobby_login::Request Request = AceRequest();
	Request.Host = L"host";
	Request.Port = L"9050";
	Request.Emulator = L"GDLE";
	Request.Account = L"acct";
	assert(lobby_login::Validate(Request, Lobby).empty());
	assert(lobby_login::Endpoint(Lobby) == Gdle.Endpoint);
	// A changed password keeps the identity; another port is another server.
	assert(ReadLauncherIdentity({L"-h", L"host", L"-p", L"9050", L"-a", L"acct:other"}).Endpoint == Gdle.Endpoint);
	assert(ReadLauncherIdentity({L"-h", L"host", L"-p", L"9060", L"-a", L"acct:pw"}).Endpoint != Gdle.Endpoint);
	// Values are consumed: a character named "-a" is not an account.
	assert(ReadLauncherIdentity({L"-user", L"-a", L"-a", L"acct"}).Account == L"acct");
	// An ACE account may hold a colon; only the GDLE shape (-p, no -v) splits -a.
	assert(ReadLauncherIdentity({L"-a", L"a:b", L"-v", L"pw", L"-h", L"host:9000"}).Account == L"a:b");
	// A leading-zero GDLE port is the lobby's host:9050.
	assert(ReadLauncherIdentity({L"-h", L"host", L"-p", L"09050", L"-a", L"acct:pw"}).Endpoint == Gdle.Endpoint);
}

static void TestValidation() {
	assert(Check(AceRequest()).empty());

	lobby_login::Request Request = AceRequest();
	Request.Host = L"";
	assert(!Check(Request).empty());
	for (const wchar_t* Host : {L"play example", L"play\"x", L"host:9000", L"a\tb", L"'x'"}) {
		Request = AceRequest();
		Request.Host = Host;
		assert(!Check(Request).empty());
	}
	for (const wchar_t* Port : {L"", L"0", L"65536", L"-1", L"+80", L"9000 ", L"123456", L"0x10"}) {
		Request = AceRequest();
		Request.Port = Port;
		assert(!Check(Request).empty());
	}
	for (const wchar_t* Port : {L"1", L"65535", L"09000"}) {
		Request = AceRequest();
		Request.Port = Port;
		assert(Check(Request).empty());
	}
	for (const wchar_t* Emulator : {L"", L"PhatAC", L"ACE "}) {
		Request = AceRequest();
		Request.Emulator = Emulator;
		assert(!Check(Request).empty());
	}
	Request = AceRequest();
	Request.Emulator = L"gdle";
	assert(Check(Request).empty());
	Request = AceRequest();
	Request.Account = L"";
	assert(!Check(Request).empty());
	Request = AceRequest();
	Request.Password = L"";
	assert(!Check(Request).empty());
	Request = AceRequest();
	Request.Password = std::wstring(L"ab\0cd", 5);
	assert(!Check(Request).empty());
	// A colon is fine in an ACE account name but would move GDLE's account:password split.
	Request = AceRequest();
	Request.Account = L"a:b";
	assert(Check(Request).empty());
	Request.Emulator = L"GDLE";
	assert(!Check(Request).empty());
}

// The optional DECAL field (ADR 0054 "Decal"): only "1" asks for Decal; absent is a login without it.
static void TestDecalField() {
	lobby_login::Login Login;
	lobby_login::Request Request = AceRequest();
	assert(lobby_login::Validate(Request, Login).empty() && !Login.bDecal);
	for (const wchar_t* Value : {L"0", L"true", L"1 ", L"yes"}) {
		Request.Decal = Value;
		assert(lobby_login::Validate(Request, Login).empty() && !Login.bDecal);
	}
	Request.Decal = L"1";
	assert(lobby_login::Validate(Request, Login).empty() && Login.bDecal);
	// It changes nothing the client is started with: Decal is injected, not passed as an argument.
	lobby_login::Login Without;
	Request.Decal.clear();
	assert(lobby_login::Validate(Request, Without).empty());
	assert(lobby_login::ClientArguments(Login) == lobby_login::ClientArguments(Without));
}

static void TestClientArguments() {
	lobby_login::Login Login;
	lobby_login::Request Request = AceRequest();
	Request.Port = L"09000";  // normalized, so the presentation scope does not depend on it
	assert(lobby_login::Validate(Request, Login).empty());
	assert(lobby_login::Endpoint(Login) == L"play.example.org:9000");
	std::vector<std::wstring> Ace = Tokens(lobby_login::ClientArguments(Login));
	assert((Ace == std::vector<std::wstring>{L"-a", L"tester", L"-v", L"pa ss\"wo\\rd\\", L"-h",
		L"play.example.org:9000"}));
	// -rodat on is added without disturbing a password that looks like an option.
	Login.Password = L"-rodat";
	const std::wstring Forced = ForceRodatOn(L"\"C:\\AC\\acclient.exe\" " + lobby_login::ClientArguments(Login));
	Ace = Tokens(Forced.substr(Forced.find(L' ') + 1));
	assert((Ace == std::vector<std::wstring>{L"-a", L"tester", L"-v", L"-rodat", L"-h",
		L"play.example.org:9000", L"-rodat", L"on"}));

	Request.Emulator = L"GDLE";
	Request.Account = L"my account";
	assert(lobby_login::Validate(Request, Login).empty());
	const std::vector<std::wstring> Gdle = Tokens(lobby_login::ClientArguments(Login));
	assert((Gdle == std::vector<std::wstring>{L"-h", L"play.example.org", L"-p", L"9000", L"-a",
		L"my account:pa ss\"wo\\rd\\"}));
}

static void TestLinkRoundTrip() {
	uint8_t Buffer[AC_LOBBY_MAX_BODY + 4];
	AcLobbyWriter Writer;
	AcLobby_Begin(&Writer, Buffer, sizeof(Buffer), AC_LOBBY_LOGIN);
	AcLobby_AddText(&Writer, AC_LOBBY_FIELD_HOST, "play.example.org");
	AcLobby_AddText(&Writer, AC_LOBBY_FIELD_PORT, "9000");
	AcLobby_AddText(&Writer, AC_LOBBY_FIELD_PASSWORD, "");
	AcLobby_AddText(&Writer, AC_LOBBY_FIELD_HOST, "second");  // a repeat keeps the first value
	const uint32_t Frame = AcLobby_Finish(&Writer);
	assert(Frame > 4u);
	const uint32_t Body = AcLobby_BodyLength(Buffer);
	assert(Body == Frame - 4u);
	assert(AcLobby_Kind(Buffer + 4, Body) == AC_LOBBY_LOGIN);
	const char* Value = nullptr;
	uint32_t Length = 0;
	assert(AcLobby_FindField(Buffer + 4, Body, AC_LOBBY_FIELD_HOST, &Value, &Length));
	assert(Length == 16u && memcmp(Value, "play.example.org", 16) == 0);
	assert(AcLobby_FindField(Buffer + 4, Body, AC_LOBBY_FIELD_PASSWORD, &Value, &Length) && Length == 0u);
	assert(!AcLobby_FindField(Buffer + 4, Body, AC_LOBBY_FIELD_ACCOUNT, &Value, &Length));

	// A field whose length runs past the body, or a truncated field header, is malformed.
	assert(AcLobby_Kind(Buffer + 4, Body - 1u) == 0u);
	const uint8_t ShortHeader[] = {AC_LOBBY_HELLO, AC_LOBBY_FIELD_VERSION, 1u};
	assert(AcLobby_Kind(ShortHeader, sizeof(ShortHeader)) == 0u);
	const uint8_t Overlong[] = {AC_LOBBY_HELLO, AC_LOBBY_FIELD_VERSION, 5u, 0u, '1'};
	assert(AcLobby_Kind(Overlong, sizeof(Overlong)) == 0u);
	const uint8_t KindOnly[] = {AC_LOBBY_CLOSE_CLIENT};
	assert(AcLobby_Kind(KindOnly, sizeof(KindOnly)) == AC_LOBBY_CLOSE_CLIENT);
	assert(AcLobby_Kind(KindOnly, 0u) == 0u);

	// Empty and oversized bodies are refused at the length prefix.
	const uint8_t Zero[4] = {0u, 0u, 0u, 0u};
	assert(AcLobby_BodyLength(Zero) == 0u);
	const uint8_t Huge[4] = {0x01u, 0x10u, 0u, 0u};  // AC_LOBBY_MAX_BODY + 1
	assert(AcLobby_BodyLength(Huge) == 0u);
	const uint8_t Max[4] = {0x00u, 0x10u, 0u, 0u};
	assert(AcLobby_BodyLength(Max) == AC_LOBBY_MAX_BODY);

	// An oversize field fails the frame rather than truncating it.
	static char Big[AC_LOBBY_MAX_FIELD + 1];
	memset(Big, 'x', sizeof(Big));
	AcLobby_Begin(&Writer, Buffer, sizeof(Buffer), AC_LOBBY_FAILED);
	AcLobby_AddField(&Writer, AC_LOBBY_FIELD_TEXT, Big, AC_LOBBY_MAX_FIELD + 1u);
	assert(AcLobby_Finish(&Writer) == 0u);
	// So does a frame whose fields together pass the body limit, even when each fits.
	AcLobby_Begin(&Writer, Buffer, sizeof(Buffer), AC_LOBBY_FAILED);
	for (int Index = 0; Index < 4; ++Index) {
		AcLobby_AddField(&Writer, AC_LOBBY_FIELD_TEXT, Big, AC_LOBBY_MAX_FIELD);
	}
	assert(AcLobby_Finish(&Writer) == 0u);
	// A buffer too small for the frame fails it too.
	uint8_t Small[8];
	AcLobby_Begin(&Writer, Small, sizeof(Small), AC_LOBBY_STATUS);
	AcLobby_AddText(&Writer, AC_LOBBY_FIELD_PHASE, "launching");
	assert(AcLobby_Finish(&Writer) == 0u);
}

static void TestLauncherDatDirectory() {
	using retail_dat_directory::ForLauncher;
	const std::wstring Settings = LR"({"dat":"D:/retail","dat_folders":"[{\"id\":\"retail\",\"path\":\"D:/retail\"},{\"id\":\"custom\",\"path\":\"D:/custom\"}]"})";
	const std::wstring Lobby = LR"({"servers":[{"host":"Play.Example.org","port":9000,"dat_folder":"custom"},{"host":"play.example.org","port":9001,"dat_folder":"missing"}]})";
	assert(!ForLauncher(LR"({"dat":"D:/old"})", Lobby, L"play.example.org:9000"));
	assert(ForLauncher(Settings, Lobby, L"play.example.org:9000") == L"D:/custom");
	assert(ForLauncher(Settings, Lobby, L"play.example.org:9010") == L"D:/retail");
	assert(ForLauncher(Settings, Lobby, L"play.example.org:9001") == L"");
}

int wmain() {
	TestLauncherDetection();
	TestLauncherIdentity();
	TestLauncherDatDirectory();
	TestValidation();
	TestDecalField();
	TestClientArguments();
	TestLinkRoundTrip();
	printf("lobby_login_test: ok\n");
	return 0;
}
