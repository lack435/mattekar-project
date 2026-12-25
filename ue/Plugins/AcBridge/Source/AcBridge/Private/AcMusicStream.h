#pragma once

#include "AcMusicSampleBank.h"
#include "Async/AsyncFileHandle.h"
#include "HAL/Event.h"
#include "HAL/Runnable.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#include <atomic>

class FRunnableThread;

// What the reader has seen since it started.
struct FAcMusicStreamStats
{
	uint32 Blocks = 0;
	uint32 FailedReads = 0;
	float SlowestReadSeconds = 0.0f;
	// The least time a block was ready before its voice reached it; negative when one came too late.
	float TightestMarginSeconds = TNumericLimits<float>::Max();
};

// #9629: plays the part of a recording past its locked opening (FAcMusicSample::ResidentFrames) from
// disk. Each of the renderer's voices has two blocks of about two seconds; while one plays, the reader
// thread fills the other, the block due soonest first. The audio render thread never waits, locks or
// allocates here: it publishes where each voice is, and asks whether a block is ready.
//
// A renderer without a stream reads whole recordings through the mapping, which may wait on the disk:
// that is for offline renders and tests only.
class FAcMusicStream final : public FRunnable
{
public:
	static constexpr int32 MaxVoices = 32;
	static constexpr int32 BlockFrames = 96000;

	// With no thread the owner calls Pump itself, on a clock of its own (offline renders and tests).
	// ReadDelaySeconds holds every block back that long after its read was issued, as a busy disk would.
	explicit FAcMusicStream(bool bInThreaded, double InReadDelaySeconds = 0.0);
	// Waits for the reads in flight: never on the audio render thread (RunAcMusicRelease).
	virtual ~FAcMusicStream();
	FAcMusicStream(const FAcMusicStream&) = delete;
	FAcMusicStream& operator=(const FAcMusicStream&) = delete;

	// The audio render thread's side.

	// Voice starts Sample and may read it up to EndFrame, FramesPerSecond at a time. False when the
	// reader has not taken the voice's last request yet: ask again on a later frame.
	bool Begin(int32 Voice, const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe>& Bank,
		const FAcMusicSample& Sample, int32 EndFrame, double FramesPerSecond);
	bool IsActive(int32 Voice) const { return Voices[Voice].AudioGeneration != 0; }
	// Voice will read nothing before Frame again.
	void Advance(int32 Voice, int32 Frame) { Voices[Voice].Position.store(Frame, std::memory_order_release); }
	void End(int32 Voice);
	bool IsReady(int32 Voice, const FAcMusicSample& Sample, int32 Frame) const;
	// The frame, from the locked opening or a ready block. Call only where IsReady.
	float FrameAt(int32 Voice, const FAcMusicSample& Sample, int32 Frame) const;
	// The first frame after the opening or block that holds Frame.
	static int32 GetNextBlockStart(const FAcMusicSample& Sample, int32 Frame);

	FAcMusicStreamStats GetStats() const;

	// The reader's side: takes new requests, publishes finished blocks and issues the next reads.
	void Pump(double Now);
	virtual uint32 Run() override;
	virtual void Stop() override;

private:
	static constexpr int32 SlotsPerVoice = 2;
	static constexpr int32 MaxReadsInFlight = 4;

	struct FRequest
	{
		TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank;
		const FAcMusicSample* Sample = nullptr;
		int32 EndFrame = 0;
		double FramesPerSecond = 1.0;
		uint32 Generation = 0;
	};
	struct FSlot
	{
		// Written by the reader: which block of which start the slot holds (MakeKey), 0 while none.
		std::atomic<uint64> Ready = 0;
		// The rest is the reader's own.
		TUniquePtr<IAsyncReadRequest> Read;
		// Outlives Read: a handle must not close under its request.
		TSharedPtr<IAsyncReadFileHandle> File;
		uint64 Key = 0;
		int32 StartFrame = 0;
		double IssuedAt = 0.0;
	};
	struct FVoiceStream
	{
		// Counts the voice's starts, so a block read for an earlier note is never played.
		uint32 LastGeneration = 0;
		uint32 AudioGeneration = 0;
		// Shared. The audio thread fills Mailbox only while bMailboxFull is false, the reader
		// empties it only while it is true.
		std::atomic<bool> bMailboxFull = false;
		std::atomic<uint32> PlayingGeneration = 0;
		std::atomic<int32> Position = 0;
		FRequest Mailbox;
		// The reader's own.
		FRequest Playing;
		TSharedPtr<IAsyncReadFileHandle> File;
		FSlot Slots[SlotsPerVoice];
	};

	static uint64 MakeKey(uint32 Generation, int32 Block) { return static_cast<uint64>(Generation) << 32 | static_cast<uint32>(Block + 1); }
	uint8* GetSlotBytes(int32 Voice, int32 Slot) { return Blocks.GetData() + GetSlotOffset(Voice, Slot); }
	static int64 GetSlotOffset(int32 Voice, int32 Slot) { return static_cast<int64>(Voice * SlotsPerVoice + Slot) * BlockFrames * 2; }
	void StopPlaying(FVoiceStream& Voice);
	void PublishFinishedReads(double Now);
	void IssueReads(double Now);

	FVoiceStream Voices[MaxVoices];
	TArray<uint8> Blocks;
	double ReadDelaySeconds = 0.0;
	bool bThreaded = false;
	FAsyncFileCallBack ReadFinished;
	FEventRef Wake{EEventMode::AutoReset};
	std::atomic<bool> bStopping = false;
	std::atomic<uint32> NumBlocks = 0;
	std::atomic<uint32> NumFailedReads = 0;
	std::atomic<float> SlowestRead = 0.0f;
	std::atomic<float> TightestMargin = TNumericLimits<float>::Max();
	TUniquePtr<FRunnableThread> Thread;
};
