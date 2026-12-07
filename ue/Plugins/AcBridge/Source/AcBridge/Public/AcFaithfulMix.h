#pragma once

#include "CoreMinimal.h"

class UAudioComponent;

/** Output L/R gains contributed by each channel of a spatialized stereo source. */
struct ACBRIDGE_API FAcBuiltInStereoSourceGains
{
	FVector2f LeftInput;
	FVector2f RightInput;
};

/** Shared ADR 0025 Faithful presentation math used by runtime playback and P5 capture. */
namespace AcFaithfulMix
{
	/** Convert the client's hundredths-dB gain to a linear multiplier. */
	ACBRIDGE_API float GainToLinear(int32 ClientGainHundredthsDb);

	/** Return the built-in stereo equal-power speaker-map gains for the shipped pan azimuth. */
	ACBRIDGE_API FVector2f BuiltInStereoPannerGains(int32 ClientPan, bool bIs3D);

	/** Return the two emitter maps produced by the shipped 200 uu stereo spread. */
	ACBRIDGE_API FAcBuiltInStereoSourceGains BuiltInStereoSourcePannerGains(
		int32 ClientPan, bool bIs3D);

	/**
	 * Configure one component for the shipped dry Faithful pan path. ClientPan is the
	 * DirectSound hundredths-dB value in [-1500, 1500]. A retail 3D-buffer event has no
	 * meaningful client pan and is rendered centered.
	 */
	ACBRIDGE_API void ConfigureClientPan(
		UAudioComponent& Comp,
		const FVector& ListenerLocation,
		const FRotator& ListenerRotation,
		int32 ClientPan,
		bool bIs3D);
}
