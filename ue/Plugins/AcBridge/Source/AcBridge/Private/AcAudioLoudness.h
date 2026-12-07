#pragma once

#include "Containers/ArrayView.h"
#include "HAL/Platform.h"

// Retail waves were mastered with no common level: the loudest sit about 10 dB over the corpus median
// (an Armoredillo attack plays near full scale), so Remastered turns those few down toward the rest.
// Original View never applies it: it replays the client's own mix.
namespace AcAudioLoudness
{
	// The level of a wave's loud part in dBFS: the RMS of its loudest tenth of 50 ms windows, channels folded
	// to mono. A one-shot's tail and silence do not dilute it, so a short hit and a long bed compare as heard.
	// Silence (or an empty buffer) reads as SilenceDb.
	float MeasureActiveLevelDb(TArrayView<const int16> InterleavedPcm, int32 NumChannels, int32 SampleRate);

	// The linear gain for a wave at ActiveLevelDb: unity at or under ThresholdDb, otherwise a cut down to the
	// threshold, never deeper than MaxCutDb. Only ever turns a wave down.
	float ComputeTrimGain(float ActiveLevelDb, float ThresholdDb, float MaxCutDb);

	constexpr float SilenceDb = -120.0f;
}
