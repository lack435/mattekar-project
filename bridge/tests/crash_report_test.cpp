// Legacy-client crash reports (#3521): which release a host reports, which bridge files belong to
// the crashed client, that the password is blanked in every form before upload, and the upload
// body Sentry's minidump endpoint reads.
#include "../tools/crash_report.h"

#include <cassert>
#include <cstdio>
#include <map>

int wmain() {
	using namespace crash_report;
	const std::wstring Root = L"C:\\Users\\p\\AppData\\Local\\Mattekar";
	const std::wstring Game = Root + L"\\versions\\2026.10.26.2\\game";
	std::map<std::wstring, std::string> Files{
		{Root + L"\\current.json", "{\"version\": \"2026.10.26.2\", \"channel\": \"beta\"}"}};
	auto Reader = [&Files](const std::wstring& Path, std::string& Text) {
		const auto Found = Files.find(Path);
		if (Found == Files.end()) {
			return false;
		}
		Text = Found->second;
		return true;
	};

	// A player install reports its version folder and setup's channel.
	const auto Release = ReadReleaseIdentity(Game, Reader);
	assert(Release && Release->Version == L"2026.10.26.2" && Release->Channel == L"beta");
	assert(GameArguments(*Release) == L" -MattekarRelease=2026.10.26.2 -MattekarChannel=beta");
	assert(SentryAttributes(*Release, "acclient") ==
		"{\"release\":\"mattekar@2026.10.26.2\",\"environment\":\"beta\","
		"\"tags\":{\"process\":\"acclient\",\"channel\":\"beta\"}}");
	// The host's own version folder wins: current.json may already name a newer release.
	Files[Root + L"\\current.json"] = "{\"version\": \"2026.10.27.1\", \"channel\": \"beta\"}";
	assert(ReadReleaseIdentity(Game, Reader)->Version == L"2026.10.26.2");

	// A developer's host (bridge\Release) has no release, so it never offers to send anything.
	assert(!ReadReleaseIdentity(L"C:\\src\\mattekar\\bridge\\Release", Reader));
	// Nor does an install whose record is missing, or whose channel is not a plain word: the
	// value goes into JSON and a command line unescaped.
	Files.clear();
	assert(!ReadReleaseIdentity(Game, Reader));
	Files[Root + L"\\current.json"] = "{\"version\": \"2026.10.26.2\", \"channel\": \"be\\\"ta\"}";
	assert(!ReadReleaseIdentity(Game, Reader));
	assert(!ParseCurrentChannel("{\"channel\": \"Beta\"}"));
	assert(!ParseCurrentChannel("{\"channel\": \"\"}"));
	assert(*ParseCurrentChannel("{\"channel\":\"stable\"}") == L"stable");

	// The bridge's files for client 4242 only, by extension; another pid's never.
	assert(IsClientFile(L"acbridge-4242-20261026-031500.dmp", 4242, L".dmp"));
	assert(IsClientFile(L"ACBRIDGE-4242-20261026-031500-1.LOG", 4242, L".log"));
	assert(!IsClientFile(L"acbridge-42421-20261026-031500.dmp", 4242, L".dmp"));
	assert(!IsClientFile(L"acbridge-4242-20261026-031500.log", 4242, L".dmp"));
	assert(!IsClientFile(L"acbridge-4242-.dmp", 4242, L".dmp"));

	// The password is -v's value; every value option consumes its value, so a password (or an
	// account) that reads "-v" is still a value.
	assert(PasswordArgument({L"-a", L"acct", L"-v", L"hunter", L"-h", L"host"}) == L"hunter");
	assert(PasswordArgument({L"-a", L"acct", L"-v", L"-v", L"-h", L"host"}) == L"-v");
	assert(PasswordArgument({L"-a", L"-v", L"-v", L"real", L"-h", L"host"}) == L"real");
	assert(PasswordArgument({L"-V", L"Hunter"}) == L"Hunter");
	assert(PasswordArgument({L"-a", L"acct"}).empty());
	assert(PasswordArgument({L"-v"}).empty());
	// GDLE (#3778): `-a account:password`, the password being everything after the first ':'.
	assert(PasswordArgument({L"-h", L"host", L"-p", L"9050", L"-a", L"acct:pa:ss"}) == L"pa:ss");
	assert(PasswordArgument({L"-a", L"acct:x", L"-v", L"hunter"}) == L"hunter");  // -v wins
	assert(PasswordArgument({L"-user", L"-a", L"-a", L"acct"}).empty());  // -user's value, no colon
	// The client lowercases -a, so a GDLE password is also blanked lowercased.
	std::string Lowered = "acct:hunter2x";
	BlankSecret(Lowered, SecretForms(L"HUNTER2x"));
	assert(Lowered == std::string("acct:") + std::string(8, '\0'));

	// The password is blanked as UTF-16LE (a command line) and as its narrow copies, every copy.
	std::string Bytes = std::string("x") + std::string("h\0u\0n\0t\0e\0r\0", 12) + "--hunter--hunter";
	assert(BlankSecret(Bytes, SecretForms(L"hunter")) == 3);
	assert(Bytes.find("hunter") == std::string::npos);
	assert(Bytes.find(std::string("h\0u\0n\0", 6)) == std::string::npos);
	assert(Bytes.size() == 1 + 12 + 16);  // blanked in place, so the dump's offsets hold
	assert(Bytes.substr(13, 2) == "--");
	// Non-ASCII: UTF-16LE, UTF-8 and the ANSI code page (an ANSI program's narrow copy).
	char Ansi[8] = {};
	const int AnsiLength = WideCharToMultiByte(CP_ACP, 0, L"p\x00E4ss", 4, Ansi, sizeof(Ansi), nullptr, nullptr);
	std::string Accented = std::string("p\xC3\xA4ss") + std::string("p\0\xE4\0s\0s\0", 8) +
		std::string(Ansi, static_cast<size_t>(AnsiLength));
	BlankSecret(Accented, SecretForms(L"p\x00E4ss"));
	assert(Accented == std::string(Accented.size(), '\0'));
	// A character outside the BMP is one UTF-8 sequence, not two halves.
	const std::vector<std::string> Emoji = SecretForms(L"ab\xD83D\xDE00" L"cd");
	assert(std::find(Emoji.begin(), Emoji.end(), std::string("ab\xF0\x9F\x98\x80" "cd")) != Emoji.end());
	// A password that matches the minidump signature blanks it, and that dump is not sent.
	std::string Header("MDMP\x93\xA7", 6);
	assert(IsMinidump(Header));
	BlankSecret(Header, SecretForms(L"MDMP"));
	assert(!IsMinidump(Header));
	assert(!IsMinidump("MDM"));
	// An unpaired surrogate cannot be encoded, so the caller sends nothing.
	assert(SecretForms(L"ab\xD83D" L"cd").empty());

	// The body: the attributes as the "sentry" field, then each file, then the closing boundary.
	const std::string Dump("MDMP\0\x01", 6);
	const std::string Log = "log";
	const std::string Body = MultipartBody("B", "{}", {{"upload_file_minidump", "a.dmp", &Dump},
		{"acbridge_log", "a.log", &Log}});
	assert(Body ==
		"--B\r\nContent-Disposition: form-data; name=\"sentry\"\r\n\r\n{}\r\n"
		"--B\r\nContent-Disposition: form-data; name=\"upload_file_minidump\"; filename=\"a.dmp\"\r\n"
		"Content-Type: application/octet-stream\r\n\r\n" + Dump + "\r\n"
		"--B\r\nContent-Disposition: form-data; name=\"acbridge_log\"; filename=\"a.log\"\r\n"
		"Content-Type: application/octet-stream\r\n\r\nlog\r\n"
		"--B--\r\n");
	assert(UploadPath() == L"/api/4512320000688128/minidump/?sentry_key=3e7dbccfa70482a0b57f912c8a32b51a");

	// The forms a report blanks: none without a password, no report at all when it is too short or
	// cannot be encoded.
	assert(BlankableForms(L"") && BlankableForms(L"")->empty());
	assert(!BlankableForms(L"abc"));
	assert(!BlankableForms(L"ab\xD83D" L"cd"));
	assert(BlankableForms(L"hunter") && !BlankableForms(L"hunter")->empty());

	// The crash filter blanks in place, in a buffer it does not own (a mapped dump file).
	char Mapped[] = "MDMP..hunter..h\0u\0n\0t\0e\0r\0..";
	const size_t MappedSize = sizeof(Mapped) - 1;
	assert(BlankSecretInPlace(Mapped, MappedSize, *BlankableForms(L"hunter")) == 2);
	assert(std::string(Mapped, MappedSize).find("hunter") == std::string::npos);
	assert(IsMinidump(Mapped, MappedSize) && !IsMinidump(Mapped, 3));
	assert(BlankSecretInPlace(Mapped, 3, *BlankableForms(L"hunter")) == 0);  // longer than the data

	// Dump names: the host's and the front door's round-trip; the bridge's and others are not theirs.
	SYSTEMTIME Time{};
	Time.wYear = 2026;
	Time.wMonth = 10;
	Time.wDay = 26;
	Time.wHour = 4;
	Time.wMinute = 5;
	Time.wSecond = 6;
	wchar_t DumpName[160] = {};
	assert(FormatDumpName(DumpName, 160, kHostProcess, L"2026.10.26.2", 4242, Time));
	assert(std::wstring(DumpName) == L"mattekarhost-2026.10.26.2-4242-20261026-040506.dmp");
	const auto Host = ParseDumpName(DumpName);
	assert(Host && Host->Process == kHostProcess && Host->Version == L"2026.10.26.2");
	const auto FrontDoor = ParseDumpName(L"frontdoor-2026.10.27.1-77-20261027-000000.DMP");
	assert(FrontDoor && FrontDoor->Process == kFrontDoorProcess && FrontDoor->Version == L"2026.10.27.1");
	assert(!ParseDumpName(L"acbridge-4242-20261026-031500.dmp"));
	assert(!ParseDumpName(L"mattekarhost-2026.10.26.2-4242-20261026-040506.log"));
	assert(!ParseDumpName(L"mattekarhost-dev-4242-20261026-040506.dmp"));
	assert(!ParseDumpName(L"mattekarhost-2026.10.26.2.dmp"));
	// The whole -<pid>-<date>-<time> suffix must be there: a foreign file never reaches the offer.
	assert(!ParseDumpName(L"mattekarhost-2026.10.26.2-foreign.dmp"));
	assert(!ParseDumpName(L"mattekarhost-2026.10.26.2-4242-2026102-040506.dmp"));
	assert(!ParseDumpName(L"mattekarhost-2026.10.26.2-4242-20261026-040506x.dmp"));
	assert(!ParseDumpName(L"mattekarhost-2026.10.26.2-4242-20261026-040506.dmp.partial"));
	assert(!FormatDumpName(DumpName, 8, kHostProcess, L"2026.10.26.2", 4242, Time));  // does not fit

	std::puts("crash_report_test: ok");
	return 0;
}
