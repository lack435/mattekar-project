// Standalone integration fixture: compile with MSVC, then run <fixture.exe> <MattekarHost.exe>.
// The same executable acts as the host's mock UE child. No real account or network is used.
#include <windows.h>
#include <shellapi.h>
#include <objbase.h>

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "../tools/rodat.h"
#include "ac_lobby_link.h"

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

static std::string ReadBytes(const std::filesystem::path& Path) {
	std::ifstream File(Path, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(File), {});
}

static std::string Field(const std::vector<uint8_t>& Body, uint8_t Key) {
	const char* Value = nullptr;
	uint32_t Length = 0;
	assert(AcLobby_FindField(Body.data(), static_cast<uint32_t>(Body.size()), Key, &Value, &Length));
	return std::string(Value, Length);
}

static bool ReadExact(HANDLE Pipe, void* Destination, DWORD Size) {
	DWORD Done = 0;
	while (Done < Size) {
		DWORD Got = 0;
		if (!ReadFile(Pipe, static_cast<uint8_t*>(Destination) + Done, Size - Done, &Got, nullptr) || !Got) {
			return false;
		}
		Done += Got;
	}
	return true;
}

static int Receive(const std::wstring& PipeName) {
	assert(GetEnvironmentVariableW(L"AC_PASSWORD", nullptr, 0) == 0);
	// Record the exact child command line. The parent will prove its canary is absent from this and all files.
	const std::wstring CommandLine = GetCommandLineW();
	std::ofstream CommandFile("child-command-line.bin", std::ios::binary);
	CommandFile.write(reinterpret_cast<const char*>(CommandLine.data()), CommandLine.size() * sizeof(wchar_t));
	CommandFile.close();
	HANDLE Pipe = CreateFileW(PipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
		SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
	assert(Pipe != INVALID_HANDLE_VALUE);
	uint8_t Prefix[4]{};
	assert(ReadExact(Pipe, Prefix, sizeof(Prefix)));
	const uint32_t Length = AcLobby_BodyLength(Prefix);
	assert(Length);
	std::vector<uint8_t> Body(Length);
	assert(ReadExact(Pipe, Body.data(), Length));
	CloseHandle(Pipe);
	assert(AcLobby_Kind(Body.data(), Length) == AC_LOBBY_LAUNCHER_LOGIN);
	assert(Field(Body, AC_LOBBY_FIELD_HOST) == "127.0.0.1");
	assert(Field(Body, AC_LOBBY_FIELD_PORT) == "9050");
	assert(Field(Body, AC_LOBBY_FIELD_CHARACTER) == "Synthetic Hero");
	std::string Account = Field(Body, AC_LOBBY_FIELD_ACCOUNT);
	std::string Password = Field(Body, AC_LOBBY_FIELD_PASSWORD);
	assert(Password == Account + "-private \"value\\");
	assert(CommandLine.find(std::wstring(Account.begin(), Account.end())) == std::wstring::npos);
	SecureZeroMemory(Password.data(), Password.size());
	SecureZeroMemory(Body.data(), Body.size());
	std::ofstream("received.txt") << "private-record-received";
	return 0;
}

int wmain(int Count, wchar_t** Arguments) {
	for (int Index = 1; Index < Count; ++Index) {
		const std::wstring Argument = Arguments[Index];
		const std::wstring Prefix = L"-MattekarNativeLogin=";
		if (Argument.compare(0, Prefix.size(), Prefix) == 0) {
			return Receive(Argument.substr(Prefix.size()));
		}
	}
	assert(Count == 2);
	const std::filesystem::path HostSource = std::filesystem::absolute(Arguments[1]);
	wchar_t Temp[MAX_PATH]{};
	assert(GetTempPathW(MAX_PATH, Temp));
	GUID Id{};
	assert(SUCCEEDED(CoCreateGuid(&Id)));
	wchar_t Identifier[64]{};
	assert(StringFromGUID2(Id, Identifier, 64));
	const std::filesystem::path Directory = std::filesystem::path(Temp) / (L"Mattekar-Launcher-" + std::wstring(Identifier));
	std::filesystem::create_directory(Directory);
	const std::filesystem::path Host = Directory / L"MattekarHost.exe";
	const std::filesystem::path Child = Directory / L"Mattekar.exe";
	std::filesystem::copy_file(HostSource, Host);
	std::filesystem::copy_file(std::filesystem::absolute(Arguments[0]), Child);
	std::ofstream(Directory / L"MattekarHost.cfg") << "acclient=missing-retail-client.exe\nmattekar=" << Child.u8string() << "\n";
	const std::wstring Account = L"canary-" + std::wstring(Identifier);
	const std::wstring Password = Account + L"-private \"value\\";
	std::wstring CommandLine;
	for (const std::wstring& Argument : {Host.wstring(), std::wstring(L"-a"), Account, std::wstring(L"-v"), Password,
		std::wstring(L"-h"), std::wstring(L"127.0.0.1:9050"), std::wstring(L"-user"), std::wstring(L"Synthetic Hero")}) {
		rodat_detail::AppendQuotedArg(CommandLine, Argument);
		CommandLine += L' ';
	}
	STARTUPINFOW Startup{};
	Startup.cb = sizeof(Startup);
	PROCESS_INFORMATION Process{};
	SetEnvironmentVariableW(L"AC_PASSWORD", Password.c_str());
	assert(CreateProcessW(nullptr, CommandLine.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
		Directory.c_str(), &Startup, &Process));
	SetEnvironmentVariableW(L"AC_PASSWORD", nullptr);
	assert(WaitForSingleObject(Process.hProcess, 30000) == WAIT_OBJECT_0);
	DWORD Exit = 1;
	assert(GetExitCodeProcess(Process.hProcess, &Exit) && Exit == 0);
	CloseHandle(Process.hThread);
	CloseHandle(Process.hProcess);
	std::string Secret;
	for (wchar_t Character : Password) {
		assert(Character < 128);
		Secret += static_cast<char>(Character);
	}
	const std::string WideSecret(reinterpret_cast<const char*>(Password.data()), Password.size() * sizeof(wchar_t));
	std::string Log;
	for (const auto& Entry : std::filesystem::directory_iterator(Directory)) {
		if (Entry.path().extension() == L".exe") {
			continue;
		}
		const std::string Bytes = ReadBytes(Entry.path());
		assert(Bytes.find(Secret) == std::string::npos && Bytes.find(WideSecret) == std::string::npos);
		if (Entry.path().extension() == L".log") {
			Log += Bytes;
		}
	}
	assert(ReadBytes(Directory / L"received.txt") == "private-record-received");
	assert(Log.find("native launcher login delivered") != std::string::npos);
	assert(Log.find("legacy client") == std::string::npos);
	assert(std::filesystem::equivalent(Directory.parent_path(), std::filesystem::path(Temp)));
	assert(Directory.filename().wstring().find(L"Mattekar-Launcher-") == 0);
	std::filesystem::remove_all(Directory);
	std::puts("native_launcher_handoff: private delivery, child arguments and all output files PASS");
}
