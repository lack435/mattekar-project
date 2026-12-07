#pragma once
// Decal in lobby mode (ADR 0054 "Decal", ADR 0008): when the player ticked Load Decal, the host finds
// Decal's Inject.dll and loads it into the client while the client is still suspended, then calls its
// DecalStartup export -- acinject's --launch order, and ThwargLauncher's. A late injection misses
// Decal's plugin layer, so a failure ends the attempt instead of starting the client without Decal.
// Launcher launches on the retail backend never come here. A launcher's own Decal injection lands in the
// host, where Inject.dll unloads itself, so such a client runs without Decal (#5888).
//
// The path and command helpers are free of system calls so bridge/tests/decal_inject_test.cpp
// exercises them; Locate is the registry and file check behind them.
#include <windows.h>

#include <string>

namespace decal_inject {

// What the player reads when Decal cannot be loaded (each names the fix).
inline const wchar_t* NotInstalledReason() {
	return L"Decal isn't installed. Install Decal, or untick Load Decal.";
}

inline const wchar_t* MissingRuntimeReason() {
	return L"Decal needs the DirectX End-User Runtime (d3dx9_30.dll). Install it, or untick Load Decal.";
}

inline const wchar_t* LoadFailedReason() {
	return L"Decal could not be loaded into the game client (details in MattekarHost.log). "
		L"Untick Load Decal to play without it.";
}

// Inject.dll in Decal's AgentPath folder (with or without a trailing separator); empty for none.
inline std::wstring InjectPathIn(const std::wstring& AgentPath) {
	if (AgentPath.empty()) {
		return std::wstring();
	}
	std::wstring Path = AgentPath;
	if (Path.back() != L'\\' && Path.back() != L'/') {
		Path += L'\\';
	}
	return Path + L"Inject.dll";
}

// The preflight's verdict: empty when Decal can be loaded, else the player's sentence. Inject.dll
// statically imports d3dx9_30.dll and fails to load without it, with no message of its own.
inline std::wstring PreflightProblem(const std::wstring& InjectPath, bool bInjectExists, bool bD3dx9Exists) {
	if (InjectPath.empty() || !bInjectExists) {
		return NotInstalledReason();
	}
	if (!bD3dx9Exists) {
		return MissingRuntimeReason();
	}
	return std::wstring();
}

// acinject's command line for the suspended client: load Inject.dll, then run DecalStartup.
inline std::wstring InjectorCommand(const std::wstring& Injector, DWORD ClientPid, const std::wstring& InjectPath) {
	return L"\"" + Injector + L"\" --pid " + std::to_wstring(ClientPid) + L" --dll \"" + InjectPath +
		L"\" --call DecalStartup";
}

// Loads Decal into the frozen client by running the injector (RunType: DWORD(const std::wstring&),
// its exit code). False, with OutReason set, when it failed: the client was never resumed, and the
// caller's teardown ends it.
template <typename RunType, typename LogType>
bool LoadIntoFrozenClient(const std::wstring& Injector, DWORD ClientPid, const std::wstring& InjectPath,
		RunType Run, LogType Log, std::wstring& OutReason) {
	const DWORD ExitCode = Run(InjectorCommand(Injector, ClientPid, InjectPath));
	if (ExitCode != 0) {
		Log("[host] Decal injection failed (injector exit code %lu); the client was never resumed",
			static_cast<unsigned long>(ExitCode));
		OutReason = LoadFailedReason();
		return false;
	}
	Log("[host] Decal loaded into the suspended client pid %lu (DecalStartup called)",
		static_cast<unsigned long>(ClientPid));
	return true;
}

// Decal's AgentPath (HKLM\SOFTWARE\Decal\Agent) from the 32-bit registry view, where Decal registers
// itself, whatever this process's bitness; empty when Decal is not registered.
inline std::wstring ReadAgentPath() {
	HKEY Key = nullptr;
	if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Decal\\Agent", 0, KEY_QUERY_VALUE | KEY_WOW64_32KEY,
			&Key) != ERROR_SUCCESS) {
		return std::wstring();
	}
	wchar_t Value[MAX_PATH]{};
	DWORD Size = sizeof(Value);
	const LSTATUS Status = RegGetValueW(Key, nullptr, L"AgentPath", RRF_RT_REG_SZ, nullptr, Value, &Size);
	RegCloseKey(Key);
	return Status == ERROR_SUCCESS ? std::wstring(Value) : std::wstring();
}

// UTF-8 for the narrow log (a path may hold any character).
inline std::string Narrow(const std::wstring& Text) {
	const int Size = WideCharToMultiByte(CP_UTF8, 0, Text.c_str(), -1, nullptr, 0, nullptr, nullptr);
	if (Size <= 1) {
		return std::string();
	}
	std::string Out(static_cast<size_t>(Size), '\0');
	WideCharToMultiByte(CP_UTF8, 0, Text.c_str(), -1, Out.data(), Size, nullptr, nullptr);
	Out.pop_back();
	return Out;
}

inline bool FileExists(const std::wstring& Path) {
	const DWORD Attributes = GetFileAttributesW(Path.c_str());
	return Attributes != INVALID_FILE_ATTRIBUTES && (Attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

// The 32-bit system folder, where d3dx9_30.dll must be: SysWOW64 on 64-bit Windows.
inline std::wstring ThirtyTwoBitSystemDirectory() {
	wchar_t Directory[MAX_PATH]{};
	UINT Length = GetSystemWow64DirectoryW(Directory, MAX_PATH);
	if (Length == 0 || Length >= MAX_PATH) {
		Length = GetSystemDirectoryW(Directory, MAX_PATH);  // 32-bit Windows: System32 is the one
	}
	return Length == 0 || Length >= MAX_PATH ? std::wstring() : std::wstring(Directory);
}

// Finds Inject.dll and runs the preflight. Empty with OutInjectPath set when Decal can be loaded,
// else the player's sentence. Logs what it found (paths only).
template <typename LogType>
std::wstring Locate(std::wstring& OutInjectPath, LogType Log) {
	OutInjectPath = InjectPathIn(ReadAgentPath());
	const std::wstring D3dx9 = ThirtyTwoBitSystemDirectory() + L"\\d3dx9_30.dll";
	const bool bInjectExists = !OutInjectPath.empty() && FileExists(OutInjectPath);
	const std::wstring Problem = PreflightProblem(OutInjectPath, bInjectExists, FileExists(D3dx9));
	if (OutInjectPath.empty()) {
		Log("[host] Decal requested; Decal is not registered (HKLM\\SOFTWARE\\Decal\\Agent AgentPath)");
	} else if (!bInjectExists) {
		Log("[host] Decal requested; %s is missing", Narrow(OutInjectPath).c_str());
	} else if (!Problem.empty()) {
		Log("[host] Decal requested; %s is missing (DirectX End-User Runtime)", Narrow(D3dx9).c_str());
	} else {
		Log("[host] Decal requested; loading %s", Narrow(OutInjectPath).c_str());
	}
	if (!Problem.empty()) {
		OutInjectPath.clear();
	}
	return Problem;
}

}  // namespace decal_inject
