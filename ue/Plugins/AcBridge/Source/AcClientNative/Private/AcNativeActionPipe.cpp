#include "AcNativeActionPipe.h"

#include "Containers/Array.h"
#include "Containers/StringConv.h"
#include "HAL/UnrealMemory.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
// windows.h's LoadImage macro would rename FAcNativeAllegianceTitles::LoadImage in a later unity file.
#undef LoadImage
#endif

FAcNativeActionPipe::~FAcNativeActionPipe()
{
	Close();
}

bool FAcNativeActionPipe::Open(const FString& PipeName)
{
#if PLATFORM_WINDOWS
	Close();
	HANDLE NewPipe = CreateNamedPipeW(*PipeName, PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
		PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_NOWAIT | PIPE_REJECT_REMOTE_CLIENTS,
		1, sizeof(AcDecal::FReply), AcDecal::MaxRequestBytes, 0, nullptr);
	if (NewPipe == INVALID_HANDLE_VALUE)
	{
		return false;
	}
	Pipe = NewPipe;
	return true;
#else
	return false;
#endif
}

void FAcNativeActionPipe::Close()
{
	Disconnect();
#if PLATFORM_WINDOWS
	if (Pipe)
	{
		CloseHandle(Pipe);
		Pipe = nullptr;
	}
#endif
}

uint32 FAcNativeActionPipe::GetClientProcessId() const
{
#if PLATFORM_WINDOWS
	ULONG ClientProcess = 0;
	if (bConnected && GetNamedPipeClientProcessId(Pipe, &ClientProcess))
	{
		return static_cast<uint32>(ClientProcess);
	}
#endif
	return 0;
}

void FAcNativeActionPipe::Disconnect()
{
#if PLATFORM_WINDOWS
	if (Pipe && bConnected)
	{
		DisconnectNamedPipe(Pipe);
	}
#endif
	bConnected = false;
	bReplied = false;
	ConnectedAt = 0;
	RequestTicket = 0;
	Request = {};
	RequestText.Reset();
}

bool FAcNativeActionPipe::Receive(AcDecal::FRequest& OutRequest, uint64& OutTicket)
{
#if PLATFORM_WINDOWS
	if (!Pipe)
	{
		return false;
	}
	const uint64 Now = GetTickCount64();
	if (!bConnected)
	{
		if (!ConnectNamedPipe(Pipe, nullptr))
		{
			const DWORD Error = GetLastError();
			if (Error != ERROR_PIPE_CONNECTED)
			{
				if (Error == ERROR_NO_DATA)
				{
					DisconnectNamedPipe(Pipe);
				}
				return false;
			}
		}
		bConnected = true;
		ConnectedAt = Now;
	}
	if (Request.RequestId)
	{
		if (Now > Request.DeadlineMilliseconds || !PeekNamedPipe(Pipe, nullptr, 0, nullptr, nullptr, nullptr))
		{
			Disconnect();
		}
		return false;
	}

	// One message: the request, then a ChatText request's line as UTF-16LE. A longer message
	// fails the read with ERROR_MORE_DATA and drops the connection.
	alignas(AcDecal::FRequest) uint8 Message[AcDecal::MaxRequestBytes];
	DWORD Read = 0;
	if (!ReadFile(Pipe, Message, sizeof(Message), &Read, nullptr))
	{
		if (GetLastError() != ERROR_NO_DATA || Now - ConnectedAt > AcDecal::ActionTimeoutMilliseconds)
		{
			Disconnect();
		}
		return false;
	}
	AcDecal::FRequest Candidate;
	if (Read >= sizeof(Candidate))
	{
		FMemory::Memcpy(&Candidate, Message, sizeof(Candidate));
	}
	const uint32 TextBytes = Read >= sizeof(Candidate) ? Read - sizeof(Candidate) : 0;
	// A ChatText or RunCommand line, or a FellowshipCreate name, follows its request; no other request carries text.
	const bool bText = Candidate.Action == AcDecal::EAction::ChatText || Candidate.Action == AcDecal::EAction::RunCommand
		|| Candidate.Action == AcDecal::EAction::FellowshipCreate;
	const uint32 MaxTextBytes = (Candidate.Action == AcDecal::EAction::ChatText
		? AcDecal::ChatTextMaxChars : AcDecal::ChatCommandMaxChars) * 2u;
	const bool bTextValid = bText ? TextBytes != 0 && TextBytes % 2 == 0 && TextBytes <= MaxTextBytes : TextBytes == 0;
	if (Read < sizeof(Candidate) || !bTextValid || Candidate.Version != AcDecal::ActionVersion || !Candidate.RequestId
		|| Candidate.DeadlineMilliseconds < Now
		|| Candidate.DeadlineMilliseconds - Now > AcDecal::ActionTimeoutMilliseconds)
	{
		Disconnect();
		return false;
	}
	RequestText.Reset();
	if (bText)
	{
		const int32 Characters = static_cast<int32>(TextBytes / 2);
		TArray<UTF16CHAR> Units;
		Units.SetNumUninitialized(Characters);
		FMemory::Memcpy(Units.GetData(), Message + sizeof(Candidate), TextBytes);
		RequestText = FString(StringCast<TCHAR>(Units.GetData(), Characters));
	}
	Request = Candidate;
	RequestTicket = ++NextTicket;
	OutRequest = Candidate;
	OutTicket = RequestTicket;
	return true;
#else
	return false;
#endif
}

void FAcNativeActionPipe::Reply(uint64 Ticket, AcDecal::EResult Result, uint32 Detail)
{
#if PLATFORM_WINDOWS
	if (!bConnected || !Request.RequestId || bReplied || Ticket != RequestTicket)
	{
		return;
	}
	const AcDecal::FReply Reply{AcDecal::ActionVersion, Request.RequestId, Request.PlayerId, Result, Detail};
	DWORD Written = 0;
	if (GetTickCount64() > Request.DeadlineMilliseconds
		|| !WriteFile(Pipe, &Reply, sizeof(Reply), &Written, nullptr) || Written != sizeof(Reply))
	{
		Disconnect();
		return;
	}
	// Keep the pipe connected until the client reads the reply and closes its end.
	bReplied = true;
#endif
}
