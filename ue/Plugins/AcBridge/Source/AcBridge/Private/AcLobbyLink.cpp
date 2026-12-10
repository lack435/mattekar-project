#include "AcLobbyLink.h"
#include "AcLobbyStore.h"

THIRD_PARTY_INCLUDES_START
#include "ac_lobby_link.h"
THIRD_PARTY_INCLUDES_END

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

static FString AcLobbyFieldText(TConstArrayView<uint8> Body, uint8 Key)
{
	const char* Value = nullptr;
	uint32 Length = 0u;
	if (!AcLobby_FindField(Body.GetData(), static_cast<uint32>(Body.Num()), Key, &Value, &Length) || Length == 0u)
	{
		return FString();
	}
	FUTF8ToTCHAR Converted(Value, static_cast<int32>(Length));
	FString Text(Converted.Length(), Converted.Get());
	FPlatformMemory::Memzero(const_cast<TCHAR*>(Converted.Get()), Converted.Length() * sizeof(TCHAR));
	return Text;
}

bool AcLobbyLinkCodec::IsLobbyPipeName(const FString& PipeName)
{
	const FString Prefix = ANSI_TO_TCHAR(AC_LOBBY_PIPE_PREFIX);
	if (!PipeName.StartsWith(Prefix, ESearchCase::IgnoreCase))
	{
		return false;
	}
	const FString Pid = PipeName.Mid(Prefix.Len());
	if (Pid.IsEmpty() || Pid.Len() > 10)
	{
		return false;
	}
	for (const TCHAR Character : Pid)
	{
		if (Character < TEXT('0') || Character > TEXT('9'))
		{
			return false;
		}
	}
	return true;
}

bool AcLobbyLinkCodec::DecodeBody(TConstArrayView<uint8> Body, FAcLobbyMessage& OutMessage)
{
	OutMessage = FAcLobbyMessage();
	const uint8 Kind = AcLobby_Kind(Body.GetData(), static_cast<uint32>(Body.Num()));
	switch (Kind)
	{
	case 0u:
		return false;
	case AC_LOBBY_HELLO:
		OutMessage.Kind = EAcLobbyMessageKind::Hello;
		break;
	case AC_LOBBY_STATUS:
		OutMessage.Kind = EAcLobbyMessageKind::Status;
		break;
	case AC_LOBBY_READY:
		OutMessage.Kind = EAcLobbyMessageKind::Ready;
		break;
	case AC_LOBBY_FAILED:
		OutMessage.Kind = EAcLobbyMessageKind::Failed;
		break;
	case AC_LOBBY_CLIENT_CLOSED:
		OutMessage.Kind = EAcLobbyMessageKind::ClientClosed;
		break;
	default:
		OutMessage.Kind = EAcLobbyMessageKind::Other;
		return true;
	}
	const FString Version = AcLobbyFieldText(Body, AC_LOBBY_FIELD_VERSION);
	OutMessage.Version = Version.IsNumeric() ? static_cast<uint32>(FCString::Strtoui64(*Version, nullptr, 10)) : 0u;
	OutMessage.Phase = AcLobbyFieldText(Body, AC_LOBBY_FIELD_PHASE);
	OutMessage.Text = AcLobbyFieldText(Body, AC_LOBBY_FIELD_TEXT);
	OutMessage.AccountScope = AcLobbyFieldText(Body, AC_LOBBY_FIELD_ACCOUNT_SCOPE);
	return true;
}

bool AcLobbyLinkCodec::TakeFrames(TArray<uint8>& Stream, TArray<FAcLobbyMessage>& OutMessages)
{
	int32 Consumed = 0;
	bool bBroken = false;
	while (Stream.Num() - Consumed >= 4)
	{
		const uint32 BodyLength = AcLobby_BodyLength(Stream.GetData() + Consumed);
		if (BodyLength == 0u)
		{
			bBroken = true;
			break;
		}
		if (static_cast<uint32>(Stream.Num() - Consumed - 4) < BodyLength)
		{
			break;
		}
		FAcLobbyMessage Message;
		if (!DecodeBody(TConstArrayView<uint8>(Stream.GetData() + Consumed + 4, static_cast<int32>(BodyLength)), Message))
		{
			bBroken = true;
			break;
		}
		if (Message.Kind != EAcLobbyMessageKind::Other)
		{
			OutMessages.Add(MoveTemp(Message));
		}
		Consumed += 4 + static_cast<int32>(BodyLength);
	}
	Stream.RemoveAt(0, Consumed, EAllowShrinking::No);
	return !bBroken;
}

/** Add Text as a field, UTF-8, then zero the converted copy (it may be a password). */
static void AcLobbyAddField(AcLobbyWriter& Writer, uint8 Key, const FString& Text)
{
	FTCHARToUTF8 Utf8(*Text, Text.Len());
	AcLobby_AddField(&Writer, Key, Utf8.Get(), static_cast<uint32>(Utf8.Length()));
	if (Utf8.Length() > 0)
	{
		FPlatformMemory::Memzero(const_cast<ANSICHAR*>(Utf8.Get()), Utf8.Length());
	}
}

bool AcLobbyLinkCodec::EncodeLogin(const FAcLobbyLoginRequest& Request, TArray<uint8>& OutFrame)
{
	OutFrame.SetNumZeroed(AC_LOBBY_MAX_BODY + 4u);
	AcLobbyWriter Writer;
	AcLobby_Begin(&Writer, OutFrame.GetData(), static_cast<uint32>(OutFrame.Num()), AC_LOBBY_LOGIN);
	AcLobbyAddField(Writer, AC_LOBBY_FIELD_SERVER_NAME, Request.ServerName);
	AcLobbyAddField(Writer, AC_LOBBY_FIELD_HOST, Request.Host);
	AcLobbyAddField(Writer, AC_LOBBY_FIELD_PORT, FString::FromInt(Request.Port));
	AcLobbyAddField(Writer, AC_LOBBY_FIELD_EMULATOR, AcLobbyStore::EmulatorKey(Request.Emulator));
	AcLobbyAddField(Writer, AC_LOBBY_FIELD_ACCOUNT, Request.Account);
	AcLobbyAddField(Writer, AC_LOBBY_FIELD_PASSWORD, Request.Password);
	if (!Request.DatDirectory.IsEmpty())
	{
		AcLobbyAddField(Writer, AC_LOBBY_FIELD_DAT_DIRECTORY, Request.DatDirectory);
	}
	if (Request.bLoadDecal)
	{
		AcLobbyAddField(Writer, AC_LOBBY_FIELD_DECAL, TEXT("1"));
	}
	const uint32 Size = AcLobby_Finish(&Writer);
	if (Size == 0u)
	{
		FPlatformMemory::Memzero(OutFrame.GetData(), OutFrame.Num());
		OutFrame.Reset();
		return false;
	}
	OutFrame.SetNum(static_cast<int32>(Size), EAllowShrinking::No);
	return true;
}

bool AcLobbyLinkCodec::EncodeCloseClient(TArray<uint8>& OutFrame)
{
	OutFrame.SetNumZeroed(8);
	AcLobbyWriter Writer;
	AcLobby_Begin(&Writer, OutFrame.GetData(), static_cast<uint32>(OutFrame.Num()), AC_LOBBY_CLOSE_CLIENT);
	const uint32 Size = AcLobby_Finish(&Writer);
	OutFrame.SetNum(static_cast<int32>(Size), EAllowShrinking::No);
	return Size != 0u;
}

bool AcLobbyLinkCodec::DecodeLauncherLogin(TConstArrayView<uint8> Body, FAcLobbyLoginRequest& OutRequest)
{
	AcLobbyCredentials::Scrub(OutRequest.Password);
	OutRequest = {};
	if (AcLobby_Kind(Body.GetData(), static_cast<uint32>(Body.Num())) != AC_LOBBY_LAUNCHER_LOGIN ||
		AcLobbyFieldText(Body, AC_LOBBY_FIELD_VERSION) != TEXT("1"))
	{
		return false;
	}
	const FString Host = AcLobbyFieldText(Body, AC_LOBBY_FIELD_HOST);
	const FString PortText = AcLobbyFieldText(Body, AC_LOBBY_FIELD_PORT);
	const FString Emulator = AcLobbyFieldText(Body, AC_LOBBY_FIELD_EMULATOR);
	int32 Port = 0;
	if (!AcLobbyStore::IsValidHost(Host) || !PortText.IsNumeric() || !LexTryParseString(Port, *PortText) ||
		!AcLobbyStore::IsValidPort(Port) || (Emulator != TEXT("ACE") && Emulator != TEXT("GDLE")))
	{
		return false;
	}
	OutRequest.Account = AcLobbyFieldText(Body, AC_LOBBY_FIELD_ACCOUNT);
	OutRequest.Password = AcLobbyFieldText(Body, AC_LOBBY_FIELD_PASSWORD);
	if (OutRequest.Account.IsEmpty() || OutRequest.Password.IsEmpty())
	{
		AcLobbyCredentials::Scrub(OutRequest.Password);
		return false;
	}
	OutRequest.Host = Host;
	OutRequest.Port = Port;
	OutRequest.Emulator = Emulator == TEXT("ACE") ? EAcLobbyEmulator::Ace : EAcLobbyEmulator::Gdle;
	OutRequest.Character = AcLobbyFieldText(Body, AC_LOBBY_FIELD_CHARACTER);
	return true;
}

FAcLobbyLink::~FAcLobbyLink()
{
	Close();
}

#if PLATFORM_WINDOWS
bool FAcLobbyLink::TryOpen(const FString& PipeName)
{
	if (Handle)
	{
		return true;
	}
	if (!AcLobbyLinkCodec::IsLobbyPipeName(PipeName))
	{
		return false;
	}
	// SECURITY_IDENTIFICATION: the server may learn who connected, never act as this user.
	const HANDLE Pipe = ::CreateFileW(*PipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
		SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
	if (Pipe == INVALID_HANDLE_VALUE)
	{
		return false;
	}
	Handle = Pipe;
	Received.Reset();
	return true;
}

void FAcLobbyLink::Close()
{
	if (Handle)
	{
		::CloseHandle(static_cast<HANDLE>(Handle));
		Handle = nullptr;
	}
	FPlatformMemory::Memzero(Received.GetData(), Received.Num());
	Received.Reset();
}

bool FAcLobbyLink::PollLauncherLogin(FAcLobbyLoginRequest& OutRequest, bool& bOutReceived)
{
	bOutReceived = false;
	if (!Handle)
	{
		return false;
	}
	DWORD Available = 0;
	if (!::PeekNamedPipe(static_cast<HANDLE>(Handle), nullptr, 0, nullptr, &Available, nullptr) ||
		Available > AC_LOBBY_MAX_BODY + 4u || Received.Num() + Available > AC_LOBBY_MAX_BODY + 4u)
	{
		Close();
		return false;
	}
	if (Available)
	{
		const int32 Previous = Received.Num();
		Received.SetNumUninitialized(Previous + static_cast<int32>(Available));
		DWORD Read = 0;
		if (!::ReadFile(static_cast<HANDLE>(Handle), Received.GetData() + Previous, Available, &Read, nullptr) || !Read)
		{
			Close();
			return false;
		}
		Received.SetNum(Previous + static_cast<int32>(Read), EAllowShrinking::No);
	}
	if (Received.Num() < 4)
	{
		return true;
	}
	const uint32 Length = AcLobby_BodyLength(Received.GetData());
	if (!Length || static_cast<uint32>(Received.Num()) > Length + 4u)
	{
		Close();
		return false;
	}
	if (static_cast<uint32>(Received.Num()) < Length + 4u)
	{
		return true;
	}
	const bool bValid = AcLobbyLinkCodec::DecodeLauncherLogin(
		TConstArrayView<uint8>(Received.GetData() + 4, static_cast<int32>(Length)), OutRequest);
	Close();
	bOutReceived = bValid;
	return bValid;
}

bool FAcLobbyLink::Poll(TArray<FAcLobbyMessage>& OutMessages)
{
	if (!Handle)
	{
		return false;
	}
	for (;;)
	{
		DWORD Available = 0;
		if (!::PeekNamedPipe(static_cast<HANDLE>(Handle), nullptr, 0, nullptr, &Available, nullptr))
		{
			Close();
			return false;
		}
		if (Available == 0)
		{
			break;
		}
		uint8 Chunk[4096];
		DWORD Read = 0;
		const DWORD Wanted = FMath::Min<DWORD>(Available, sizeof(Chunk));
		if (!::ReadFile(static_cast<HANDLE>(Handle), Chunk, Wanted, &Read, nullptr) || Read == 0)
		{
			Close();
			return false;
		}
		Received.Append(Chunk, static_cast<int32>(Read));
		if (!AcLobbyLinkCodec::TakeFrames(Received, OutMessages))
		{
			Close();
			return false;
		}
	}
	return true;
}

bool FAcLobbyLink::Send(TArray<uint8>& Frame)
{
	bool bWritten = false;
	if (Handle && Frame.Num() > 0)
	{
		DWORD Written = 0;
		bWritten = ::WriteFile(static_cast<HANDLE>(Handle), Frame.GetData(), static_cast<DWORD>(Frame.Num()),
			&Written, nullptr) && Written == static_cast<DWORD>(Frame.Num());
	}
	if (Frame.Num() > 0)
	{
		FPlatformMemory::Memzero(Frame.GetData(), Frame.Num());
	}
	Frame.Reset();
	if (!bWritten)
	{
		Close();
	}
	return bWritten;
}
#else
bool FAcLobbyLink::TryOpen(const FString&)
{
	return false;
}

void FAcLobbyLink::Close()
{
	Handle = nullptr;
	Received.Reset();
}

bool FAcLobbyLink::Poll(TArray<FAcLobbyMessage>&)
{
	return false;
}

bool FAcLobbyLink::PollLauncherLogin(FAcLobbyLoginRequest&, bool& bOutReceived)
{
	bOutReceived = false;
	return false;
}

bool FAcLobbyLink::Send(TArray<uint8>& Frame)
{
	FPlatformMemory::Memzero(Frame.GetData(), Frame.Num());
	Frame.Reset();
	return false;
}
#endif
