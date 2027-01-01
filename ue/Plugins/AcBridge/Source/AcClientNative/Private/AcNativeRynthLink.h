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
	// The optional plugins to run (RynthLink 0.5); empty leaves "plugins" out, for only the ones Rynth always runs.
	TArray<FString> Plugins;
	// Distance unit preference ("metric"); empty leaves "units" out.
	FString Units = TEXT("metric");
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
	// The last DRAW3D (a malformed one is dropped); null when none came in this pump.
	FAcRynthShapesRef Shapes;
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
	// HELLO_ACK's "plugins" (what runs for this client) and "optionalPlugins" (what it could also ask for); empty
	// until IsReady(), and from a Rynth before 0.5.
	const TArray<FString>& GetPlugins() const { return Plugins; }
	const TArray<FString>& GetOptionalPlugins() const { return OptionalPlugins; }
	// HELLO_ACK's features named coordinate_click: this Rynth does something with a clicked coordinate.
	bool TakesCoordinateClicks() const { return bTakesCoordinateClicks; }

	// A whole server game message, opcode first, before the session handles it. It is also kept in the history (the
	// compacted replay log Decal's late attach uses), so a Rynth that connects or reconnects later catches up.
	void SendServerMessage(uint16 Queue, const uint8* Bytes, size_t Size);
	// A message the session sent the server: kept in the history only (its rules read EnterWorld and the like).
	void RecordSent(uint16 Queue, const uint8* Bytes, size_t Size);
	void SendPose(const AcCore::FObjectPosition& Position, bool bOnGround);
	// SERVER_TIME, once Rynth accepted the hello.
	void SendServerTime(double Seconds);
	// A typed line whose first word is one of GetCommandPrefixes(): it goes to Rynth and never to the server.
	void SendCommand(const FString& Line);
	// A game action the session sent for the player (not one Rynth asked for), as the whole 0xF7B1 message.
	void SendOwnAction(const uint8* Message, size_t Size);
	void SendSelection(uint32 ObjectId);
	// UI_VIEW and UI_INPUT (the panels), once Rynth accepted the hello.
	//
	// The player's view may be too fine for Rynth: its font atlas grows with the scale and must fit one frame, or Rynth
	// drops the client (#9815). The link then sends a smaller scale over an area smaller by as much, and converts
	// both ways: what Rynth draws comes back in the player's pixels, the pointer and the camera go out in Rynth's.
	void SendUiView(const FAcNativeRynthUiView& View);
	void SendUiInput(const std::vector<uint8_t>& Events);
	// CAMERA (the shapes in the world), once Rynth accepted the hello.
	void SendCamera(const FAcNativeRynthCamera& Camera);
	// COORDINATE_CLICK: a clicked chat coordinate (NS then EW, S and W negative), once Rynth accepted the hello.
	void SendCoordinateClick(double NorthSouth, double EastWest);
	// ACTION_RESULT for a SEND_ACTION_TRACKED: what became of the action on this side.
	void SendActionResult(uint32 Id, AcCore::RynthLink::EActionStatus Status, uint32 Code);

	// Whether the character is in the world. A Rynth that connects before then hears the history at once, as the
	// login it missed; one that connects in the world gets it as a replay (REPLAY_BEGIN, the history, REPLAY_END)
	// once its HELLO_ACK lists "replay", and otherwise asks for a relog.
	void SetInWorld(bool bInWorld);

	// Whether the link may connect to a Rynth (the player's Load RynthCore choice, which can change at character
	// select). While not, it keeps the history but never connects, and the next pump closes a connection it has.
	void SetConnectAllowed(bool bAllowed);

	// The largest scale to send on the next connection, from what this one learned. A later link of the same process
	// starts from it.
	float GetLargestUiScale() const { return LargestUiScale; }
	void SetLargestUiScale(float Scale)
	{
		LargestUiScale = FMath::IsFinite(Scale)
			? FMath::Clamp(Scale, SmallestRynthUiScale, LargestRynthUiScale)
			: FirstLargestUiScale;
	}

	static constexpr double RetrySeconds = 5.0;
	// A connection that ends sooner than this is a short one; after this many in a row the link stops trying until the
	// next world entry, or until Load RynthCore is turned off and on. Each connection starts Rynth's plugins afresh,
	// with their login messages and requests.
	static constexpr double ShortConnectionSeconds = 30.0;
	static constexpr int32 MaxShortConnections = 3;
	// The scales Rynth accepts; it reads anything outside this range as 1.
	static constexpr float SmallestRynthUiScale = 0.5f;
	static constexpr float LargestRynthUiScale = 4.0f;
	// Where a process starts, before it has seen an atlas: Rynth's own fonts at this scale take 13.3 of the 16 MiB.
	static constexpr float FirstLargestUiScale = 1.5f;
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
	void FinishConnect(double Now);
	// The next connection's largest scale, from the size of the atlas Rynth built at this one's.
	void MeasureFontAtlas(const AcCore::RynthLink::FUiTexture& Texture);
	void Close(const TCHAR* Reason, double Now, FAcRynthLinkRequests& OutRequests);
	void Flush(double Now, FAcRynthLinkRequests& OutRequests);
	void Receive(double Now, FAcRynthLinkRequests& OutRequests);
	void Dispatch(const AcCore::RynthLink::FFrame& Frame, FAcRynthLinkRequests& OutRequests);
	void Enqueue(const std::vector<uint8_t>& Frame);
	// The history's inbound records as SERVER_MESSAGE frames.
	void AppendHistory(std::vector<uint8_t>& Out) const;
	void KeepHistory(uint8 Direction, uint16 Queue, const uint8* Bytes, size_t Size);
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
	TArray<FString> Plugins;
	TArray<FString> OptionalPlugins;
	bool bTakesCoordinateClicks = false;
	AcCore::FDecalReplayLog History{MaxHistoryBytes};
	uint32 HistorySequence = 0;
	bool bInWorld = false;
	bool bConnectAllowed = true;
	// This connection was made in the world: live server messages wait for the replay (they are in the history).
	bool bLateAttach = false;
	// What the log already said about the discovery file, so a missing Rynth is not logged every retry.
	FString LastConnectProblem;
	double ConnectedAt = 0.0;
	int32 ShortConnections = 0;
	bool bGaveUp = false;
	float LargestUiScale = FirstLargestUiScale;
	// This connection's largest scale, fixed for its length: Rynth keeps its windows where it placed them, in pixels.
	float ConnectionUiScale = FirstLargestUiScale;
	// The scale last sent (0 before the first view), and how much larger the player's pixels are than Rynth's.
	float SentUiScale = 0.0f;
	float UiMagnification = 1.0f;
	// Rynth was shown a view and has not sent its font atlas yet.
	bool bAwaitingFontAtlas = false;
	// Last font atlas size and scale logged on this connection so repeated atlas uploads do not spam the log.
	uint16 LoggedFontAtlasWidth = 0;
	uint16 LoggedFontAtlasHeight = 0;
	float LoggedFontAtlasScale = 0.0f;
	bool bPendingClose = false;
	FString PendingCloseReason;
};
