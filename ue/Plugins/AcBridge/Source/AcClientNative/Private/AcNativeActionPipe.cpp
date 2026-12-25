#include "AcNativeActionPipe.h"

#include "Containers/Array.h"
#include "Containers/StringConv.h"
#include "HAL/UnrealMemory.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include "ac_decal_action_pipe_win32.h"
#include "Windows/HideWindowsPlatformTypes.h"
// windows.h's LoadImage macro would rename FAcNativeAllegianceTitles::LoadImage in a later unity file.
#undef LoadImage
#endif

FAcNativeActionPipe::FAcNativeActionPipe() = default;
FAcNativeActionPipe::~FAcNativeActionPipe() = default;

bool FAcNativeActionPipe::Open(const FString& PipeName)
{
#if PLATFORM_WINDOWS
	Close();
	Pipe = MakeUnique<AcDecal::FActionPipeWin32>();
	if (!Pipe->Open(*PipeName))
	{
		Pipe.Reset();
		return false;
	}
	return true;
#else
	return false;
#endif
}

void FAcNativeActionPipe::Close()
{
#if PLATFORM_WINDOWS
	Pipe.Reset();
#endif
	Reconnect();
}

bool FAcNativeActionPipe::IsOpen() const
{
#if PLATFORM_WINDOWS
	return Pipe.IsValid();
#else
	return false;
#endif
}

uint32 FAcNativeActionPipe::GetClientProcessId() const
{
#if PLATFORM_WINDOWS
	if (Pipe)
	{
		return Pipe->GetClientProcessId();
	}
#endif
	return 0;
}

void FAcNativeActionPipe::Reconnect()
{
#if PLATFORM_WINDOWS
	if (Pipe)
	{
		Pipe->Reconnect();
	}
#endif
	bReplied = false;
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
	if (Request.RequestId)
	{
		if (Now <= Request.DeadlineMilliseconds && Pipe->IsClientAlive())
		{
			return false;
		}
		// Listens again at once: the next client may already be waiting (#9032).
		Reconnect();
	}

	// One message: the request, then a ChatText request's line as UTF-16LE. A longer message
	// fails the read with ERROR_MORE_DATA and drops the connection.
	DWORD Read = 0;
	const uint8* Message = Pipe->Read(Now, Read);
	if (!Message)
	{
		return false;
	}
	AcDecal::FRequest Candidate{};
	if (Read >= sizeof(Candidate))
	{
		FMemory::Memcpy(&Candidate, Message, sizeof(Candidate));
	}
	const uint32 TextBytes = Read >= sizeof(Candidate) ? Read - sizeof(Candidate) : 0;
	// A ChatText, RunCommand or TalkDirect line, or a FellowshipCreate name, follows its request; no other request
	// carries text.
	const bool bText = Candidate.Action == AcDecal::EAction::ChatText || Candidate.Action == AcDecal::EAction::RunCommand
		|| Candidate.Action == AcDecal::EAction::FellowshipCreate || Candidate.Action == AcDecal::EAction::TalkDirect;
	const uint32 MaxTextBytes = (Candidate.Action == AcDecal::EAction::ChatText
		? AcDecal::ChatTextMaxChars : AcDecal::ChatCommandMaxChars) * 2u;
	const bool bTextValid = bText ? TextBytes != 0 && TextBytes % 2 == 0 && TextBytes <= MaxTextBytes : TextBytes == 0;
	if (Read < sizeof(Candidate) || !bTextValid || Candidate.Version != AcDecal::ActionVersion || !Candidate.RequestId
		|| Candidate.DeadlineMilliseconds < Now
		|| Candidate.DeadlineMilliseconds - Now > AcDecal::ActionTimeoutMilliseconds)
	{
		Reconnect();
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
	if (!Pipe || !Request.RequestId || bReplied || Ticket != RequestTicket)
	{
		return;
	}
	const AcDecal::FReply Reply{AcDecal::ActionVersion, Request.RequestId, Request.PlayerId, Result, Detail};
	if (GetTickCount64() > Request.DeadlineMilliseconds || !Pipe->Write(Reply))
	{
		Reconnect();
		return;
	}
	// Keep the pipe connected until the client reads the reply and closes its end.
	bReplied = true;
#endif
}
