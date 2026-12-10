#include "AcNativeSessionWorker.h"

#include "AcNativeRynthLink.h"
#include "AcCore/AcRynthLink.h"
#include "Containers/StringConv.h"
#include "Misc/ScopeLock.h"

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogAcNativeRynth, Log, All);

// RynthLink's pacing (SPEC.md): the pose at least 10 times a second while it changes and once a second when it
// does not; the server clock about once a second.
static constexpr double RynthMovingPoseSeconds = 0.1;
static constexpr double RynthStillPoseSeconds = 1.0;
static constexpr double RynthClockSeconds = 1.0;
static constexpr int32 MaxQueuedRynthCommands = 16;

static bool IsSameRynthPose(const AcCore::FObjectPosition& Left, const AcCore::FObjectPosition& Right)
{
	return Left.CellId == Right.CellId && Left.Origin.X == Right.Origin.X && Left.Origin.Y == Right.Origin.Y
		&& Left.Origin.Z == Right.Origin.Z && Left.Rotation.W == Right.Rotation.W && Left.Rotation.X == Right.Rotation.X
		&& Left.Rotation.Y == Right.Rotation.Y && Left.Rotation.Z == Right.Rotation.Z;
}

void FAcNativeSessionWorker::OpenRynthLink()
{
	if (!bRynthLinkEnabled)
	{
		return;
	}
	FAcRynthLinkHello Hello;
	Hello.ClientName = TEXT("Mattekar");
	Hello.Account = Account;
	Hello.DatDirectory = DatDirectory;
	// "select": Rynth may select for the player. "own_actions": the session reports the player's game actions.
	// "action_results": Rynth hears when the session would not start one of its actions. "replay": a Rynth that
	// connects in the world gets the session's history (FAcNativeRynthLink). "move" and "jump": Rynth holds movement
	// keys, faces and jumps for the player (RunRynthMoves). "ui": Rynth's panels, which the game thread draws
	// (TakeRynthUi) and sends the player's input to (SendRynthUiInput).
	Hello.Capabilities = {TEXT("select"), TEXT("own_actions"), TEXT("action_results"), TEXT("replay"), TEXT("move"),
		TEXT("jump"), TEXT("ui")};
	RynthLink = MakeUnique<FAcNativeRynthLink>(Sockets, MoveTemp(Hello));
	UE_LOG(LogAcNativeRynth, Log, TEXT("RynthLink is on: the session connects to a RynthHost when one runs."));
}

void FAcNativeSessionWorker::ObserveRynthPhase(EAcNativeSessionPhase InPhase, EAcNativeSessionPhase PreviousPhase)
{
	if (!RynthLink)
	{
		return;
	}
	if (InPhase == EAcNativeSessionPhase::Closed || InPhase == EAcNativeSessionPhase::Failed)
	{
		// Closing the connection ends this game session on Rynth's side.
		RynthLink.Reset();
		FScopeLock Lock(&UpdateMutex);
		RynthCommandPrefixes.clear();
		QueuedRynthCommands.Reset();
		ResetRynthUiLocked();
		return;
	}
	// A Rynth that connects in the world gets the history as a replay; before then, as the login so far.
	RynthLink->SetInWorld(InPhase == EAcNativeSessionPhase::InWorld);
	if (InPhase != EAcNativeSessionPhase::InWorld)
	{
		RynthDrive.Release();
		RynthSentPose.Reset();
		RynthSentSelection.Reset();
		RynthCombatResults.Reset();
	}
	if (PreviousPhase == EAcNativeSessionPhase::InWorld && InPhase != EAcNativeSessionPhase::InWorld)
	{
		// The panels take no input outside the world: drop what was queued and let go of any key or button Rynth
		// holds (the connection stays up through a character switch).
		{
			FScopeLock Lock(&UpdateMutex);
			RynthUi.Input.clear();
		}
		std::vector<uint8_t> Events;
		AcCore::RynthLink::AppendUiFocusLost(Events);
		RynthLink->SendUiInput(Events);
	}
}

bool FAcNativeSessionWorker::IsRynthCommandLocked(const FString& Line) const
{
	if (RynthCommandPrefixes.empty() || bCloseRequested.load() || Line.IsEmpty())
	{
		return false;
	}
	const FTCHARToUTF8 Utf8(*Line);
	return AcCore::RynthLink::MatchesCommandPrefix(std::string_view(reinterpret_cast<const char*>(Utf8.Get()), Utf8.Length()),
		RynthCommandPrefixes);
}

bool FAcNativeSessionWorker::QueueRynthCommandLocked(const FString& Line)
{
	if (!IsRynthCommandLocked(Line))
	{
		return false;
	}
	if (QueuedRynthCommands.Num() < MaxQueuedRynthCommands)
	{
		QueuedRynthCommands.Add(Line);
	}
	// Even a line dropped from a full queue is Rynth's: it never reaches the server.
	return true;
}

void FAcNativeSessionWorker::PumpRynthLink(double Now)
{
	FAcRynthLinkRequests Requests;
	RynthLink->Pump(Now, Requests);
	const bool bConnected = RynthLink->IsConnected();
	if (bConnected != bRynthWasConnected)
	{
		bRynthWasConnected = bConnected;
		// A new connection hears the current pose and selection at once.
		RynthSentPose.Reset();
		RynthSentSelection.Reset();
		RynthClockTime = 0.0;
		bRynthInvalidActionLogged = false;
		// The last Rynth's waiting actions are not this one's to hear about.
		RynthCombatResults.Reset();
		// A lost connection lets go of every key Rynth held; a new one starts with none.
		RynthDrive.Release();
	}

	TArray<FString> RynthLines;
	TOptional<FAcNativeRynthUiView> UiView;
	std::vector<uint8_t> UiInput;
	TOptional<double> ClockOffset;
	uint32 CurrentSelection = 0;
	AcCore::FObjectPosition CurrentPose;
	bool bCurrentGrounded = false;
	bool bHasPose = false;
	{
		FScopeLock Lock(&UpdateMutex);
		if (Requests.bReadyChanged)
		{
			RynthCommandPrefixes = RynthLink->IsReady() ? RynthLink->GetCommandPrefixes() : std::vector<std::string>{};
			// A new Rynth draws from scratch: the textures of the last one are gone, and it hears the view again.
			ResetRynthUiLocked();
			RynthUi.bReady = RynthLink->IsReady();
			RynthUi.bViewChanged = RynthUi.bReady;
		}
		if (RynthUi.bReady)
		{
			if (!Requests.UiTextures.IsEmpty())
			{
				RynthUi.Textures.Append(MoveTemp(Requests.UiTextures));
				++RynthUi.Revision;
			}
			if (Requests.UiFrame)
			{
				RynthUi.Frame = MoveTemp(Requests.UiFrame);
				++RynthUi.Revision;
			}
			if (RynthUi.bViewChanged)
			{
				UiView = RynthUi.View;
				RynthUi.bViewChanged = false;
			}
			UiInput = MoveTemp(RynthUi.Input);
		}
		RynthUi.Input.clear();
		RynthLines = MoveTemp(QueuedRynthCommands);
		QueuedRynthCommands.Reset();
		if (ServerClockOffset)
		{
			ClockOffset = *ServerClockOffset;
		}
		CurrentSelection = SelectedObjectId;
		bHasPose = MovementSnapshot.ObjectId != 0;
		CurrentPose = MovementSnapshot.Position;
		bCurrentGrounded = MovementSnapshot.bGrounded;
		for (const FAcRynthLinkPrint& Print : Requests.Prints)
		{
			if (bCloseRequested.load())
			{
				break;
			}
			TArray<FString> Lines;
			Print.Text.ParseIntoArray(Lines, TEXT("\n"), true);
			for (FString& Line : Lines)
			{
				Line.TrimEndInline();
				if (!Line.IsEmpty())
				{
					FAcNativeGameplayText Entry;
					Entry.Text = MoveTemp(Line);
					Entry.ChatType = Print.ChatType;
					AppendUiEvent({MoveTemp(Entry)});
				}
			}
		}
	}

	if (UiView)
	{
		RynthLink->SendUiView(*UiView);
	}
	RynthLink->SendUiInput(UiInput);
	for (const FString& Command : RynthLines)
	{
		if (RynthLink->IsReady())
		{
			RynthLink->SendCommand(Command);
		}
		else
		{
			PostGameplayNotice(TEXT("Rynth is not connected."), false);
		}
	}
	if (Requests.Select && Phase == EAcNativeSessionPhase::InWorld)
	{
		SetSelection(*Requests.Select);
	}
	RunRynthActions(Requests.Actions, Now);
	ExpireRynthCombatResults(Now);
	if (bConnected)
	{
		RunRynthMoves(Requests.Moves, Now);
	}

	if (!bConnected)
	{
		return;
	}
	if (ClockOffset && Now >= RynthClockTime)
	{
		RynthLink->SendServerTime(Now + *ClockOffset);
		RynthClockTime = Now + RynthClockSeconds;
	}
	if (Phase != EAcNativeSessionPhase::InWorld)
	{
		return;
	}
	if (!RynthSentSelection || *RynthSentSelection != CurrentSelection)
	{
		RynthLink->SendSelection(CurrentSelection);
		RynthSentSelection = CurrentSelection;
	}
	if (bHasPose)
	{
		const bool bChanged = !RynthSentPose || !IsSameRynthPose(*RynthSentPose, CurrentPose) || bCurrentGrounded != bRynthSentGrounded;
		if (!RynthSentPose || Now >= RynthPoseTime + (bChanged ? RynthMovingPoseSeconds : RynthStillPoseSeconds))
		{
			RynthLink->SendPose(CurrentPose, bCurrentGrounded);
			RynthSentPose = CurrentPose;
			bRynthSentGrounded = bCurrentGrounded;
			RynthPoseTime = Now;
		}
	}
}

void FAcNativeSessionWorker::RunRynthMoves(const TArray<AcCore::RynthLink::FMoveRequest>& Moves, double Now)
{
	namespace RynthFrames = AcCore::RynthLink;
	if (Moves.IsEmpty() || Phase != EAcNativeSessionPhase::InWorld || bCloseRequested.load()
		|| bCharacterLogoffRequested.load())
	{
		return;
	}
	for (const RynthFrames::FMoveRequest& Move : Moves)
	{
		switch (Move.Type)
		{
		case RynthFrames::Key:
			if (!RynthDrive.ApplyKey(Move.Motion, Move.bOn, Move.bRun))
			{
				UE_LOG(LogAcNativeRynth, Verbose, TEXT("RynthLink: ignored a key for motion 0x%08X."), Move.Motion);
			}
			break;
		case RynthFrames::Autorun:
			RynthDrive.SetAutorun(Move.bOn);
			break;
		case RynthFrames::Stop:
			// Retail's StopCompletely, as the player's Stop key: every held key and the autorun. Rynth released its
			// own keys with it, so none of them stays latched for its next press.
			ApplyMovementAction(EAcNativeMovementAction::Stop, Now);
			RynthDrive.Release();
			break;
		case RynthFrames::Face:
			// Rynth runs: it turns at the run rate.
			PlayerMovement.TurnToHeading(Move.Degrees, true, Now);
			break;
		case RynthFrames::Jump:
			RynthDrive.StartJump(Move.Extent, Move.Velocity, Now);
			break;
		default:
			break;
		}
	}
}

void FAcNativeSessionWorker::ResetRynthUiLocked()
{
	// Unique across sessions, so the panels tell another session's connection from this one's.
	static std::atomic<uint32> LastGeneration{0};
	RynthUi.bReady = false;
	RynthUi.Generation = ++LastGeneration;
	++RynthUi.Revision;
	RynthUi.Textures.Reset();
	RynthUi.Frame.Reset();
	RynthUi.Input.clear();
}

bool FAcNativeSessionWorker::IsRynthUiReady() const
{
	FScopeLock Lock(&UpdateMutex);
	return RynthUi.bReady;
}

bool FAcNativeSessionWorker::TakeRynthUi(uint32& InOutRevision, FAcNativeRynthUi& Out)
{
	FScopeLock Lock(&UpdateMutex);
	if (InOutRevision == RynthUi.Revision)
	{
		return false;
	}
	InOutRevision = RynthUi.Revision;
	Out.Generation = RynthUi.Generation;
	Out.Textures = MoveTemp(RynthUi.Textures);
	RynthUi.Textures.Reset();
	Out.Frame = RynthUi.Frame;
	return true;
}

void FAcNativeSessionWorker::SetRynthUiView(const FAcNativeRynthUiView& View)
{
	FScopeLock Lock(&UpdateMutex);
	if (!(RynthUi.View == View))
	{
		RynthUi.View = View;
		RynthUi.bViewChanged = true;
	}
}

void FAcNativeSessionWorker::SendRynthUiInput(const std::vector<uint8_t>& Events)
{
	FScopeLock Lock(&UpdateMutex);
	if (RynthUi.bReady && RynthUi.Input.size() + Events.size() <= MaxQueuedRynthUiInputBytes)
	{
		RynthUi.Input.insert(RynthUi.Input.end(), Events.begin(), Events.end());
	}
}
