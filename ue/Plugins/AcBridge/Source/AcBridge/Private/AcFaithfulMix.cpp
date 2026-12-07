#include "AcFaithfulMix.h"

#include "Components/AudioComponent.h"
#include "Sound/SoundAttenuation.h"

namespace
{
	constexpr float kFaithfulSourceRadius = 100.0f;
	constexpr float kFaithfulStereoSpread = 200.0f;

	FVector2f EqualPowerStereoOutputGains(float AzimuthRadians)
	{
		float Azimuth = FMath::Fmod(FMath::RadiansToDegrees(AzimuthRadians) + 360.0f, 360.0f);
		float LeftGain = 0.0f;
		float RightGain = 0.0f;
		if (Azimuth >= 90.0f && Azimuth <= 270.0f)
		{
			const float Fraction = (Azimuth - 90.0f) / 180.0f;
			FMath::SinCos(&LeftGain, &RightGain, Fraction * (PI * 0.5f));
		}
		else
		{
			if (Azimuth < 270.0f)
			{
				Azimuth += 360.0f;
			}
			const float Fraction = (Azimuth - 270.0f) / 180.0f;
			FMath::SinCos(&RightGain, &LeftGain, Fraction * (PI * 0.5f));
		}
		return FVector2f(
			FMath::Clamp(LeftGain, 0.0f, 1.0f),
			FMath::Clamp(RightGain, 0.0f, 1.0f));
	}

	float ClientPanAzimuth(int32 ClientPan, bool bIs3D)
	{
		const float PanNorm = bIs3D ? 0.0f : FMath::Clamp(ClientPan / 1500.0f, -1.0f, 1.0f);
		return PanNorm * (PI * 0.5f);
	}
}

float AcFaithfulMix::GainToLinear(int32 ClientGainHundredthsDb)
{
	const float Db = FMath::Clamp(ClientGainHundredthsDb, -5000, 0) / 100.0f;
	return FMath::Pow(10.0f, Db / 20.0f);
}

FVector2f AcFaithfulMix::BuiltInStereoPannerGains(int32 ClientPan, bool bIs3D)
{
	// AudioMixerChannelMaps.cpp places stereo speakers at -90/+90 deg and
	// AudioMixerDevice.cpp applies an equal-power SinCos interpolation between them.
	return EqualPowerStereoOutputGains(ClientPanAzimuth(ClientPan, bIs3D));
}

FAcBuiltInStereoSourceGains AcFaithfulMix::BuiltInStereoSourcePannerGains(
	int32 ClientPan, bool bIs3D)
{
	// Audio.cpp offsets the two emitters perpendicular to listener->source by half
	// StereoSpread before AudioMixerDevice.cpp builds each equal-power channel map.
	// This displacement is equivalent to AudioMixerSource's atan(HalfSpread / Distance)
	// azimuth offset and remains coupled to the runtime radius and spread constants.
	const float Azimuth = ClientPanAzimuth(ClientPan, bIs3D);
	const FVector2f Center(
		kFaithfulSourceRadius * FMath::Cos(Azimuth),
		kFaithfulSourceRadius * FMath::Sin(Azimuth));
	const float HalfSpread = kFaithfulStereoSpread * 0.5f;
	const FVector2f LeftOffset(
		HalfSpread * FMath::Sin(Azimuth),
		-HalfSpread * FMath::Cos(Azimuth));
	const FVector2f LeftPosition = Center + LeftOffset;
	const FVector2f RightPosition = Center - LeftOffset;
	return {
		EqualPowerStereoOutputGains(FMath::Atan2(LeftPosition.Y, LeftPosition.X)),
		EqualPowerStereoOutputGains(FMath::Atan2(RightPosition.Y, RightPosition.X)),
	};
}

void AcFaithfulMix::ConfigureClientPan(
	UAudioComponent& Comp,
	const FVector& ListenerLocation,
	const FRotator& ListenerRotation,
	int32 ClientPan,
	bool bIs3D)
{
	// UE exposes no per-source 2D pan. Realize the client's pan through the shipped
	// spatializer with attenuation disabled; P5 compares this exact path to DirectSound.
	Comp.bOverrideAttenuation = true;
	FSoundAttenuationSettings& Atten = Comp.AttenuationOverrides;
	Atten.bAttenuate = false;
	Atten.bSpatialize = true;
	Atten.AttenuationShape = EAttenuationShape::Sphere;
	Atten.AttenuationShapeExtents = FVector(100.0f, 0.0f, 0.0f);
	Atten.FalloffDistance = 100000.0f;
	Atten.bEnableReverbSend = false;
	Atten.bEnableOcclusion = false;
	Atten.StereoSpread = kFaithfulStereoSpread;
	Atten.bApplyNormalizationToStereoSounds = false;
	Comp.bAllowSpatialization = true;

	const float AzimuthRad = ClientPanAzimuth(ClientPan, bIs3D);
	const FVector Forward = ListenerRotation.Vector();
	const FVector Right = FRotationMatrix(ListenerRotation).GetScaledAxis(EAxis::Y);
	Comp.SetWorldLocation(
		ListenerLocation
		+ (Forward * FMath::Cos(AzimuthRad) + Right * FMath::Sin(AzimuthRad))
		* kFaithfulSourceRadius);
}
