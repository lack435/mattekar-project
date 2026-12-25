#include "AcMusicStream.h"

#include "AcBridgeLog.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformTime.h"
#include "HAL/RunnableThread.h"

FAcMusicStream::FAcMusicStream(bool bInThreaded, double InReadDelaySeconds)
	: ReadDelaySeconds(InReadDelaySeconds), bThreaded(bInThreaded)
{
	Blocks.SetNumUninitialized(GetSlotOffset(MaxVoices, 0));
	ReadFinished = [this](bool, IAsyncReadRequest*) { Wake->Trigger(); };
	if (bThreaded)
	{
		Thread.Reset(FRunnableThread::Create(this, TEXT("AcMusicStream"), 64 * 1024, TPri_AboveNormal));
	}
}

FAcMusicStream::~FAcMusicStream()
{
	if (Thread)
	{
		Thread->Kill(true);
		Thread.Reset();
	}
	for (FVoiceStream& Voice : Voices)
	{
		StopPlaying(Voice);
		for (FSlot& Slot : Voice.Slots)
		{
			if (Slot.Read)
			{
				Slot.Read->EnsureCompletion();
				Slot.Read.Reset();
			}
		}
	}
}

bool FAcMusicStream::Begin(int32 VoiceIndex, const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe>& Bank,
	const FAcMusicSample& Sample, int32 EndFrame, double FramesPerSecond)
{
	FVoiceStream& Voice = Voices[VoiceIndex];
	if (Voice.bMailboxFull.load(std::memory_order_acquire))
	{
		return false;
	}
	Voice.LastGeneration = FMath::Max<uint32>(Voice.LastGeneration + 1, 1);
	Voice.AudioGeneration = Voice.LastGeneration;
	Voice.Mailbox.Bank = Bank;
	Voice.Mailbox.Sample = &Sample;
	Voice.Mailbox.EndFrame = FMath::Min(EndFrame, Sample.Frames.Num());
	Voice.Mailbox.FramesPerSecond = FMath::Max(FramesPerSecond, 1.0);
	Voice.Mailbox.Generation = Voice.AudioGeneration;
	Voice.Position.store(0, std::memory_order_release);
	Voice.PlayingGeneration.store(Voice.AudioGeneration, std::memory_order_release);
	Voice.bMailboxFull.store(true, std::memory_order_release);
	Wake->Trigger();
	return true;
}

void FAcMusicStream::End(int32 VoiceIndex)
{
	FVoiceStream& Voice = Voices[VoiceIndex];
	Voice.AudioGeneration = 0;
	Voice.PlayingGeneration.store(0, std::memory_order_release);
	Wake->Trigger();
}

bool FAcMusicStream::IsReady(int32 VoiceIndex, const FAcMusicSample& Sample, int32 Frame) const
{
	if (Frame < Sample.ResidentFrames)
	{
		return true;
	}
	const FVoiceStream& Voice = Voices[VoiceIndex];
	const int32 Block = (Frame - Sample.ResidentFrames) / BlockFrames;
	return Voice.AudioGeneration != 0
		&& Voice.Slots[Block % SlotsPerVoice].Ready.load(std::memory_order_acquire) == MakeKey(Voice.AudioGeneration, Block);
}

float FAcMusicStream::FrameAt(int32 VoiceIndex, const FAcMusicSample& Sample, int32 Frame) const
{
	if (Frame < Sample.ResidentFrames)
	{
		return Sample.FrameAt(Frame);
	}
	const int32 Streamed = Frame - Sample.ResidentFrames;
	const uint8* Bytes = Blocks.GetData() + GetSlotOffset(VoiceIndex, Streamed / BlockFrames % SlotsPerVoice);
	return FAcMusicSample::ToFloat(FAcMusicPcm16View{Bytes, BlockFrames}[Streamed % BlockFrames]);
}

int32 FAcMusicStream::GetNextBlockStart(const FAcMusicSample& Sample, int32 Frame)
{
	return Frame < Sample.ResidentFrames ? Sample.ResidentFrames
		: Sample.ResidentFrames + ((Frame - Sample.ResidentFrames) / BlockFrames + 1) * BlockFrames;
}

FAcMusicStreamStats FAcMusicStream::GetStats() const
{
	FAcMusicStreamStats Stats{};
	Stats.Blocks = NumBlocks.load(std::memory_order_relaxed);
	Stats.FailedReads = NumFailedReads.load(std::memory_order_relaxed);
	Stats.SlowestReadSeconds = SlowestRead.load(std::memory_order_relaxed);
	Stats.TightestMarginSeconds = TightestMargin.load(std::memory_order_relaxed);
	return Stats;
}

void FAcMusicStream::StopPlaying(FVoiceStream& Voice)
{
	for (FSlot& Slot : Voice.Slots)
	{
		if (Slot.Read)
		{
			Slot.Read->Cancel();
		}
	}
	Voice.Playing = FRequest{};
	Voice.File.Reset();
}

void FAcMusicStream::Pump(double Now)
{
	for (FVoiceStream& Voice : Voices)
	{
		if (Voice.bMailboxFull.load(std::memory_order_acquire))
		{
			StopPlaying(Voice);
			Voice.Playing = MoveTemp(Voice.Mailbox);
			Voice.Mailbox = FRequest{};
			Voice.bMailboxFull.store(false, std::memory_order_release);
		}
		if (Voice.Playing.Sample && Voice.PlayingGeneration.load(std::memory_order_acquire) != Voice.Playing.Generation)
		{
			StopPlaying(Voice);
		}
	}
	PublishFinishedReads(Now);
	IssueReads(Now);
}

void FAcMusicStream::PublishFinishedReads(double Now)
{
	for (FVoiceStream& Voice : Voices)
	{
		for (FSlot& Slot : Voice.Slots)
		{
			if (!Slot.Read || Now < Slot.IssuedAt + ReadDelaySeconds)
			{
				continue;
			}
			if (!bThreaded)
			{
				// On the owner's clock only ReadDelaySeconds counts, not how long the disk really took.
				Slot.Read->WaitCompletion();
			}
			if (!Slot.Read->PollCompletion())
			{
				continue;
			}
			const bool bRead = Slot.Read->GetReadResults() != nullptr;
			Slot.Read->EnsureCompletion();
			Slot.Read.Reset();
			Slot.File.Reset();
			// A block the note no longer wants, its read cancelled or not, just frees the slot.
			if (!Voice.Playing.Sample || Slot.Key >> 32 != Voice.Playing.Generation)
			{
				continue;
			}
			if (!bRead)
			{
				// Asked for again on the next pass while there is still time.
				NumFailedReads.fetch_add(1, std::memory_order_relaxed);
				continue;
			}
			Slot.Ready.store(Slot.Key, std::memory_order_release);
			const double Margin = (Slot.StartFrame - Voice.Position.load(std::memory_order_acquire)) / Voice.Playing.FramesPerSecond;
			NumBlocks.fetch_add(1, std::memory_order_relaxed);
			SlowestRead.store(FMath::Max(SlowestRead.load(std::memory_order_relaxed), static_cast<float>(Now - Slot.IssuedAt)), std::memory_order_relaxed);
			TightestMargin.store(FMath::Min(TightestMargin.load(std::memory_order_relaxed), static_cast<float>(Margin)), std::memory_order_relaxed);
		}
	}
}

void FAcMusicStream::IssueReads(double Now)
{
	struct FWanted
	{
		int32 Voice = 0;
		int32 Block = 0;
		int32 StartFrame = 0;
		double DueSeconds = 0.0;
	};
	TArray<FWanted, TInlineAllocator<MaxVoices * SlotsPerVoice>> Wanted;
	int32 InFlight = 0;
	for (int32 VoiceIndex = 0; VoiceIndex < MaxVoices; ++VoiceIndex)
	{
		FVoiceStream& Voice = Voices[VoiceIndex];
		for (const FSlot& Slot : Voice.Slots)
		{
			InFlight += Slot.Read ? 1 : 0;
		}
		if (!Voice.Playing.Sample)
		{
			continue;
		}
		const FAcMusicSample& Sample = *Voice.Playing.Sample;
		const int32 Position = Voice.Position.load(std::memory_order_acquire);
		// In the opening both slots are free; past it, one holds the block that is playing.
		const int32 Current = Position < Sample.ResidentFrames ? -1 : (Position - Sample.ResidentFrames) / BlockFrames;
		const int32 Last = Current < 0 ? 1 : Current + 1;
		for (int32 Block = Current + 1; Block <= Last; ++Block)
		{
			const int32 StartFrame = Sample.ResidentFrames + Block * BlockFrames;
			const FSlot& Slot = Voice.Slots[Block % SlotsPerVoice];
			if (StartFrame < Voice.Playing.EndFrame && !Slot.Read
				&& Slot.Ready.load(std::memory_order_relaxed) != MakeKey(Voice.Playing.Generation, Block))
			{
				Wanted.Add({VoiceIndex, Block, StartFrame, (StartFrame - Position) / Voice.Playing.FramesPerSecond});
			}
		}
	}
	Wanted.Sort([](const FWanted& Left, const FWanted& Right) { return Left.DueSeconds < Right.DueSeconds; });
	for (const FWanted& Next : Wanted)
	{
		if (InFlight >= MaxReadsInFlight)
		{
			return;
		}
		FVoiceStream& Voice = Voices[Next.Voice];
		const FAcMusicSample& Sample = *Voice.Playing.Sample;
		if (!Voice.File)
		{
			Voice.File = MakeShareable(FPlatformFileManager::Get().GetPlatformFile().OpenAsyncRead(*Sample.File));
			if (!Voice.File)
			{
				NumFailedReads.fetch_add(1, std::memory_order_relaxed);
				continue;
			}
		}
		const int32 SlotIndex = Next.Block % SlotsPerVoice;
		FSlot& Slot = Voice.Slots[SlotIndex];
		Slot.Ready.store(0, std::memory_order_release);
		Slot.Key = MakeKey(Voice.Playing.Generation, Next.Block);
		Slot.StartFrame = Next.StartFrame;
		Slot.IssuedAt = Now;
		const int64 NumBytes = static_cast<int64>(FMath::Min(BlockFrames, Sample.Frames.Num() - Next.StartFrame)) * 2;
		// The engine's pak reader serves the critical path first; a loose file has no priorities.
		Slot.Read.Reset(Voice.File->ReadRequest(Sample.DataOffset + static_cast<int64>(Next.StartFrame) * 2, NumBytes,
			AIOP_CriticalPath, &ReadFinished, GetSlotBytes(Next.Voice, SlotIndex)));
		if (!Slot.Read)
		{
			NumFailedReads.fetch_add(1, std::memory_order_relaxed);
			continue;
		}
		Slot.File = Voice.File;
		++InFlight;
	}
}

uint32 FAcMusicStream::Run()
{
	while (!bStopping.load(std::memory_order_acquire))
	{
		Pump(FPlatformTime::Seconds());
		bool bPlaying = false;
		bool bReading = false;
		for (const FVoiceStream& Voice : Voices)
		{
			bPlaying |= Voice.Playing.Sample != nullptr;
			bReading |= Voice.Slots[0].Read || Voice.Slots[1].Read;
		}
		// A read's callback fires just before it counts as complete, and voices do not announce the
		// blocks they finish, so both are looked at again soon. With neither, sleep until a note starts.
		Wake->Wait(bReading ? 5 : bPlaying ? 50 : MAX_uint32);
	}
	return 0;
}

void FAcMusicStream::Stop()
{
	bStopping.store(true, std::memory_order_release);
	Wake->Trigger();
}
