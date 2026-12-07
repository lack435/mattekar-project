#include "AcAutopilotDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcNameplateRoster.h"
#include "AcObjectMirror.h"
#include "AcPresentationFrame.h"
#include "AcUiModel.h"
#include "ac_bridge_protocol.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"

// A character that has not closed on its waypoint by this much for this long has met something.
static constexpr double AutopilotStuckProgressCm = 25.0;
static constexpr double AutopilotStuckSeconds = 4.0;
// The recorder keeps a point every couple of metres: dense enough to follow a doorway.
static constexpr double AutopilotRecordSpacingCm = 200.0;
// Bounds this wide are not a body (a stray component): keep the reach sane.
static constexpr double AutopilotMaxTargetRadiusCm = 500.0;

static UAcAutopilotDomain* FindAutopilotDomain(UWorld* World)
{
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge ? Bridge->GetDomain<UAcAutopilotDomain>() : nullptr;
}

// ExecConsole splits on spaces, so rejoin the arguments and drop surrounding quotes.
static FString AutopilotJoinArguments(const TArray<FString>& Arguments, int32 First = 0)
{
	TArray<FString> Rest;
	for (int32 Index = First; Index < Arguments.Num(); ++Index)
	{
		Rest.Add(Arguments[Index]);
	}
	return FString::Join(Rest, TEXT(" ")).TrimStartAndEnd().TrimQuotes();
}

// Refusals log at Error so the editor's ExecConsole tool reports the call as failed.
static void RunAutoPlay(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	UAcAutopilotDomain* Autopilot = FindAutopilotDomain(World);
	FString Error = Autopilot ? FString() : TEXT("no bridge in this world (start PIE)");
	if (!Autopilot || !Autopilot->Play(AutopilotJoinArguments(Arguments), Error))
	{
		Output.Logf(ELogVerbosity::Error, TEXT("AC_AUTO refused: %s"), *Error);
		return;
	}
	Output.Log(Autopilot->DescribeStatus());
}

static void RunAutoAttack(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	UAcAutopilotDomain* Autopilot = FindAutopilotDomain(World);
	FString Error = Autopilot ? FString() : TEXT("no bridge in this world (start PIE)");
	FAcAutopilotAttackSettings Settings;
	bool bOk = Autopilot != nullptr;
	if (bOk && Arguments.IsEmpty())
	{
		bOk = false;
		Error = TEXT("usage: ac.Auto.Attack <nearest|selected|0xIID> [height=high|medium|low] [power=0-1] [seconds=N] [reach_cm=N] [gait=run|walk] [steer=on|off]");
	}
	bOk = bOk && Settings.ParseArguments(TArray<FString>(Arguments.GetData() + 1, Arguments.Num() - 1), Error);
	if (!bOk || !Autopilot->Attack(Arguments[0], Settings, Error))
	{
		Output.Logf(ELogVerbosity::Error, TEXT("AC_AUTO refused: %s"), *Error);
		return;
	}
	Output.Log(Autopilot->DescribeStatus());
}

static void RunAutoStop(const TArray<FString>&, UWorld* World, FOutputDevice& Output)
{
	if (UAcAutopilotDomain* Autopilot = FindAutopilotDomain(World))
	{
		Autopilot->Stop();
		Output.Log(Autopilot->DescribeStatus());
	}
}

static void RunAutoStatus(const TArray<FString>&, UWorld* World, FOutputDevice& Output)
{
	if (const UAcAutopilotDomain* Autopilot = FindAutopilotDomain(World))
	{
		Output.Log(Autopilot->DescribeStatus());
		return;
	}
	Output.Log(ELogVerbosity::Error, TEXT("AC_AUTO refused: no bridge in this world (start PIE)"));
}

static void RunAutoRecord(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	UAcAutopilotDomain* Autopilot = FindAutopilotDomain(World);
	const FString Verb = Arguments.IsEmpty() ? FString() : Arguments[0];
	FString Error = Autopilot ? FString() : TEXT("no bridge in this world (start PIE)");
	bool bOk = Autopilot != nullptr;
	if (bOk && Verb == TEXT("start"))
	{
		bOk = Autopilot->StartRecording(Error);
	}
	else if (bOk && Verb == TEXT("stop"))
	{
		bOk = Autopilot->StopRecording(AutopilotJoinArguments(Arguments, 1), Error);
	}
	else if (bOk)
	{
		bOk = false;
		Error = TEXT("usage: ac.Auto.Record start | ac.Auto.Record stop <absolute path>");
	}
	if (!bOk)
	{
		Output.Logf(ELogVerbosity::Error, TEXT("AC_AUTO refused: %s"), *Error);
		return;
	}
	Output.Log(Autopilot->DescribeStatus());
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcAutoPlayCommand(
	TEXT("ac.Auto.Play"),
	TEXT("Walk the character through an autopilot path file: ac.Auto.Play <absolute path>."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunAutoPlay));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcAutoAttackCommand(
	TEXT("ac.Auto.Attack"),
	TEXT("Fight one creature: ac.Auto.Attack <nearest|selected|0xIID> [height=high|medium|low] [power=0-1] [seconds=N] [reach_cm=N] [gait=run|walk] [steer=on|off]."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunAutoAttack));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcAutoStopCommand(
	TEXT("ac.Auto.Stop"),
	TEXT("Stop the character autopilot (walk or attack) and hand the character back."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunAutoStop));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcAutoStatusCommand(
	TEXT("ac.Auto.Status"),
	TEXT("Print the autopilot state: AC_AUTO state=idle|starting|playing|done|failed waypoint=i/n progress=.. remaining_cm=.."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunAutoStatus));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcAutoRecordCommand(
	TEXT("ac.Auto.Record"),
	TEXT("Record the character's track as an autopilot path: ac.Auto.Record start, then ac.Auto.Record stop <absolute path>."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunAutoRecord));

static const TCHAR* AutopilotStateName(EAcAutopilotState State)
{
	switch (State)
	{
	case EAcAutopilotState::Playing:
		return TEXT("playing");
	case EAcAutopilotState::Done:
		return TEXT("done");
	case EAcAutopilotState::Failed:
		return TEXT("failed");
	case EAcAutopilotState::Idle:
	default:
		return TEXT("idle");
	}
}

void UAcAutopilotDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Mirror = Owner.GetDomain<UAcObjectMirror>();
}

void UAcAutopilotDomain::Deinitialize()
{
	Stop();
	bRecording = false;
	Subsystem = nullptr;
	Mirror = nullptr;
}

void UAcAutopilotDomain::OnBridgeLost()
{
	if (State == EAcAutopilotState::Playing)
	{
		Fail(TEXT("bridge_lost"));
	}
	bRecording = false;
}

bool UAcAutopilotDomain::Play(const FString& InPathFile, FString& OutError)
{
	if (!bInWorld)
	{
		OutError = TEXT("not in world");
		return false;
	}
	if (FPaths::IsRelative(InPathFile))
	{
		OutError = FString::Printf(TEXT("path must be absolute: '%s'"), *InPathFile);
		return false;
	}
	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *InPathFile))
	{
		OutError = FString::Printf(TEXT("cannot read path file '%s'"), *InPathFile);
		return false;
	}
	FAcAutopilotPath Parsed;
	if (!FAcAutopilotPath::Parse(Json, Parsed, OutError))
	{
		OutError = FString::Printf(TEXT("%s: %s"), *FPaths::GetCleanFilename(InPathFile), *OutError);
		return false;
	}
	AbortAttack();
	Release();
	Mode = EMode::Walk;
	AttackTarget = 0;
	Path = MoveTemp(Parsed);
	PathFile = InPathFile;
	Points.Reset();
	LastStep = FAcAutopilotStep();
	EndpointCm = 0.0;
	Reason.Reset();
	// The anchor and start are sampled on the next tick, from that frame's player pose.
	bPendingStart = true;
	PlaySeconds = FPlatformTime::Seconds();
	State = EAcAutopilotState::Playing;
	UE_LOG(LogAcCamera, Log, TEXT("autopilot playing %s (%d waypoints)"), *PathFile, Path.Waypoints.Num());
	return true;
}

bool UAcAutopilotDomain::Attack(const FString& Target, const FAcAutopilotAttackSettings& Settings, FString& OutError)
{
	if (!bInWorld)
	{
		OutError = TEXT("not in world");
		return false;
	}
	const FString Spec = Target.TrimStartAndEnd().ToLower();
	const FString Digits = Spec.StartsWith(TEXT("0x")) ? Spec.Mid(2) : FString();
	bool bIid = !Digits.IsEmpty() && Digits.Len() <= 8;
	for (const TCHAR Character : Digits)
	{
		bIid = bIid && FChar::IsHexDigit(Character);
	}
	if (Spec != TEXT("nearest") && Spec != TEXT("selected") && !bIid)
	{
		OutError = FString::Printf(TEXT("target must be nearest, selected or an object id (0x...), not '%s'"), *Target);
		return false;
	}
	AbortAttack();
	Release();
	Mode = EMode::Attack;
	AttackTargetSpec = Spec;
	AttackTarget = 0;
	AttackSettings = Settings;
	AttackLoop = FAcAutopilotAttack();
	Path = FAcAutopilotPath();
	PathFile.Reset();
	Points.Reset();
	LastStep = FAcAutopilotStep();
	EndpointCm = 0.0;
	Reason.Reset();
	// The target is resolved on the next tick, from that frame.
	bPendingStart = true;
	PlaySeconds = FPlatformTime::Seconds();
	State = EAcAutopilotState::Playing;
	UE_LOG(LogAcCamera, Log, TEXT("autopilot attack %s"), *AttackTargetSpec);
	return true;
}

void UAcAutopilotDomain::Stop()
{
	AbortAttack();
	Release();
	if (State == EAcAutopilotState::Playing)
	{
		UE_LOG(LogAcCamera, Log, TEXT("autopilot stopped"));
	}
	State = EAcAutopilotState::Idle;
	bPendingStart = false;
}

void UAcAutopilotDomain::Release()
{
	if (UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		Input->ClearAutopilotCommand();
	}
}

void UAcAutopilotDomain::AbortAttack()
{
	if (Mode != EMode::Attack || State != EAcAutopilotState::Playing || AttackTarget == 0)
	{
		return;
	}
	// With retail's auto-repeat on the client keeps swinging after the last press; a selection change
	// cancels that (ClientCombatSystem::RecvNotice_SelectionChanged sends Event_CancelAttack), as a
	// player clicking empty ground does. Only our own creature is deselected.
	const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	if (Model && Input && Model->GetSelection().bHasTarget && Model->GetSelection().SelectedIid == AttackTarget)
	{
		Input->SendObjectCommand(AC_USE_VERB_SELECT, 0);
	}
}

void UAcAutopilotDomain::Fail(const FString& InReason)
{
	AbortAttack();
	Release();
	State = EAcAutopilotState::Failed;
	bPendingStart = false;
	Reason = InReason;
	UE_LOG(LogAcCamera, Warning, TEXT("autopilot failed: %s"), *Reason);
}

bool UAcAutopilotDomain::StartRecording(FString& OutError)
{
	if (!bInWorld)
	{
		OutError = TEXT("not in world");
		return false;
	}
	Recorded.Reset();
	bRecording = true;
	return true;
}

bool UAcAutopilotDomain::StopRecording(const FString& OutFile, FString& OutError)
{
	if (!bRecording)
	{
		OutError = TEXT("not recording (ac.Auto.Record start first)");
		return false;
	}
	if (OutFile.IsEmpty() || FPaths::IsRelative(OutFile))
	{
		OutError = FString::Printf(TEXT("path must be absolute: '%s'"), *OutFile);
		return false;
	}
	if (Recorded.Num() < 2)
	{
		OutError = TEXT("the character has not moved yet");
		return false;
	}
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(OutFile), true);
	if (!FFileHelper::SaveStringToFile(FAcAutopilotPath::ToJson(Recorded, EAcAutopilotGait::Run), *OutFile))
	{
		OutError = FString::Printf(TEXT("cannot write '%s'"), *OutFile);
		return false;
	}
	UE_LOG(LogAcCamera, Log, TEXT("autopilot recorded %d waypoints to %s"), Recorded.Num(), *OutFile);
	bRecording = false;
	return true;
}

bool UAcAutopilotDomain::ResolvePlayer(const FAcFrameContextV2& Ctx, FVector& OutLocation, FTransform& OutFrame) const
{
	const FAcCoherentPresentationFrameV1& Frame = Ctx.PresentationFrame();
	if (!Frame.bHavePlayerPose)
	{
		return false;
	}
	OutLocation = Frame.PlayerUeLocation + FVector(Ctx.World->OriginLocation);
	// The character faces its UE yaw - 90 (the follow camera's CamYawOffsetDeg), as the cinematic camera's player frame does.
	OutFrame = FTransform(FRotator(0.0, Frame.PlayerUeYaw - 90.0f, 0.0), OutLocation);
	return true;
}

void UAcAutopilotDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	bInWorld = Ctx.bInWorld && Ctx.World;
	if (!bInWorld)
	{
		if (State == EAcAutopilotState::Playing)
		{
			Fail(TEXT("left_world"));
		}
		bRecording = false;
		return;
	}
	FVector Player{FVector::ZeroVector};
	FTransform PlayerFrame{FTransform::Identity};
	const bool bHavePlayer = ResolvePlayer(Ctx, Player, PlayerFrame);
	if (bRecording && bHavePlayer && AcAutopilotShouldRecord(Recorded, Player, AutopilotRecordSpacingCm))
	{
		Recorded.Add(Player);
	}
	// A finished walk keeps measuring where the character settles: it still slows to a stop after
	// the input lets go, and a capture needs that distance, not the 0 left to walk (#3948).
	if (State == EAcAutopilotState::Done && Mode == EMode::Walk && bHavePlayer && !Points.IsEmpty())
	{
		EndpointCm = FVector::Dist2D(Player, Points.Last());
	}
	if (State != EAcAutopilotState::Playing)
	{
		return;
	}
	if (!bHavePlayer)
	{
		// Never steer blind: a walk waiting for its first pose waits with no command; one under way
		// that loses the player stops rather than running on its last heading.
		Release();
		if (!bPendingStart)
		{
			Fail(TEXT("lost_player_pose"));
		}
		else if (FPlatformTime::Seconds() - PlaySeconds > AutopilotStuckSeconds)
		{
			Fail(TEXT("no_player_pose"));
		}
		return;
	}
	if (Mode == EMode::Attack)
	{
		TickAttack(Ctx, Player);
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (bPendingStart)
	{
		bPendingStart = false;
		Start = Player;
		Points = Path.Resolve(PlayerFrame);
		BestRemainingCm = TNumericLimits<double>::Max();
		LastImprovementSeconds = Now;
	}
	const int32 PreviousIndex = LastStep.WaypointIndex;
	LastStep = AcAutopilotSteer(Start, Points, LastStep.WaypointIndex, Player, Path.ArriveCm);
	if (LastStep.bArrived)
	{
		Release();
		EndpointCm = Points.IsEmpty() ? 0.0 : FVector::Dist2D(Player, Points.Last());
		State = EAcAutopilotState::Done;
		UE_LOG(LogAcCamera, Log, TEXT("autopilot done: %s"), *PathFile);
		return;
	}
	if (LastStep.WaypointIndex != PreviousIndex)
	{
		BestRemainingCm = TNumericLimits<double>::Max();
		LastImprovementSeconds = Now;
	}
	if (LastStep.RemainingCm < BestRemainingCm - AutopilotStuckProgressCm)
	{
		BestRemainingCm = LastStep.RemainingCm;
		LastImprovementSeconds = Now;
	}
	else if (Now - LastImprovementSeconds > AutopilotStuckSeconds)
	{
		Fail(FString::Printf(TEXT("stuck_at_waypoint_%d"), LastStep.WaypointIndex));
		return;
	}
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	if (!Input)
	{
		Fail(TEXT("no_input"));
		return;
	}
	const uint32 Buttons = AC_IN_FORWARD | (Path.Gait == EAcAutopilotGait::Run ? AC_IN_RUN : 0u);
	Input->SetAutopilotCommand(Buttons, true, LastStep.HeadingDeg, AC_ATK_HEIGHT_MEDIUM);
}

uint32 UAcAutopilotDomain::ResolveAttackTarget(const FAcFrameContextV2& Ctx) const
{
	const FAcCoherentPresentationFrameV1& Frame = Ctx.PresentationFrame();
	const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
	uint32 Target = 0;
	if (AttackTargetSpec == TEXT("selected"))
	{
		const FAcUiSelection* Selection = Model ? &Model->GetSelection() : nullptr;
		Target = Selection && Selection->bValid && Selection->bHasTarget ? static_cast<uint32>(Selection->SelectedIid) : 0u;
	}
	else if (AttackTargetSpec == TEXT("nearest") && Model)
	{
		// The roster is nearest first and carries the client's own attackable verdict.
		for (const FAcNameplate& Entry : Model->GetNameplates().Entries)
		{
			if (Entry.Relation == EAcNameplateRelation::Hostile && !Entry.bPlayer && Frame.FindObject(Entry.ObjectIid))
			{
				Target = Entry.ObjectIid;
				break;
			}
		}
	}
	else
	{
		Target = static_cast<uint32>(FParse::HexNumber(*AttackTargetSpec.Mid(2)));
	}
	return Target != 0 && Target != Ctx.PlayerGuid && Frame.FindObject(Target) ? Target : 0u;
}

void UAcAutopilotDomain::TickAttack(const FAcFrameContextV2& Ctx, const FVector& Player)
{
	const double Now = FPlatformTime::Seconds();
	AttackNowSeconds = Now;
	if (bPendingStart)
	{
		// The object table and roster can trail a fresh session by a few frames: wait for them a while.
		AttackTarget = ResolveAttackTarget(Ctx);
		if (AttackTarget == 0)
		{
			if (Now - PlaySeconds > AutopilotStuckSeconds)
			{
				Fail(FString::Printf(TEXT("no_target_%s"), *AttackTargetSpec));
			}
			return;
		}
		bPendingStart = false;
		AttackLoop.Start(AttackSettings, Now);
		UE_LOG(LogAcCamera, Log, TEXT("autopilot attacking 0x%08X"), AttackTarget);
	}
	FAcAutopilotAttackView View;
	View.NowSeconds = Now;
	View.Player = Player;
	View.bTargetPresent = Ctx.PresentationFrame().FindObject(AttackTarget) != nullptr;
	if (const AActor* Actor = View.bTargetPresent && Mirror ? Mirror->FindMirroredActor(AttackTarget) : nullptr)
	{
		View.bTargetLocated = true;
		View.Target = Actor->GetActorLocation() + FVector(Ctx.World->OriginLocation);
		// The narrower horizontal half of its bounds: an outstretched arm should not count as body.
		const FVector Extent = Actor->GetComponentsBoundingBox(true).GetExtent();
		View.TargetRadiusCm = FMath::Clamp(FMath::Min(Extent.X, Extent.Y), 0.0, AutopilotMaxTargetRadiusCm);
	}
	if (const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr)
	{
		const FAcUiSelection& Selection = Model->GetSelection();
		View.bTargetSelected = Selection.bValid && Selection.bHasTarget && Selection.SelectedIid == AttackTarget;
		View.bTargetHealthValid = Selection.bHealthValid;
		View.TargetHealth = Selection.HealthFraction;
		const FAcUiActionBarState& Bar = Model->GetActionBar();
		if (Bar.bValid)
		{
			View.Stance = Bar.Presentation == EAcUiActionBarPresentation::Melee ? EAcAutopilotStance::Melee
				: Bar.Presentation == EAcUiActionBarPresentation::Missile ? EAcAutopilotStance::Missile
				: Bar.Presentation == EAcUiActionBarPresentation::Spell ? EAcAutopilotStance::Magic
				: EAcAutopilotStance::None;
		}
		if (Bar.bValid && Bar.bCombatValid)
		{
			const FAcUiCombatBarState& Combat = Bar.Combat;
			View.bBarBusy = Combat.bBuilding || Combat.bAttackInProgress || Combat.bServerPending ||
				Combat.bRequestHeld || Combat.bQueued || Combat.bRepeating;
		}
	}
	const FAcAutopilotAttackCommand Command = AttackLoop.Tick(View);
	if (Command.bFailed)
	{
		Fail(Command.Reason);
		return;
	}
	if (Command.bFinished)
	{
		if (Command.Reason == TEXT("time"))
		{
			AbortAttack();
		}
		Release();
		State = EAcAutopilotState::Done;
		Reason = Command.Reason;
		UE_LOG(LogAcCamera, Log, TEXT("autopilot attack done: %s after %d swings"), *Reason, AttackLoop.GetSwings());
		return;
	}
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	if (!Input)
	{
		Fail(TEXT("no_input"));
		return;
	}
	if (Command.bSelect)
	{
		Input->SendObjectCommand(AC_USE_VERB_SELECT, AttackTarget);
	}
	if (Command.bToggleStance && !Input->RequestCombatToggle(6))
	{
		AttackLoop.RetryStanceToggle();
	}
	Input->SetAutopilotCommand(Command.Buttons, Command.bSteer, Command.HeadingDeg, AttackSettings.Height);
}

FString UAcAutopilotDomain::DescribeStatus() const
{
	const int32 Count = Points.Num() > 0 ? Points.Num() : Path.Waypoints.Num();
	// A walk waiting for its first player pose has issued nothing yet: "starting", not "playing".
	const TCHAR* StateName = State == EAcAutopilotState::Playing && bPendingStart ? TEXT("starting")
		: AutopilotStateName(State);
	const bool bAttack = Mode == EMode::Attack;
	// A timed attack's progress is its share of its seconds, frozen where it ended (a creature that
	// died early does not jump to 1.0 and fire every later cue); an untimed one is 0 until done.
	const double Progress = !bAttack ? LastStep.Progress
		: bPendingStart ? 0.0
		: AttackSettings.Seconds > 0.0 ? AttackLoop.GetProgress(AttackNowSeconds)
		: State == EAcAutopilotState::Done ? 1.0 : 0.0;
	return FString::Printf(TEXT("AC_AUTO state=%s mode=%s waypoint=%d/%d progress=%.3f remaining_cm=%.0f endpoint_cm=%.0f target=0x%08X swings=%d phase=%s recording=%d recorded=%d reason=%s file=%s"),
		StateName, bAttack ? TEXT("attack") : TEXT("walk"), LastStep.WaypointIndex, Count, Progress,
		LastStep.RemainingCm, EndpointCm, AttackTarget, bAttack ? AttackLoop.GetSwings() : 0,
		bAttack && State == EAcAutopilotState::Playing && !bPendingStart ? AttackLoop.GetPhaseName() : TEXT("none"),
		bRecording ? 1 : 0, Recorded.Num(), Reason.IsEmpty() ? TEXT("none") : *Reason,
		PathFile.IsEmpty() ? TEXT("none") : *PathFile);
}
