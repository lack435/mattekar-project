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

	// Below this a snow family is not falling (#7947).
	constexpr float SnowFallingIntensity = 0.01f;

	// Drift runs only on a dry sky: the profile carries no rain and nothing falls locally. Snow
	// land under a clear sky (tundra, or temperate land Winter makes snow climate) still resolves
	// the snow family, at zero intensity; that is not snowing, so it drifts like any clear sky and
	// a season never changes the sky by itself (ADR 0062 section 3, #7947). Dust and ash are
	// climate weather at any strength and keep the authored sky. FamilyType is the precipitation
	// family enum (None, Rain, Snow, Dust, Ash); a template keeps this header UE-free.
	template <typename FamilyType>
	constexpr bool IsDriftAllowed(bool bProfileDry, FamilyType LocalFamily, float LocalIntensity)
	{
		return bProfileDry && (LocalFamily == FamilyType::None ||
			(LocalFamily == FamilyType::Snow && LocalIntensity <= SnowFallingIntensity));
	}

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

	// ---- Per-phase volumetric cloud profiles (#8814) ------------------------------------------------
	// Drives M_AcVolumetricCloud (AcCloudField.ush): each weather phase gets its own silhouette,
	// altitude envelope, dual-layer cirrus amount, underside albedo/AO and multi-scattering balance
	// instead of relaxing rain/storms back to a fair-weather midpoint.
	constexpr float MaxCloudTopKm = 14.5f;

	struct FCloudRgb
	{
		float R = 1.0f;
		float G = 1.0f;
		float B = 1.0f;
	};

	struct FCloudPhaseInput
	{
		double GameSeconds = -1.0;
		float AuthoredCoverage = 0.2f;
		float DriftAmplitude = 0.5f;
		float TypeAmount = 1.0f;
		bool bDriftAllowed = true;
		bool bCloudyKind = false;
		bool bStormCapable = false;
		float RainIntensity = 0.0f;   // active warm rain (0..1)
		float SnowIntensity = 0.0f;   // active falling snow (0..1)
		float BlizzardBlend = 0.0f;   // heavy snow whiteout (0..1)
		float DustActivity = 0.0f;    // desert dust atmosphere (0..1)
		float AshActivity = 0.0f;     // volcanic ash / caldera (0..1)
		const float* ForceCharacter = nullptr;
		const float* ForceDrift = nullptr;
	};

	struct FCloudVisualProfile
	{
		float Coverage = 0.35f;
		float CloudType = 0.22f;       // 0 = convective cumulus, 1 = broad stratus
		float Density = 0.028f;        // 1/m extinction scale
		float Erosion = 0.78f;         // 3D Worley billow carving
		float LowerTopFrac = 0.55f;    // lower deck cap within the volume layer
		float AnvilStrength = 0.0f;    // convective thunderhead anvil spread
		float CirrusAmount = 0.35f;    // upper wispy cirrus veil (0..1)
		float LayerBottomKm = 2.5f;
		float LayerHeightKm = 6.8f;
		FCloudRgb BaseAlbedo = { 0.90f, 0.92f, 0.96f };
		FCloudRgb TopAlbedo = { 1.00f, 0.995f, 0.985f };
		float UndersideAO = 0.76f;
		float PhaseG = 0.70f;
		float PhaseG2 = -0.28f;
		float PhaseBlend = 0.55f;
		float MultiScatterContribution = 0.78f;
		float MultiScatterOcclusion = 0.38f;
		float MultiScatterEccentricity = 0.55f;
		FCloudRgb GroundAlbedo = { 0.45f, 0.51f, 0.41f };
	};

	inline float LerpScalar(float A, float B, float Alpha)
	{
		return A + (B - A) * Clamp01(Alpha);
	}

	inline FCloudRgb LerpRgb(const FCloudRgb& A, const FCloudRgb& B, float Alpha)
	{
		const float T = Clamp01(Alpha);
		return { A.R + (B.R - A.R) * T, A.G + (B.G - A.G) * T, A.B + (B.B - A.B) * T };
	}

	inline FCloudVisualProfile LerpCloudProfile(const FCloudVisualProfile& A, const FCloudVisualProfile& B, float Alpha)
	{
		const float T = Clamp01(Alpha);
		FCloudVisualProfile Out;
		Out.Coverage = LerpScalar(A.Coverage, B.Coverage, T);
		Out.CloudType = LerpScalar(A.CloudType, B.CloudType, T);
		Out.Density = LerpScalar(A.Density, B.Density, T);
		Out.Erosion = LerpScalar(A.Erosion, B.Erosion, T);
		Out.LowerTopFrac = LerpScalar(A.LowerTopFrac, B.LowerTopFrac, T);
		Out.AnvilStrength = LerpScalar(A.AnvilStrength, B.AnvilStrength, T);
		Out.CirrusAmount = LerpScalar(A.CirrusAmount, B.CirrusAmount, T);
		Out.LayerBottomKm = LerpScalar(A.LayerBottomKm, B.LayerBottomKm, T);
		Out.LayerHeightKm = LerpScalar(A.LayerHeightKm, B.LayerHeightKm, T);
		Out.BaseAlbedo = LerpRgb(A.BaseAlbedo, B.BaseAlbedo, T);
		Out.TopAlbedo = LerpRgb(A.TopAlbedo, B.TopAlbedo, T);
		Out.UndersideAO = LerpScalar(A.UndersideAO, B.UndersideAO, T);
		Out.PhaseG = LerpScalar(A.PhaseG, B.PhaseG, T);
		Out.PhaseG2 = LerpScalar(A.PhaseG2, B.PhaseG2, T);
		Out.PhaseBlend = LerpScalar(A.PhaseBlend, B.PhaseBlend, T);
		Out.MultiScatterContribution = LerpScalar(A.MultiScatterContribution, B.MultiScatterContribution, T);
		Out.MultiScatterOcclusion = LerpScalar(A.MultiScatterOcclusion, B.MultiScatterOcclusion, T);
		Out.MultiScatterEccentricity = LerpScalar(A.MultiScatterEccentricity, B.MultiScatterEccentricity, T);
		Out.GroundAlbedo = LerpRgb(A.GroundAlbedo, B.GroundAlbedo, T);
		return Out;
	}

	/** How much cloud the places behind character select have: broken, with open sky between (#9988). */
	constexpr float SceneCloudCover = 0.3f;

	/** Weather for those places: the same open sky whatever the season and climate bring down. Ash hangs as in play. */
	inline FCloudPhaseInput MakeSceneSky(FCloudPhaseInput Weather)
	{
		Weather.AuthoredCoverage = SceneCloudCover;
		Weather.bDriftAllowed = false;
		Weather.bCloudyKind = false;
		Weather.bStormCapable = false;
		Weather.RainIntensity = 0.0f;
		Weather.SnowIntensity = 0.0f;
		Weather.BlizzardBlend = 0.0f;
		Weather.DustActivity = 0.0f;
		return Weather;
	}

	inline FCloudVisualProfile ResolveCloudProfile(const FCloudPhaseInput& In)
	{
		const float Type = Clamp01(In.TypeAmount);
		const float CharVal = In.ForceCharacter ? Clamp01(*In.ForceCharacter) : Character(In.GameSeconds);
		const float T = 0.5f + (CharVal - 0.5f) * Type;

		const float Amp = In.bDriftAllowed ? (In.DriftAmplitude < 0.0f ? 0.0f : In.DriftAmplitude) : 0.0f;
		const float DriftVal = In.bDriftAllowed
			? (In.ForceDrift ? (*In.ForceDrift < -1.0f ? -1.0f : (*In.ForceDrift > 1.0f ? 1.0f : *In.ForceDrift))
				: Drift(In.GameSeconds))
			: 0.0f;
		const float Clearing = Clamp01(Amp / 0.5f);

		// 1. Dry baseline: distinct Sunny/Clear vs Cloudy/Overcast character.
		const bool bCloudyDry = In.bCloudyKind || In.bStormCapable;
		FCloudVisualProfile Dry;
		if (!bCloudyDry)
		{
			// Sunny / Clear: crisp luminous cumulus fleet + sweeping feathery cirrus veil.
			const float BaseCov = Clamp01(In.AuthoredCoverage);
			Dry.Coverage = DriftVal >= 0.0f
				? Clamp01(BaseCov + 0.40f * Clearing * DriftVal)
				: LerpScalar(BaseCov, 0.0f, (-DriftVal) * Clearing);
			Dry.CloudType = LerpScalar(0.14f, 0.36f, T);
			Dry.Density = LerpScalar(0.0052f, 0.0036f, T);
			Dry.Erosion = LerpScalar(0.86f, 0.58f, T);
			Dry.LowerTopFrac = LerpScalar(0.56f, 0.40f, T);
			Dry.AnvilStrength = 0.0f;
			Dry.CirrusAmount = LerpScalar(0.12f, 0.72f, T);
			Dry.LayerBottomKm = LerpScalar(4.2f, 5.0f, T);
			Dry.LayerHeightKm = 10.5f - Dry.LayerBottomKm;
			Dry.BaseAlbedo = { 0.68f, 0.72f, 0.78f };
			Dry.TopAlbedo = { 0.78f, 0.79f, 0.82f };
			Dry.UndersideAO = 0.88f;
			Dry.PhaseG = 0.54f;
			Dry.PhaseG2 = -0.22f;
			Dry.PhaseBlend = 0.50f;
			Dry.MultiScatterContribution = 0.64f;
			Dry.MultiScatterOcclusion = 0.24f;
			Dry.MultiScatterEccentricity = 0.48f;
			Dry.GroundAlbedo = { 0.26f, 0.30f, 0.26f };
		}
		else
		{
			// Pure Cloudy keeps a moody broken-to-overcast floor (0.36); dry Rainy groups (8 of 20)
			// still open wider between showers (0.14) so Dereth is not perpetually overcast.
			const float BaseCov = Clamp01(In.AuthoredCoverage);
			const float ClearFloor = In.bStormCapable ? 0.14f : 0.36f;
			Dry.Coverage = DriftVal >= 0.0f
				? Clamp01(BaseCov + 0.20f * Clearing * DriftVal)
				: LerpScalar(BaseCov, ClearFloor, (-DriftVal) * Clearing);
			Dry.CloudType = LerpScalar(0.32f, 0.60f, T);
			Dry.Density = LerpScalar(0.0072f, 0.0052f, T);
			Dry.Erosion = LerpScalar(0.84f, 0.60f, T);
			Dry.LowerTopFrac = LerpScalar(0.66f, 0.52f, T);
			Dry.AnvilStrength = 0.0f;
			Dry.CirrusAmount = LerpScalar(0.08f, 0.24f, T);
			Dry.LayerBottomKm = LerpScalar(3.2f, 3.9f, T);
			Dry.LayerHeightKm = 9.8f - Dry.LayerBottomKm;
			Dry.BaseAlbedo = { 0.60f, 0.64f, 0.70f };
			Dry.TopAlbedo = { 0.78f, 0.79f, 0.82f };
			Dry.UndersideAO = 0.78f;
			Dry.PhaseG = 0.54f;
			Dry.PhaseG2 = -0.20f;
			Dry.PhaseBlend = 0.50f;
			Dry.MultiScatterContribution = 0.62f;
			Dry.MultiScatterOcclusion = 0.30f;
			Dry.MultiScatterEccentricity = 0.46f;
			Dry.GroundAlbedo = { 0.22f, 0.25f, 0.22f };
		}

		FCloudVisualProfile Result = Dry;

		// 2. Local dry climate atmospheres: desert dust and volcanic ash.
		if (In.DustActivity > 0.001f && In.RainIntensity <= 0.01f && In.SnowIntensity <= 0.01f)
		{
			FCloudVisualProfile Dust = Dry;
			Dust.Coverage = LerpScalar(Dry.Coverage, 0.52f, 0.85f);
			Dust.CloudType = 0.55f;
			Dust.Density = 0.014f;
			Dust.Erosion = 0.68f;
			Dust.LowerTopFrac = 0.74f;
			Dust.CirrusAmount = 0.18f;
			Dust.LayerBottomKm = 2.6f;
			Dust.LayerHeightKm = 6.6f;
			Dust.BaseAlbedo = { 0.68f, 0.58f, 0.46f };
			Dust.TopAlbedo = { 0.80f, 0.74f, 0.66f };
			Dust.UndersideAO = 0.56f;
			Dust.PhaseG = 0.70f;
			Dust.PhaseG2 = -0.20f;
			Dust.PhaseBlend = 0.58f;
			Dust.MultiScatterContribution = 0.52f;
			Dust.MultiScatterOcclusion = 0.46f;
			Dust.GroundAlbedo = { 0.34f, 0.26f, 0.17f };
			Result = LerpCloudProfile(Result, Dust, In.DustActivity);
		}
		if (In.AshActivity > 0.001f)
		{
			FCloudVisualProfile Ash = Dry;
			Ash.Coverage = 0.70f;
			Ash.CloudType = 0.44f;
			Ash.Density = 0.022f;
			Ash.Erosion = 0.85f;
			Ash.LowerTopFrac = 0.92f;
			Ash.AnvilStrength = 0.45f;
			Ash.CirrusAmount = 0.0f;
			Ash.LayerBottomKm = 1.9f;
			Ash.LayerHeightKm = 7.4f;
			Ash.BaseAlbedo = { 0.24f, 0.23f, 0.25f };
			Ash.TopAlbedo = { 0.46f, 0.44f, 0.43f };
			Ash.UndersideAO = 0.36f;
			Ash.PhaseG = 0.52f;
			Ash.PhaseG2 = -0.18f;
			Ash.PhaseBlend = 0.48f;
			Ash.MultiScatterContribution = 0.38f;
			Ash.MultiScatterOcclusion = 0.56f;
			Ash.MultiScatterEccentricity = 0.42f;
			Ash.GroundAlbedo = { 0.08f, 0.07f, 0.07f };
			Result = LerpCloudProfile(Result, Ash, In.AshActivity);
		}

		// 3. Active warm precipitation: airy, luminous broken nimbostratus (rain) vs towering brooding
		// cumulonimbus with sunlit horizon breaks (storm) so rain skies breathe instead of turning black.
		if (In.RainIntensity > 0.001f && In.SnowIntensity <= 0.01f && In.BlizzardBlend <= 0.01f)
		{
			FCloudVisualProfile Rain;
			Rain.Coverage = 0.58f;
			Rain.CloudType = 0.54f;
			Rain.Density = 0.0058f;
			Rain.Erosion = 0.80f;
			Rain.LowerTopFrac = 0.72f;
			Rain.AnvilStrength = 0.0f;
			Rain.CirrusAmount = 0.0f;
			Rain.LayerBottomKm = 2.7f;
			Rain.LayerHeightKm = 5.4f;
			Rain.BaseAlbedo = { 0.55f, 0.59f, 0.65f };
			Rain.TopAlbedo = { 0.80f, 0.81f, 0.84f };
			Rain.UndersideAO = 0.72f;
			Rain.PhaseG = 0.56f;
			Rain.PhaseG2 = -0.22f;
			Rain.PhaseBlend = 0.52f;
			Rain.MultiScatterContribution = 0.70f;
			Rain.MultiScatterOcclusion = 0.28f;
			Rain.MultiScatterEccentricity = 0.48f;
			Rain.GroundAlbedo = { 0.22f, 0.24f, 0.25f };

			const float RainWeight = Clamp01(In.RainIntensity / 0.72f);
			Result = LerpCloudProfile(Result, Rain, RainWeight);

			if (In.bStormCapable)
			{
				FCloudVisualProfile Storm;
				Storm.Coverage = 0.55f;
				Storm.CloudType = 0.26f;
				Storm.Density = 0.0068f;
				Storm.Erosion = 0.96f;
				Storm.LowerTopFrac = 0.80f;
				Storm.AnvilStrength = 0.62f;
				Storm.CirrusAmount = 0.0f;
				Storm.LayerBottomKm = 2.2f;
				Storm.LayerHeightKm = 6.6f;
				Storm.BaseAlbedo = { 0.46f, 0.50f, 0.56f };
				Storm.TopAlbedo = { 0.80f, 0.82f, 0.85f };
				Storm.UndersideAO = 0.64f;
				Storm.PhaseG = 0.66f;
				Storm.PhaseG2 = -0.24f;
				Storm.PhaseBlend = 0.54f;
				Storm.MultiScatterContribution = 0.66f;
				Storm.MultiScatterOcclusion = 0.31f;
				Storm.MultiScatterEccentricity = 0.48f;
				Storm.GroundAlbedo = { 0.22f, 0.24f, 0.27f };

				const float StormWeight = Clamp01((In.RainIntensity - 0.40f) / 0.60f);
				Result = LerpCloudProfile(Result, Storm, StormWeight);
			}
		}

		// 4. Active snow & blizzard: broken cold-blue stratocumulus -> heavy low snow squalls with horizon glow.
		if (In.SnowIntensity > 0.001f)
		{
			FCloudVisualProfile LightSnow;
			LightSnow.Coverage = 0.54f;
			LightSnow.CloudType = 0.45f;
			LightSnow.Density = 0.0068f;
			LightSnow.Erosion = 0.74f;
			LightSnow.LowerTopFrac = 0.72f;
			LightSnow.AnvilStrength = 0.0f;
			LightSnow.CirrusAmount = 0.22f;
			LightSnow.LayerBottomKm = 2.4f;
			LightSnow.LayerHeightKm = 6.2f;
			LightSnow.BaseAlbedo = { 0.68f, 0.72f, 0.78f };
			LightSnow.TopAlbedo = { 0.84f, 0.85f, 0.88f };
			LightSnow.UndersideAO = 0.74f;
			LightSnow.PhaseG = 0.56f;
			LightSnow.PhaseG2 = -0.22f;
			LightSnow.PhaseBlend = 0.52f;
			LightSnow.MultiScatterContribution = 0.72f;
			LightSnow.MultiScatterOcclusion = 0.30f;
			LightSnow.MultiScatterEccentricity = 0.50f;
			LightSnow.GroundAlbedo = { 0.46f, 0.50f, 0.56f };

			Result = LerpCloudProfile(Result, LightSnow, Clamp01(In.SnowIntensity * 2.5f));
		}
		if (In.BlizzardBlend > 0.001f)
		{
			FCloudVisualProfile Blizzard;
			Blizzard.Coverage = 0.86f;
			Blizzard.CloudType = 0.78f;
			Blizzard.Density = 0.0135f;
			Blizzard.Erosion = 0.62f;
			Blizzard.LowerTopFrac = 0.92f;
			Blizzard.AnvilStrength = 0.0f;
			Blizzard.CirrusAmount = 0.0f;
			Blizzard.LayerBottomKm = 1.6f;
			Blizzard.LayerHeightKm = 4.8f;
			Blizzard.BaseAlbedo = { 0.74f, 0.78f, 0.84f };
			Blizzard.TopAlbedo = { 0.88f, 0.89f, 0.92f };
			Blizzard.UndersideAO = 0.80f;
			Blizzard.PhaseG = 0.48f;
			Blizzard.PhaseG2 = -0.18f;
			Blizzard.PhaseBlend = 0.50f;
			Blizzard.MultiScatterContribution = 0.78f;
			Blizzard.MultiScatterOcclusion = 0.26f;
			Blizzard.MultiScatterEccentricity = 0.45f;
			Blizzard.GroundAlbedo = { 0.54f, 0.58f, 0.62f };

			Result = LerpCloudProfile(Result, Blizzard, In.BlizzardBlend);
		}

		// Guarantee the cloud top stays inside the moon-sprite budget (< 15 km).
		if (Result.LayerBottomKm < 1.4f) { Result.LayerBottomKm = 1.4f; }
		if (Result.LayerBottomKm > 8.0f) { Result.LayerBottomKm = 8.0f; }
		const float MaxHeight = MaxCloudTopKm - Result.LayerBottomKm;
		if (Result.LayerHeightKm < 3.0f) { Result.LayerHeightKm = 3.0f; }
		if (Result.LayerHeightKm > MaxHeight) { Result.LayerHeightKm = MaxHeight; }
		Result.Coverage = Clamp01(Result.Coverage);
		return Result;
	}
}
