#include "AcNativeSessionWorker.h"

#include "AcNativeRynthLink.h"
#include "AcCore/AcRynthLink.h"
#include "Containers/StringConv.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogAcNativeRynth, Log, All);

// RynthLink's pacing (SPEC.md): the pose at least 10 times a second while it changes and once a second when it
// does not; the server clock about once a second.
static constexpr double RynthMovingPoseSeconds = 0.1;
static constexpr double RynthStillPoseSeconds = 1.0;
static constexpr double RynthClockSeconds = 1.0;
static constexpr int32 MaxQueuedRynthCommands = 16;
// The camera at most this often: Rynth draws its labels at about 30 frames a second.
static constexpr double RynthCameraSeconds = 1.0 / 30.0;

// The largest panel scale the last connection found to fit: the next login starts from it.
static std::atomic<float> RynthLargestUiScale{FAcNativeRynthLink::FirstLargestUiScale};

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
	// (TakeRynthUi) and sends the player's input to (SendRynthUiInput). "draw3d": Rynth's shapes in the world, which
	// the game thread draws (TakeRynthShapes), and the camera it puts labels with (SetRynthCamera).
	// "coordinate_click": clicked map coordinates in chat (COORDINATE_CLICK).
	Hello.Capabilities = {TEXT("select"), TEXT("own_actions"), TEXT("action_results"), TEXT("replay"), TEXT("move"),
		TEXT("jump"), TEXT("ui"), TEXT("draw3d"), TEXT("coordinate_click")};
	Hello.Plugins = RynthPlugins;
	Hello.Units = TEXT("metric");
	RynthLink = MakeUnique<FAcNativeRynthLink>(Sockets, MoveTemp(Hello));
	RynthLink->SetLargestUiScale(RynthLargestUiScale.load());
	UE_LOG(LogAcNativeRynth, Log, TEXT("RynthLink is open: the session connects to a RynthHost when one runs and %s."),
		bRynthLinkConnect.load() ? TEXT("Load RynthCore is on") : TEXT("once Load RynthCore is turned on"));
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
		RynthLargestUiScale.store(RynthLink->GetLargestUiScale());
		RynthLink.Reset();
		FScopeLock Lock(&UpdateMutex);
		RynthCommandPrefixes.clear();
		QueuedRynthCommands.Reset();
		QueuedRynthCoordinateClicks.Reset();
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
		// Leaving the world drops the item action itself.
		bRynthAwaitsUseDone = false;
		RynthUseDeadline = 0.0;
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
	// RynthOracle lists /myquests only to notice it, and Rynth answers it with "not a Rynth command": it is the server's.
	if (FAcNativeQuestListFilter::IsRequest(Line))
	{
		return false;
	}
	const FTCHARToUTF8 Utf8(*Line);
	return AcCore::RynthLink::MatchesCommandPrefix(std::string_view(reinterpret_cast<const char*>(Utf8.Get()), Utf8.Length()),
		RynthCommandPrefixes);
}

void FAcNativeSessionWorker::NoteTypedLineLocked(const FString& Line, double Now)
{
	// Any line for Rynth may ask for the list, as /ra myquests does; Rynth's request does not say why it came.
	if (FAcNativeQuestListFilter::IsRequest(Line) || IsRynthCommandLocked(Line))
	{
		NotePlayerQuestRequestLocked(Now);
	}
	QuestList.NotePlayerInput(Now);
}

void FAcNativeSessionWorker::NotePluginWindowInput(bool bRynth)
{
	FScopeLock Lock(&UpdateMutex);
	const double Now = FPlatformTime::Seconds();
	if (bRynth)
	{
		NotePlayerQuestRequestLocked(Now);
	}
	else
	{
		QuestList.NotePlayerInput(Now);
	}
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

bool FAcNativeSessionWorker::RequestChatCoordinateClick(double NorthSouth, double EastWest)
{
	FScopeLock Lock(&UpdateMutex);
	if (!RynthUi.bReady || bCloseRequested.load() || !FMath::IsFinite(NorthSouth) || !FMath::IsFinite(EastWest)
		|| QueuedRynthCoordinateClicks.Num() >= MaxQueuedRynthCommands)
	{
		return false;
	}
	QueuedRynthCoordinateClicks.Add({NorthSouth, EastWest});
	// Every ready Rynth hears the click; one that does nothing with it leaves it to the caller too (#10473).
	return RynthUi.bTakesCoordinateClicks;
}

void FAcNativeSessionWorker::PumpRynthLink(double Now)
{
	FAcRynthLinkRequests Requests;
	RynthLink->SetConnectAllowed(bRynthLinkConnect.load());
	RynthLink->Pump(Now, Requests);
	const bool bConnected = RynthLink->IsConnected();
	if (bConnected != bRynthWasConnected)
	{
		bRynthWasConnected = bConnected;
		// A new connection hears the current pose and selection at once.
		RynthSentPose.Reset();
		RynthSentSelection.Reset();
		RynthClockTime = 0.0;
		RynthCameraTime = 0.0;
		RynthInvalidActionsLogged.Reset();
		// The last Rynth's waiting actions are not this one's to hear about.
		RynthCombatResults.Reset();
		RynthHeldSalvage.Reset();
		RynthHeldItems.Reset();
		bRynthAwaitsUseDone = false;
		RynthUseDeadline = 0.0;
		// A lost connection lets go of every key Rynth held; a new one starts with none.
		RynthDrive.Release();
	}

	TArray<FString> RynthLines;
	TArray<FRynthCoordinateClick> RynthCoordinateClicks;
	TOptional<FAcNativeRynthUiView> UiView;
	bool bRequestFrame = false;
	TOptional<FAcNativeRynthCamera> Camera;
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
			RynthUi.bTakesCoordinateClicks = RynthUi.bReady && RynthLink->TakesCoordinateClicks();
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
			bRequestFrame = RynthUi.bFrameRequested && RynthUi.View.bVisible;
			if (RynthUi.bViewChanged || bRequestFrame)
			{
				UiView = RynthUi.View;
				RynthUi.bViewChanged = false;
			}
			if (Requests.Shapes)
			{
				RynthUi.Shapes = MoveTemp(Requests.Shapes);
				++RynthUi.ShapesRevision;
			}
			if ((RynthUi.bCameraChanged || UiView.IsSet()) && RynthUi.bHasCamera && (UiView.IsSet() || Now >= RynthCameraTime))
			{
				Camera = RynthUi.Camera;
				RynthUi.bCameraChanged = false;
				RynthCameraTime = Now + RynthCameraSeconds;
			}
			UiInput = MoveTemp(RynthUi.Input);
		}
		RynthUi.bFrameRequested = false;
		RynthUi.Input.clear();
		RynthLines = MoveTemp(QueuedRynthCommands);
		QueuedRynthCommands.Reset();
		RynthCoordinateClicks = MoveTemp(QueuedRynthCoordinateClicks);
		QueuedRynthCoordinateClicks.Reset();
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
					AppendUiEvent({MoveTemp(Entry), true});
				}
			}
		}
	}

	if (Requests.bReadyChanged && RynthLink->IsReady())
	{
		// Send the server clock as soon as Rynth accepts HELLO rather than waiting for the 1 s cadence.
		RynthClockTime = 0.0;
	}
	if (UiView)
	{
		if (bRequestFrame)
		{
			FAcNativeRynthUiView Hidden = *UiView;
			Hidden.bVisible = false;
			RynthLink->SendUiView(Hidden);
		}
		RynthLink->SendUiView(*UiView);
	}
	RynthLink->SendUiInput(UiInput);
	if (Camera)
	{
		RynthLink->SendCamera(*Camera);
	}
	for (const FRynthCoordinateClick& Click : RynthCoordinateClicks)
	{
		if (RynthLink->IsReady())
		{
			RynthLink->SendCoordinateClick(Click.NorthSouth, Click.EastWest);
		}
	}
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
		SetSelection(*Requests.Select, /*bFromPlugin=*/true);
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
	if (RynthLink->IsReady() && ClockOffset && Now >= RynthClockTime)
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
	RynthUi.bTakesCoordinateClicks = false;
	RynthUi.Generation = ++LastGeneration;
	++RynthUi.Revision;
	RynthUi.Textures.Reset();
	RynthUi.Frame.Reset();
	RynthUi.Input.clear();
	// A new Rynth draws its own shapes and hears the camera again.
	RynthUi.Shapes.Reset();
	++RynthUi.ShapesRevision;
	RynthUi.bCameraChanged = RynthUi.bHasCamera;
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

bool FAcNativeSessionWorker::TakeRynthShapes(uint32& InOutRevision, FAcRynthShapesRef& Out)
{
	FScopeLock Lock(&UpdateMutex);
	if (InOutRevision == RynthUi.ShapesRevision)
	{
		return false;
	}
	InOutRevision = RynthUi.ShapesRevision;
	Out = RynthUi.Shapes;
	return true;
}

void FAcNativeSessionWorker::SetRynthCamera(const FAcNativeRynthCamera& Camera)
{
	FScopeLock Lock(&UpdateMutex);
	if (!RynthUi.bHasCamera || !(RynthUi.Camera == Camera))
	{
		RynthUi.Camera = Camera;
		RynthUi.bHasCamera = true;
		RynthUi.bCameraChanged = true;
	}
}

void FAcNativeSessionWorker::RequestRynthUiFrame()
{
	FScopeLock Lock(&UpdateMutex);
	RynthUi.bFrameRequested = RynthUi.bReady;
}

void FAcNativeSessionWorker::SendRynthUiInput(const std::vector<uint8_t>& Events)
{
	FScopeLock Lock(&UpdateMutex);
	if (RynthUi.bReady && RynthUi.Input.size() + Events.size() <= MaxQueuedRynthUiInputBytes)
	{
		RynthUi.Input.insert(RynthUi.Input.end(), Events.begin(), Events.end());
	}
}
