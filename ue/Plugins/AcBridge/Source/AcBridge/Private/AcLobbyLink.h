#pragma once

#include "CoreMinimal.h"
#include "AcLobbyStore.h"

// The UE end of the lobby link (ADR 0054; wire format: shared/include/ac_lobby_link.h): the named pipe
// MattekarHost.exe created and named on the command line (-MattekarLobby=<pipe>). A frame is never
// logged: the login request carries the account password.

enum class EAcLobbyMessageKind : uint8
{
	Hello,
	Status,
	Ready,
	Failed,
	ClientClosed,
	/** A kind this build does not know: ignored. */
	Other,
};

/** A host -> UE message, its known fields decoded (an unknown field is ignored, a repeated one keeps its first). */
struct FAcLobbyMessage
{
	EAcLobbyMessageKind Kind = EAcLobbyMessageKind::Other;
	uint32 Version = 0;
	FString Phase;
	FString Text;
	FString AccountScope;
};

/** What a LOGIN carries. The caller scrubs Password (AcLobbyCredentials::Scrub) once it is encoded. */
struct FAcLobbyLoginRequest
{
	FString ServerName;
	FString Host;
	int32 Port = 0;
	EAcLobbyEmulator Emulator = EAcLobbyEmulator::Ace;
	FString Account;
	FString Password;
	FString Character;
	FString DatDirectory;
	/** Ask the host to load Decal into the client (the optional DECAL field, ADR 0054 "Decal"). */
	bool bLoadDecal = false;
};

namespace AcLobbyLinkCodec
{
	/** A name the host makes: the lobby pipe prefix, then a decimal process id. */
	bool IsLobbyPipeName(const FString& PipeName);
	/** Decode one frame's body (the bytes after the length prefix); false when its framing is broken. */
	bool DecodeBody(TConstArrayView<uint8> Body, FAcLobbyMessage& OutMessage);
	/**
	 * Take every complete frame off the front of a received byte stream, decoded, leaving a partial frame
	 * in Stream. False when the stream is broken (an empty or oversized body, a malformed one): close the link.
	 */
	bool TakeFrames(TArray<uint8>& Stream, TArray<FAcLobbyMessage>& OutMessages);
	/** Encode a LOGIN frame (prefix included); false when a field does not fit. */
	bool EncodeLogin(const FAcLobbyLoginRequest& Request, TArray<uint8>& OutFrame);
	bool EncodeCloseClient(TArray<uint8>& OutFrame);
	/** Decode the one-shot native launcher record; failures clear its credential. */
	bool DecodeLauncherLogin(TConstArrayView<uint8> Body, FAcLobbyLoginRequest& OutRequest);
}

/** The pipe client. Game thread only: it polls (PeekNamedPipe) rather than block on a read. */
class FAcLobbyLink
{
public:
	FAcLobbyLink() = default;
	~FAcLobbyLink();
	FAcLobbyLink(const FAcLobbyLink&) = delete;
	FAcLobbyLink& operator=(const FAcLobbyLink&) = delete;

	/** Connect to the host's pipe; false while it is not there (or busy) yet. */
	bool TryOpen(const FString& PipeName);
	void Close();
	bool IsOpen() const { return Handle != nullptr; }
	/** Read what has arrived; false (and closed) when the host went away or sent a broken frame. */
	bool Poll(TArray<FAcLobbyMessage>& OutMessages);
	/** Consume one native launcher record and close; bOutReceived is false for an incomplete record. */
	bool PollLauncherLogin(FAcLobbyLoginRequest& OutRequest, bool& bOutReceived);
	/** Write a whole frame, then zero it (a LOGIN's password); false (and closed) when the pipe is gone. */
	bool Send(TArray<uint8>& Frame);

private:
	void* Handle = nullptr;
	TArray<uint8> Received;
};
