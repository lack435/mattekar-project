#include "AcCore/AcMotionInterpreter.h"
#include "AcCore/AcMotionSequence.h"
#include "AcCore/AcMoveToManager.h"
#include "../AcClientCore/Private/AcCore/AcMoveToTargetNotifications.h"

#include <cassert>

namespace AcCore
{
	static void TestTargetSenderCadence()
	{
		constexpr uint32_t Target = 41;
		constexpr uint32_t PreviousTarget = 42;
		constexpr uint32_t FirstObserver = 88;
		constexpr uint32_t SecondObserver = 89;
		FMoveToTargetNotifications Notifications;
		assert(!Notifications.BeginSubstep(Target, 7.5));

		// The target begins as an observer and keeps its own clock after clearing.
		Notifications.Track(Target, PreviousTarget);
		const auto* Unobserved = Notifications.BeginSubstep(Target, 8.0);
		assert(Unobserved && Unobserved->empty());
		Notifications.Untrack(Target, PreviousTarget);
		Unobserved = Notifications.BeginSubstep(Target, 8.5);
		assert(Unobserved && Unobserved->empty());

		Notifications.Track(FirstObserver, Target);
		assert(Notifications.BeginSubstep(FirstObserver, 8.625)->empty());
		Notifications.Track(SecondObserver, Target);
		assert(!Notifications.BeginSubstep(Target, 8.875));
		const auto* Observers = Notifications.BeginSubstep(Target, 9.0);
		assert(Observers && *Observers == (std::set<uint32_t>{FirstObserver, SecondObserver}));
		assert(!Notifications.BeginSubstep(Target, 9.0));

		Notifications.Untrack(FirstObserver, Target);
		assert(Notifications.Remove(Target) == (std::set<uint32_t>{SecondObserver}));
		assert(!Notifications.BeginSubstep(Target, 9.125));
		Notifications.Enable(Target);
		assert(Notifications.BeginSubstep(Target, 9.125)->empty());
	}

	static void TestSeededTargetSenderCadence()
	{
		constexpr uint32_t Target = 41;
		constexpr uint32_t Observer = 88;
		FMoveToTargetNotifications Uninterrupted;
		Uninterrupted.Enable(Target);
		assert(Uninterrupted.BeginSubstep(Target, 20.25));
		Uninterrupted.Track(Observer, Target);

		FMoveToTargetNotifications Resumed;
		Resumed.Track(Observer, Target);
		Resumed.SeedClock(Target, 20.25);
		assert(!Resumed.BeginSubstep(Target, 20.5));
		assert(!Uninterrupted.BeginSubstep(Target, 20.5));
		const auto* Expected = Uninterrupted.BeginSubstep(Target, 20.75);
		const auto* Actual = Resumed.BeginSubstep(Target, 20.75);
		assert(Expected && Actual && *Actual == *Expected && Actual->count(Observer) == 1);
	}

	static void ExpectChange(const FMoveToStep& Step, size_t Index, EMoveToMotionChange Type,
		uint32_t Command, uint32_t HoldKey, float Rate)
	{
		assert(Index < Step.MotionChanges.size());
		const FMoveToMotionChange& Change = Step.MotionChanges[Index];
		assert(Change.Type == Type && Change.Command == Command && Change.HoldKey == HoldKey && Change.Rate == Rate);
	}

	static FMoveToMotion MoveRequest()
	{
		FMoveToMotion Motion{};
		Motion.Flags = 0x243;
		Motion.Speed = 1.5f;
		Motion.DistanceToObject = 1.0f;
		Motion.MinimumDistance = 0.5f;
		Motion.FailDistance = 25.0f;
		Motion.WalkRunThreshold = 1.0f;
		Motion.DesiredHeading = 180.0f;
		Motion.RunRate = 2.0f;
		return Motion;
	}

	static void TestPositionMove()
	{
		FMoveToManager Manager;
		FMoveToActor Actor{};
		const FVector3 Target{4.0f, 0.0f, 0.0f};
		FMoveToStep Step = Manager.Start(MoveRequest(), Actor, Target);
		assert(Manager.IsActive() && Step.FallbackRunRate == 2.0f && Step.MotionChanges.size() == 2);
		ExpectChange(Step, 0, EMoveToMotionChange::StopCompletely, 0, 0, 1.0f);
		ExpectChange(Step, 1, EMoveToMotionChange::Start, MotionCommand::TurnRight, 0, 1.5f);

		Actor.Heading = 91.0f;
		Actor.bHasContact = false;
		assert(Manager.Advance(Actor).MotionChanges.empty());
		Actor.bHasContact = true;
		Step = Manager.Advance(Actor);
		assert(Step.Heading == 90.0f && Step.Continuation == EMoveToContinuation::AfterTurnStop);
		assert(Step.MotionChanges.size() == 1);
		ExpectChange(Step, 0, EMoveToMotionChange::Stop, MotionCommand::TurnRight, 0, 1.0f);
		Actor.Heading = *Step.Heading;
		Actor.bSequenceMotionPending = true;
		Step = Manager.ContinueAfterStops(Actor);
		ExpectChange(Step, 0, EMoveToMotionChange::Start, MotionCommand::WalkForward, 2, 1.5f);
		Actor.bSequenceMotionPending = false;

		Actor.Heading = 119.0f;
		Step = Manager.Advance(Actor);
		ExpectChange(Step, 0, EMoveToMotionChange::Start, MotionCommand::TurnLeft, 2, 1.5f);
		Actor.bMotionsPending = true;
		Step = Manager.Advance(Actor);
		ExpectChange(Step, 0, EMoveToMotionChange::Stop, MotionCommand::TurnLeft, 2, 1.5f);

		Actor.bMotionsPending = false;
		Step = Manager.Advance(Actor);
		ExpectChange(Step, 0, EMoveToMotionChange::Start, MotionCommand::TurnLeft, 2, 1.5f);
		Actor.Origin.X = 3.1f;
		Step = Manager.Advance(Actor);
		assert(Step.Continuation == EMoveToContinuation::AfterForwardStop && Step.MotionChanges.size() == 2);
		ExpectChange(Step, 0, EMoveToMotionChange::Stop, MotionCommand::WalkForward, 2, 1.5f);
		ExpectChange(Step, 1, EMoveToMotionChange::Stop, MotionCommand::TurnLeft, 2, 1.5f);
		constexpr uint32_t Style = 0x8000003Du;
		constexpr uint32_t ReadyKey = 0x003D0003u;
		constexpr uint32_t WalkKey = 0x003D0005u;
		constexpr uint32_t StopAnimation = 0x03000003u;
		FDatMotionTable Table{};
		Table.DefaultStyle = Style;
		Table.StyleDefaults[Style] = MotionCommand::Ready;
		Table.Cycles[ReadyKey].Clips.push_back({0x03000001u, 0, 0, 30.0f});
		Table.Cycles[WalkKey].Clips.push_back({0x03000002u, 0, 0, 30.0f});
		Table.Links[WalkKey][MotionCommand::Ready].Clips.push_back({StopAnimation, 0, 0, 30.0f});
		const FAnimationFrameCount Frames = [](uint32_t) { return 1u; };
		FMotionSequence Sequence;
		assert(Sequence.Initialize(Table, Frames).bAccepted);
		assert(Sequence.Select(Table, MotionCommand::WalkForward, 1.0f, Frames).bAccepted);
		Sequence.TakeImmediateCompletions();
		assert(Sequence.Stop(Table, MotionCommand::WalkForward, Frames).bAccepted);
		Sequence.TakeImmediateCompletions();
		assert(Sequence.GetPendingActionCount() == 0 && Sequence.HasPendingMotions());
		assert(Sequence.GetCursor()->Clip.AnimationId == StopAnimation && !Sequence.GetCursor()->bCyclic);
		Actor.bSequenceMotionPending = Sequence.HasPendingMotions();
		assert(Manager.ContinueAfterStops(Actor).MotionChanges.empty());
		assert(Manager.Advance(Actor).MotionChanges.empty());
		Sequence.Advance(0.04, {});
		Actor.bSequenceMotionPending = Sequence.HasPendingMotions();
		Step = Manager.Advance(Actor);
		ExpectChange(Step, 0, EMoveToMotionChange::Start, MotionCommand::TurnRight, 2, 1.5f);
		Actor.Heading = 181.0f;
		Step = Manager.Advance(Actor);
		assert(!Manager.IsActive() && Step.Heading == 180.0f && Step.Completion == 0u);
		ExpectChange(Step, 0, EMoveToMotionChange::Stop, MotionCommand::TurnRight, 2, 1.0f);
		ExpectChange(Step, 1, EMoveToMotionChange::StopCompletely, 0, 0, 1.0f);
	}

	static void TestTrackedTarget()
	{
		FMoveToManager Manager;
		FMoveToActor Actor{};
		FMoveToMotion Motion = MoveRequest();
		Motion.Flags = 0x683;
		Motion.TargetObjectId = 17;
		Actor.ObjectId = 12;
		Actor.Radius = 0.25f;
		Actor.Height = 1.0f;
		const FMoveToTarget Target{23, 0.25f, 1.0f, {}};
		FMoveToStep Step = Manager.Start(Motion, Actor, {}, Target);
		assert(Step.TrackTarget == 23u && !Step.Completion && Step.MotionChanges.size() == 1);
		const FMoveToTarget Replacement{31, 0.25f, 1.0f, {}};
		Step = Manager.Start(Motion, Actor, {}, Replacement);
		assert(Step.TrackTarget == 31u && !Step.bClearTarget);
		assert(!Manager.UpdateTarget(23, {}, Actor).Completion && Manager.IsActive());
		Step = Manager.Start(Motion, Actor, {}, Target);
		assert(Step.TrackTarget == 23u && !Step.bClearTarget);
		assert(!Manager.UpdateTarget(17, {}, Actor).Completion && Manager.IsActive());
		Step = Manager.UpdateTarget(23, {}, Actor);
		assert(Step.Completion == 0x38u && Step.bClearTarget && !Manager.IsActive());

		const FMoveToTargetSample Sample{{4.0f, 0.0f, 0.0f}, {0.0f, 4.0f, 0.0f}};
		Manager.Start(Motion, Actor, {}, Target);
		Step = Manager.UpdateTarget(23, Sample, Actor);
		ExpectChange(Step, 0, EMoveToMotionChange::Start, MotionCommand::WalkForward, 2, 1.5f);
		Actor.Velocity = {1.0f, 0.0f, 0.0f};
		Step = Manager.Advance(Actor);
		assert(Step.TargetQuantum == 3.5);
		Step = Manager.UpdateTarget(23, {}, Actor);
		assert(Step.Completion == 0x37u && Step.bClearTarget && !Step.StickyTarget);

		Manager.Start(Motion, Actor, {}, Target);
		Manager.UpdateTarget(23, Sample, Actor);
		Actor.Origin.X = 2.75f;
		Actor.Heading = 90.0f;
		Step = Manager.Advance(Actor);
		assert(Step.Completion == 0u && Step.bClearTarget && Step.StickyTarget);
		assert(Step.StickyTarget->ObjectId == 23 && Step.StickyTarget->Radius == 0.25f);
	}

	static void TestTurnAndFailure()
	{
		FMoveToManager Manager;
		FMoveToActor Actor{};
		FTurnToMotion Turn{};
		Turn.Target = FTurnToObjectTarget{17, 270.5f};
		Turn.DesiredHeading = 30.0f;
		Turn.Speed = 1.0f;
		Actor.bMotionsPending = true;
		assert(Manager.Start(Turn, Actor).MotionChanges.empty());
		Actor.bMotionsPending = false;
		ExpectChange(Manager.Advance(Actor), 0, EMoveToMotionChange::Start, MotionCommand::TurnLeft, 0, 1.0f);
		Actor.Heading = 270.5f;
		FMoveToStep Step = Manager.Advance(Actor);
		assert(Step.Heading == 270.5f && Step.Completion == 0u);

		Actor.Heading = 0.0f;
		const FMoveToTarget Target{23, 0.0f, 0.0f, FMoveToTargetSample{{4.0f, 0.0f, 0.0f}, {}}};
		ExpectChange(Manager.Start(Turn, Actor, Target), 0, EMoveToMotionChange::Start, MotionCommand::TurnRight, 0, 1.0f);
		Actor.Heading = 91.0f;
		assert(Manager.Advance(Actor).Heading == 90.0f);

		FMoveToMotion Motion = MoveRequest();
		Motion.FailDistance = 0.5f;
		Actor.Heading = 0.0f;
		Manager.Start(Motion, Actor, {0.0f, 10.0f, 0.0f});
		Actor.Time = 1.5;
		assert(!Manager.Advance(Actor).Completion && Manager.GetFailedProgressTicks() == 1);
		Actor.bInterpolating = true;
		assert(!Manager.Advance(Actor).Completion && Manager.GetFailedProgressTicks() == 1);
		Actor.Origin.Y = 1.0f;
		Step = Manager.Advance(Actor);
		assert(Step.Completion == 0x3Du && !Manager.IsActive());
	}

	static void TestStickyArrivalWaitsForTurnStop()
	{
		FMoveToManager Manager;
		FMoveToMotion Motion = MoveRequest();
		Motion.Flags |= 0x80;
		Motion.TargetObjectId = 23;
		Motion.DesiredHeading = 0.0f;
		const FVector3 Destination{4.0f, 0.0f, 0.0f};
		const FMoveToTarget Target{23, 0.25f, 1.0f, FMoveToTargetSample{Destination, Destination}};
		FMoveToActor Actor{};
		Actor.ObjectId = 12;
		Actor.Radius = 0.25f;
		Actor.Height = 1.0f;
		const FMoveToStep Start = Manager.Start(Motion, Actor, {}, Target);
		ExpectChange(Start, 1, EMoveToMotionChange::Start, MotionCommand::TurnRight, 0, 1.5f);

		FDatMotionTable Table{};
		Table.DefaultStyle = 0x8000003Du;
		Table.StyleDefaults[Table.DefaultStyle] = MotionCommand::Ready;
		Table.Cycles[0x003D0003u].Clips.push_back({0x03000001u, 0, 0, 30.0f});
		Table.Modifiers[0x003D000Du] = {};
		const FAnimationFrameCount Frames = [](uint32_t) { return 1u; };
		FMotionSequence Sequence;
		assert(Sequence.Initialize(Table, Frames).bAccepted);
		assert(Sequence.Select(Table, MotionCommand::TurnRight, 1.5f, Frames).bAccepted);
		Sequence.TakeImmediateCompletions();

		// Interpolation has already moved the actor into range while it was turning.
		Actor.Origin.X = 3.25f;
		Actor.Heading = 91.0f;
		const FMoveToStep Stop = Manager.Advance(Actor);
		assert(Stop.Heading == 90.0f && Stop.Continuation == EMoveToContinuation::AfterTurnStop);
		assert(!Stop.StickyTarget && !Stop.bClearTarget && Stop.MotionChanges.size() == 1);
		ExpectChange(Stop, 0, EMoveToMotionChange::Stop, MotionCommand::TurnRight, 0, 1.0f);
		Actor.Heading = *Stop.Heading;
		assert(Sequence.Stop(Table, MotionCommand::TurnRight, Frames).bAccepted);
		Actor.bSequenceMotionPending = Sequence.HasPendingMotions();
		assert(Actor.bSequenceMotionPending && Sequence.GetPendingActionCount() == 0);
		const FMoveToStep Hold = Manager.ContinueAfterStops(Actor);
		assert(Manager.IsActive() && !Hold.StickyTarget && !Hold.bClearTarget && Hold.MotionChanges.empty());

		const std::vector<FMotionDone> Completed = Sequence.TakeImmediateCompletions();
		assert(Completed.size() == 1 && Completed.front().Command == MotionCommand::Ready);
		Actor.bSequenceMotionPending = Sequence.HasPendingMotions();
		const FMoveToStep Arrive = Manager.Advance(Actor);
		assert(!Manager.IsActive() && Arrive.Completion == 0u && Arrive.bClearTarget && Arrive.StickyTarget);
		assert(Arrive.StickyTarget->ObjectId == 23);
	}

	static void TestPatrolStopTurnAndRun()
	{
		// Replacement position request before Apparition frame 504200.
		const FVector3 Target{65.2f, 143.3f, 80.008995f};
		FMoveToMotion Motion{};
		Motion.Flags = 0x1EE4F;
		Motion.DistanceToObject = 0.6f;
		Motion.WalkRunThreshold = 15.0f;
		Motion.Speed = 1.0f;
		Motion.RunRate = 2.0833335f;
		FMoveToActor Actor{};
		Actor.Origin = {60.552727f, 119.475945f, 80.008995f};
		Actor.Heading = 45.0f;
		Actor.bMotionsPending = true;

		FMoveToManager Manager;
		const FMoveToStep Start = Manager.Start(Motion, Actor, Target);
		assert(Start.MotionChanges.size() == 1 && Start.FallbackRunRate == Motion.RunRate);
		ExpectChange(Start, 0, EMoveToMotionChange::StopCompletely, 0, 0, 1.0f);
		assert(Manager.Advance(Actor).MotionChanges.empty());
		Actor.bMotionsPending = false;
		const FMoveToStep BeginTurn = Manager.Advance(Actor);
		ExpectChange(BeginTurn, 0, EMoveToMotionChange::Start, MotionCommand::TurnLeft, 0, 1.0f);

		FRawMotionState Raw{};
		Raw.TurnCommand = BeginTurn.MotionChanges[0].Command;
		FMotionInterpreter Interpreter;
		Interpreter.SetFallbackRunRate(*Start.FallbackRunRate);
		const FMotionMovement Turning = Interpreter.InterpretRawMovement(Raw, FMotionWeenie{});
		assert(Turning.Forward.Command == MotionCommand::Ready && Turning.Turn.Command == MotionCommand::TurnRight);
		assert(Turning.Turn.Rate == -1.0f);

		Actor.Heading = 10.0f;
		const FMoveToStep StopTurn = Manager.Advance(Actor);
		assert(StopTurn.Heading && StopTurn.Continuation == EMoveToContinuation::AfterTurnStop);
		ExpectChange(StopTurn, 0, EMoveToMotionChange::Stop, MotionCommand::TurnLeft, 0, 1.0f);
		Actor.Heading = *StopTurn.Heading;
		const FMoveToStep BeginRun = Manager.ContinueAfterStops(Actor);
		ExpectChange(BeginRun, 0, EMoveToMotionChange::Start, MotionCommand::WalkForward, 2, 1.0f);
		Raw.TurnCommand = 0;
		Raw.ForwardCommand = BeginRun.MotionChanges[0].Command;
		Raw.CurrentHoldKey = BeginRun.MotionChanges[0].HoldKey;
		const FMotionMovement Running = Interpreter.InterpretRawMovement(Raw, FMotionWeenie{});
		assert(Running.Forward.Command == MotionCommand::RunForward && Running.Forward.Rate == Motion.RunRate);
	}
}

int main()
{
	AcCore::TestTargetSenderCadence();
	AcCore::TestSeededTargetSenderCadence();
	AcCore::TestPositionMove();
	AcCore::TestTrackedTarget();
	AcCore::TestTurnAndFailure();
	AcCore::TestStickyArrivalWaitsForTurnStop();
	AcCore::TestPatrolStopTurnAndRun();
}
