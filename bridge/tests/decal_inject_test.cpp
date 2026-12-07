// Decal in lobby mode (ADR 0054 "Decal"): where Inject.dll is looked for, the preflight's verdicts,
// the injector command for the suspended client, and that a failed load ends the attempt with the
// player's sentence.
#include "../tools/decal_inject.h"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include <shellapi.h>

#pragma comment(lib, "shell32.lib")

static int GLogCalls = 0;

static void TestLog(const char*, ...) {
	++GLogCalls;
}

static void TestInjectPath() {
	using decal_inject::InjectPathIn;
	// Decal's installer writes AgentPath with a trailing separator.
	assert(InjectPathIn(L"C:\\Program Files (x86)\\Decal 3.0\\") == L"C:\\Program Files (x86)\\Decal 3.0\\Inject.dll");
	assert(InjectPathIn(L"C:\\Decal") == L"C:\\Decal\\Inject.dll");
	assert(InjectPathIn(L"D:/Decal/") == L"D:/Decal/Inject.dll");
	assert(InjectPathIn(L"").empty());
}

static void TestPreflight() {
	using decal_inject::PreflightProblem;
	const std::wstring Inject = L"C:\\Decal\\Inject.dll";
	assert(PreflightProblem(Inject, true, true).empty());
	// Not registered, or registered with no Inject.dll: not installed, whatever DirectX has.
	assert(PreflightProblem(L"", false, true) == decal_inject::NotInstalledReason());
	assert(PreflightProblem(Inject, false, false) == decal_inject::NotInstalledReason());
	// Inject.dll without d3dx9_30.dll fails silently in the client: say which runtime is missing.
	assert(PreflightProblem(Inject, true, false) == decal_inject::MissingRuntimeReason());
}

static std::vector<std::wstring> Tokens(const std::wstring& Line) {
	int Count = 0;
	wchar_t** Arguments = CommandLineToArgvW(Line.c_str(), &Count);
	std::vector<std::wstring> Out(Arguments, Arguments + Count);
	LocalFree(Arguments);
	return Out;
}

static void TestInjectorCommand() {
	const std::wstring Command = decal_inject::InjectorCommand(L"C:\\Mattekar Host\\acinject.exe", 4242,
		L"C:\\Program Files (x86)\\Decal 3.0\\Inject.dll");
	assert((Tokens(Command) == std::vector<std::wstring>{L"C:\\Mattekar Host\\acinject.exe", L"--pid", L"4242",
		L"--dll", L"C:\\Program Files (x86)\\Decal 3.0\\Inject.dll", L"--call", L"DecalStartup"}));
}

static void TestLoad() {
	std::wstring Ran;
	std::wstring Reason;
	const auto Succeeds = [&Ran](const std::wstring& Command) {
		Ran = Command;
		return DWORD{0};
	};
	assert(decal_inject::LoadIntoFrozenClient(L"inj.exe", 7, L"Inject.dll", Succeeds, TestLog, Reason));
	assert(Reason.empty());
	assert(Ran == decal_inject::InjectorCommand(L"inj.exe", 7, L"Inject.dll"));

	// Any nonzero exit (a failed load, a missing export, the host's bounded wait running out) fails the
	// attempt with the player's sentence.
	for (const DWORD ExitCode : {DWORD{1}, DWORD{STILL_ACTIVE}}) {
		Reason.clear();
		const auto Fails = [ExitCode](const std::wstring&) { return ExitCode; };
		assert(!decal_inject::LoadIntoFrozenClient(L"inj.exe", 7, L"Inject.dll", Fails, TestLog, Reason));
		assert(Reason == decal_inject::LoadFailedReason());
	}
	assert(GLogCalls == 3);
}

int wmain() {
	TestInjectPath();
	TestPreflight();
	TestInjectorCommand();
	TestLoad();
	printf("decal_inject_test: ok\n");
	return 0;
}
