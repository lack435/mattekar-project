#pragma once

#include "AcCore/AcPhysicsShadow.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Serialization/Archive.h"

THIRD_PARTY_INCLUDES_START
#include "ac_physics_shadow_samples.h"
THIRD_PARTY_INCLUDES_END

// Owns the opt-in reader and the independent stage 3 timeline. Stage 1 still
// drains and projects the raw ring at its own cadence.
class FAcPhysicsShadowObserver final
{
public:
	~FAcPhysicsShadowObserver();
	void Tick(const uint8* RawSection, uint32 WriterPid, uint64 WriterToken, double Now);
	void Close();
	void Disable();

private:
	static constexpr int32 ClassCount = 5;

	struct FClassStats
	{
		uint64 Observed = 0;
		uint64 Unavailable = 0;
		uint64 Diverged = 0;
		TMap<uint32, uint64> Differences;
	};

	bool TryOpen(uint32 WriterPid, uint64 WriterToken);
#if PLATFORM_WINDOWS
	bool StartLease();
	void RenewLease();
	void StopLease();
#endif
	bool AdvanceRaw(const uint8* Section, uint32 Epoch, uint32 Sequence);
	bool ProcessInput(const uint8* RawSection, const AcMessageRecord& Record);
	bool ProcessBatch(const uint8* RawSection, const AcMessageRecord& Record);
	bool ProcessTiming(const uint8* RawSection, const AcMessageRecord& Record);
	void WriteRecord(uint32 Epoch, const AcMessageRecord& Record, const uint8* Data);
	void CompareFrame(double Time);
	void LogSummary() const;
	void Fail(const TCHAR* Reason);

	AcCore::FPhysicsShadow Predictor;
	AcPhysicsShadowSamples::FInboundDispatch Dispatch{[this](double Time, const uint8_t* Data, size_t Size)
	{
		Predictor.Observe(Data, Size, Time);
	}};
	AcMessageRingHeader* Section = nullptr;
	void* Handle = nullptr;
	void* ReaderMutex = nullptr;
	void* LeaseTimer = nullptr;
	TUniquePtr<FArchive> Capture;
	TArray<uint8> RawPayload;
	TArray<uint8> PhysicsPayload;
	TArray<AcPhysicsShadowObject> Rows;
	AcMessageRingReader RawReader{};
	AcMessageRingReader PhysicsReader{};
	AcPhysicsShadowFrameBatch Batch{};
	FClassStats Classes[ClassCount]{};
	uint32 ActiveWriterPid = 0;
	uint64 ActiveWriter = 0;
	uint64 FailedWriter = 0;
	uint32 RawSequence = 0;
	uint32 RawDrops = 0;
	uint32 InitialPhysicsDrops = 0;
	uint32 PhysicsDrops = 0;
	uint32 FrameGaps = 0;
	bool bRawStartedLate = false;
	bool bRawEpochChanged = false;
	bool bPhysicsEpochChanged = false;
	bool bCaptureFailed = false;
	bool bCollectingStartup = false;
	bool bHasStartup = false;
	uint64 Frames = 0;
	uint64 LastWorldTick = 0;
	uint64 UnsupportedInputs = 0;
	double NextOpen = 0.0;
	double NextSummary = 0.0;
};
