#include "AcLegacyViewPerformance.h"
#include "AcLegacyViewDomain.h"

#include "AcLegacyViewUtilities.h" // AcLegacyViewPrivate::Percentile95

THIRD_PARTY_INCLUDES_START
#include "ac_legacy_frame_policy.h" // AC_LEGACY_PERFORMANCE_SAMPLE_CAPACITY
THIRD_PARTY_INCLUDES_END

namespace
{
	constexpr int32 PerformanceSampleCapacity =
		static_cast<int32>(AC_LEGACY_PERFORMANCE_SAMPLE_CAPACITY);
}

void UAcLegacyViewPerformance::FSampleBuffer::Add(float Value)
{
	if (!FMath::IsFinite(Value) || Value < 0.0f) return;
	if (Samples.Num() >= PerformanceSampleCapacity)
	{
		Samples.RemoveAt(0, 1, EAllowShrinking::No);
	}
	Samples.Add(Value);
}

float UAcLegacyViewPerformance::FSampleBuffer::P95() const
{
	return AcLegacyViewPrivate::Percentile95(Samples);
}

void UAcLegacyViewPerformance::RecordEntryLatency(float Ms) { EntryLatency.Add(Ms); }
void UAcLegacyViewPerformance::RecordReturnLatency(float Ms) { ReturnLatency.Add(Ms); }
void UAcLegacyViewPerformance::RecordInputLatency(float Ms) { InputLatency.Add(Ms); }
void UAcLegacyViewPerformance::RecordFrameAge(float Ms) { FrameAge.Add(Ms); }
void UAcLegacyViewPerformance::RecordRemasteredCpu(float Ms) { RemasteredCpu.Add(Ms); }
void UAcLegacyViewPerformance::RecordConsumerRead(float Ms) { ConsumerRead.Add(Ms); }
void UAcLegacyViewPerformance::RecordConsumerUpload(float Ms) { ConsumerUpload.Add(Ms); }
void UAcLegacyViewPerformance::RecordAppFrame(float Ms) { AppFrame.Add(Ms); }
void UAcLegacyViewPerformance::RecordGameThread(float Ms) { GameThread.Add(Ms); }
void UAcLegacyViewPerformance::RecordRenderThread(float Ms) { RenderThread.Add(Ms); }
void UAcLegacyViewPerformance::RecordGpuFrame(float Ms) { GpuFrame.Add(Ms); }

void UAcLegacyViewPerformance::RecordFrameInterval(double AcceptedSeconds)
{
	if (LastFreshFrameSeconds > 0.0)
	{
		const float IntervalMs = static_cast<float>(
			(AcceptedSeconds - LastFreshFrameSeconds) * 1000.0);
		FrameInterval.Add(IntervalMs);
		bFrameIntervalP95Dirty = true;
		if (IntervalMs > 200.0f && StallCount != UINT32_MAX)
			++StallCount;
	}
	LastFreshFrameSeconds = AcceptedSeconds;
}

void UAcLegacyViewPerformance::ResetFrameIntervalClock()
{
	LastFreshFrameSeconds = 0.0;
}

float UAcLegacyViewPerformance::EntryLatencyP95Ms() const { return EntryLatency.P95(); }
float UAcLegacyViewPerformance::ReturnLatencyP95Ms() const { return ReturnLatency.P95(); }
float UAcLegacyViewPerformance::InputLatencyP95Ms() const { return InputLatency.P95(); }
float UAcLegacyViewPerformance::FrameAgeP95Ms() const { return FrameAge.P95(); }
float UAcLegacyViewPerformance::RemasteredCpuP95Ms() const { return RemasteredCpu.P95(); }
float UAcLegacyViewPerformance::ConsumerReadP95Ms() const { return ConsumerRead.P95(); }
float UAcLegacyViewPerformance::ConsumerUploadP95Ms() const { return ConsumerUpload.P95(); }
float UAcLegacyViewPerformance::AppFrameP95Ms() const { return AppFrame.P95(); }
float UAcLegacyViewPerformance::GameThreadP95Ms() const { return GameThread.P95(); }
float UAcLegacyViewPerformance::RenderThreadP95Ms() const { return RenderThread.P95(); }
float UAcLegacyViewPerformance::GpuFrameP95Ms() const { return GpuFrame.P95(); }

float UAcLegacyViewPerformance::FrameIntervalP95Ms() const
{
	if (bFrameIntervalP95Dirty)
	{
		CachedFrameIntervalP95Ms = FrameInterval.P95();
		bFrameIntervalP95Dirty = false;
	}
	return CachedFrameIntervalP95Ms;
}

float UAcLegacyViewPerformance::FreshFramesPerSecond() const
{
	const float IntervalP95Ms = FrameIntervalP95Ms();
	return IntervalP95Ms > 0.0f ? 1000.0f / IntervalP95Ms : 0.0f;
}

int32 UAcLegacyViewPerformance::SampleCount() const
{
	return FMath::Min3(EntryLatency.Num(), ReturnLatency.Num(), InputLatency.Num());
}

bool UAcLegacyViewPerformance::HasEnoughSamples() const
{
	return EntryLatency.Num() >= 20 &&
		ReturnLatency.Num() >= 20 && InputLatency.Num() >= 20 &&
		FrameAge.Num() >= 60 && FrameInterval.Num() >= 60 &&
		RemasteredCpu.Num() >= 120;
}

bool UAcLegacyViewPerformance::IsWithinBudget(float* OutFrameIntervalP95Ms) const
{
	const float FrameIntervalP95MsValue = FrameIntervalP95Ms();
	if (OutFrameIntervalP95Ms) *OutFrameIntervalP95Ms = FrameIntervalP95MsValue;
	return FreshFramesPerSecond() >= 30.0f &&
		FrameAgeP95Ms() <= 67.0f && EntryLatencyP95Ms() <= 100.0f &&
		ReturnLatencyP95Ms() <= 50.0f &&
		InputLatencyP95Ms() <= FrameIntervalP95MsValue &&
		RemasteredCpuP95Ms() <= 0.2f;
}

FString UAcLegacyViewPerformance::CapabilitySummary() const
{
	if (Width == 0u || Height == 0u)
	{
		return TEXT("Original View capability pending a client frame.");
	}
	if (!HasEnoughSamples())
	{
		return FString::Printf(
			TEXT("Original View measuring %ux%u: toggles %d/20, frames %d/60, baseline %d/120."),
			Width, Height, SampleCount(),
			FMath::Min(FrameAge.Num(), FrameInterval.Num()),
			RemasteredCpu.Num());
	}
	float FrameIntervalP95MsValue = 0.0f;
	const float FreshFramesPerSecondValue = FreshFramesPerSecond();
	const bool bEligible = IsWithinBudget(&FrameIntervalP95MsValue);
	return FString::Printf(
		TEXT("Original View %s at %ux%u: %.1f fps, frame age p95 %.1f ms, entry %.1f ms, return %.1f ms, input %.1f/%.1f ms, remastered CPU %.3f ms, stalls %u."),
		bEligible ? TEXT("eligible") : TEXT("below measured budget"),
		Width, Height, FreshFramesPerSecondValue,
		FrameAgeP95Ms(), EntryLatencyP95Ms(), ReturnLatencyP95Ms(),
		InputLatencyP95Ms(), FrameIntervalP95MsValue, RemasteredCpuP95Ms(),
		StallCount);
}

bool UAcLegacyViewPerformance::HasSettledPlayerCapability() const
{
	return Width != 0u && Height != 0u && HasEnoughSamples();
}

FText UAcLegacyViewPerformance::PlayerCapabilitySummary() const
{
	if (Width == 0u || Height == 0u)
	{
		return NSLOCTEXT("MattekarOriginalView", "CapabilityPending",
			"Original View is waiting for a client frame.");
	}
	if (!HasEnoughSamples())
	{
		return NSLOCTEXT("MattekarOriginalView", "CapabilityMeasuring",
			"Original View is measuring this client resolution.");
	}
	const bool bEligible = IsWithinBudget();
	const FText Pattern = bEligible
		? NSLOCTEXT("MattekarOriginalView", "CapabilityEligible",
			"Original View is ready at {0} x {1}.")
		: NSLOCTEXT("MattekarOriginalView", "CapabilityBelowBudget",
			"Original View performance is below target at {0} x {1}.");
	return FText::Format(Pattern,
		FText::AsNumber(Width,
			&FNumberFormattingOptions::DefaultNoGrouping()),
		FText::AsNumber(Height,
			&FNumberFormattingOptions::DefaultNoGrouping()));
}

void UAcLegacyViewPerformance::ResetResolution(uint32 InWidth, uint32 InHeight)
{
	Width = InWidth;
	Height = InHeight;
	EntryLatency.Reset();
	ReturnLatency.Reset();
	InputLatency.Reset();
	FrameAge.Reset();
	RemasteredCpu.Reset();
	ConsumerRead.Reset();
	ConsumerUpload.Reset();
	AppFrame.Reset();
	GameThread.Reset();
	RenderThread.Reset();
	GpuFrame.Reset();
	FrameInterval.Reset();
	LastFreshFrameSeconds = 0.0;
	CachedFrameIntervalP95Ms = 0.0f;
	bFrameIntervalP95Dirty = true;
	StallCount = 0u;
}

float UAcLegacyViewDomain::GetEntryLatencyP95Ms() const
{
	return Performance ? Performance->EntryLatencyP95Ms() : 0.0f;
}

float UAcLegacyViewDomain::GetReturnLatencyP95Ms() const
{
	return Performance ? Performance->ReturnLatencyP95Ms() : 0.0f;
}

float UAcLegacyViewDomain::GetInputLatencyP95Ms() const
{
	return Performance ? Performance->InputLatencyP95Ms() : 0.0f;
}

float UAcLegacyViewDomain::GetFrameAgeP95Ms() const
{
	return Performance ? Performance->FrameAgeP95Ms() : 0.0f;
}

float UAcLegacyViewDomain::GetFrameIntervalP95Ms() const
{
	return Performance ? Performance->FrameIntervalP95Ms() : 0.0f;
}

float UAcLegacyViewDomain::GetFreshFramesPerSecond() const
{
	return Performance ? Performance->FreshFramesPerSecond() : 0.0f;
}

float UAcLegacyViewDomain::GetRemasteredCpuP95Ms() const
{
	return Performance ? Performance->RemasteredCpuP95Ms() : 0.0f;
}

float UAcLegacyViewDomain::GetConsumerReadP95Ms() const
{
	return Performance ? Performance->ConsumerReadP95Ms() : 0.0f;
}

float UAcLegacyViewDomain::GetConsumerUploadP95Ms() const
{
	return Performance ? Performance->ConsumerUploadP95Ms() : 0.0f;
}

float UAcLegacyViewDomain::GetAppFrameP95Ms() const
{
	return Performance ? Performance->AppFrameP95Ms() : 0.0f;
}

float UAcLegacyViewDomain::GetGameThreadP95Ms() const
{
	return Performance ? Performance->GameThreadP95Ms() : 0.0f;
}

float UAcLegacyViewDomain::GetRenderThreadP95Ms() const
{
	return Performance ? Performance->RenderThreadP95Ms() : 0.0f;
}

float UAcLegacyViewDomain::GetGpuFrameP95Ms() const
{
	return Performance ? Performance->GpuFrameP95Ms() : 0.0f;
}

uint32 UAcLegacyViewDomain::GetFrameStallCount() const
{
	return Performance ? Performance->GetStallCount() : 0u;
}

int32 UAcLegacyViewDomain::GetPerformanceSampleCount() const
{
	return Performance ? Performance->SampleCount() : 0;
}

FString UAcLegacyViewDomain::GetCapabilitySummary() const
{
	// A null service is the pre-Initialize / no-client-frame state, so mirror the
	// service's own zero-resolution "pending" verdict rather than an empty string.
	return Performance ? Performance->CapabilitySummary()
		: FString(TEXT("Original View capability pending a client frame."));
}

bool UAcLegacyViewDomain::HasSettledPlayerCapability() const
{
	return Performance ? Performance->HasSettledPlayerCapability() : false;
}

FText UAcLegacyViewDomain::GetPlayerCapabilitySummary() const
{
	// See GetCapabilitySummary: a null service reads as the pending state.
	return Performance ? Performance->PlayerCapabilitySummary()
		: NSLOCTEXT("MattekarOriginalView", "CapabilityPending",
			"Original View is waiting for a client frame.");
}

void UAcLegacyViewDomain::ResetResolutionPerformance(uint32 Width, uint32 Height)
{
	if (Performance) Performance->ResetResolution(Width, Height);
}

void UAcLegacyViewDomain::ResetPerformanceMetrics()
{
	if (Performance) Performance->ResetResolution(GetSourceWidth(), GetSourceHeight());
}
