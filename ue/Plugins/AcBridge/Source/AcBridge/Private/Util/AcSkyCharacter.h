#pragma once

#include <cmath>

// Sky character: slow, deterministic variation of the volumetric cloud field on
// non-precipitating days. The client's day groups carry only four cloud coverages
// (Sunny 0.2, Clear 0.35, Cloudy 0.7, Rainy 0.9) and nothing else about the clouds is
// driven, so every clear sky was the same cloud field slid by the wind. Two slow signals
// from the client's game clock (the same clock the precipitation cycle rides, so the sky is
// the same at the same in-game time across restarts, travel and machines):
//
//   Drift     [-1, 1]  normalized cloudiness signal, mapped asymmetrically in Resolve:
//                      positive adds up to the amplitude to the authored coverage, negative
//                      lerps the authored coverage toward ClearCoverage, so every non-raining
//                      group (a dry Rainy one included) runs from an empty sky to overcast
//   Character [0, 1]   cloud TYPE: 0 = low broken cumulus (dense, eroded, a low thick
//                      layer), 1 = a high thin sheet (sparse, smooth, a high shallow layer)
//
// Both are sums of a few incommensurate sines with periods between ~20 minutes and ~2 hours
// of game time (the client clock runs at real time), so the field never repeats on a visible
// cadence and never steps. Pure and
// UE-free so the automation test covers exactly what the weather domain applies.
namespace AcSkyCharacter
{
	constexpr float TwoPi = 6.28318530718f;

	inline float Clamp01(float V) { return V < 0.0f ? 0.0f : (V > 1.0f ? 1.0f : V); }

	// A negative or non-finite clock is "no valid clock" (the weather domain passes -1 while
	// the lighting snapshot is invalid): neutral drift, stock type.
	inline bool ClockValid(double GameSeconds) { return std::isfinite(GameSeconds) && GameSeconds >= 0.0; }

	// Coverage drift in [-1, 1]. The raw sum of sines (weights sum to 1) spends most of its
	// time at 0.4-0.6 of full scale and only touches the ends when all three align, which
	// read as "opening up a little" rather than a clear day. Saturating it (x1.5, clamped)
	// holds the drift at each end for real stretches -- whole clear spells and whole overcast
	// spells -- while the transitions between them stay smooth.
	constexpr float DriftSaturation = 1.5f;

	inline float Drift(double GameSeconds)
	{
		if (!ClockValid(GameSeconds)) { return 0.0f; }
		const double T = GameSeconds;
		const float Raw = static_cast<float>(
			0.50 * std::sin(TwoPi * T / 1350.0 + 0.7) +   // 22 min
			0.30 * std::sin(TwoPi * T / 3150.0 + 2.1) +   // 52 min
			0.20 * std::sin(TwoPi * T / 6750.0 + 4.4));   // 1 h 52
		const float Scaled = Raw * DriftSaturation;
		return Scaled < -1.0f ? -1.0f : (Scaled > 1.0f ? 1.0f : Scaled);
	}

	// Cloud type character in [0, 1], on periods that do not line up with the drift.
	inline float Character(double GameSeconds)
	{
		if (!ClockValid(GameSeconds)) { return 0.5f; }
		const double T = GameSeconds;
		const float S = static_cast<float>(
			0.60 * std::sin(TwoPi * T / 4050.0 + 1.3) +   // 1 h 07
			0.40 * std::sin(TwoPi * T / 7950.0 + 3.9));   // 2 h 12
		return 0.5f + 0.5f * S;
	}

	// The stock m_SimpleVolumetricCloud_Inst values the type endpoints are spread around.
	constexpr float StockDensity = 0.008f;
	constexpr float StockErosion = 0.8f;         // Noise_Strength.r
	constexpr float StockLayerBottomKm = 5.0f;   // UVolumetricCloudComponent defaults
	constexpr float StockLayerHeightKm = 10.0f;

	// The coverage every non-raining group clears toward at full negative drift: -0.2 in
	// authored units (the stock material empties out near -0.5 after the -0.3 developer bias).
	// Without this a Rainy group in a dry spell (authored 0.9, eight of the twenty day groups)
	// could only ever open to a broken overcast, and the world read as always cloudy.
	constexpr float ClearCoverage = -0.2f;

	struct FSkyLook
	{
		float Coverage = 0.0f;        // the drifted coverage (replaces the authored value)
		float Density = StockDensity;
		float Erosion = StockErosion;
		float LayerBottomKm = StockLayerBottomKm;
		float LayerHeightKm = StockLayerHeightKm;
	};

	// Resolve the look for a moment of game time. The drift is asymmetric about the authored
	// coverage: the clouding side adds up to DriftAmplitude, the clearing side lerps toward
	// ClearCoverage so every non-raining group can reach an empty sky. DriftAmplitude 0 =
	// authored coverage only. TypeAmount (0..1) scales how far the type departs from the stock
	// look (0 = stock clouds). Callers fade TypeAmount out with precipitation so a rainstorm
	// never happens under a thin high sheet, and pass DriftAmplitude 0 on precipitating groups
	// so rain still reads as rain. ForceCharacter / ForceDrift (test only) replace the clock
	// signals when non-null.
	inline FSkyLook Resolve(double GameSeconds, float AuthoredCoverage, float DriftAmplitude,
		float TypeAmount, const float* ForceCharacter = nullptr, const float* ForceDrift = nullptr)
	{
		FSkyLook Look;
		const float Amp = DriftAmplitude < 0.0f ? 0.0f : DriftAmplitude;
		const float DriftValue = ForceDrift
			? (*ForceDrift < -1.0f ? -1.0f : (*ForceDrift > 1.0f ? 1.0f : *ForceDrift))
			: Drift(GameSeconds);
		// Amp 0 disables both sides (the clearing side scales by Amp / 0.5 so the cvar keeps
		// one meaning: 0 off, the default full, values between partial).
		const float Clearing = Amp / 0.5f > 1.0f ? 1.0f : Amp / 0.5f;
		Look.Coverage = DriftValue >= 0.0f
			? AuthoredCoverage + Amp * DriftValue
			: AuthoredCoverage + (ClearCoverage - AuthoredCoverage) * (-DriftValue) * Clearing;
		const float Type = Clamp01(TypeAmount);
		const float CharacterValue = ForceCharacter ? Clamp01(*ForceCharacter) : Character(GameSeconds);
		// t = 0 low cumulus, t = 1 high sheet; the stock look sits at t = 0.5 so TypeAmount 0
		// is exactly the pre-change clouds.
		const float T = 0.5f + (CharacterValue - 0.5f) * Type;
		auto Mix = [T](float Low, float High) { return Low + (High - Low) * T; };
		Look.Density = Mix(0.012f, 0.004f);
		Look.Erosion = Mix(1.0f, 0.6f);
		// Endpoints straddle the stock 5 km + 10 km so t = 0.5 IS the stock layer, and both
		// keep the cloud top at 15 km (the moon-sprite distance budget).
		Look.LayerBottomKm = Mix(3.0f, 7.0f);
		Look.LayerHeightKm = Mix(12.0f, 8.0f);
		return Look;
	}
}
