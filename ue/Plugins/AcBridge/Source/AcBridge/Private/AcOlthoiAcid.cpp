#include "AcOlthoiAcid.h"

#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/SecureHash.h"

AcOlthoiAcid::FPhases AcOlthoiAcid::MakePhases(const FVector& AbsoluteEmitter)
{
	// Match the editable recipe's whole-centimeter absolute key. Hashing avoids
	// nearly identical phases on adjacent grid placements, independent of load order.
	const FString Key = FString::Printf(TEXT("%lld:%lld:%lld"),
		static_cast<int64>(FMath::RoundHalfToEven(AbsoluteEmitter.X)),
		static_cast<int64>(FMath::RoundHalfToEven(AbsoluteEmitter.Y)),
		static_cast<int64>(FMath::RoundHalfToEven(AbsoluteEmitter.Z)));
	const FTCHARToUTF8 Bytes(*Key);
	uint8 Digest[16] = {};
	FMD5 Hash;
	Hash.Update(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length());
	Hash.Final(Digest);
	const auto Phase = [&Digest](int32 Offset)
	{
		const uint32 Value = static_cast<uint32>(Digest[Offset]) |
			(static_cast<uint32>(Digest[Offset + 1]) << 8) |
			(static_cast<uint32>(Digest[Offset + 2]) << 16) |
			(static_cast<uint32>(Digest[Offset + 3]) << 24);
		return static_cast<double>(Value) / 4294967296.0 * UE_TWO_PI;
	};
	return {Phase(0), Phase(4)};
}

float AcOlthoiAcid::Brightness(double Seconds, const FPhases& Phases, float Motion)
{
	return 1.f + .08f * FMath::Clamp(Motion, 0.f, 1.f) * static_cast<float>(FMath::Sin(Seconds * UE_TWO_PI / 9.2 + Phases.Brightness));
}

float AcOlthoiAcid::Whitening(double Seconds, const FPhases& Phases, float Motion)
{
	return .30f * FMath::Clamp(Motion, 0.f, 1.f) * (.5f + .5f * static_cast<float>(FMath::Sin(Seconds * UE_TWO_PI / 14.7 + Phases.Colour)));
}

FLinearColor AcOlthoiAcid::Tint(const FLinearColor& Native, float Whitening)
{
	const float Peak = FMath::Max3(Native.R, Native.G, Native.B);
	const FLinearColor Pale = FMath::Lerp(Native, FLinearColor(Peak, Peak, Peak, Native.A), FMath::Clamp(Whitening, 0.f, .3f));
	const auto Luminance = [](const FLinearColor& Colour)
	{
		return .2126f * Colour.R + .7152f * Colour.G + .0722f * Colour.B;
	};
	const float Scale = Luminance(Native) / FMath::Max(1.e-6f, Luminance(Pale));
	return FLinearColor(Pale.R * Scale, Pale.G * Scale, Pale.B * Scale, Native.A);
}
