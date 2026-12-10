// The lobby link transport behind lobby_pipe.h (ADR 0054).
#include "lobby_pipe.h"

#include <deque>
#include <tlhelp32.h>

#include "ac_lobby_link.h"
#include "crash_dump.h"
#include "decal_inject.h"
#include "native_launcher_login.h"

namespace lobby_pipe {

static HANDLE GPipe = INVALID_HANDLE_VALUE;
static HANDLE GArrived = nullptr;    // manual-reset: set while GInbox is non-empty or GBroken
static HANDLE GWriteDone = nullptr;  // the main thread's write completion
static CRITICAL_SECTION GLock;
static std::deque<std::vector<uint8_t>> GInbox;
static volatile LONG GBroken = 0;
static LogFunction GLog = nullptr;

static void MarkBroken() {
	InterlockedExchange(&GBroken, 1);
	SetEvent(GArrived);
}

bool IsBroken() {
	return InterlockedCompareExchange(&GBroken, 0, 0) != 0;
}

HANDLE Arrived() {
	return GArrived;
}

std::wstring PipeName(DWORD HostPid) {
	std::wstring Name;
	for (const char* Character = AC_LOBBY_PIPE_PREFIX; *Character; ++Character) {
		Name += static_cast<wchar_t>(*Character);
	}
	return Name + std::to_wstring(HostPid);
}

bool Create(const std::wstring& Name, LogFunction Log) {
	GLog = Log;
	InitializeCriticalSection(&GLock);
	GArrived = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	GWriteDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	if (!GArrived || !GWriteDone) {
		GLog("[host] lobby pipe: CreateEvent failed: %lu", GetLastError());
		return false;
	}
	// An explicit DACL for the current user alone: the default pipe DACL also lets Everyone
	// read, and a login request carries the password.
	HANDLE Token = nullptr;
	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Token)) {
		GLog("[host] lobby pipe: OpenProcessToken failed: %lu", GetLastError());
		return false;
	}
	DWORD UserSize = 0;
	GetTokenInformation(Token, TokenUser, nullptr, 0, &UserSize);
	std::vector<DWORD> UserBuffer((UserSize + sizeof(DWORD) - 1) / sizeof(DWORD) + 1);
	const bool bUser = UserSize != 0 &&
		GetTokenInformation(Token, TokenUser, UserBuffer.data(), UserSize, &UserSize);
	CloseHandle(Token);
	if (!bUser) {
		GLog("[host] lobby pipe: GetTokenInformation failed: %lu", GetLastError());
		return false;
	}
	PSID User = reinterpret_cast<TOKEN_USER*>(UserBuffer.data())->User.Sid;
	const DWORD AclSize = sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) - sizeof(DWORD) + GetLengthSid(User);
	std::vector<DWORD> AclBuffer((AclSize + sizeof(DWORD) - 1) / sizeof(DWORD));
	PACL Acl = reinterpret_cast<PACL>(AclBuffer.data());
	SECURITY_DESCRIPTOR Descriptor{};
	if (!InitializeAcl(Acl, AclSize, ACL_REVISION) ||
		!AddAccessAllowedAce(Acl, ACL_REVISION, FILE_GENERIC_READ | FILE_GENERIC_WRITE, User) ||
		!InitializeSecurityDescriptor(&Descriptor, SECURITY_DESCRIPTOR_REVISION) ||
		!SetSecurityDescriptorDacl(&Descriptor, TRUE, Acl, FALSE)) {
		GLog("[host] lobby pipe: building its security descriptor failed: %lu", GetLastError());
		return false;
	}
	SECURITY_ATTRIBUTES Security{sizeof(Security), &Descriptor, FALSE};
	GPipe = CreateNamedPipeW(Name.c_str(),
		PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE | FILE_FLAG_OVERLAPPED,
		PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
		1, 8192, 8192, 0, &Security);
	if (GPipe == INVALID_HANDLE_VALUE) {
		GLog("[host] lobby pipe: CreateNamedPipe failed: %lu", GetLastError());
		return false;
	}
	return true;
}

// Reads exactly Size bytes on the reader thread's own event. False on EOF or an error.
static bool ReadExact(HANDLE Event, uint8_t* Out, DWORD Size) {
	DWORD Done = 0;
	while (Done < Size) {
		OVERLAPPED Overlapped{};
		Overlapped.hEvent = Event;
		DWORD Got = 0;
		if (!ReadFile(GPipe, Out + Done, Size - Done, nullptr, &Overlapped) &&
			GetLastError() != ERROR_IO_PENDING) {
			return false;
		}
		if (!GetOverlappedResult(GPipe, &Overlapped, &Got, TRUE) || Got == 0) {
			return false;
		}
		Done += Got;
	}
	return true;
}

static DWORD WINAPI Reader(void*) {
	HANDLE Event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	for (;;) {
		uint8_t Prefix[4]{};
		if (!Event || !ReadExact(Event, Prefix, 4)) {
			break;
		}
		const uint32_t Length = AcLobby_BodyLength(Prefix);
		std::vector<uint8_t> Body(Length);
		if (Length == 0u || !ReadExact(Event, Body.data(), Length) ||
			AcLobby_Kind(Body.data(), Length) == 0u) {
			GLog("[host] lobby link: malformed frame from UE; closing the link");
			break;
		}
		EnterCriticalSection(&GLock);
		GInbox.push_back(std::move(Body));
		SetEvent(GArrived);
		LeaveCriticalSection(&GLock);
	}
	GLog("[host] lobby link closed");
	MarkBroken();
	if (Event) {
		CloseHandle(Event);
	}
	return 0;
}

// Packaged UE may have a bootstrap process above the process that opens the link.
static bool IsUeClient(HANDLE Ue) {
	ULONG Client = 0;
	if (!GetNamedPipeClientProcessId(GPipe, &Client)) {
		return false;
	}
	const DWORD Expected = GetProcessId(Ue);
	if (Client == Expected) {
		return true;
	}
	HANDLE Snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (Snapshot == INVALID_HANDLE_VALUE) {
		return false;
	}
	std::vector<PROCESSENTRY32W> Processes;
	PROCESSENTRY32W Entry{};
	Entry.dwSize = sizeof(Entry);
	if (Process32FirstW(Snapshot, &Entry)) {
		do {
			Processes.push_back(Entry);
		} while (Process32NextW(Snapshot, &Entry));
	}
	CloseHandle(Snapshot);
	for (size_t Depth = 0; Client && Depth < Processes.size(); ++Depth) {
		DWORD Parent = 0;
		for (const PROCESSENTRY32W& Process : Processes) {
			if (Process.th32ProcessID == Client) {
				Parent = Process.th32ParentProcessID;
				break;
			}
		}
		if (Parent == Expected) {
			return true;
		}
		Client = Parent;
	}
	return false;
}

bool Connect(HANDLE Ue, bool bVerifyClient) {
	OVERLAPPED Overlapped{};
	Overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	if (!Overlapped.hEvent) {
		return false;
	}
	bool bConnected = false;
	if (ConnectNamedPipe(GPipe, &Overlapped) || GetLastError() == ERROR_PIPE_CONNECTED) {
		bConnected = true;
	} else if (GetLastError() == ERROR_IO_PENDING) {
		HANDLE Waits[2] = {Overlapped.hEvent, Ue};
		DWORD Ignored = 0;
		if (WaitForMultipleObjects(2, Waits, FALSE, INFINITE) == WAIT_OBJECT_0) {
			bConnected = GetOverlappedResult(GPipe, &Overlapped, &Ignored, FALSE) != FALSE;
		} else {
			CancelIoEx(GPipe, &Overlapped);
			GetOverlappedResult(GPipe, &Overlapped, &Ignored, TRUE);
		}
	} else {
		GLog("[host] lobby pipe: ConnectNamedPipe failed: %lu", GetLastError());
	}
	CloseHandle(Overlapped.hEvent);
	if (!bConnected) {
		return false;
	}
	if (bVerifyClient && !IsUeClient(Ue)) {
		GLog("[host] launcher login: refusing a pipe client outside the UE process tree");
		return false;
	}
	HANDLE Thread = CreateThread(nullptr, 0, Reader, nullptr, 0, nullptr);
	if (!Thread) {
		GLog("[host] lobby link: reader thread failed: %lu", GetLastError());
		return false;
	}
	CloseHandle(Thread);
	return true;
}

bool Take(std::vector<uint8_t>& OutBody, uint8_t& OutKind) {
	EnterCriticalSection(&GLock);
	const bool bAny = !GInbox.empty();
	if (bAny) {
		OutBody = std::move(GInbox.front());
		GInbox.pop_front();
		OutKind = AcLobby_Kind(OutBody.data(), static_cast<uint32_t>(OutBody.size()));
	}
	if (GInbox.empty() && !IsBroken()) {
		ResetEvent(GArrived);
	}
	LeaveCriticalSection(&GLock);
	return bAny;
}

static bool SendFrame(const uint8_t* Frame, uint32_t Size) {
	if (IsBroken()) {
		return false;
	}
	OVERLAPPED Overlapped{};
	Overlapped.hEvent = GWriteDone;
	DWORD Written = 0;
	if ((!WriteFile(GPipe, Frame, Size, nullptr, &Overlapped) && GetLastError() != ERROR_IO_PENDING) ||
		!GetOverlappedResult(GPipe, &Overlapped, &Written, TRUE) || Written != Size) {
		GLog("[host] lobby link: write failed (%lu); closing the link", GetLastError());
		MarkBroken();
		return false;
	}
	return true;
}

bool Send(uint8_t Kind, std::initializer_list<Field> Fields) {
	uint8_t Frame[AC_LOBBY_MAX_BODY + 4];
	AcLobbyWriter Writer;
	AcLobby_Begin(&Writer, Frame, sizeof(Frame), Kind);
	for (const Field& Each : Fields) {
		AcLobby_AddField(&Writer, Each.Key, Each.Value.data(), static_cast<uint32_t>(Each.Value.size()));
	}
	const uint32_t Size = AcLobby_Finish(&Writer);
	if (Size == 0u) {
		GLog("[host] lobby link: message %u did not fit a frame; not sent", static_cast<unsigned>(Kind));
		SecureZeroMemory(Frame, sizeof(Frame));
		return false;
	}
	const bool bSent = SendFrame(Frame, Size);
	SecureZeroMemory(Frame, sizeof(Frame));
	return bSent;
}

bool SendLauncherLogin(const native_launcher_login::Request& Login) {
	uint8_t Frame[AC_LOBBY_MAX_BODY + 4]{};
	const uint32_t Size = native_launcher_login::Encode(Login, Frame, sizeof(Frame));
	const bool bSent = Size != 0 && SendFrame(Frame, Size);
	SecureZeroMemory(Frame, sizeof(Frame));
	return bSent;
}

std::string Text(const std::wstring& Text) {
	const int Size = WideCharToMultiByte(CP_UTF8, 0, Text.c_str(), static_cast<int>(Text.size()),
		nullptr, 0, nullptr, nullptr);
	std::string Out(Size > 0 ? static_cast<size_t>(Size) : 0u, '\0');
	if (Size > 0) {
		WideCharToMultiByte(CP_UTF8, 0, Text.c_str(), static_cast<int>(Text.size()), Out.data(), Size,
			nullptr, nullptr);
	}
	if (Out.size() > AC_LOBBY_MAX_FIELD) {
		size_t Cut = AC_LOBBY_MAX_FIELD;
		while (Cut > 0 && (static_cast<unsigned char>(Out[Cut]) & 0xC0u) == 0x80u) {
			--Cut;
		}
		Out.resize(Cut);
	}
	return Out;
}

bool ReadField(const std::vector<uint8_t>& Body, uint8_t Key, std::wstring& OutValue) {
	OutValue.clear();
	const char* Value = nullptr;
	uint32_t Length = 0;
	if (!AcLobby_FindField(Body.data(), static_cast<uint32_t>(Body.size()), Key, &Value, &Length) ||
		Length == 0u) {
		return true;
	}
	const int Size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, Value, static_cast<int>(Length),
		nullptr, 0);
	if (Size <= 0) {
		return false;
	}
	OutValue.assign(static_cast<size_t>(Size), L'\0');
	MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, Value, static_cast<int>(Length), OutValue.data(), Size);
	return true;
}

std::wstring ReadLogin(const std::vector<uint8_t>& Body, lobby_login::Login& OutLogin,
                       std::wstring& OutServerName) {
	lobby_login::Request Request;
	// A refused login's password is in this process's memory all the same, so a later crash
	// dump must blank it too.
	const bool bPassword = ReadField(Body, AC_LOBBY_FIELD_PASSWORD, Request.Password);
	if (bPassword) {
		crash_dump::AddPassword(Request.Password);
	}
	std::wstring Problem;
	if (!bPassword ||
		!ReadField(Body, AC_LOBBY_FIELD_SERVER_NAME, OutServerName) ||
		!ReadField(Body, AC_LOBBY_FIELD_HOST, Request.Host) ||
		!ReadField(Body, AC_LOBBY_FIELD_PORT, Request.Port) ||
		!ReadField(Body, AC_LOBBY_FIELD_EMULATOR, Request.Emulator) ||
		!ReadField(Body, AC_LOBBY_FIELD_ACCOUNT, Request.Account) ||
		!ReadField(Body, AC_LOBBY_FIELD_DECAL, Request.Decal) ||
		!ReadField(Body, AC_LOBBY_FIELD_DAT_DIRECTORY, OutLogin.DatDirectory)) {
		Problem = L"The login request could not be read.";
	} else {
		Problem = lobby_login::Validate(Request, OutLogin);
	}
	// Load Decal: refused before any client exists when Decal cannot load (ADR 0054 "Decal").
	if (Problem.empty() && OutLogin.bDecal) {
		Problem = decal_inject::Locate(OutLogin.DecalInject, GLog);
	}
	if (!Request.Password.empty()) {
		SecureZeroMemory(Request.Password.data(), Request.Password.size() * sizeof(wchar_t));
	}
	return Problem;
}

}  // namespace lobby_pipe
