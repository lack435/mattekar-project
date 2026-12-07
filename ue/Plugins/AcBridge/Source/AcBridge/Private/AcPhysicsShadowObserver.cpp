#include "AcPhysicsShadowObserver.h"

#include "Algo/AnyOf.h"

#include "AcBridgeInstance.h"
#include "AcNativeDatDirectory.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformAtomics.h"
#include "Logging/LogMacros.h"
#include "Misc/DateTime.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogAcPhysicsShadow, Log, All);

static constexpr const TCHAR* ClassNames[] = {TEXT("player"), TEXT("npc"), TEXT("creature"), TEXT("missile"), TEXT("static")};
static constexpr uint8 CaptureEnd = 255;

struct FPhysicsCaptureRecord
{
	uint32 Epoch;
	uint32 Sequence;
	uint32 Bytes;
	uint8 Direction;
	uint8 Reserved;
	uint16 Queue;
	double Time;
};
static_assert(sizeof(FPhysicsCaptureRecord) == 24);

static bool IsWriter(const AcMessageRingHeader& Header, uint32 Pid, uint64 Token)
{
	return Header.magic == AC_MESSAGE_RING_MAGIC && Header.version == AC_MESSAGE_RING_VERSION &&
		Header.data_bytes == AC_MESSAGE_RING_DATA_BYTES && Header.writer_pid == Pid &&
		AcMessageRing_WriterStartToken(&Header) == Token;
}

FAcPhysicsShadowObserver::~FAcPhysicsShadowObserver()
{
	Close();
}

#if PLATFORM_WINDOWS
bool FAcPhysicsShadowObserver::StartLease()
{
	PTP_TIMER Timer = CreateThreadpoolTimer([](PTP_CALLBACK_INSTANCE, PVOID Context, PTP_TIMER)
	{
		static_cast<FAcPhysicsShadowObserver*>(Context)->RenewLease();
	}, this, nullptr);
	if (!Timer)
	{
		return false;
	}
	LeaseTimer = Timer;
	RenewLease();
	constexpr uint32 IntervalMs = AC_PHYSICS_SHADOW_LEASE_MS / 4;
	LARGE_INTEGER FirstRenewal{};
	FirstRenewal.QuadPart = -static_cast<int64>(IntervalMs) * 10000; // relative, in 100 ns units
	FILETIME DueTime{FirstRenewal.LowPart, static_cast<DWORD>(FirstRenewal.HighPart)};
	SetThreadpoolTimer(Timer, &DueTime, IntervalMs, 0);
	return true;
}

void FAcPhysicsShadowObserver::RenewLease()
{
	if (IsWriter(*Section, ActiveWriterPid, ActiveWriter))
	{
		const uint32 Heartbeat = GetTickCount();
		FPlatformAtomics::InterlockedExchange(
			reinterpret_cast<volatile int32*>(&Section->reserved[AC_PHYSICS_SHADOW_LEASE_WORD]),
			static_cast<int32>(Heartbeat ? Heartbeat : MAX_uint32));
	}
}

void FAcPhysicsShadowObserver::StopLease()
{
	if (PTP_TIMER Timer = static_cast<PTP_TIMER>(LeaseTimer))
	{
		SetThreadpoolTimer(Timer, nullptr, 0, 0);
		WaitForThreadpoolTimerCallbacks(Timer, true);
		CloseThreadpoolTimer(Timer);
		LeaseTimer = nullptr;
	}
}
#endif

bool FAcPhysicsShadowObserver::TryOpen(uint32 WriterPid, uint64 WriterToken)
{
#if PLATFORM_WINDOWS
	const char* Bases[] = {AC_PHYSICS_SHADOW_SHMEM_NAME, AC_PHYSICS_SHADOW_SHMEM_NAME_LOCAL};
	for (const char* Base : Bases)
	{
		const FString Name = AcBridgeInstance::Name(Base);
		HANDLE Candidate = Name.IsEmpty() ? nullptr : OpenFileMappingW(FILE_MAP_WRITE, false, *Name);
		if (!Candidate)
		{
			continue;
		}
		AcMessageRingHeader* View = static_cast<AcMessageRingHeader*>(
			MapViewOfFile(Candidate, FILE_MAP_WRITE, 0, 0, AC_MESSAGE_RING_SECTION_BYTES));
		if (!View || !IsWriter(*View, WriterPid, WriterToken))
		{
			if (View)
			{
				UnmapViewOfFile(View);
			}
			CloseHandle(Candidate);
			continue;
		}
		const uint32 ExistingLease = View->reserved[AC_PHYSICS_SHADOW_LEASE_WORD];
		const FString MutexName = Name + TEXT(AC_PHYSICS_SHADOW_READER_MUTEX_SUFFIX);
		HANDLE Mutex = CreateMutexW(nullptr, false, *MutexName);
		const DWORD Claim = Mutex ? WaitForSingleObject(Mutex, 0) : WAIT_FAILED;
		const bool bOwnsMutex = Claim == WAIT_OBJECT_0 || Claim == WAIT_ABANDONED;
		if (!bOwnsMutex || !IsWriter(*View, WriterPid, WriterToken) ||
			(Claim == WAIT_OBJECT_0 && ExistingLease &&
			GetTickCount() - ExistingLease < AC_PHYSICS_SHADOW_LEASE_MS))
		{
			if (bOwnsMutex)
			{
				ReleaseMutex(Mutex);
			}
			if (Mutex)
			{
				CloseHandle(Mutex);
			}
			UnmapViewOfFile(View);
			CloseHandle(Candidate);
			return false;
		}
		Handle = Candidate;
		ReaderMutex = Mutex;
		Section = View;
		ActiveWriterPid = WriterPid;
		ActiveWriter = WriterToken;
		PhysicsReader = {View->commit_cursor, View->epoch, 0, 1};
		InitialPhysicsDrops = View->records_dropped;
		const FString DatDirectory = AcResolveNativeDatDirectory();
		if (!Predictor.Open(std::filesystem::path(*DatDirectory)))
		{
			Fail(TEXT("could not open installed physics DATs"));
			return false;
		}
		const FString CaptureDir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NativePhysicsShadow"));
		IFileManager& Files = IFileManager::Get();
		Files.MakeDirectory(*CaptureDir, true);
		const FString CapturePath = FPaths::Combine(CaptureDir,
			FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S")) + TEXT("-") +
			FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".apsc"));
		Capture.Reset(Files.CreateFileWriter(*CapturePath, FILEWRITE_NoReplaceExisting));
		if (!Capture)
		{
			Fail(TEXT("could not create local capture"));
			return false;
		}
		uint8 Header[] = {'A', 'P', 'S', 'C', AC_PHYSICS_SHADOW_CAPTURE_VERSION, 0, 0, 0};
		Capture->Serialize(Header, sizeof(Header));
		const uint32 Request = FGuid::NewGuid().A;
		FPlatformAtomics::InterlockedExchange(
			reinterpret_cast<volatile int32*>(&Section->reserved[AC_PHYSICS_SHADOW_STARTUP_REQUEST_WORD]),
			static_cast<int32>(Request ? Request : 1u));
		RawPayload.SetNumUninitialized(AC_MESSAGE_RING_MAX_PAYLOAD);
		PhysicsPayload.SetNumUninitialized(AC_MESSAGE_RING_MAX_PAYLOAD);
		if (!StartLease())
		{
			Fail(TEXT("could not start the physics observation lease"));
			return false;
		}
		UE_LOG(LogAcPhysicsShadow, Log, TEXT("retail observation writer=%u capture=%s"), WriterPid, *CapturePath);
		return true;
	}
#endif
	return false;
}

void FAcPhysicsShadowObserver::Tick(const uint8* RawSection, uint32 WriterPid, uint64 WriterToken, double Now)
{
#if PLATFORM_WINDOWS
	if (Section && !IsWriter(*Section, WriterPid, WriterToken))
	{
		bPhysicsEpochChanged = true;
		Close();
	}
	if (!Section)
	{
		if (Now < NextOpen || WriterToken == FailedWriter)
		{
			return;
		}
		NextOpen = Now + 1.0;
		if (!TryOpen(WriterPid, WriterToken))
		{
			return;
		}
		NextSummary = Now + 60.0;
	}
	const uint8* Data = reinterpret_cast<const uint8*>(Section + 1);
	for (int32 Index = 0; Index < 4096; ++Index)
	{
		if (Section->epoch != PhysicsReader.epoch)
		{
			bPhysicsEpochChanged = true;
			Fail(TEXT("physics ring epoch changed"));
			return;
		}
		PhysicsDrops = Section->records_dropped - InitialPhysicsDrops;
		if (PhysicsDrops)
		{
			Fail(TEXT("physics writer dropped records"));
			return;
		}
		AcMessageRecord Record{};
		const uint32 Epoch = PhysicsReader.epoch;
		const int Result = AcMessageRing_ReadNext(Section, Data, &PhysicsReader, &Record, PhysicsPayload.GetData(),
			PhysicsPayload.Num());
		if (PhysicsReader.epoch != Epoch || Section->epoch != Epoch)
		{
			bPhysicsEpochChanged = true;
			Fail(TEXT("physics ring epoch changed"));
			return;
		}
		if (Result == AC_MESSAGE_READ_NONE)
		{
			break;
		}
		if (Result != AC_MESSAGE_READ_RECORD)
		{
			Fail(TEXT("physics ring lost records"));
			return;
		}
		bool bAccepted = false;
		switch (Record.direction)
		{
		case AC_PHYSICS_SHADOW_INPUT_RECORD:
			bAccepted = ProcessInput(RawSection, Record);
			break;
		case AC_PHYSICS_SHADOW_FRAME_RECORD:
		case AC_PHYSICS_SHADOW_STARTUP_RECORD:
			bAccepted = ProcessBatch(RawSection, Record);
			break;
		default:
			bAccepted = ProcessTiming(RawSection, Record);
			break;
		}
		if (!bAccepted || Capture->IsError())
		{
			Fail(TEXT("physics capture is incomplete or invalid"));
			return;
		}
	}
	if (Now >= NextSummary)
	{
		NextSummary = Now + 60.0;
		LogSummary();
	}
#endif
}

bool FAcPhysicsShadowObserver::AdvanceRaw(const uint8* SectionBytes, uint32 Epoch, uint32 Sequence)
{
	const AcMessageRingHeader* Raw = reinterpret_cast<const AcMessageRingHeader*>(SectionBytes);
	if (!IsWriter(*Raw, ActiveWriterPid, ActiveWriter) || Raw->epoch != Epoch ||
		(RawReader.attached && RawReader.epoch != Epoch))
	{
		bRawEpochChanged = true;
		return false;
	}
	RawDrops = Raw->records_dropped;
	if (!RawReader.attached)
	{
		bRawStartedLate = Raw->reserve_cursor > AC_MESSAGE_RING_DATA_BYTES;
		if (bRawStartedLate)
		{
			return false;
		}
		// Replay needs the full raw history. Pin the cursor so a wrap during
		// the first read is reported as a lap instead of skipping to commit.
		RawReader = {0, Epoch, 0, 1};
	}
	if (RawDrops || Sequence < RawSequence)
	{
		return false;
	}
	while (RawSequence < Sequence)
	{
		AcMessageRecord Record{};
		const int Result = AcMessageRing_ReadNext(Raw, SectionBytes + sizeof(*Raw), &RawReader,
			&Record, RawPayload.GetData(), RawPayload.Num());
		if (RawReader.epoch != Epoch || Raw->epoch != Epoch)
		{
			bRawEpochChanged = true;
			return false;
		}
		if (Result != AC_MESSAGE_READ_RECORD || Record.sequence != RawSequence + 1 ||
			(Record.direction != AC_MESSAGE_DIR_INBOUND && Record.direction != AC_MESSAGE_DIR_OUTBOUND))
		{
			return false;
		}
		++RawSequence;
		WriteRecord(Epoch, Record, RawPayload.GetData());
		if (Record.direction == AC_MESSAGE_DIR_INBOUND)
		{
			Dispatch.Push(Record.queue_id, Record.client_time, RawPayload.GetData(), Record.payload_bytes);
		}
	}
	return true;
}

bool FAcPhysicsShadowObserver::ProcessInput(const uint8* RawSection, const AcMessageRecord& Record)
{
	if (Record.payload_bytes != sizeof(AcPhysicsShadowInput) || Rows.Num() != static_cast<int32>(Batch.object_count))
	{
		return false;
	}
	AcPhysicsShadowInput Input{};
	FMemory::Memcpy(&Input, PhysicsPayload.GetData(), sizeof(Input));
	WriteRecord(PhysicsReader.epoch, Record, PhysicsPayload.GetData());
	Dispatch.FinishPhysics();
	if (!AdvanceRaw(RawSection, Input.message_epoch, Input.message_sequence) ||
		Input.kind < AC_PHYSICS_SHADOW_SET_MOTION || Input.kind > AC_PHYSICS_SHADOW_JUMP)
	{
		return false;
	}
	const auto Kind = static_cast<AcCore::FPhysicsShadowDrive::EKind>(Input.kind - AC_PHYSICS_SHADOW_SET_MOTION);
	UnsupportedInputs += !Predictor.ApplyDrive({Input.player_id, Kind, Input.command, Input.down != 0, Input.heading},
		Record.client_time);
	return true;
}

bool FAcPhysicsShadowObserver::ProcessTiming(const uint8* RawSection, const AcMessageRecord& Record)
{
	AcPhysicsShadowSamples::FTiming Timing{};
	if (Rows.Num() != static_cast<int32>(Batch.object_count) ||
		!AcPhysicsShadowSamples::ReadTiming(Record.direction, Record.client_time,
			PhysicsPayload.GetData(), Record.payload_bytes, LastWorldTick, Timing))
	{
		return false;
	}
	Dispatch.BeforeTiming(Record.direction, Record.client_time, Timing);
	if (!AdvanceRaw(RawSection, Timing.Stamp.message_epoch, Timing.Stamp.message_sequence))
	{
		return false;
	}
	WriteRecord(PhysicsReader.epoch, Record, PhysicsPayload.GetData());
	AcPhysicsShadowSamples::ApplyTiming(Predictor, Record.direction, Record.client_time, Timing);
	return true;
}

bool FAcPhysicsShadowObserver::ProcessBatch(const uint8* RawSection, const AcMessageRecord& Record)
{
	const bool bStartup = Record.direction == AC_PHYSICS_SHADOW_STARTUP_RECORD;
	const uint32 HeaderBytes = bStartup ? sizeof(AcPhysicsShadowStartupBatch) : sizeof(Batch);
	const uint32 RowBytes = bStartup ? sizeof(AcPhysicsShadowStartupObjectV4) : sizeof(AcPhysicsShadowObject);
	if (Record.payload_bytes < HeaderBytes)
	{
		return false;
	}
	AcPhysicsShadowFrameBatch Current{};
	FMemory::Memcpy(&Current, PhysicsPayload.GetData(), sizeof(Current));
	if (Current.message_drops)
	{
		RawDrops = Current.message_drops;
		return false;
	}
	if (Current.object_count > AC_BRIDGE_MAX_OBJECTS || Current.first_row > Current.object_count ||
		Current.row_count > Current.object_count - Current.first_row ||
		(Current.object_count && !Current.row_count) || (Current.frame_flags & AC_FRAME_TRUNCATED) ||
		Record.payload_bytes != HeaderBytes + Current.row_count * RowBytes)
	{
		++FrameGaps;
		return false;
	}
	if (bStartup)
	{
		AcPhysicsShadowStartupBatch Startup{};
		FMemory::Memcpy(&Startup, PhysicsPayload.GetData(), sizeof(Startup));
		if (bHasStartup || !Current.player_id || !Current.object_count ||
			(LastWorldTick && Startup.world_tick != LastWorldTick))
		{
			return false;
		}
	}
	if (Current.first_row == 0)
	{
		if (Rows.Num() != static_cast<int32>(Batch.object_count))
		{
			return false;
		}
		if (Batch.frame_index && Current.frame_index != Batch.frame_index + 1)
		{
			++FrameGaps;
			return false;
		}
		Batch = Current;
		bCollectingStartup = bStartup;
		Rows.Reset(Current.object_count);
		Dispatch.FinishPhysics();
	}
	if (Current.frame_index != Batch.frame_index || Current.first_row != static_cast<uint32>(Rows.Num()) ||
		Current.message_epoch != Batch.message_epoch || Current.message_sequence != Batch.message_sequence ||
		Current.object_count != Batch.object_count || bCollectingStartup != bStartup)
	{
		return false;
	}
	if (bStartup)
	{
		if (!AdvanceRaw(RawSection, Current.message_epoch, Current.message_sequence))
		{
			return false;
		}
		for (uint32 Index = 0; Index < Current.row_count; ++Index)
		{
			AcPhysicsShadowStartupObjectV4 Startup{};
			FMemory::Memcpy(&Startup, PhysicsPayload.GetData() + HeaderBytes + Index * RowBytes, RowBytes);
			if (!AcPhysicsShadowSamples::ApplyStartup(Predictor, Startup))
			{
				return false;
			}
			Rows.Add(Startup.v3.object);
		}
	}
	else if (Current.row_count)
	{
		const int32 First = Rows.AddUninitialized(Current.row_count);
		FMemory::Memcpy(Rows.GetData() + First, PhysicsPayload.GetData() + HeaderBytes, Current.row_count * RowBytes);
	}
	WriteRecord(PhysicsReader.epoch, Record, PhysicsPayload.GetData());
	if (Rows.Num() == static_cast<int32>(Batch.object_count))
	{
		if (!AdvanceRaw(RawSection, Batch.message_epoch, Batch.message_sequence))
		{
			return false;
		}
		if (bStartup)
		{
			bHasStartup = true;
		}
		else if (bHasStartup)
		{
			CompareFrame(Record.client_time);
		}
	}
	return true;
}

void FAcPhysicsShadowObserver::WriteRecord(uint32 Epoch, const AcMessageRecord& Record, const uint8* Data)
{
	const uint32 Bytes = Record.direction == AC_MESSAGE_DIR_OUTBOUND ? 0u : Record.payload_bytes;
	FPhysicsCaptureRecord Header{Epoch, Record.sequence, Bytes, Record.direction, 0, Record.queue_id, Record.client_time};
	Capture->Serialize(&Header, sizeof(Header));
	if (Bytes)
	{
		Capture->Serialize(const_cast<uint8*>(Data), Bytes);
	}
}

void FAcPhysicsShadowObserver::CompareFrame(double Time)
{
	if (!Batch.player_id)
	{
		return;
	}
	const AcPhysicsShadowObject* Player = Rows.FindByPredicate([this](const AcPhysicsShadowObject& Row)
	{
		return Row.object_id == Batch.player_id;
	});
	if (!Player)
	{
		return;
	}
	++Frames;
	for (const AcPhysicsShadowObject& Row : Rows)
	{
		if (!AcPhysicsShadowSamples::ShouldCompare(Row, *Player))
		{
			continue;
		}
		const int32 ObjectClass = static_cast<int32>(AcPhysicsShadowSamples::Classify(Row, Batch.player_id));
		FClassStats& Stats = Classes[ObjectClass];
		++Stats.Observed;
		const std::optional<AcCore::FPhysicsShadowPose> Native = Predictor.FindPose(Row.object_id);
		if (!Native)
		{
			++Stats.Unavailable;
			continue;
		}
		const uint32 Difference = AcCore::ComparePhysicsShadowPoses(*Native, AcPhysicsShadowSamples::ToPose(Row));
		if (Difference)
		{
			++Stats.Diverged;
			if (++Stats.Differences.FindOrAdd(Difference) == 1)
			{
				UE_LOG(LogAcPhysicsShadow, Log,
					TEXT("class=%s differences=0x%03x frame=%llu object=0x%08x raw=%u/%u cell=%08x/%08x origin=(%.6f %.6f %.6f)/(%.6f %.6f %.6f)"),
					ClassNames[ObjectClass], Difference, Batch.frame_index, Row.object_id, Batch.message_epoch, Batch.message_sequence,
					Native->CellId, Row.cell_id, Native->Origin.X, Native->Origin.Y, Native->Origin.Z, Row.x, Row.y, Row.z);
			}
		}
	}
}

void FAcPhysicsShadowObserver::LogSummary() const
{
	static_assert(UE_ARRAY_COUNT(ClassNames) == ClassCount);
	static_assert(static_cast<int32>(AcPhysicsShadowSamples::EObjectClass::Count) == ClassCount);
	const bool bHasLoss = bCaptureFailed || bRawStartedLate || RawReader.laps || bRawEpochChanged || RawDrops ||
		PhysicsReader.laps || bPhysicsEpochChanged || PhysicsDrops || FrameGaps;
	UE_LOG(LogAcPhysicsShadow, Log, TEXT("frames=%llu unsupported_inputs=%llu loss=%d"),
		Frames, UnsupportedInputs, bHasLoss ? 1 : 0);
	if (bHasLoss)
	{
		UE_LOG(LogAcPhysicsShadow, Warning, TEXT("raw_late=%d raw_laps=%u raw_epoch=%d raw_drops=%u physics_laps=%u physics_epoch=%d physics_drops=%u frame_gaps=%u"),
			bRawStartedLate, RawReader.laps, bRawEpochChanged, RawDrops, PhysicsReader.laps, bPhysicsEpochChanged,
			PhysicsDrops, FrameGaps);
	}
	for (int32 Index = 0; Index < ClassCount; ++Index)
	{
		const FClassStats& Stats = Classes[Index];
		UE_LOG(LogAcPhysicsShadow, Log, TEXT("class=%s observed=%llu compared=%llu unavailable=%llu diverged=%llu"),
			ClassNames[Index], Stats.Observed, Stats.Observed - Stats.Unavailable, Stats.Unavailable, Stats.Diverged);
		for (const TPair<uint32, uint64>& Difference : Stats.Differences)
		{
			UE_LOG(LogAcPhysicsShadow, Verbose, TEXT("class=%s differences=0x%03x count=%llu"),
				ClassNames[Index], Difference.Key, Difference.Value);
		}
	}
}

void FAcPhysicsShadowObserver::Fail(const TCHAR* Reason)
{
	UE_LOG(LogAcPhysicsShadow, Warning, TEXT("%s"), Reason);
	FailedWriter = ActiveWriter;
	bCaptureFailed = true;
	Close();
}

void FAcPhysicsShadowObserver::Disable()
{
	Close();
	FailedWriter = 0;
	NextOpen = 0.0;
}

void FAcPhysicsShadowObserver::Close()
{
#if PLATFORM_WINDOWS
	StopLease();
#endif
	if (Capture)
	{
		FrameGaps += Rows.Num() != static_cast<int32>(Batch.object_count);
		LogSummary();
		const uint32 Loss[] = {bRawStartedLate, RawReader.laps, bRawEpochChanged, RawDrops,
			PhysicsReader.laps, bPhysicsEpochChanged, PhysicsDrops, FrameGaps};
		// Malformed data or a write failure with no measured loss leaves an incomplete file.
		if ((!bCaptureFailed && LastWorldTick && bHasStartup) || Algo::AnyOf(Loss, [](uint32 Count) { return Count != 0; }))
		{
			const AcMessageRecord End{0, sizeof(Loss), 0, CaptureEnd, 0, 0, 0.0};
			WriteRecord(0, End, reinterpret_cast<const uint8*>(Loss));
		}
		Capture.Reset();
	}
#if PLATFORM_WINDOWS
	if (Section)
	{
		if (IsWriter(*Section, ActiveWriterPid, ActiveWriter))
		{
			FPlatformAtomics::InterlockedExchange(
				reinterpret_cast<volatile int32*>(&Section->reserved[AC_PHYSICS_SHADOW_STARTUP_REQUEST_WORD]), 0);
			// The timer has stopped and we still own the reader mutex.
			FPlatformAtomics::InterlockedExchange(
				reinterpret_cast<volatile int32*>(&Section->reserved[AC_PHYSICS_SHADOW_LEASE_WORD]), 0);
		}
		UnmapViewOfFile(Section);
	}
	if (Handle)
	{
		CloseHandle(Handle);
	}
	if (ReaderMutex)
	{
		ReleaseMutex(ReaderMutex);
		CloseHandle(ReaderMutex);
	}
#endif
	Handle = nullptr;
	ReaderMutex = nullptr;
	Section = nullptr;
	ActiveWriter = 0;
	ActiveWriterPid = 0;
	bCollectingStartup = false;
	bHasStartup = false;
	Dispatch.Reset();
	RawReader = {};
	PhysicsReader = {};
	RawSequence = 0;
	RawDrops = 0;
	InitialPhysicsDrops = 0;
	PhysicsDrops = 0;
	bRawStartedLate = false;
	bRawEpochChanged = false;
	bPhysicsEpochChanged = false;
	bCaptureFailed = false;
	Batch = {};
	Rows.Reset();
	Frames = 0;
	LastWorldTick = 0;
	UnsupportedInputs = 0;
	FrameGaps = 0;
	for (FClassStats& Stats : Classes)
	{
		Stats = {};
	}
}
