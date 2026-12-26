#include "AcNativeMotionTrace.h"

#if WITH_EDITOR
#include "AcCore/AcMotionMessages.h"
#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcRemoteMovement.h"
#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"
#include "HAL/UnrealMemory.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/DateTime.h"
#include "Misc/OutputDevice.h"

#include <algorithm>
#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogAcNativeMotionTrace, Log, All);

// Both identities update together so a restarted capture cannot mix fixtures.
static std::atomic<uint64> NativeMotionTraceSubjects{0};

static uint32 ReadMotionTraceIdentity(const FString& Text)
{
	TCHAR* End = nullptr;
	const uint64 Identity = FCString::Strtoui64(*Text, &End, 0);
	return End && End != *Text && *End == 0 && Identity <= MAX_uint32 ? static_cast<uint32>(Identity) : 0;
}

static void ConfigureNativeMotionTrace(const TArray<FString>& Arguments, FOutputDevice& Output)
{
	if (Arguments.IsEmpty())
	{
		NativeMotionTraceSubjects.store(0);
		Output.Log(TEXT("AC_MOTION_TRACE stopped"));
		return;
	}
	const uint32 PlayerId = ReadMotionTraceIdentity(Arguments[0]);
	const uint32 TargetId = Arguments.Num() == 2 ? ReadMotionTraceIdentity(Arguments[1]) : 0;
	if (!PlayerId || Arguments.Num() > 2 || (Arguments.Num() == 2 && (!TargetId || TargetId == PlayerId)))
	{
		Output.Log(TEXT("Expected ac.Native.MotionTrace <player iid> [target iid]."));
		return;
	}
	NativeMotionTraceSubjects.store((static_cast<uint64>(PlayerId) << 32) | TargetId);
	Output.Log(TEXT("AC_MOTION_TRACE armed"));
}

static FAutoConsoleCommandWithArgsAndOutputDevice NativeMotionTraceCommand(
	TEXT("ac.Native.MotionTrace"),
	TEXT("Record physics samples for the given native player and optional target. No arguments stop recording."),
	FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateStatic(&ConfigureNativeMotionTrace));

static FString DescribeMotionTraceClip(const AcCore::FMotionCursor& Cursor)
{
	const AcCore::FDatMotionClip& Clip = Cursor.Clip;
	return FString::Printf(TEXT("%X,%d,%d,%.9g,%.9g,%d"), Clip.AnimationId, Clip.LowFrame, Clip.HighFrame,
		static_cast<double>(Clip.FrameRate), Cursor.Frame, Cursor.bCyclic ? 1 : 0);
}

static void WriteNativeMotionTraceRow(int64 TimeMilliseconds, uint32 ObjectId, const AcCore::FObjectPosition& Pose,
	const AcCore::FMotionMovement& Movement, int32 HoldKey, uint32 Generation,
	const std::optional<AcCore::FMotionCursor>& Cursor, const std::vector<AcCore::FMotionCursor>& Queued)
{
	FString QueueText;
	for (const AcCore::FMotionCursor& Entry : Queued)
	{
		if (!QueueText.IsEmpty())
		{
			QueueText.AppendChar(TEXT('/'));
		}
		QueueText += DescribeMotionTraceClip(Entry);
	}
	const FString ActiveText = Cursor ? DescribeMotionTraceClip(*Cursor) : TEXT("-");
	UE_LOG(LogAcNativeMotionTrace, Display,
		TEXT("AC_MOTION_TRACE %lld %X %X %.8g,%.8g,%.8g %.9g,%.9g,%.9g,%.9g %X,%X,%X,%X,%d %u %s %s"),
		TimeMilliseconds, ObjectId, Pose.CellId, Pose.Origin.X, Pose.Origin.Y, Pose.Origin.Z,
		Pose.Rotation.W, Pose.Rotation.X, Pose.Rotation.Y, Pose.Rotation.Z,
		Movement.Style, Movement.Forward.Command, Movement.Turn.Command, Movement.Sidestep.Command, HoldKey,
		Generation, *ActiveText, QueueText.IsEmpty() ? TEXT("-") : *QueueText);
}

void TraceNativeMotionMessage(const std::vector<uint8_t>& Bytes)
{
	if (NativeMotionTraceSubjects.load() == 0)
	{
		return;
	}
	const FDateTime Now = FDateTime::UtcNow();
	const int64 TimeMilliseconds = Now.ToUnixTimestamp() * 1000 + Now.GetMillisecond();
	// The action's type after the envelope's own words, then a move's flags: which commands differ from standing still.
	uint32 Words[4] = {};
	FMemory::Memcpy(Words, Bytes.data(), FMath::Min(Bytes.size(), sizeof(Words)));
	UE_LOG(LogAcNativeMotionTrace, Display, TEXT("AC_MOTION_SENT %lld %s %X"), TimeMilliseconds,
		Words[2] == AcCore::MoveToStateActionType ? TEXT("move") : Words[2] == AcCore::AutonomousPositionActionType
		? TEXT("position") : TEXT("other"), Words[3]);
}

void TraceNativeMotionFrame(const AcCore::FPlayerMovement& Player, const AcCore::FRemoteMovement& Remote,
	const std::vector<AcCore::FRemoteMovementSnapshot>& RemoteFrames)
{
	const uint64 Subjects = NativeMotionTraceSubjects.load();
	if (Subjects == 0)
	{
		return;
	}
	const AcCore::FPlayerMovementSnapshot Local = Player.GetSnapshot();
	if (Local.ObjectId != static_cast<uint32>(Subjects >> 32))
	{
		return;
	}
	const FDateTime Now = FDateTime::UtcNow();
	const int64 TimeMilliseconds = Now.ToUnixTimestamp() * 1000 + Now.GetMillisecond();
	WriteNativeMotionTraceRow(TimeMilliseconds, Local.ObjectId, Local.Position, Local.Movement,
		static_cast<int32>(Player.GetCurrentHoldKey()), Local.PlaybackGeneration, Local.Cursor, Player.CopyQueuedClips());
	const uint32 TargetId = static_cast<uint32>(Subjects);
	const auto Target = std::find_if(RemoteFrames.begin(), RemoteFrames.end(), [TargetId](const AcCore::FRemoteMovementSnapshot& Frame)
	{
		return Frame.ObjectId == TargetId;
	});
	if (Target != RemoteFrames.end())
	{
		const AcCore::FMotionMovement Motion = Target->Movement.value_or(AcCore::FMotionMovement{});
		WriteNativeMotionTraceRow(TimeMilliseconds, TargetId, Target->Position, Motion, -1,
			Target->PlaybackGeneration, Target->Cursor, Remote.CopyQueuedClips(TargetId));
	}
	else if (TargetId)
	{
		UE_LOG(LogAcNativeMotionTrace, Display, TEXT("AC_MOTION_TRACE_GONE %lld %X"), TimeMilliseconds, TargetId);
	}
}
#endif
