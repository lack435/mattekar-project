// The crash filter behind crash_dump.h. Arm() prepares everything and starts a writer thread
// with its own stack; at crash time the filter only hands that thread the exception and waits, so
// a stack overflow on the faulting thread does not stop the dump. The writer formats into fixed
// buffers, writes <name>.partial (a name the front door never offers), blanks the password through
// a mapped view of the file, and only then renames it to <name>.dmp. The file is delete-on-close
// until it is clean, so a failure, or the process ending mid-write, leaves no unblanked copy.
// None of this allocates: a crash may have corrupted the heap.
#include "crash_dump.h"

#include <windows.h>
#include <dbghelp.h>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "crash_report.h"
#include "crash_report_offer.h"

#pragma comment(lib, "dbghelp.lib")

namespace crash_dump {

static std::wstring GDirectory;
static std::wstring GProcess;
static std::wstring GVersion;
// The forms to blank. AddPassword replaces the set while another thread may be dumping, so it is
// swapped as one pointer and an old set is never freed (a few bytes per login). Null after a
// password that cannot be blanked: no dump is written at all then.
static std::vector<std::string>* volatile GPasswordForms = nullptr;
static HANDLE GRequest = nullptr;  // the filter -> the writer: a crash to dump
static HANDLE GDone = nullptr;     // the writer -> the filter: finished
static EXCEPTION_POINTERS* GPointers = nullptr;
static DWORD GFaultingThread = 0;
static LONG GHandling = 0;

// Blanks the password in the written dump through a file mapping. False when that fails, or when
// the blanking destroyed the dump's signature (the password matched it).
static bool BlankDump(HANDLE File, const std::vector<std::string>& Forms) {
	LARGE_INTEGER Size{};
	if (!GetFileSizeEx(File, &Size) || Size.QuadPart <= 0) {
		return false;
	}
	HANDLE Mapping = CreateFileMappingW(File, nullptr, PAGE_READWRITE, 0, 0, nullptr);
	if (!Mapping) {
		return false;
	}
	char* const View = static_cast<char*>(MapViewOfFile(Mapping, FILE_MAP_WRITE, 0, 0, 0));
	bool bClean = false;
	if (View) {
		const size_t Bytes = static_cast<size_t>(Size.QuadPart);
		crash_report::BlankSecretInPlace(View, Bytes, Forms);
		bClean = crash_report::IsMinidump(View, Bytes) && FlushViewOfFile(View, 0);
		UnmapViewOfFile(View);
	}
	CloseHandle(Mapping);
	return bClean;
}

static void WriteDump() {
	const std::vector<std::string>* const Forms = GPasswordForms;
	if (!Forms) {
		return;  // a password that cannot be blanked: no dump rather than one that carries it
	}
	SYSTEMTIME Now;
	GetLocalTime(&Now);
	wchar_t Name[160] = {};
	wchar_t Final[MAX_PATH * 2] = {};
	wchar_t Partial[MAX_PATH * 2] = {};
	if (!crash_report::FormatDumpName(Name, 160, GProcess.c_str(), GVersion.c_str(), GetCurrentProcessId(), Now) ||
		_snwprintf_s(Final, MAX_PATH * 2, _TRUNCATE, L"%s\\%s", GDirectory.c_str(), Name) <= 0 ||
		_snwprintf_s(Partial, MAX_PATH * 2, _TRUNCATE, L"%s.partial", Final) <= 0) {
		return;
	}
	HANDLE File = CreateFileW(Partial, GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr, CREATE_ALWAYS,
		FILE_ATTRIBUTE_NORMAL, nullptr);
	if (File == INVALID_HANDLE_VALUE) {
		return;
	}
	// Delete-on-close from the start, cleared only for a clean dump: if the process ends at any
	// point before that (the filter's wait timed out, another fault), Windows closes the handle and
	// the file goes with it. Nothing else can open it meanwhile (no sharing).
	FILE_DISPOSITION_INFO Disposition{TRUE};
	if (!SetFileInformationByHandle(File, FileDispositionInfo, &Disposition, sizeof(Disposition))) {
		CloseHandle(File);
		DeleteFileW(Partial);  // still empty: nothing was written
		return;
	}
	MINIDUMP_EXCEPTION_INFORMATION Exception{GFaultingThread, GPointers, FALSE};
	bool bClean = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), File, MiniDumpNormal,
		&Exception, nullptr, nullptr) && BlankDump(File, *Forms);
	if (bClean) {
		Disposition.DeleteFile = FALSE;
		bClean = SetFileInformationByHandle(File, FileDispositionInfo, &Disposition, sizeof(Disposition)) != FALSE;
	}
	CloseHandle(File);
	if (bClean && !MoveFileExW(Partial, Final, MOVEFILE_REPLACE_EXISTING)) {
		DeleteFileW(Partial);  // blanked, but never offered under a .partial name either way
	}
}

static DWORD WINAPI Writer(void*) {
	WaitForSingleObject(GRequest, INFINITE);
	WriteDump();
	SetEvent(GDone);
	return 0;
}

static LONG WINAPI Filter(EXCEPTION_POINTERS* Pointers) {
	// One dump per process, even when another thread faults while this one is waiting.
	if (InterlockedExchange(&GHandling, 1) == 0) {
		GPointers = Pointers;
		GFaultingThread = GetCurrentThreadId();
		SetEvent(GRequest);
		WaitForSingleObject(GDone, 60000);
	}
	return EXCEPTION_CONTINUE_SEARCH;  // Windows' own handling ends the process as before
}

void Arm(const wchar_t* Process, const std::wstring& Version, const std::wstring& Password) {
	const std::optional<std::vector<std::string>> Forms = crash_report::BlankableForms(Password);
	const std::wstring Directory = crash_report::CrashDirectory();
	if (!Forms || Directory.empty() || GRequest) {
		return;
	}
	CreateDirectoryW(Directory.substr(0, Directory.find_last_of(L'\\')).c_str(), nullptr);
	CreateDirectoryW(Directory.c_str(), nullptr);
	GDirectory = Directory;
	GProcess = Process;
	GVersion = Version;
	GPasswordForms = new std::vector<std::string>(*Forms);
	GRequest = CreateEventW(nullptr, FALSE, FALSE, nullptr);
	GDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	HANDLE Thread = GRequest && GDone ? CreateThread(nullptr, 256 * 1024, Writer, nullptr, 0, nullptr) : nullptr;
	if (!Thread) {
		return;  // no writer, no filter: the process crashes as it would without this
	}
	CloseHandle(Thread);
	SetUnhandledExceptionFilter(Filter);
}

void AddPassword(const std::wstring& Password) {
	const std::vector<std::string>* const Current = GPasswordForms;
	if (!GRequest || !Current || Password.empty()) {
		return;  // unarmed, already off, or nothing to add
	}
	const std::optional<std::vector<std::string>> Forms = crash_report::BlankableForms(Password);
	std::vector<std::string>* Next = nullptr;
	if (Forms) {
		Next = new std::vector<std::string>(*Current);
		for (const std::string& Form : *Forms) {
			if (std::find(Next->begin(), Next->end(), Form) == Next->end()) {
				Next->push_back(Form);
			}
		}
	}
	// Only this process's main thread adds passwords, so a plain exchange is enough; the writer
	// reads the pointer once and keeps whichever set it saw.
	InterlockedExchangePointer(reinterpret_cast<void* volatile*>(&GPasswordForms), Next);
}

}  // namespace crash_dump
