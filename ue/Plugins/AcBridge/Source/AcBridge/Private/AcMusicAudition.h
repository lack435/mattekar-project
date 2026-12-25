#pragma once

#include "AcMusicParameters.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

class FAcMusicSampleBank;
class FAcMusicStream;
class FJsonObject;

// Offline audition: renders the shipped score over a scripted state timeline with no
// client, bridge or play session, and measures what a listener would notice first.

// From StartSeconds on, the score follows Parameters (danger and town activity are
// smoothed exactly as the live domain smooths them).
struct FAcMusicAuditionStep
{
	double StartSeconds = 0.0;
	FAcMusicParameters Parameters{};
};

struct FAcMusicAuditionGap
{
	double StartSeconds = 0.0;
	double Seconds = 0.0;
};

struct FAcMusicAuditionBrightWindow
{
	double StartSeconds = 0.0;
	float HighShareDb = 0.0f;
	float LevelDb = 0.0f;
};

struct FAcMusicAuditionReport
{
	double Seconds = 0.0;
	float PeakDb = -144.0f;
	uint64 MissingSamples = 0;
	int32 MaxVoices = 0;
	TArray<FAcMusicAuditionGap> SilenceGaps;
	// The brightest audible half-second windows, brightest first (informational: busy
	// percussion is legitimately bright, so pitched brightness is gated on the bank).
	TArray<FAcMusicAuditionBrightWindow> BrightWindows;
};

// "0:biome=highlands;20:creature=lugian,danger=0.3;35:danger=0.8". Each step inherits
// the previous one. Keys: region, biome, creature, danger, town, instrument, melody, seed.
bool ParseAcMusicAuditionTimeline(const FString& Spec, TArray<FAcMusicAuditionStep>& OutSteps, FString& OutError);

// Interleaved stereo, samples-only playback from Bank: whole recordings, or through an unthreaded
// Stream as the game plays them, on the render's own clock.
void RenderAcMusicAudition(const TArray<FAcMusicAuditionStep>& Steps, double Seconds, int32 SampleRate,
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe>& Bank, TArray<float>& OutStereo,
	FAcMusicAuditionReport& OutReport, FAcMusicStream* Stream = nullptr);

// Fills peak, silence gaps (every sample below -70 dBFS for a second or more) and the
// brightest audible windows.
void AnalyzeAcMusicAudition(TConstArrayView<float> Stereo, int32 SampleRate, FAcMusicAuditionReport& InOutReport);

// Share of a signal's energy above about 2.5 kHz in dB, through a two-pole high-pass.
// Calibrated at 44.1-48 kHz, the bank's and the audition's rates. Pitched recordings
// above the limit grate when a score loops (a rejected bowed psaltery measured -6 dB).
float MeasureAcMusicHighShareDb(TConstArrayView<float> Mono, int32 SampleRate);
constexpr float AcMusicPitchedBrightnessLimitDb = -8.0f;

bool WriteAcMusicAuditionWav(const FString& Path, TConstArrayView<float> Stereo, int32 SampleRate);

// The report fields shared by the offline commandlet and live ac.music.Record captures:
// wav, seconds, peak_db, missing_samples, max_voices, silence_gaps, bright_windows.
TSharedRef<FJsonObject> MakeAcMusicAuditionReportJson(const FAcMusicAuditionReport& Report, const FString& WavPath);
FString SerializeAcMusicAuditionReportJson(const TSharedRef<FJsonObject>& Json);
