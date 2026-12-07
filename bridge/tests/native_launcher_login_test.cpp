#include "../tools/native_launcher_login.h"

#include <cassert>
#include <cstdio>

static void TestParse() {
	native_launcher_login::Request Ace;
	assert(native_launcher_login::Parse({L"-a", L"tester", L"-v", L"pa ss\"word\\", L"-h",
		L"play.example.org:09050", L"-user", L"Hero"}, Ace).empty());
	assert(Ace.Credentials.Host == L"play.example.org" && Ace.Credentials.Port == 9050);
	assert(Ace.Credentials.Account == L"tester" && Ace.Credentials.Password == L"pa ss\"word\\");
	assert(Ace.Character == L"Hero" && Ace.Credentials.Kind == lobby_login::Emulator::Ace);
	native_launcher_login::Request Gdle;
	assert(native_launcher_login::Parse({L"-h", L"host", L"-p", L"9001", L"-a", L"tester:pa:ss"}, Gdle).empty());
	assert(Gdle.Credentials.Account == L"tester" && Gdle.Credentials.Password == L"pa:ss");
	assert(Gdle.Credentials.Port == 9001 && Gdle.Credentials.Kind == lobby_login::Emulator::Gdle);
	native_launcher_login::Request Repeated;
	assert(native_launcher_login::Parse({L"-a", L"old", L"-A", L"tester", L"-V", L"-h", L"-H", L"host"}, Repeated).empty());
	assert(Repeated.Credentials.Account == L"tester" && Repeated.Credentials.Password == L"-h");
	assert(Repeated.Credentials.Port == 9000);
	for (const std::vector<std::wstring>& Bad : {
		std::vector<std::wstring>{L"-a", L"tester", L"-v", L"secret", L"-h"},
		{L"-a", L"tester", L"-v", L"secret", L"-h", L"host:0"},
		{L"-a", L"tester", L"-h", L"host"},
		{L"-a", L"tester", L"-v", L"secret", L"-h", L"host:65536"}}) {
		native_launcher_login::Request Invalid;
		const std::wstring Error = native_launcher_login::Parse(Bad, Invalid);
		assert(!Error.empty() && Error.find(L"secret") == std::wstring::npos);
	}
}

static void TestHandoffRecord() {
	native_launcher_login::Request Login;
	assert(native_launcher_login::Parse({L"-a", L"tester", L"-v", L"pa ss\"word\\", L"-h", L"host:9000", L"-user", L"Hero"}, Login).empty());
	uint8_t Frame[AC_LOBBY_MAX_BODY + 4]{};
	const uint32_t Size = native_launcher_login::Encode(Login, Frame, sizeof(Frame));
	assert(Size && AcLobby_Kind(Frame + 4, Size - 4) == AC_LOBBY_LAUNCHER_LOGIN);
	const char* Value = nullptr;
	uint32_t Length = 0;
	assert(AcLobby_FindField(Frame + 4, Size - 4, AC_LOBBY_FIELD_PASSWORD, &Value, &Length));
	assert(std::string(Value, Length) == "pa ss\"word\\");
	assert(AcLobby_FindField(Frame + 4, Size - 4, AC_LOBBY_FIELD_CHARACTER, &Value, &Length));
	assert(std::string(Value, Length) == "Hero");
	SecureZeroMemory(Frame, sizeof(Frame));
	Login.Credentials.Password.assign(AC_LOBBY_MAX_FIELD + 1, L'x');
	assert(!native_launcher_login::Encode(Login, Frame, sizeof(Frame)));
	for (uint8_t Byte : Frame) {
		assert(Byte == 0);
	}
	const std::wstring Arguments = native_launcher_login::UeArguments(L"\\\\.\\pipe\\Mattekar.Lobby.123");
	assert(Arguments.find(L"MattekarBackend=native") != std::wstring::npos);
	assert(Arguments.find(L"tester") == std::wstring::npos && Arguments.find(L"word") == std::wstring::npos);
}

int wmain() {
	TestParse();
	TestHandoffRecord();
	std::puts("native_launcher_login_test: OK");
}
