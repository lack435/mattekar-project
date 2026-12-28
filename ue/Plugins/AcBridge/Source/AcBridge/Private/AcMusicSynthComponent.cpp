#include "AcMusicSynthComponent.h"

#include "AcMusicRenderer.h"
#include "AcMusicSampleBank.h"
#include "AcMusicStream.h"
#include "AcBridgeLog.h"
#include "HAL/CriticalSection.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"
#include "Misc/Paths.h"
#include "HAL/PlatformTime.h"
#include "Sound/SoundGenerator.h"
#include "Tasks/Task.h"

// Only small value snapshots cross threads. The renderer and voices belong solely
// to the generator; it holds no UObject pointers and survives component teardown.
struct FAcMusicSharedState
{
	FCriticalSection Mutex{};
	FAcMusicParameters Parameters{};
	FAcMusicDiagnostics Diagnostics{};
	FAcMusicStreamStats StreamStats{};
	TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> SampleBank = nullptr;
	bool bDestroyed = false;
};

namespace
{
	class FAcMusicGenerator final : public ISoundGenerator
	{
	public:
		// The bank may still be loading; it is adopted under the try-lock in OnGenerateAudio,
		// never read here without the mutex.
		FAcMusicGenerator(int32 SampleRate, const TSharedRef<FAcMusicSharedState, ESPMode::ThreadSafe>& InState)
			: Renderer(SampleRate, nullptr), Stream(MakeUnique<FAcMusicStream>(true)), State(InState)
		{
			Renderer.SetStream(Stream.Get());
		}

		virtual ~FAcMusicGenerator()
		{
			// Generators end on the audio render thread, which must not wait for the stream's reads.
			RunAcMusicRelease([Released = MoveTemp(Stream)]() mutable { Released.Reset(); });
		}

		int32 OnGenerateAudio(float* OutAudio, int32 NumSamples) override
		{
			// A busy game thread can defer a parameter update by one callback; the
			// realtime render thread must never wait for that thread to release a lock.
			if (State->Mutex.TryLock())
			{
				Renderer.SetParameters(State->Parameters);
				Renderer.SetSampleBank(State->SampleBank);
				State->Mutex.Unlock();
			}
			Renderer.Render(OutAudio, NumSamples / 2);
			if (NumSamples % 2 != 0)
			{
				OutAudio[NumSamples - 1] = 0.0f;
			}
			if (State->Mutex.TryLock())
			{
				State->Diagnostics = Renderer.GetDiagnostics();
				State->StreamStats = Stream->GetStats();
				State->Mutex.Unlock();
			}
			return NumSamples;
		}

		int32 GetNumChannels() const override
		{
			return 2;
		}

	private:
		FAcMusicRenderer Renderer;
		TUniquePtr<FAcMusicStream> Stream;
		TSharedRef<FAcMusicSharedState, ESPMode::ThreadSafe> State;
	};
}

UAcMusicSynthComponent::UAcMusicSynthComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	NumChannels = 2;
	bAutoActivate = false;
	bAllowSpatialization = false;
	bIsUISound = false;
	SharedState = MakeShared<FAcMusicSharedState, ESPMode::ThreadSafe>();
}

void UAcMusicSynthComponent::SetParameters(const FAcMusicParameters& Parameters)
{
	FAcMusicDiagnostics Diagnostics{};
	{
		FScopeLock Lock(&SharedState->Mutex);
		SharedState->Parameters = Parameters;
		if (SharedState->Diagnostics.MissingNoteCount == 0)
		{
			return;
		}
		Diagnostics = SharedState->Diagnostics;
	}
	LogAcMusicMissingNotes(Diagnostics, LoggedMissingNotes);
}

void UAcMusicSynthComponent::OnRegister()
{
	// The product owns these promoted samples. Packaged builds read the staged
	// UFS payload; neither path depends on Saved files or the private art repository.
	// Reading every recording takes a while as the bank grows, so it loads off the game
	// thread; the generator renders without recordings (silence in samples-only mode)
	// until the bank is handed over.
	if (bSampleBankRequested)
	{
		Super::OnRegister();
		return;
	}
	bSampleBankRequested = true;
	const TSharedRef<FAcMusicSharedState, ESPMode::ThreadSafe> State = SharedState.ToSharedRef();
	const double Started = FPlatformTime::Seconds();
	if (TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Cached = FAcMusicSampleBank::FindCachedShipped())
	{
		UE_LOG(LogAcAudio, Display, TEXT("AC_MUSIC_SAMPLES loaded=%d mapped=%d pinned_mb=%lld seconds=%.2f (cached)%s"),
			Cached->Num(), Cached->NumMapped(), Cached->GetPinnedBytes() >> 20,
			FPlatformTime::Seconds() - Started,
			!Cached->GetFirstMapFailure().IsEmpty() ? *(TEXT(" copied, as ") + Cached->GetFirstMapFailure()) : TEXT(""));
		FScopeLock Lock(&State->Mutex);
		State->SampleBank = MoveTemp(Cached);
		Super::OnRegister();
		return;
	}
	FAcMusicSampleBank::LaunchShippedLoad(
		[State](TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank, const FString& Error,
			double ElapsedSeconds, bool bCached)
		{
			UE_LOG(LogAcAudio, Display, TEXT("AC_MUSIC_SAMPLES loaded=%d mapped=%d pinned_mb=%lld seconds=%.2f %s%s%s"),
				Bank ? Bank->Num() : 0, Bank ? Bank->NumMapped() : 0, Bank ? Bank->GetPinnedBytes() >> 20 : 0LL,
				ElapsedSeconds, bCached ? TEXT("(cached) ") : TEXT(""), *Error,
				Bank && !Bank->GetFirstMapFailure().IsEmpty() ? *(TEXT("copied, as ") + Bank->GetFirstMapFailure()) : TEXT(""));
			FScopeLock Lock(&State->Mutex);
			if (!State->bDestroyed)
			{
				State->SampleBank = MoveTemp(Bank);
			}
		});
	Super::OnRegister();
}

void UAcMusicSynthComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	if (SharedState)
	{
		TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> ReleasedBank;
		{
			FScopeLock Lock(&SharedState->Mutex);
			SharedState->bDestroyed = true;
			ReleasedBank = MoveTemp(SharedState->SampleBank);
		}
		ReleasedBank.Reset();
	}
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

FAcMusicDiagnostics UAcMusicSynthComponent::GetDiagnostics() const
{
	FScopeLock Lock(&SharedState->Mutex);
	return SharedState->Diagnostics;
}

FAcMusicStreamStats UAcMusicSynthComponent::GetStreamStats() const
{
	FScopeLock Lock(&SharedState->Mutex);
	return SharedState->StreamStats;
}

ISoundGeneratorPtr UAcMusicSynthComponent::CreateSoundGenerator(const FSoundGeneratorInitParams& InParameters)
{
	return MakeShared<FAcMusicGenerator, ESPMode::ThreadSafe>(FMath::RoundToInt(InParameters.SampleRate), SharedState.ToSharedRef());
}
