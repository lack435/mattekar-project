// Pure visual-math for the teleport-gate portal: the inbound-exit choreography envelope, the
// remastered entry pulse, the collapse wall response, and the tunnel base rotation. These are
// deterministic functions of time and tuning scalars -- no UObject, world or CVar state -- so the
// automation tests can exercise them directly and UAcTeleportGate's render path calls the same code.
// Split out of AcTeleportGatePortalVisual.cpp; behavior is unchanged.

#pragma once

#include "CoreMinimal.h"

namespace AcTeleportGatePortalPrivate
{
	// SceneCapture does not inherit the main view's upscaler resolution. Bound its pixel work
	// by Effects quality as well, keeping the viewport aspect and never upscaling small windows.
	FIntPoint PortalCaptureSize(FIntPoint ViewportSize, float ScreenPercentage, int32 EffectsQuality);

	// Classic retains the measured 991 ms collapse + 992 ms world reveal. Remastered uses the same
	// total budget for pressure, rupture and a recoil that settles in the destination. Loading never
	// stretches either treatment: both start only after both sides are ready.
	constexpr double kInboundCollapseSeconds = 0.991;
	constexpr double kInboundRevealSeconds = 0.992;
	constexpr double kInboundExitSeconds = kInboundCollapseSeconds + kInboundRevealSeconds;

	struct FInboundExitVisual
	{
		float Alpha = 1.0f;
		float Warp = 0.0f;
		float Rupture = 0.0f;
		FLinearColor Motion = FLinearColor(0, 0, 0, 0); // UV offset XY, directional crop ZW
		// Normalized landing envelope after the cut: R = drop swing [-1,1], G = roll swing [-1,1],
		// B = forward punch [0,1], A = glare/focus recovery [0,1]. The gate scales these by the
		// DEV landing CVars. Zero for Classic, holds, cancelled exits and late frames.
		FLinearColor Landing = FLinearColor(0, 0, 0, 0);
		bool bComplete = false;
	};

	// TimeScale is the DEV slow-motion multiplier (ac.Portal.ExitTimeScale), passed explicitly so the
	// envelope stays a pure function for the automation tests regardless of the live CVar.
	// GlareCurve is the recovery exponent (ac.Portal.LandingGlareCurve): the glare follows
	// 1 - x^N over its window, so it holds near full while the eyes are blown out and then recovers
	// quickly. N = 1 is a plain linear fade; 3..4 holds longer before the drop.
	FInboundExitVisual EvaluateInboundExitVisual(bool bPlaying, double ElapsedSeconds, bool bAuthored,
		double TimeScale = 1.0, float GlareCurve = 4.0f);

	/** The snatch is at its tightest here. A scene with a held last frame is pulled in until then, and the tunnel opens from it. */
	constexpr double kPortalEntryPeakSeconds = 0.055;
	/** ac.Portal.EntryStrength. */
	float GetPortalEntryStrength();
	constexpr double kPortalEntrySeconds = 0.400;
	struct FPortalEntryVisual
	{
		float Warp = 0.0f;
		FLinearColor Motion = FLinearColor(0, 0, 0, 0);
	};

	FPortalEntryVisual EvaluatePortalEntryVisual(bool bEnabled, double ElapsedSeconds, float Strength);

	struct FPortalCollapseResponse
	{
		float Accent = 0.0f;
		float Settle = 0.0f;
		float Straighten = 0.0f;
	};

	// Reuse the visible collapse warp, not loading progress or another clock. Keep violet color as its
	// brightness settles; returning to cyan would read as a second beat. AccentScale
	// (ac.Portal.CollapseAccent, 0..2) and SqueezeScale (ac.Portal.CollapseSqueeze, 0..1) are separate
	// from the recoil: the user keeps the violet, wants it stronger, and wants no recoil.
	FPortalCollapseResponse EvaluatePortalCollapseResponse(
		bool bAuthored, bool bWorldExit, float Alpha, float Warp,
		float AccentScale = 1.0f, float SqueezeScale = 1.0f);

	FRotator PortalTunnelBaseRotation(bool bAuthored, float ClassicPitch, float ClassicYaw, float ClassicRoll);
}
