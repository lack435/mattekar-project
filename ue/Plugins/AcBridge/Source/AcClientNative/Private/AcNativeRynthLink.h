#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Misc/Optional.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

#include "AcCore/AcDecalReplayLog.h"
#include "AcCore/AcMotionMessages.h"
#include "AcCore/AcRynthLink.h"
#include "AcNativeRynthUi.h"

#include <string>
#include <vector>

// What the session tells Rynth about itself in HELLO. Never a password.
struct FAcRynthLinkHello
{
	FString ClientName;
	FString Account;
	FString DatDirectory;
	TArray<FString> Capabilities;
};

// A chat line Rynth asked the client to show (PRINT).
struct FAcRynthLinkPrint
{
	uint32 ChatType = 0;
	FString Text;
};

// A game action Rynth asked for (SEND_ACTION, or SEND_ACTION_TRACKED with an id to answer).
struct FAcRynthLinkAction
{
	bool bTracked = false;
	uint32 Id = 0;
	// False for a type Rynth does not send or a payload that does not fit its type: refuse it.
	bool bValid = false;
	AcCore::RynthLink::FAction Action;
};

// What Rynth asked for since the last pump.
struct FAcRynthLinkRequests
{
	TArray<FAcRynthLinkPrint> Prints;
	// SELECT: the last object Rynth asked to select (0 clears the selection).
	TOptional<uint32> Select;
	// In the order Rynth sent them.
	TArray<FAcRynthLinkAction> Actions;
	// KEY, AUTORUN, STOP, FACE and JUMP, in the order Rynth sent them; a malformed one is dropped.
	TArray<AcCore::RynthLink::FMoveRequest> Moves;
	// UI_TEXTURE sets and deletes in order, and the last UI_FRAME; malformed ones are dropped.
	TArray<AcCore::RynthLink::FUiTexture> UiTextures;
	FAcRynthUiFrameRef UiFrame;
	// The connection became ready, or stopped being ready, in this pump.
	bool bReadyChanged = false;
};

/**
 * The native session's RynthLink connection (re/wire/native-rynthlink.md): a TCP client to the RynthHost the
 * player runs, found through its discovery file. It connects without blocking, says hello, keeps trying every
 * few seconds while no Rynth answers, and carries the session's server messages, pose, clock, typed commands,
 * own actions and selection. Called only by the transport thread.
 */
class FAcNativeRynthLink final
{
public:
	FAcNativeRynthLink(ISocketSubsystem& InSockets, FAcRynthLinkHello InHello, FString InDiscoveryPath = DefaultDiscoveryPath());
	~FAcNativeRynthLink();

	FAcNativeRynthLink(const FAcNativeRynthLink&) = delete;
	FAcNativeRynthLink& operator=(const FAcNativeRynthLink&) = delete;

	// %LOCALAPPDATA%\RynthCore\link.json, where a running RynthHost writes its port and token.
	static FString DefaultDiscoveryPath();

	// Connects when it is time to try, flushes what is queued and reads what Rynth sent.
	void Pump(double Now, FAcRynthLinkRequests& OutRequests);

	bool IsConnected() const { return State == EState::AwaitingAck || State == EState::Ready; }
	// True once Rynth accepted the hello: its command prefixes are known.
	bool IsReady() const { return State == EState::Ready; }
	// UTF-8, as HELLO_ACK listed them; empty until IsReady(). AcCore::RynthLink::MatchesCommandPrefix checks a line.
	const std::vector<std::string>& GetCommandPrefixes() const { return CommandPrefixes; }

	// A whole server game message, opcode first, before the session handles it. It is also kept in the history (the
	// compacted replay log Decal's late attach uses), so a Rynth that connects or reconnects later catches up.
	void SendServerMessage(uint16 Queue, const uint8* Bytes, size_t Size);
	// A message the session sent the server: kept in the history only (its rules read EnterWorld and the like).
	void RecordSent(uint16 Queue, const uint8* Bytes, size_t Size);
	void SendPose(const AcCore::FObjectPosition& Position, bool bOnGround);
	void SendServerTime(double Seconds);
	// A typed line whose first word is one of GetCommandPrefixes(): it goes to Rynth and never to the server.
	void SendCommand(const FString& Line);
	// A game action the session sent for the player (not one Rynth asked for), as the whole 0xF7B1 message.
	void SendOwnAction(const uint8* Message, size_t Size);
	void SendSelection(uint32 ObjectId);
	// UI_VIEW and UI_INPUT (the panels), once Rynth accepted the hello.
	void SendUiView(const FAcNativeRynthUiView& View);
	void SendUiInput(const std::vector<uint8_t>& Events);
	// ACTION_RESULT for a SEND_ACTION_TRACKED: what became of the action on this side.
	void SendActionResult(uint32 Id, AcCore::RynthLink::EActionStatus Status, uint32 Code);

	// Whether the character is in the world. A Rynth that connects before then hears the history at once, as the
	// login it missed; one that connects in the world gets it as a replay (REPLAY_BEGIN, the history, REPLAY_END)
	// once its HELLO_ACK lists "replay", and otherwise asks for a relog.
	void SetInWorld(bool bInWorld);

	static constexpr double RetrySeconds = 5.0;
	static constexpr double ConnectTimeoutSeconds = 2.0;
	static constexpr size_t MaxQueuedBytes = 32u * 1024u * 1024u;
	// The history's bound, as Decal's replay log counts it; past it a late Rynth asks for a relog.
	static constexpr size_t MaxHistoryBytes = 16u * 1024u * 1024u;

private:
	enum class EState : uint8
	{
		Idle,
		Connecting,
		AwaitingAck,
		Ready,
	};

	void BeginConnect(double Now);
	void FinishConnect();
	void Close(const TCHAR* Reason, double Now, FAcRynthLinkRequests& OutRequests);
	void Flush(double Now, FAcRynthLinkRequests& OutRequests);
	void Receive(double Now, FAcRynthLinkRequests& OutRequests);
	void Dispatch(const AcCore::RynthLink::FFrame& Frame, FAcRynthLinkRequests& OutRequests);
	void Enqueue(const std::vector<uint8_t>& Frame);
	// The history's inbound records as SERVER_MESSAGE frames.
	void AppendHistory(std::vector<uint8_t>& Out) const;
	void Replay(bool bRynthReplays);
	std::string MakeHello(const FString& Token) const;

	ISocketSubsystem& Sockets;
	const FAcRynthLinkHello Hello;
	const FString DiscoveryPath;
	FUniqueSocket Socket;
	EState State = EState::Idle;
	double NextAttempt = 0.0;
	double ConnectDeadline = 0.0;
	std::vector<uint8_t> Outgoing;
	size_t OutgoingSent = 0;
	AcCore::RynthLink::FFrameReader Reader;
	std::vector<std::string> CommandPrefixes;
	AcCore::FDecalReplayLog History{MaxHistoryBytes};
	uint32 HistorySequence = 0;
	bool bInWorld = false;
	// This connection was made in the world: live server messages wait for the replay (they are in the history).
	bool bLateAttach = false;
	// What the log already said about the discovery file, so a missing Rynth is not logged every retry.
	FString LastConnectProblem;
	bool bPendingClose = false;
	FString PendingCloseReason;
};
