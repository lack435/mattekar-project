#include "AcMotionCapture.h"

#include "AcNativeMotionCapture.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcMotionCapture, Log, All);

// About 100 MB of rows, as the native half.
static constexpr int32 MaxDrawnCaptureRows = 600000;
// The speed a drudge's sim only reaches when retail corrects it (2x its run speed or a sticky lunge).
static constexpr double FastCentimetresPerSecond = 1200.0;

struct FDrawnCaptureRow
{
	double WallSeconds = 0.0;
	uint32 ObjectId = 0;
	bool bPlayer = false;
	FVector Simulated{FVector::ZeroVector};
	FVector Sampled{FVector::ZeroVector};
	FVector Drawn{FVector::ZeroVector};
	AcMotionCapture::FDrawnCause Cause;
	float LowerBody = 0.0f;
};

static const TCHAR* PathStateName(EAcServerPathState State)
{
	switch (State)
	{
	case EAcServerPathState::FewPoints:
		return TEXT("few_points");
	case EAcServerPathState::FarFromSim:
		return TEXT("far_from_sim");
	case EAcServerPathState::Interpolating:
		return TEXT("interpolating");
	case EAcServerPathState::Extrapolating:
		return TEXT("extrapolating");
	case EAcServerPathState::Holding:
		return TEXT("holding");
	case EAcServerPathState::SpeedCapped:
		return TEXT("speed_capped");
	case EAcServerPathState::OnSimulation:
		return TEXT("on_sim");
	case EAcServerPathState::Sticky:
		return TEXT("sticky");
	case EAcServerPathState::Chasing:
		return TEXT("chasing");
	case EAcServerPathState::RejoinHold:
		return TEXT("rejoin_hold");
	default:
		return TEXT("off");
	}
}

const TCHAR* AcMotionCapture::SmootherName(EAcRemoteSmootherResult Result)
{
	switch (Result)
	{
	case EAcRemoteSmootherResult::Glided:
		return TEXT("glided");
	case EAcRemoteSmootherResult::Cut:
		return TEXT("cut");
	default:
		return TEXT("restarted");
	}
}

static bool bDrawnCaptureRecording = false;
static bool bDrawnCaptureTruncated = false;
static double DrawnCaptureStartSeconds = 0.0;
static TArray<FDrawnCaptureRow> DrawnCaptureRows;
static TMap<uint32, float> LowerBodyWeights;

bool AcMotionCapture::IsRecording()
{
	return bDrawnCaptureRecording;
}

void AcMotionCapture::RecordCharacter(uint32 ObjectId, bool bPlayer, const FVector& Simulated, const FVector& Sampled,
	const FVector& Drawn, const FDrawnCause& Cause)
{
	if (DrawnCaptureRows.Num() >= MaxDrawnCaptureRows)
	{
		bDrawnCaptureTruncated = true;
		return;
	}
	const float* LowerBody = LowerBodyWeights.Find(ObjectId);
	DrawnCaptureRows.Add({FPlatformTime::Seconds(), ObjectId, bPlayer, Simulated, Sampled, Drawn, Cause,
		LowerBody ? *LowerBody : 0.0f});
}

void AcMotionCapture::RecordLowerBody(uint32 ObjectId, float Weight)
{
	if (Weight > 0.0f)
	{
		LowerBodyWeights.Add(ObjectId, Weight);
	}
	else
	{
		LowerBodyWeights.Remove(ObjectId);
	}
}

/** Metres a creature covered faster than FastCentimetresPerSecond, per creature-minute: how much retail correction shows. */
static double FastMetresPerCreatureMinute(const TArray<FDrawnCaptureRow>& Rows, const TSet<uint32>& Kept,
	bool bDrawnPath, double& OutCreatureMinutes)
{
	TMap<uint32, const FDrawnCaptureRow*> Previous;
	TMap<uint32, double> FirstSeen;
	TMap<uint32, double> LastSeen;
	double FastCentimetres = 0.0;
	for (const FDrawnCaptureRow& Row : Rows)
	{
		if (Row.bPlayer || !Kept.Contains(Row.ObjectId))
		{
			continue;
		}
		FirstSeen.FindOrAdd(Row.ObjectId, Row.WallSeconds);
		LastSeen.Add(Row.ObjectId, Row.WallSeconds);
		if (const FDrawnCaptureRow** Before = Previous.Find(Row.ObjectId))
		{
			const double Elapsed = Row.WallSeconds - (*Before)->WallSeconds;
			const FVector From = bDrawnPath ? (*Before)->Drawn : (*Before)->Simulated;
			const FVector To = bDrawnPath ? Row.Drawn : Row.Simulated;
			const double Step = FVector::Dist2D(From, To);
			// A step over 3 m is a cut (teleport, respawn), counted by neither path.
			if (Elapsed > 0.0 && Step <= 300.0 && Step / Elapsed > FastCentimetresPerSecond)
			{
				FastCentimetres += Step;
			}
		}
		Previous.Add(Row.ObjectId, &Row);
	}
	OutCreatureMinutes = 0.0;
	for (const TPair<uint32, double>& First : FirstSeen)
	{
		OutCreatureMinutes += (LastSeen[First.Key] - First.Value) / 60.0;
	}
	return OutCreatureMinutes > 0.0 ? FastCentimetres / 100.0 / OutCreatureMinutes : 0.0;
}

static void StartMotionCapture(const TArray<FString>& Arguments, FOutputDevice& Output)
{
	const double RadiusMeters = Arguments.Num() > 1 ? FCString::Atod(*Arguments[1]) : 40.0;
	DrawnCaptureRows.Reset();
	bDrawnCaptureTruncated = false;
	DrawnCaptureStartSeconds = FPlatformTime::Seconds();
	bDrawnCaptureRecording = true;
	AcNativeMotionCapture::Start(RadiusMeters);
	Output.Logf(TEXT("AC_MOTION_CAPTURE recording, radius %.1f m"), RadiusMeters > 0.0 ? RadiusMeters : 40.0);
}

static void StopMotionCapture(FOutputDevice& Output)
{
	if (!bDrawnCaptureRecording)
	{
		Output.Log(TEXT("AC_MOTION_CAPTURE not recording"));
		return;
	}
	bDrawnCaptureRecording = false;
	bool bNativeTruncated = false;
	const TArray<FString> NativeRows = AcNativeMotionCapture::Stop(bNativeTruncated);
	const double Seconds = FPlatformTime::Seconds() - DrawnCaptureStartSeconds;

	// The native rows carry the radius; keep the drawn rows of the objects they name. With none (the retail
	// backend), keep every character drawn.
	TSet<uint32> Kept;
	if (NativeRows.IsEmpty())
	{
		for (const FDrawnCaptureRow& Row : DrawnCaptureRows)
		{
			Kept.Add(Row.ObjectId);
		}
	}
	for (const FString& Row : NativeRows)
	{
		FString Rest;
		FString Id;
		if (Row.Split(TEXT(","), nullptr, &Rest) && Rest.Split(TEXT(","), &Id, nullptr))
		{
			Kept.Add(static_cast<uint32>(FCString::Strtoui64(*Id, nullptr, 16)));
		}
	}

	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(),
		TEXT("MotionCaptures"), FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"))));
	FString Native = FString(AcNativeMotionCapture::GetHeader()) + TEXT("\n");
	Native += FString::Join(NativeRows, TEXT("\n"));
	FString Drawn = TEXT("wall_s,object_id,is_player,sim_x,sim_y,sim_z,sampled_x,sampled_y,sampled_z,drawn_x,drawn_y,")
		TEXT("drawn_z,offset_x,offset_y,sim_yaw,sampled_yaw,drawn_yaw,path_state,smoother,jump_phase,jump_run_pose,")
		TEXT("jump_grounded,jump_forward,jump_motion_stamp,jump_ground_stamp,jump_vz,jump_run_speed,lower_body\n");
	int32 DrawnRows = 0;
	for (const FDrawnCaptureRow& Row : DrawnCaptureRows)
	{
		if (!Kept.Contains(Row.ObjectId))
		{
			continue;
		}
		++DrawnRows;
		Drawn += FString::Printf(TEXT("%.4f,%X,%d,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.2f,%.2f,%.2f,%s,%s,"),
			Row.WallSeconds, Row.ObjectId, Row.bPlayer ? 1 : 0, Row.Simulated.X, Row.Simulated.Y, Row.Simulated.Z,
			Row.Sampled.X, Row.Sampled.Y, Row.Sampled.Z, Row.Drawn.X, Row.Drawn.Y, Row.Drawn.Z,
			Row.Drawn.X - Row.Sampled.X, Row.Drawn.Y - Row.Sampled.Y, Row.Cause.SimulatedYaw, Row.Cause.SampledYaw,
			Row.Cause.DrawnYaw, PathStateName(Row.Cause.Path), Row.Cause.Smoother);
		if (const FAcRemoteRunningJumpTrace* Jump = Row.Cause.Jump.GetPtrOrNull())
		{
			Drawn += FString::Printf(TEXT("%u,%d,%d,%X,%u,%u,%.1f,%.1f,"), Jump->Phase, Jump->bRunPose ? 1 : 0,
				Jump->bGrounded ? 1 : 0, Jump->ForwardCommand, Jump->MotionStamp, Jump->GroundPositionStamp,
				Jump->VerticalSpeed, Jump->RunSpeed);
		}
		else
		{
			Drawn += TEXT(",,,,,,,,");
		}
		Drawn += FString::Printf(TEXT("%.2f\n"), Row.LowerBody);
	}
	double CreatureMinutes = 0.0;
	const double SimFast = FastMetresPerCreatureMinute(DrawnCaptureRows, Kept, false, CreatureMinutes);
	const double DrawnFast = FastMetresPerCreatureMinute(DrawnCaptureRows, Kept, true, CreatureMinutes);
	const FString Summary = FString::Printf(TEXT("AC_MOTION_CAPTURE %s: %.1f s, %d objects, %.2f creature-min, ")
		TEXT("%d native rows, %d drawn rows, fast >12 m/s per creature-min: sim %.1f m, drawn %.1f m%s"),
		*Directory, Seconds, Kept.Num(), CreatureMinutes, NativeRows.Num(), DrawnRows, SimFast, DrawnFast,
		(bNativeTruncated || bDrawnCaptureTruncated) ? TEXT(" (row cap hit, truncated)") : TEXT(""));
	DrawnCaptureRows.Empty();
	LowerBodyWeights.Empty();

	const bool bWrote = FFileHelper::SaveStringToFile(Native, *FPaths::Combine(Directory, TEXT("native.csv"))) &&
		FFileHelper::SaveStringToFile(Drawn, *FPaths::Combine(Directory, TEXT("drawn.csv"))) &&
		FFileHelper::SaveStringToFile(Summary + TEXT("\n"), *FPaths::Combine(Directory, TEXT("summary.txt")));
	if (!bWrote)
	{
		UE_LOG(LogAcMotionCapture, Error, TEXT("AC_MOTION_CAPTURE could not write %s"), *Directory);
	}
	UE_LOG(LogAcMotionCapture, Display, TEXT("%s"), *Summary);
	Output.Log(Summary);
}

static void ConfigureMotionCapture(const TArray<FString>& Arguments, FOutputDevice& Output)
{
	const FString Verb = Arguments.IsEmpty() ? FString() : Arguments[0];
	if (Verb.Equals(TEXT("Start"), ESearchCase::IgnoreCase))
	{
		StartMotionCapture(Arguments, Output);
	}
	else if (Verb.Equals(TEXT("Stop"), ESearchCase::IgnoreCase))
	{
		StopMotionCapture(Output);
	}
	else
	{
		Output.Log(TEXT("Expected ac.Mirror.CaptureMotion Start [radius_m] | Stop."));
	}
}

static FAutoConsoleCommandWithArgsAndOutputDevice MotionCaptureCommand(
	TEXT("ac.Mirror.CaptureMotion"),
	TEXT("Start [radius_m, default 40] / Stop: record the player and nearby creatures' server, simulated and drawn ")
	TEXT("positions each frame (native backend), written under Saved/MotionCaptures/<timestamp>/ on Stop."),
	FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateStatic(&ConfigureMotionCapture));
