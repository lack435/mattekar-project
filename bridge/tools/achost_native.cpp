// Native launches have no retail child. Launcher credentials cross the private login link once.
#include "achost_internal.h"
#include "lobby_pipe.h"
#include "native_launcher_login.h"

#include <shellapi.h>

namespace AcHostPrivate {

int RunNative(const Config& Config, const std::wstring& InstallRoot, const std::wstring& ExeDirectory,
              const std::optional<crash_report::ReleaseIdentity>& Release) {
	std::wstring ExtraArguments = L" -MattekarBackend=native";
	std::wstring PipeName;
	{
		// This scope ends immediately after delivery, not when the player's session ends.
		native_launcher_login::Request Login;
		int Count = 0;
		LPWSTR* RawArguments = CommandLineToArgvW(GetCommandLineW(), &Count);
		if (!RawArguments) {
			return FailLaunch(L"The launcher login arguments could not be read.");
		}
		std::vector<std::wstring> Arguments(RawArguments + 1, RawArguments + Count);
		const bool bLauncher = lobby_login::HasLauncherLogin(Arguments);
		const std::wstring Problem = bLauncher ? native_launcher_login::Parse(Arguments, Login) : L"";
		for (std::wstring& Argument : Arguments) {
			SecureZeroMemory(Argument.data(), Argument.size() * sizeof(wchar_t));
		}
		for (int Index = 0; Index < Count; ++Index) {
			SecureZeroMemory(RawArguments[Index], wcslen(RawArguments[Index]) * sizeof(wchar_t));
		}
		LocalFree(RawArguments);
		if (!Problem.empty()) {
			return FailLaunch(Problem.c_str());
		}
		if (bLauncher) {
			PipeName = lobby_pipe::PipeName(GetCurrentProcessId());
			if (!lobby_pipe::Create(PipeName, Log)) {
				return FailLaunch(L"Mattekar could not open its login link.");
			}
			ExtraArguments = native_launcher_login::UeArguments(PipeName);
			// A launcher uses this one-shot record, not the developer environment credential path.
			SetEnvironmentVariableW(L"AC_PASSWORD", nullptr);
		}
		if (Config.mattekar.empty() || !LaunchUe(Config, InstallRoot, ExeDirectory, Release, ExtraArguments)) {
			return FailLaunch(L"The Mattekar game could not be started.");
		}
		if (bLauncher) {
			if (!lobby_pipe::Connect(g_ue, true) || !lobby_pipe::SendLauncherLogin(Login)) {
				CloseUe();
				return FailLaunch(L"Mattekar could not receive its launcher login.");
			}
			Log("[host] native launcher login delivered");
		}
	}
	DWORD ExitCode = 1;
	if (WaitForSingleObject(g_ue, INFINITE) == WAIT_OBJECT_0) {
		GetExitCodeProcess(g_ue, &ExitCode);
	}
	CloseHandle(g_ue);
	return static_cast<int>(ExitCode);
}

} // namespace AcHostPrivate
