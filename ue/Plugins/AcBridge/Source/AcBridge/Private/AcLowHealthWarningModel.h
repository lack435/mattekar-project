#pragma once

#include "HAL/Platform.h"

/**
 * #2400: the low-health screen-edge warning as pure rules with no viewport, so they test without one.
 * The local player's health share under the threshold (Settings > Interface, 25-75%, 50% by default)
 * gives an intensity: 0 at the threshold, rising on a smoothstep to 1 near no health. FState eases the
 * warning in and out so one hit never pops it, a slow pulse joins under 25% health (never with Reduce
 * Environmental Motion), and Opacity folds them into the vignette's strength. UAcLowHealthWarningDomain
 * decides the hidden states, feeds this and paints the vignette.
 */
namespace AcLowHealthWarning
{
	/** Health share at which the intensity reaches 1 ("full near 0"). */
	constexpr float FullAtHealth = 0.05f;
	/** Health share under which the pulse joins (the user's default: under 25%). */
	constexpr float PulseBelowHealth = 0.25f;
	/** The pulse ramps in over this much health under PulseBelowHealth, so it never starts at full depth. */
	constexpr float PulseRampHealth = 0.05f;
	/** Seconds per pulse: slow. */
	constexpr float PulsePeriodSeconds = 1.6f;
	/** How much of the strength a full-intensity pulse takes away at its trough. */
	constexpr float PulseDepth = 0.35f;
	/**
	 * The strength the vignette shows as soon as it is active, before intensity adds the rest: the
	 * smoothstep is near 0 just under the threshold, and a warning nobody can see is no warning.
	 */
	constexpr float MinimumStrength = 0.35f;
	/** Seconds to fade fully in, and fully out. */
	constexpr float FadeInSeconds = 0.5f;
	constexpr float FadeOutSeconds = 0.8f;
	/** Time constant (seconds) the shown intensity follows its target with: a hit eases in. */
	constexpr float IntensitySmoothingSeconds = 0.35f;

	/** What the domain knows this frame. */
	struct FInputs
	{
		/** The frame is in world (false out of world; the bridge's loss also hides). */
		bool bInWorld = false;
		/** Original View shows the client's own frame, or the portal tunnel holds the screen. */
		bool bPresentationSuppressed = false;
		/** Settings > Interface > Low Health Warning. */
		bool bEnabled = true;
		/** The threshold as a share of max health (0.25-0.75). */
		float ThresholdFraction = 0.5f;
		/** The UI model's player vitals are valid. */
		bool bVitalsValid = false;
		int32 HealthCurrent = 0;
		int32 HealthMax = 0;
	};

	/** The player's health share, clamped to [0, 1]; 0 without a max. */
	float HealthFraction(int32 HealthCurrent, int32 HealthMax);

	/**
	 * 0 at or above the threshold, a smoothstep from the threshold down to FullAtHealth, 1 at or under
	 * it. Monotonic: never rises as health rises.
	 */
	float Intensity(float Health, float ThresholdFraction);

	/** What the warning does this frame. */
	enum class EMode : uint8
	{
		/** Gone at once, eased state forgotten: out of world, Original View, the portal tunnel. */
		Hidden,
		/** Fades out: switched off, no valid vitals, dead, or at or above the threshold. */
		FadeOut,
		/** Fades in and follows the intensity. */
		Active,
	};

	/**
	 * The frame's mode. Active needs the warning enabled, valid vitals with a max, any health left (dead
	 * is off: the client's death screen says enough) and health under the threshold.
	 */
	EMode Resolve(const FInputs& Inputs);

	/** Whether the pulse runs: under PulseBelowHealth and not with reduced motion. */
	bool IsPulsing(float Health, bool bReducedMotion);

	/**
	 * The pulse's multiplier on the strength, in [1 - PulseDepth, 1]: exactly 1 when not pulsing, its
	 * depth scaling with the intensity and ramping in over PulseRampHealth.
	 */
	float PulseFactor(float Health, float IntensityValue, double TimeSeconds,
		bool bReducedMotion);

	/** The eased warning: how present it is (the fade) and the intensity it shows. */
	struct FState
	{
		/** 0 hidden, 1 fully shown. */
		float Presence = 0.0f;
		/** The shown intensity, following the target. */
		float Intensity = 0.0f;

		bool IsVisible() const { return Presence > 0.0f; }
		void Reset() { Presence = 0.0f; Intensity = 0.0f; }
	};

	/** Move the state toward the frame's target: fade in while active, out while not. */
	void Advance(FState& State, bool bActive, float TargetIntensity, float DeltaSeconds);

	/** The vignette's strength, [0, 1]: the presence times MinimumStrength-plus-intensity times the pulse. */
	float Opacity(const FState& State, float Health, double TimeSeconds, bool bReducedMotion);
}
