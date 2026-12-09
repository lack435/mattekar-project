// The dialogs and the upload of a crash report (crash_report.h): the host's offer for a crashed
// legacy client, and the front door's offer for the host's or its own crash dump from an earlier run.
#include "crash_report_offer.h"
#include "host_config.h"

#include <windows.h>
#include <winhttp.h>
#include <iterator>

#include <string>
#include <vector>

#include "crash_report.h"

#pragma comment(lib, "winhttp.lib")

namespace crash_report {

static constexpr unsigned long long kMaximumUploadBytes = 40ull * 1024 * 1024;  // Sentry's limit

// The newest of the bridge's `Extension` files for client `Pid` written at or after `Since`.
static std::wstring FindClientFile(const std::wstring& Directory, unsigned long Pid,
	const std::wstring& Extension, const FILETIME& Since) {
	WIN32_FIND_DATAW Entry{};
	HANDLE Find = FindFirstFileW((Directory + L"\\acbridge-*").c_str(), &Entry);
	if (Find == INVALID_HANDLE_VALUE) {
		return std::wstring();
	}
	std::wstring Best;
	FILETIME BestTime = Since;
	do {
		if ((Entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 &&
			IsClientFile(Entry.cFileName, Pid, Extension) &&
			CompareFileTime(&Entry.ftLastWriteTime, &BestTime) >= 0) {
			Best = Directory + L"\\" + Entry.cFileName;
			BestTime = Entry.ftLastWriteTime;
		}
	} while (FindNextFileW(Find, &Entry));
	FindClose(Find);
	return Best;
}

static bool ReadWholeFile(const std::wstring& Path, std::string& OutBytes) {
	HANDLE File = CreateFileW(Path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
		nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (File == INVALID_HANDLE_VALUE) {
		return false;
	}
	LARGE_INTEGER Size{};
	bool bOk = GetFileSizeEx(File, &Size) && static_cast<unsigned long long>(Size.QuadPart) <= kMaximumUploadBytes;
	if (bOk) {
		OutBytes.resize(static_cast<size_t>(Size.QuadPart));
		DWORD Read = 0;
		bOk = OutBytes.empty() || (ReadFile(File, OutBytes.data(), static_cast<DWORD>(OutBytes.size()),
			&Read, nullptr) && Read == OutBytes.size());
	}
	CloseHandle(File);
	return bOk;
}

// POSTs `Body` to Sentry's minidump endpoint; returns the HTTP status, or 0 when it never got one.
static DWORD Post(const std::string& Boundary, const std::string& Body) {
	DWORD Status = 0;
	HINTERNET Session = WinHttpOpen(L"MattekarHost", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
		WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
	if (!Session) {
		return 0;
	}
	WinHttpSetTimeouts(Session, 10000, 10000, 30000, 30000);
	HINTERNET Connection = WinHttpConnect(Session, kIngestHost, INTERNET_DEFAULT_HTTPS_PORT, 0);
	HINTERNET Request = Connection ? WinHttpOpenRequest(Connection, L"POST", UploadPath().c_str(), nullptr,
		WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
	if (Request) {
		std::wstring Header = L"Content-Type: multipart/form-data; boundary=";
		for (const char Character : Boundary) {
			Header += static_cast<wchar_t>(Character);
		}
		if (WinHttpSendRequest(Request, Header.c_str(), static_cast<DWORD>(-1L),
				const_cast<char*>(Body.data()), static_cast<DWORD>(Body.size()),
				static_cast<DWORD>(Body.size()), 0) &&
			WinHttpReceiveResponse(Request, nullptr)) {
			DWORD Size = sizeof(Status);
			WinHttpQueryHeaders(Request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
				WINHTTP_HEADER_NAME_BY_INDEX, &Status, &Size, WINHTTP_NO_HEADER_INDEX);
		}
		WinHttpCloseHandle(Request);
	}
	if (Connection) {
		WinHttpCloseHandle(Connection);
	}
	WinHttpCloseHandle(Session);
	return Status;
}

// Uploads `Files` as one report for `Process` of `Release`; returns the HTTP status (0 when it
// never got one, or the report is larger than Sentry accepts).
static DWORD SendReport(const ReleaseIdentity& Release, const char* Process, const std::vector<FilePart>& Files) {
	const std::string Boundary = "mattekar-crash-" + std::to_string(GetTickCount64());
	const std::string Body = MultipartBody(Boundary, SentryAttributes(Release, Process), Files);
	return Body.size() > kMaximumUploadBytes ? 0 : Post(Boundary, Body);
}

static bool IsSent(const DWORD Status) {
	return Status >= 200 && Status < 300;
}

std::wstring CrashDirectory() {
	wchar_t InstallRoot[MAX_PATH * 4] = {};
	const DWORD Length = GetEnvironmentVariableW(host_config::kInstallRootEnvironment,
		InstallRoot, static_cast<DWORD>(std::size(InstallRoot)));
	if (Length > 0 && Length < std::size(InstallRoot)) {
		return std::wstring(InstallRoot) + L"\\Saved\\Crashes";
	}
	wchar_t Profile[MAX_PATH] = {};
	if (!GetEnvironmentVariableW(L"USERPROFILE", Profile, MAX_PATH)) {
		return std::wstring();
	}
	return std::wstring(Profile) + L"\\.mattekar\\logs";
}

void OfferClientCrashReport(const ReleaseIdentity& Release, unsigned long ClientPid,
	const FILETIME& ClientStarted, const std::wstring& Password, const LogFunction& Log) {
	const std::wstring Directory = CrashDirectory();
	if (Directory.empty()) {
		return;
	}
	const std::wstring DumpPath = FindClientFile(Directory, ClientPid, L".dmp", ClientStarted);
	if (DumpPath.empty()) {
		return;  // the client exited without the exit watch catching a crash
	}
	Log("[host] client crashed; minidump " + AsciiOf(DumpPath.substr(Directory.size() + 1)));
	// Settle how the password is removed before asking. After a yes, the upload still stops for an
	// unreadable dump, a dump the blanking damaged (its signature matched the password), or a
	// report larger than Sentry accepts; each is logged.
	const std::optional<std::vector<std::string>> Blankable = BlankableForms(Password);
	if (!Blankable) {
		Log("[host] crash report not offered: the password cannot be removed safely");
		return;
	}
	const std::vector<std::string>& PasswordForms = *Blankable;
	const int Answer = MessageBoxW(nullptr,
		L"The Asheron's Call client inside Mattekar crashed.\n\n"
		L"Send a crash report to the Mattekar developers? It contains a memory snapshot of the "
		L"client and its log. Your password is removed before anything is sent.",
		L"Mattekar", MB_YESNO | MB_ICONWARNING | MB_SETFOREGROUND | MB_TOPMOST);
	if (Answer != IDYES) {
		Log("[host] crash report not sent (the player declined)");
		return;
	}
	std::string Dump;
	if (!ReadWholeFile(DumpPath, Dump)) {
		Log("[host] crash report not sent: the minidump could not be read");
		return;
	}
	size_t Blanked = BlankSecret(Dump, PasswordForms);
	if (!IsMinidump(Dump)) {
		Log("[host] crash report not sent: removing the password damaged the minidump");
		return;
	}
	std::vector<FilePart> Files{{"upload_file_minidump", AsciiOf(DumpPath.substr(Directory.size() + 1)), &Dump}};
	std::string ClientLog;
	const std::wstring LogPath = FindClientFile(Directory, ClientPid, L".log", ClientStarted);
	if (!LogPath.empty() && ReadWholeFile(LogPath, ClientLog)) {
		Blanked += BlankSecret(ClientLog, PasswordForms);
		Files.push_back({"acbridge_log", AsciiOf(LogPath.substr(Directory.size() + 1)), &ClientLog});
	}
	const DWORD Status = SendReport(Release, "acclient", Files);
	Log("[host] crash report " + std::string(IsSent(Status) ? "sent" : "failed") + " (HTTP " +
		std::to_string(Status) + ", " + std::to_string(Blanked) + " password copies blanked)");
}

void OfferPendingCrashReports(const std::wstring& Channel, const LogFunction& Log) {
	const std::wstring Directory = CrashDirectory();
	if (Directory.empty()) {
		return;
	}
	std::vector<std::pair<std::wstring, PendingDump>> Dumps;
	WIN32_FIND_DATAW Entry{};
	HANDLE Find = FindFirstFileW((Directory + L"\\*.dmp").c_str(), &Entry);
	if (Find == INVALID_HANDLE_VALUE) {
		return;
	}
	do {
		if ((Entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
			if (const std::optional<PendingDump> Dump = ParseDumpName(Entry.cFileName)) {
				Dumps.push_back({Directory + L"\\" + Entry.cFileName, *Dump});
			}
		}
	} while (FindNextFileW(Find, &Entry));
	FindClose(Find);
	if (Dumps.empty()) {
		return;
	}
	Log("[front door] " + std::to_string(Dumps.size()) + " crash dump(s) from an earlier run");
	const int Answer = MessageBoxW(nullptr,
		L"Mattekar crashed the last time it ran.\n\n"
		L"Send a crash report to the Mattekar developers? It contains a memory snapshot of the part "
		L"of Mattekar that crashed. Your password was removed when it was saved.",
		L"Mattekar", MB_YESNO | MB_ICONWARNING | MB_SETFOREGROUND | MB_TOPMOST);
	// Whatever the answer, each dump is offered once: it is deleted after its decision.
	for (const auto& [Path, Dump] : Dumps) {
		const std::string Name = AsciiOf(Path.substr(Directory.size() + 1));
		if (Answer != IDYES) {
			Log("[front door] crash report " + Name + " not sent (the player declined)");
		} else {
			std::string Bytes;
			if (!ReadWholeFile(Path, Bytes) || !IsMinidump(Bytes)) {
				Log("[front door] crash report " + Name + " not sent: not a readable minidump");
			} else {
				const std::vector<FilePart> Files{{"upload_file_minidump", Name, &Bytes}};
				const DWORD Status = SendReport({Dump.Version, Channel}, AsciiOf(Dump.Process).c_str(), Files);
				Log("[front door] crash report " + Name + (IsSent(Status) ? " sent" : " failed") +
					" (HTTP " + std::to_string(Status) + ")");
			}
		}
		DeleteFileW(Path.c_str());
	}
}

}  // namespace crash_report
