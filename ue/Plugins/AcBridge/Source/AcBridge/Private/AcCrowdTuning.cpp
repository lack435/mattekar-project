#include "AcCrowdTuning.h"

#include "AcCore/AcPresentationLocomotion.h"
#include "AcNativeServerPath.h"
#include "HAL/IConsoleManager.h"

// Every value here applies on the next frame: no restart. The names carry their unit (Ms, M, MPerS, Deg); a bare name
// is a ratio or a share.

// --- ServerPath: where a creature is drawn (gameplay.modern.server_path) ---
static TAutoConsoleVariable<float> CVarBufferMs(TEXT("ac.Crowd.ServerPath.BufferMs"), 300.0f,
	TEXT("How far behind the newest server position a creature is drawn (ms). Longer is smoother, shorter lags less."));
static TAutoConsoleVariable<float> CVarExtrapolateMs(TEXT("ac.Crowd.ServerPath.ExtrapolateMs"), 100.0f,
	TEXT("Past the newest server position, how long a creature keeps going along its last leg before it holds (ms)."));
static TAutoConsoleVariable<float> CVarSetOffLegMs(TEXT("ac.Crowd.ServerPath.SetOffLegMs"), 1000.0f,
	TEXT("A creature setting off after standing starts its leg no earlier than this before the new position (ms)."));
static TAutoConsoleVariable<float> CVarTeleportM(TEXT("ac.Crowd.ServerPath.TeleportM"), 30.0f,
	TEXT("A server position this far (m) from the client's simulation is a teleport: the simulation is drawn."));
static TAutoConsoleVariable<float> CVarMaxSpeedMPerS(TEXT("ac.Crowd.ServerPath.MaxSpeedMPerS"), 10.0f,
	TEXT("Before its run speed is known, a creature is never drawn faster than this (m/s): a leap reads as a run."));
static TAutoConsoleVariable<float> CVarRunSpeedMargin(TEXT("ac.Crowd.ServerPath.RunSpeedMargin"), 1.05f,
	TEXT("Once its run speed is known, a creature is never drawn faster than this multiple of it."));
static TAutoConsoleVariable<float> CVarAccelMPerS2(TEXT("ac.Crowd.ServerPath.AccelMPerS2"), 30.0f,
	TEXT("A drawn creature gathers speed no faster than this (m/s^2): setting off, it runs up rather than glides off."));
static TAutoConsoleVariable<float> CVarLeanM(TEXT("ac.Crowd.ServerPath.LeanM"), 1.0f,
	TEXT("How far (m) a creature stuck to a target may lean off the server's path toward a target out of reach."));
static TAutoConsoleVariable<float> CVarInReachM(TEXT("ac.Crowd.ServerPath.InReachM"), 2.0f,
	TEXT("Centre to centre (m) within which a stuck creature is in reach of its target and leans not at all."));
static TAutoConsoleVariable<float> CVarEaseMs(TEXT("ac.Crowd.ServerPath.EaseMs"), 70.0f,
	TEXT("The lean, and the ease onto the simulation, close by e every this many ms."));
static TAutoConsoleVariable<float> CVarStaleMs(TEXT("ac.Crowd.ServerPath.StaleMs"), 500.0f,
	TEXT("In a fight, with no server position for this long (ms), a creature eases onto the client's simulation."));
static TAutoConsoleVariable<float> CVarAttackCatchUpMs(TEXT("ac.Crowd.ServerPath.AttackCatchUpMs"), 250.0f,
	TEXT("While attacking, the gap to where a creature should be closes by e every this many ms, however fast."));
static TAutoConsoleVariable<float> CVarAttackSnapMs(TEXT("ac.Crowd.ServerPath.AttackSnapMs"), 80.0f,
	TEXT("During the swing itself, a gap over AttackSnapM closes by e every this many ms: a short snap, not a skate."));
static TAutoConsoleVariable<float> CVarAttackSnapM(TEXT("ac.Crowd.ServerPath.AttackSnapM"), 0.5f,
	TEXT("The gap (m) over which a swing snaps at AttackSnapMs instead of catching up at AttackCatchUpMs."));
static TAutoConsoleVariable<float> CVarAttackRunM(TEXT("ac.Crowd.ServerPath.AttackRunM"), 1.0f,
	TEXT("In a fight, a gap wider than this (m) closes at a run (AttackRunMargin x run speed), never as a slide."));
static TAutoConsoleVariable<float> CVarAttackRunMargin(TEXT("ac.Crowd.ServerPath.AttackRunMargin"), 1.2f,
	TEXT("In a fight, a gap wider than AttackRunM closes at this multiple of the creature's run speed."));
static TAutoConsoleVariable<bool> CVarChaseQuietTarget(TEXT("ac.Crowd.ServerPath.ChaseQuietTarget"), false,
	TEXT("In a fight with the server quiet, a creature whose simulation stands out of reach runs after its target (off: ACE holds it still)."));
static TAutoConsoleVariable<float> CVarRejoinHoldMs(TEXT("ac.Crowd.ServerPath.RejoinHoldMs"), 1500.0f,
	TEXT("After a quiet attack, a creature drawn ahead of the server's path stands until the path passes it, at most this long (ms; 0 off)."));
static TAutoConsoleVariable<float> CVarMaxTurnDegPerS(TEXT("ac.Crowd.ServerPath.MaxTurnDegPerS"), 720.0f,
	TEXT("A drawn creature turns no faster than this (deg/s), so a heading change is a turn, never a snap."));
static TAutoConsoleVariable<float> CVarTurnMoveMs(TEXT("ac.Crowd.ServerPath.TurnMoveMs"), 500.0f,
	TEXT("A move turns the body to face along it only if it covers TurnMoveM within this many ms."));
static TAutoConsoleVariable<float> CVarTurnMoveM(TEXT("ac.Crowd.ServerPath.TurnMoveM"), 0.5f,
	TEXT("A move turns the body to face along it only if it covers this many metres within TurnMoveMs."));
static TAutoConsoleVariable<float> CVarAfterAttackMs(TEXT("ac.Crowd.ServerPath.AfterAttackMs"), 1500.0f,
	TEXT("After an attack, a creature faces along its motion (running at its target) or holds for this long (ms)."));

// --- Locomotion: which walk, run or stop cycle the legs play ---
static TAutoConsoleVariable<float> CVarStartDwellMs(TEXT("ac.Crowd.Locomotion.StartDwellMs"), 150.0f,
	TEXT("A new walk, run, sidestep or turn plays once it has been wanted this long (ms): guards against flicker."));
static TAutoConsoleVariable<float> CVarStopDwellMs(TEXT("ac.Crowd.Locomotion.StopDwellMs"), 100.0f,
	TEXT("A stop plays once it has been wanted this long (ms)."));
static TAutoConsoleVariable<float> CVarGaitDwellMs(TEXT("ac.Crowd.Locomotion.GaitDwellMs"), 50.0f,
	TEXT("A walk-run switch while already moving forward plays once wanted this long (ms)."));
static TAutoConsoleVariable<float> CVarActionDwellMs(TEXT("ac.Crowd.Locomotion.ActionDwellMs"), 50.0f,
	TEXT("Under an attack, the legs set off once moving has been wanted this long (ms): a lunge is short."));
static TAutoConsoleVariable<float> CVarRateTolerance(TEXT("ac.Crowd.Locomotion.RateTolerance"), 0.15f,
	TEXT("A cadence change smaller than this share of the playing rate keeps the playing rate."));
static TAutoConsoleVariable<float> CVarStartMPerS(TEXT("ac.Crowd.Locomotion.StartMPerS"), 0.6f,
	TEXT("Drawn speed (m/s) at which a standing creature sets off (or StartWalkShare of its walk's speed, if lower)."));
static TAutoConsoleVariable<float> CVarStopMPerS(TEXT("ac.Crowd.Locomotion.StopMPerS"), 0.4f,
	TEXT("Drawn speed (m/s) under which a moving creature stops (or StopWalkShare of its walk's speed, if lower)."));
static TAutoConsoleVariable<float> CVarStartWalkShare(TEXT("ac.Crowd.Locomotion.StartWalkShare"), 0.6f,
	TEXT("Setting off, as a share of the walk clip's own ground speed, for creatures whose walk is slow."));
static TAutoConsoleVariable<float> CVarStopWalkShare(TEXT("ac.Crowd.Locomotion.StopWalkShare"), 0.4f,
	TEXT("Stopping, as a share of the walk clip's own ground speed, for creatures whose walk is slow."));
static TAutoConsoleVariable<float> CVarRunFromRunShare(TEXT("ac.Crowd.Locomotion.RunFromRunShare"), 0.65f,
	TEXT("A walking creature runs once it is drawn faster than this share of the run clip's own speed."));
static TAutoConsoleVariable<float> CVarWalkFromRunShare(TEXT("ac.Crowd.Locomotion.WalkFromRunShare"), 0.55f,
	TEXT("A running creature walks once it is drawn slower than this share of the run clip's own speed."));
static TAutoConsoleVariable<float> CVarMinWalkRate(TEXT("ac.Crowd.Locomotion.MinWalkRate"), 0.4f,
	TEXT("The walk cycle plays no slower than this rate, however slowly the body moves."));
static TAutoConsoleVariable<float> CVarMaxWalkRate(TEXT("ac.Crowd.Locomotion.MaxWalkRate"), 2.2f,
	TEXT("The walk cycle plays no faster than this rate."));
static TAutoConsoleVariable<float> CVarMinRunRate(TEXT("ac.Crowd.Locomotion.MinRunRate"), 0.55f,
	TEXT("The run cycle plays no slower than this rate."));
static TAutoConsoleVariable<float> CVarMaxRunRate(TEXT("ac.Crowd.Locomotion.MaxRunRate"), 4.0f,
	TEXT("The run cycle plays no faster than this rate."));
static TAutoConsoleVariable<float> CVarTurnStartDegPerS(TEXT("ac.Crowd.Locomotion.TurnStartDegPerS"), 45.0f,
	TEXT("A standing creature turning faster than this (deg/s) plays its turn clip."));
static TAutoConsoleVariable<float> CVarSpeedWindowMs(TEXT("ac.Crowd.Locomotion.SpeedWindowMs"), 150.0f,
	TEXT("The legs judge the body's speed over this many ms of how it was drawn. Shorter reacts faster, jitters more."));
static TAutoConsoleVariable<float> CVarLookAheadMs(TEXT("ac.Crowd.Locomotion.LookAheadMs"), 150.0f,
	TEXT("On the plain path, the legs also read where the path goes this many ms ahead, so a gait is ready in time."));
static TAutoConsoleVariable<float> CVarCrossFadeMs(TEXT("ac.Crowd.Locomotion.CrossFadeMs"), 200.0f,
	TEXT("A creature on the server's path fades from one clip to the next over this many ms."));

// --- Split: attacks on the move ---
static TAutoConsoleVariable<bool> CVarSplitEnabled(TEXT("ac.Crowd.Split.Enabled"), true,
	TEXT("An attack on the move plays on the upper body over the legs' walk or run (bipeds only); off plays it whole."));
static TAutoConsoleVariable<float> CVarSplitFadeMs(TEXT("ac.Crowd.Split.FadeMs"), 150.0f,
	TEXT("The legs fade onto the walk or run under an attack, and back, over this many ms."));
static TAutoConsoleVariable<float> CVarSplitPelvisShare(TEXT("ac.Crowd.Split.PelvisShare"), 0.5f,
	TEXT("How far the pelvis follows the legs rather than the attack (0 the attack, 1 the legs); the torso rides it."));

// --- Smoother: Smooth Creature Movement (gameplay.modern.remote_motion) ---
static TAutoConsoleVariable<float> CVarSmootherDecayMs(TEXT("ac.Crowd.Smoother.DecayMs"), 80.0f,
	TEXT("The gap between the drawn and simulated body closes by e every this many ms (within the speed limit)."));
static TAutoConsoleVariable<float> CVarSmootherFloorMPerS(TEXT("ac.Crowd.Smoother.FloorMPerS"), 11.0f,
	TEXT("The drawn body never closes that gap faster than this (m/s), nor than SpeedScale x its recent speed."));
static TAutoConsoleVariable<float> CVarSmootherSpeedScale(TEXT("ac.Crowd.Smoother.SpeedScale"), 1.5f,
	TEXT("The drawn body never moves faster than this multiple of its recent drawn speed (above FloorMPerS)."));
static TAutoConsoleVariable<float> CVarSmootherCruiseMs(TEXT("ac.Crowd.Smoother.CruiseMs"), 400.0f,
	TEXT("The recent drawn speed the limit scales with is averaged over about this many ms."));
static TAutoConsoleVariable<float> CVarSmootherSnapM(TEXT("ac.Crowd.Smoother.SnapM"), 3.0f,
	TEXT("A gap wider than this (m) is a cut, not a glide."));
static TAutoConsoleVariable<float> CVarSmootherPauseMs(TEXT("ac.Crowd.Smoother.PauseMs"), 500.0f,
	TEXT("A pause in drawing longer than this (ms; portal space, a hitch) restarts from the simulated body."));

static double Seconds(const TAutoConsoleVariable<float>& Milliseconds)
{
	return FMath::Max(0.0f, Milliseconds.GetValueOnGameThread()) / 1000.0;
}

static double Centimetres(const TAutoConsoleVariable<float>& Metres)
{
	return FMath::Max(0.0f, Metres.GetValueOnGameThread()) * 100.0;
}

static float NonNegative(const TAutoConsoleVariable<float>& Variable)
{
	return FMath::Max(0.0f, Variable.GetValueOnGameThread());
}

FAcServerPathTuning AcCrowdTuning::GetServerPath()
{
	FAcServerPathTuning Tuning;
	Tuning.BufferSeconds = Seconds(CVarBufferMs);
	Tuning.MaxExtrapolateSeconds = Seconds(CVarExtrapolateMs);
	Tuning.MaxLegSeconds = FMath::Max(0.05, Seconds(CVarSetOffLegMs));
	Tuning.SnapDistance = Centimetres(CVarTeleportM);
	Tuning.MaxDrawSpeed = FMath::Max(1.0, Centimetres(CVarMaxSpeedMPerS));
	Tuning.RunSpeedMargin = FMath::Max(0.1f, CVarRunSpeedMargin.GetValueOnGameThread());
	Tuning.MaxAcceleration = FMath::Max(1.0, Centimetres(CVarAccelMPerS2));
	Tuning.StickyReach = Centimetres(CVarLeanM);
	Tuning.StickyAttackDistance = Centimetres(CVarInReachM);
	Tuning.StickyEaseSeconds = FMath::Max(0.001, Seconds(CVarEaseMs));
	Tuning.StaleSeconds = Seconds(CVarStaleMs);
	Tuning.AttackCatchUpSeconds = FMath::Max(0.001, Seconds(CVarAttackCatchUpMs));
	Tuning.AttackSnapSeconds = FMath::Max(0.001, Seconds(CVarAttackSnapMs));
	Tuning.AttackSnapDistance = Centimetres(CVarAttackSnapM);
	Tuning.AttackRunDistance = Centimetres(CVarAttackRunM);
	Tuning.AttackRunMargin = FMath::Max(0.1f, CVarAttackRunMargin.GetValueOnGameThread());
	Tuning.bChaseQuietTarget = CVarChaseQuietTarget.GetValueOnGameThread();
	Tuning.RejoinHoldSeconds = Seconds(CVarRejoinHoldMs);
	Tuning.MaxTurnRate = FMath::Max(1.0f, CVarMaxTurnDegPerS.GetValueOnGameThread());
	Tuning.TurnMoveSeconds = FMath::Max(0.01, Seconds(CVarTurnMoveMs));
	Tuning.TurnMoveDistance = Centimetres(CVarTurnMoveM);
	Tuning.ReturnSeconds = Seconds(CVarAfterAttackMs);
	Tuning.DrawnWindowSeconds = FMath::Max(0.01, Seconds(CVarSpeedWindowMs));
	Tuning.PathLookaheadSeconds = FMath::Max(0.01, Seconds(CVarLookAheadMs));
	return Tuning;
}

FAcRemoteErrorSmootherTuning AcCrowdTuning::GetSmoother()
{
	FAcRemoteErrorSmootherTuning Tuning;
	Tuning.DecaySeconds = FMath::Max(0.001, Seconds(CVarSmootherDecayMs));
	Tuning.FloorSpeed = Centimetres(CVarSmootherFloorMPerS);
	Tuning.SpeedScale = NonNegative(CVarSmootherSpeedScale);
	Tuning.CruiseSeconds = FMath::Max(0.001, Seconds(CVarSmootherCruiseMs));
	Tuning.SnapDistance = Centimetres(CVarSmootherSnapM);
	Tuning.GapSeconds = Seconds(CVarSmootherPauseMs);
	return Tuning;
}

void AcCrowdTuning::PushToNativeWorker()
{
	AcCore::FPresentationTuning Presentation;
	Presentation.DwellSeconds = Seconds(CVarStartDwellMs);
	Presentation.StopDwellSeconds = Seconds(CVarStopDwellMs);
	Presentation.GaitDwellSeconds = Seconds(CVarGaitDwellMs);
	Presentation.ActionDwellSeconds = Seconds(CVarActionDwellMs);
	Presentation.RateTolerance = NonNegative(CVarRateTolerance);
	Presentation.StartSpeed = NonNegative(CVarStartMPerS);
	Presentation.StopSpeed = NonNegative(CVarStopMPerS);
	Presentation.StartWalkShare = NonNegative(CVarStartWalkShare);
	Presentation.StopWalkShare = NonNegative(CVarStopWalkShare);
	Presentation.RunFromRunShare = NonNegative(CVarRunFromRunShare);
	Presentation.WalkFromRunShare = NonNegative(CVarWalkFromRunShare);
	// A floor above its ceiling would make std::clamp undefined: the ceiling wins.
	Presentation.MaxWalkRate = FMath::Max(0.01f, CVarMaxWalkRate.GetValueOnGameThread());
	Presentation.MinWalkRate = FMath::Clamp(CVarMinWalkRate.GetValueOnGameThread(), 0.0f, Presentation.MaxWalkRate);
	Presentation.MaxRunRate = FMath::Max(0.01f, CVarMaxRunRate.GetValueOnGameThread());
	Presentation.MinRunRate = FMath::Clamp(CVarMinRunRate.GetValueOnGameThread(), 0.0f, Presentation.MaxRunRate);
	Presentation.TurnStartRate = NonNegative(CVarTurnStartDegPerS);
	AcNativeServerPath::SetPresentationTuning(Presentation);
}

bool AcCrowdTuning::IsSplitEnabled()
{
	return CVarSplitEnabled.GetValueOnGameThread();
}

double AcCrowdTuning::GetSplitFadeSeconds()
{
	return FMath::Max(0.001, Seconds(CVarSplitFadeMs));
}

float AcCrowdTuning::GetSplitPelvisShare()
{
	return FMath::Clamp(CVarSplitPelvisShare.GetValueOnGameThread(), 0.0f, 1.0f);
}

double AcCrowdTuning::GetClipCrossFadeSeconds()
{
	return FMath::Max(0.001, Seconds(CVarCrossFadeMs));
}
