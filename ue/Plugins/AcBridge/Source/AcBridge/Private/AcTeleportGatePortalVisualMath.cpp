// Bodies for the teleport-gate portal visual-math declared in AcTeleportGatePortalVisualMath.h.
// Pure code motion split out of AcTeleportGatePortalVisual.cpp -- behavior is unchanged.

#include "AcTeleportGatePortalVisualMath.h"

namespace AcTeleportGatePortalPrivate
{
	FIntPoint PortalCaptureSize(FIntPoint ViewportSize, float ScreenPercentage, int32 EffectsQuality)
	{
		if (ViewportSize.X <= 16 || ViewportSize.Y <= 16)
		{
			ViewportSize = FIntPoint(1280, 720);
		}
		// A zero screen percentage means automatic in UE; use the Effects cap in that case.
		const double ResolutionScale = FMath::IsFinite(ScreenPercentage) && ScreenPercentage > 0.0f
			? FMath::Clamp(double(ScreenPercentage) / 100.0, 0.25, 1.0) : 1.0;
		constexpr double PixelBudgets[] = {
			960.0 * 540.0, 1280.0 * 720.0, 1600.0 * 900.0, 1920.0 * 1080.0, 2560.0 * 1440.0};
		const double PixelBudget = PixelBudgets[FMath::Clamp(EffectsQuality, 0, 4)];
		const double Scale = FMath::Min(ResolutionScale,
			FMath::Sqrt(PixelBudget / (double(ViewportSize.X) * double(ViewportSize.Y))));
		return FIntPoint(FMath::Max(1, FMath::FloorToInt(ViewportSize.X * Scale)),
			FMath::Max(1, FMath::FloorToInt(ViewportSize.Y * Scale)));
	}

	FInboundExitVisual EvaluateInboundExitVisual(bool bPlaying, double ElapsedSeconds, bool bAuthored,
		double TimeScale, float GlareCurve)
	{
		FInboundExitVisual Result;
		if (!bPlaying)
		{
			return Result; // ordinary undistorted tunnel -- the only phase allowed to absorb load time
		}
		if (bAuthored)
		{
			// DEV slow motion for judging the choreography: stretches the whole authored exit
			// timeline (and therefore control release). 1 = real time.
			const double ScaledExitSeconds = kInboundExitSeconds * FMath::Clamp(TimeScale, 0.25, 20.0);
			if (ElapsedSeconds >= ScaledExitSeconds)
			{
				Result.Alpha = 0.0f;
				Result.Rupture = 1.0f;
				Result.bComplete = true;
				return Result; // all distortion has settled before control handoff
			}
			const float T = FMath::Clamp(static_cast<float>(ElapsedSeconds / ScaledExitSeconds), 0.0f, 1.0f);
			// The release straddles the source handoff. The cover is shredded open across the
			// stretch peak in about 160 ms, fast enough that the eye cannot follow the edge, while
			// both images still share the same stretch and short, damped screen recoil. The user
			// found the earlier half-second zipper opening campy rather than violent.
			// Retail's exit is a full collapse to radial rays over ~1 s, a cut at the peak, then the
			// world unwinding from the same rays. The earlier Remastered envelope only reached 0.12 until
			// 42% and then snapped, which undersold the collapse. Collapse now runs over the first
			// ~1.03 s to the full exponent, holds through the shred, and the world unwinds over ~0.8 s.
			const float Attack = FMath::SmoothStep(0.0f, 0.52f, T);
			const float Recovery = 1.0f - FMath::SmoothStep(0.56f, 0.96f, T);
			Result.Warp = Attack * Recovery;
			// Hard cut at the peak, as retail does: the full collapse to rays hides the source switch,
			// so no torn shape is drawn. The user judged both the zipper and the radial shred as not
			// reading in motion; the FOV arc does the work alone.
			Result.Rupture = T >= 0.56f ? 1.0f : 0.0f;
			const float Kick = FMath::SmoothStep(0.43f, 0.56f, T)
				* FMath::Square(1.0f - FMath::SmoothStep(0.56f, 0.96f, T));
			const float RecoilTime = FMath::Max(0.0f, T - 0.56f) * float(kInboundExitSeconds);
			Result.Motion = FLinearColor(
				0.018f * Kick * FMath::Cos(RecoilTime * 31.0f),
				0.012f * Kick * FMath::Cos(RecoilTime * 23.0f + 0.6f),
				0.20f * Kick, 0.06f * Kick);
			// The landing: the far side has to catch the traveller, or the world reads as
			// "suddenly standing there". Normalized curves in real seconds after the cut: a forward
			// punch that decays, two damped swings for the drop/roll stumble, and a slower glare/focus
			// recovery for the eyes adjusting from the dark tunnel to daylight. The gate scales them
			// into real camera FOV, position, roll and exposure plus a resolving blur. Everything is
			// closed out exactly before control release.
			// Start ~80 ms BEFORE the cut, while the portal still covers the world: the camera domain
			// applies the impulse on its own tick, so an impulse first set on the cut frame reaches the
			// camera a frame late and the world flashes through at normal exposure. Under cover the
			// early frames are invisible (RecoilTime is clamped at zero, so the curves still begin at the cut).
			if (T > 0.52f)
			{
				const float Tau = RecoilTime;
				const float Closeout = 1.0f - FMath::SmoothStep(0.80f, 0.96f, T);
				const float Swing = FMath::Exp(-4.5f * Tau) * Closeout;
				const float Drop = Swing * FMath::Sin(2.0f * PI * 1.6f * Tau);
				const float Roll = Swing * FMath::Sin(2.0f * PI * 1.6f * Tau + 0.9f);
				const float Punch = FMath::Exp(-6.0f * Tau) * Closeout;
				// Hold-then-recover rather than an exponential fade, which read as linear: blown out
				// for a beat, then the world resolves. ~0.6 s window; Closeout guarantees exact zero.
				const float GlareX = FMath::Clamp(Tau / 0.60f, 0.0f, 1.0f);
				const float Glare = (1.0f - FMath::Pow(GlareX, FMath::Clamp(GlareCurve, 1.0f, 8.0f))) * Closeout;
				Result.Landing = FLinearColor(Drop, Roll, Punch, Glare);
			}
			return Result;
		}
		if (ElapsedSeconds < kInboundCollapseSeconds)
		{
			const float T = FMath::Clamp(
				static_cast<float>(ElapsedSeconds / kInboundCollapseSeconds), 0.0f, 1.0f);
			Result.Warp = FMath::SmoothStep(0.0f, 1.0f, T);
			return Result;
		}
		Result.Alpha = 0.0f;
		if (ElapsedSeconds < kInboundExitSeconds)
		{
			const float T = FMath::Clamp(static_cast<float>(
				(ElapsedSeconds - kInboundCollapseSeconds) / kInboundRevealSeconds), 0.0f, 1.0f);
			Result.Warp = 1.0f - FMath::SmoothStep(0.0f, 1.0f, T);
			return Result;
		}
		Result.bComplete = true;
		return Result;
	}

	FPortalEntryVisual EvaluatePortalEntryVisual(bool bEnabled, double ElapsedSeconds, float Strength)
	{
		FPortalEntryVisual Result;
		if (!bEnabled || ElapsedSeconds < 0.0 || ElapsedSeconds >= kPortalEntrySeconds)
		{
			return Result;
		}
		Strength = FMath::Clamp(Strength, 0.0f, 1.0f);
		const float T = static_cast<float>(ElapsedSeconds);
		// Arrive already under tension, peak in 55 ms, then let go into ordinary travel.
		// One lateral jolt, not an oscillating shake or an added camera roll. This affects
		// only the opaque tunnel image; neither the departing world nor the destination.
		const float Snatch = Strength * (0.40f + 0.60f * FMath::SmoothStep(0.0f, float(kPortalEntryPeakSeconds), T))
			* (1.0f - FMath::SmoothStep(float(kPortalEntryPeakSeconds), float(kPortalEntrySeconds), T));
		const float Jolt = Strength * (1.0f - FMath::SmoothStep(0.0f, 0.240f, T));
		Result.Warp = 0.90f * Snatch;
		Result.Motion = FLinearColor(0.026f * Jolt, -0.014f * Jolt, 0.06f * Snatch, 0.22f * Snatch);
		return Result;
	}

	FPortalCollapseResponse EvaluatePortalCollapseResponse(
		bool bAuthored, bool bWorldExit, float Alpha, float Warp,
		float AccentScale, float SqueezeScale)
	{
		FPortalCollapseResponse Result;
		if (!bAuthored || bWorldExit || Alpha <= 0.0f)
		{
			return Result;
		}
		Result.Accent = FMath::SmoothStep(0.05f, 0.65f, Warp) * FMath::Clamp(AccentScale, 0.0f, 2.0f);
		Result.Settle = FMath::SmoothStep(0.72f, 1.0f, Warp);
		// A bounded squeeze of the tunnel: the curved centreline is stretched straight along the view
		// axis by up to 25% at full warp, so the bend races into the vanishing point with the frame.
		Result.Straighten = 0.25f * Warp * FMath::Clamp(SqueezeScale, 0.0f, 1.0f);
		return Result;
	}

	FRotator PortalTunnelBaseRotation(bool bAuthored, float ClassicPitch, float ClassicYaw, float ClassicRoll)
	{
		// Interchange maps the Blender tunnel's +Y length onto UE -Y. Turn that authored axis toward the
		// capture's +X view direction; Classic keeps the accepted DAT diagnostic orientation.
		return bAuthored
			? FRotator(0.0f, 90.0f, 0.0f)
			: FRotator(ClassicPitch, ClassicYaw, ClassicRoll);
	}
}
