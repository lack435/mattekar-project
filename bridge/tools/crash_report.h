#pragma once
// Crash reports for the native processes (#3521 item 4, #3539). When acclient.exe crashes in a
// player install and the bridge's exit watch wrote a minidump, the host asks the player whether to
// send it to the project's Sentry. When the host or the front door itself crashes, crash_dump.h
// writes a password-blanked minidump, and the front door offers it on the next launch. Nothing is
// sent without a yes. The game's own crashes go through Epic's Crash Reporter dialog
// (docs/packaging.md "Crash reports"); all carry the same release tags. Header-only so
// bridge/tests/crash_report_test.cpp exercises the rules; crash_report.cpp holds the dialogs and
// the upload.
#include <algorithm>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "front_door.h"
#include "host_config.h"

namespace crash_report {

// Sentry's ingest for the mattekar project. ue/Config/DefaultEngine.ini [CrashReportClient]
// DataRouterUrl names the same project and public client key, which is meant to ship in clients;
// tools/harness/test_crash_report_endpoint.py checks that the two agree.
inline constexpr wchar_t kIngestHost[] = L"o4512319990923264.ingest.us.sentry.io";
inline constexpr wchar_t kProjectId[] = L"4512320000688128";
inline constexpr wchar_t kPublicKey[] = L"3e7dbccfa70482a0b57f912c8a32b51a";

// `Text` as ASCII, any other character as '?'. The values narrowed here (versions, channels,
// the bridge's file names, current.json) are ASCII when valid.
inline std::string AsciiOf(const std::wstring& Text) {
	std::string Out;
	for (const wchar_t Character : Text) {
		Out += Character < 0x80 ? static_cast<char>(Character) : '?';
	}
	return Out;
}

// Sentry's minidump endpoint for that project (path and query, for WinHTTP).
inline std::wstring UploadPath() {
	return std::wstring(L"/api/") + kProjectId + L"/minidump/?sentry_key=" + kPublicKey;
}

// The release a player install runs: the version folder the host sits in and the channel setup
// recorded. A developer's host has none, so it never offers to send anything.
struct ReleaseIdentity {
	std::wstring Version;
	std::wstring Channel;
};

// The "channel" member of current.json ({"version": "...", "channel": "..."}, written by setup).
// Only lowercase letters, so the value can go into JSON and a command line unescaped.
inline std::optional<std::wstring> ParseCurrentChannel(const std::string& Json) {
	const std::string Key = "\"channel\"";
	size_t At = Json.find(Key);
	if (At == std::string::npos) {
		return std::nullopt;
	}
	At += Key.size();
	auto SkipSpace = [&]() {
		while (At < Json.size() && (Json[At] == ' ' || Json[At] == '\t' || Json[At] == '\r' ||
			Json[At] == '\n')) {
			++At;
		}
	};
	SkipSpace();
	if (At >= Json.size() || Json[At] != ':') {
		return std::nullopt;
	}
	++At;
	SkipSpace();
	if (At >= Json.size() || Json[At] != '"') {
		return std::nullopt;
	}
	const size_t Start = ++At;
	const size_t End = Json.find('"', Start);
	if (End == std::string::npos || End == Start || End - Start > 16) {
		return std::nullopt;
	}
	std::wstring Channel;
	for (size_t Index = Start; Index < End; ++Index) {
		if (Json[Index] < 'a' || Json[Index] > 'z') {
			return std::nullopt;
		}
		Channel += static_cast<wchar_t>(Json[Index]);
	}
	return Channel;
}

// The release of a host in <root>\versions\<v>\game, with the channel from <root>\current.json.
// `ReadFile(path, text)` reads a small file; injected for the tests.
template <typename ReadFileType>
std::optional<ReleaseIdentity> ReadReleaseIdentity(const std::wstring& HostDirectory,
	ReadFileType ReadFile) {
	const std::wstring Root = host_config::InstallRoot(HostDirectory);
	if (Root.empty()) {
		return std::nullopt;
	}
	std::wstring VersionFolder = HostDirectory;
	while (!VersionFolder.empty() && (VersionFolder.back() == L'\\' || VersionFolder.back() == L'/')) {
		VersionFolder.pop_back();
	}
	VersionFolder.erase(VersionFolder.find_last_of(L"\\/"));  // drop "game"
	const std::wstring Version = VersionFolder.substr(VersionFolder.find_last_of(L"\\/") + 1);
	std::string Current;
	if (!front_door::IsVersion(Version) || !ReadFile(Root + L"\\current.json", Current)) {
		return std::nullopt;
	}
	const std::optional<std::wstring> Channel = ParseCurrentChannel(Current);
	if (!Channel) {
		return std::nullopt;
	}
	return ReleaseIdentity{Version, *Channel};
}

// The game's arguments naming the release, read by ue/Source/Mattekar/Mattekar.cpp to tag its
// crash reports.
inline std::wstring GameArguments(const ReleaseIdentity& Release) {
	return L" -MattekarRelease=" + Release.Version + L" -MattekarChannel=" + Release.Channel;
}

// Sentry's event attributes for a report: the release, the channel as its environment, and which
// process crashed. Version and channel are validated, so they need no JSON escaping.
inline std::string SentryAttributes(const ReleaseIdentity& Release, const char* Process) {
	const std::string Version = AsciiOf(Release.Version);
	const std::string Channel = AsciiOf(Release.Channel);
	return std::string("{\"release\":\"mattekar@") + Version + "\",\"environment\":\"" + Channel +
		"\",\"tags\":{\"process\":\"" + Process + "\",\"channel\":\"" + Channel + "\"}}";
}

// Whether `Name` is one of the bridge's files for client `Pid` with `Extension` (".dmp" or
// ".log"): acbridge-<pid>-<date>-<time>[...]<extension> (bridge/src/exit_watch.cpp, diag_log.cpp).
inline bool IsClientFile(const std::wstring& Name, unsigned long Pid, const std::wstring& Extension) {
	const std::wstring Prefix = L"acbridge-" + std::to_wstring(Pid) + L"-";
	return Name.size() > Prefix.size() + Extension.size() &&
		_wcsnicmp(Name.c_str(), Prefix.c_str(), Prefix.size()) == 0 &&
		_wcsicmp(Name.c_str() + Name.size() - Extension.size(), Extension.c_str()) == 0;
}

// The account password among the login arguments (argv[1..]): the value of -v (ACE), else the
// part of -a after its first ':' (GDLE's `-a account:password`). Each value option
// (-a/-v/-h/-p/-user) consumes its value, so a password or account that reads "-v" is a value.
inline std::wstring PasswordArgument(const std::vector<std::wstring>& Arguments) {
	std::wstring Password;
	std::wstring AccountPassword;
	for (size_t Index = 0; Index + 1 < Arguments.size(); ++Index) {
		if (rodat_detail::IsValueOption(Arguments[Index].c_str())) {
			if (_wcsicmp(Arguments[Index].c_str(), L"-v") == 0) {
				Password = Arguments[Index + 1];
			} else if (_wcsicmp(Arguments[Index].c_str(), L"-a") == 0) {
				const size_t Colon = Arguments[Index + 1].find(L':');
				AccountPassword = Colon == std::wstring::npos ? std::wstring()
					: Arguments[Index + 1].substr(Colon + 1);
			}
			++Index;
		}
	}
	return Password.empty() ? AccountPassword : Password;
}

// A password this short matches unrelated bytes all over a minidump, so blanking it would wreck
// the report; the host offers nothing then.
inline constexpr size_t kMinimumBlankableSecret = 4;

// The byte forms `Secret` can take in the client's memory or log: UTF-16LE (Windows' own command
// line), and the ANSI code page and UTF-8 (the narrow copies an ANSI program like acclient makes),
// each also ASCII-lowercased -- the client lowercases its whole -a argument, which for GDLE holds
// the password. Empty when a form cannot be made, so the caller sends nothing rather than a partly
// blanked file.
inline std::vector<std::string> SecretForms(const std::wstring& Secret) {
	std::wstring Lower = Secret;
	for (wchar_t& Character : Lower) {
		if (Character >= L'A' && Character <= L'Z') {
			Character = static_cast<wchar_t>(Character - L'A' + L'a');
		}
	}
	std::vector<std::string> Forms;
	const auto Add = [&Forms](const std::string& Form) {
		if (std::find(Forms.begin(), Forms.end(), Form) == Forms.end()) {
			Forms.push_back(Form);
		}
	};
	const std::wstring* const Texts[] = {&Secret, &Lower};
	for (const std::wstring* Text : Texts) {
		std::string Wide;
		for (const wchar_t Character : *Text) {
			Wide += static_cast<char>(Character & 0xFF);
			Wide += static_cast<char>((Character >> 8) & 0xFF);
		}
		Add(Wide);
		for (const UINT CodePage : {static_cast<UINT>(CP_ACP), static_cast<UINT>(CP_UTF8)}) {
			const DWORD Flags = CodePage == CP_UTF8 ? WC_ERR_INVALID_CHARS : 0;
			const int Length = WideCharToMultiByte(CodePage, Flags, Text->c_str(), static_cast<int>(Text->size()),
				nullptr, 0, nullptr, nullptr);
			if (Length <= 0) {
				return {};
			}
			std::string Narrow(static_cast<size_t>(Length), '\0');
			WideCharToMultiByte(CodePage, Flags, Text->c_str(), static_cast<int>(Text->size()), Narrow.data(),
				Length, nullptr, nullptr);
			Add(Narrow);
		}
	}
	return Forms;
}

// The forms to blank for `Password`: none for no password, nothing at all (std::nullopt) when it is
// too short to blank safely or cannot be encoded -- then no report is made.
inline std::optional<std::vector<std::string>> BlankableForms(const std::wstring& Password) {
	if (Password.empty()) {
		return std::vector<std::string>();
	}
	if (Password.size() < kMinimumBlankableSecret) {
		return std::nullopt;
	}
	std::vector<std::string> Forms = SecretForms(Password);
	if (Forms.empty()) {
		return std::nullopt;
	}
	return Forms;
}

// Blanks every copy of each of `Forms` in `Data`, in place so a minidump's offsets hold, and returns
// how many it blanked. It allocates nothing, so a crash handler can run it on a mapped dump file.
inline size_t BlankSecretInPlace(char* Data, size_t Size, const std::vector<std::string>& Forms) {
	size_t Count = 0;
	for (const std::string& Form : Forms) {
		if (Form.empty() || Form.size() > Size) {
			continue;
		}
		for (char* At = std::search(Data, Data + Size, Form.begin(), Form.end()); At != Data + Size;
			At = std::search(At + Form.size(), Data + Size, Form.begin(), Form.end())) {
			std::fill(At, At + Form.size(), '\0');
			++Count;
		}
	}
	return Count;
}

// BlankSecretInPlace over a whole buffer. The account password reaches acclient and the host on
// their command lines, so their memory can hold it; nothing is sent until it is gone.
inline size_t BlankSecret(std::string& Bytes, const std::vector<std::string>& Forms) {
	return BlankSecretInPlace(Bytes.data(), Bytes.size(), Forms);
}

// Mattekar's own processes that write a crash dump (crash_dump.h): the name prefixes their dumps
// and is the report's process tag.
inline constexpr wchar_t kHostProcess[] = L"mattekarhost";
inline constexpr wchar_t kFrontDoorProcess[] = L"frontdoor";

// <process>-<version>-<pid>-<yyyymmdd>-<hhmmss>.dmp into `Out`. Allocates nothing (a crash
// handler calls it); false when it does not fit.
inline bool FormatDumpName(wchar_t* Out, size_t Count, const wchar_t* Process, const wchar_t* Version,
	unsigned long Pid, const SYSTEMTIME& Time) {
	// _TRUNCATE: a name that does not fit returns -1 instead of calling the invalid-parameter handler.
	return _snwprintf_s(Out, Count, _TRUNCATE, L"%s-%s-%lu-%04u%02u%02u-%02u%02u%02u.dmp", Process, Version,
		Pid, Time.wYear, Time.wMonth, Time.wDay, Time.wHour, Time.wMinute, Time.wSecond) > 0;
}

// A crash dump one of Mattekar's own processes left: which one, and which release it ran.
struct PendingDump {
	std::wstring Process;
	std::wstring Version;
};

// The process and version in a FormatDumpName name; nothing for any other file (the bridge's
// acbridge-* dumps, logs, a name with a bad version).
inline std::optional<PendingDump> ParseDumpName(const std::wstring& Name) {
	const std::wstring Suffix = L".dmp";
	if (Name.size() <= Suffix.size() || _wcsicmp(Name.c_str() + Name.size() - Suffix.size(), Suffix.c_str()) != 0) {
		return std::nullopt;
	}
	for (const wchar_t* Process : {kHostProcess, kFrontDoorProcess}) {
		const std::wstring Prefix = std::wstring(Process) + L"-";
		if (Name.compare(0, Prefix.size(), Prefix) != 0) {
			continue;
		}
		const size_t VersionEnd = Name.find(L'-', Prefix.size());
		if (VersionEnd == std::wstring::npos) {
			return std::nullopt;
		}
		const std::wstring Version = Name.substr(Prefix.size(), VersionEnd - Prefix.size());
		if (!front_door::IsVersion(Version)) {
			return std::nullopt;
		}
		// The rest is exactly -<pid>-<yyyymmdd>-<hhmmss>.dmp.
		size_t At = VersionEnd + 1;
		auto Digits = [&](size_t Minimum, size_t Maximum) {
			const size_t Start = At;
			while (At < Name.size() && At - Start < Maximum && Name[At] >= L'0' && Name[At] <= L'9') {
				++At;
			}
			return At - Start >= Minimum;
		};
		auto Dash = [&]() { return At < Name.size() && Name[At++] == L'-'; };
		if (!Digits(1, 10) || !Dash() || !Digits(8, 8) || !Dash() || !Digits(6, 6) ||
			At != Name.size() - Suffix.size()) {
			return std::nullopt;
		}
		return PendingDump{Process, Version};
	}
	return std::nullopt;
}

// Whether `Bytes` still opens with a minidump's "MDMP" signature: a password can match it, and a
// dump whose header was blanked is worth nothing to Sentry.
inline bool IsMinidump(const char* Data, size_t Size) {
	return Size >= 4 && Data[0] == 'M' && Data[1] == 'D' && Data[2] == 'M' && Data[3] == 'P';
}

inline bool IsMinidump(const std::string& Bytes) {
	return IsMinidump(Bytes.data(), Bytes.size());
}

// One file in a multipart/form-data body.
struct FilePart {
	std::string Field;
	std::string FileName;
	const std::string* Bytes = nullptr;
};

// The upload body: the event attributes as the "sentry" field, then each file.
inline std::string MultipartBody(const std::string& Boundary, const std::string& Attributes,
	const std::vector<FilePart>& Files) {
	std::string Body = "--" + Boundary + "\r\nContent-Disposition: form-data; name=\"sentry\"\r\n\r\n" +
		Attributes + "\r\n";
	for (const FilePart& File : Files) {
		Body += "--" + Boundary + "\r\nContent-Disposition: form-data; name=\"" + File.Field +
			"\"; filename=\"" + File.FileName + "\"\r\nContent-Type: application/octet-stream\r\n\r\n";
		Body += *File.Bytes;
		Body += "\r\n";
	}
	Body += "--" + Boundary + "--\r\n";
	return Body;
}

}  // namespace crash_report
