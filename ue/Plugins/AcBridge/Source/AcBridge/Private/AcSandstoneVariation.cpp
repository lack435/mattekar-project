#include "AcSandstoneVariation.h"

#include "AcPrimitiveDataSlots.h"
#include "Components/StaticMeshComponent.h"
#include "Math/UnrealMathUtility.h"
#include "Util/AcFrameMath.h"

static uint32 RotateRight(uint32 Value, uint32 Shift)
{
	return (Value >> Shift) | (Value << (32 - Shift));
}

static void Mix(uint32* State, int32 A, int32 B, int32 C, int32 D, uint32 X, uint32 Y)
{
	State[A] += State[B] + X;
	State[D] = RotateRight(State[D] ^ State[A], 16);
	State[C] += State[D];
	State[B] = RotateRight(State[B] ^ State[C], 12);
	State[A] += State[B] + Y;
	State[D] = RotateRight(State[D] ^ State[A], 8);
	State[C] += State[D];
	State[B] = RotateRight(State[B] ^ State[C], 7);
}

static int64 RoundCentimetres(double Value)
{
	// Python round(), used by the accepted audition, rounds ties to even.
	const double Lower = FMath::FloorToDouble(Value);
	const double Fraction = Value - Lower;
	const int64 Integer = static_cast<int64>(Lower);
	return Integer + ((Fraction > 0.5 || (Fraction == 0.5 && (Integer & 1))) ? 1 : 0);
}

bool AcSandstoneVariation::IsSupported(uint32 ModelId)
{
	switch (ModelId)
	{
	case 0x02000255: case 0x020003CB: case 0x020003E2: case 0x020004BF:
	case 0x020005CA: case 0x020005CB: case 0x020005CC: case 0x020005CD:
	case 0x020005CE: case 0x020005CF: case 0x020005D0: case 0x0200068B:
	case 0x020006C8: case 0x020006C9: case 0x020006CA: case 0x020006CB:
	case 0x020006CD: case 0x020006CE: case 0x020006D0: case 0x020006D1:
	case 0x010007CD: case 0x01000A7B: case 0x01000A7C: case 0x01000A7D:
	case 0x01000F9F: case 0x01000FA0: case 0x01001080:
	case 0x02001A41: case 0x02001A9A: case 0x0200087C:
	case 0x01000A8D: case 0x01000AB9:
		return true;
	default:
		return false;
	}
}

FVector AcSandstoneVariation::NativeAbsoluteCentimetres(uint32 LandblockWord, const FVector& LandblockLocalMeters)
{
	// Double sums: a float landblock-plus-local sum resolves only 0.2-0.4 cm across the
	// world, which moves centimetre rounding. No world origin enters: absolute
	// coordinates stay below 2^23 cm, where rebasing and restoring an origin is exact.
	const FVector AcWorld(
		static_cast<double>((LandblockWord >> 8) & 0xFF) * AcUtil::AcLandblockMeters + LandblockLocalMeters.X,
		static_cast<double>(LandblockWord & 0xFF) * AcUtil::AcLandblockMeters + LandblockLocalMeters.Y,
		LandblockLocalMeters.Z);
	return AcUtil::AcWorldToUe(AcWorld, FIntVector::ZeroValue);
}

uint16 AcSandstoneVariation::PlacementSeed(uint32 ModelId, const FVector& AbsoluteCentimetres)
{
	if (ModelId == 0 || AbsoluteCentimetres.ContainsNaN() ||
		AbsoluteCentimetres.GetAbsMax() > 1.e15)
	{
		return 0;
	}
	// One 28-byte message: little-endian uint32 identity and three int64
	// centimetre coordinates. BLAKE2s with digest_size=4 matches hashlib exactly.
	uint8 Bytes[64]{};
	for (int32 Byte = 0; Byte < 4; ++Byte)
	{
		Bytes[Byte] = static_cast<uint8>(ModelId >> (8 * Byte));
	}
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const uint64 Coordinate = static_cast<uint64>(RoundCentimetres(AbsoluteCentimetres[Axis]));
		for (int32 Byte = 0; Byte < 8; ++Byte)
		{
			Bytes[4 + Axis * 8 + Byte] = static_cast<uint8>(Coordinate >> (8 * Byte));
		}
	}
	uint32 Message[16]{};
	for (int32 Index = 0; Index < 16; ++Index)
	{
		for (int32 Byte = 0; Byte < 4; ++Byte)
		{
			Message[Index] |= static_cast<uint32>(Bytes[Index * 4 + Byte]) << (8 * Byte);
		}
	}
	static constexpr uint32 Initial[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
		0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
	static constexpr uint8 Schedule[10][16] = {
		{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15},
		{14,10,4,8,9,15,13,6,1,12,0,2,11,7,5,3},
		{11,8,12,0,5,2,15,13,10,14,3,6,7,1,9,4},
		{7,9,3,1,13,12,11,14,2,6,5,10,4,0,15,8},
		{9,0,5,7,2,4,10,15,14,1,11,12,6,8,3,13},
		{2,12,6,10,0,11,8,3,4,13,7,5,15,14,1,9},
		{12,5,1,15,14,13,4,10,0,7,6,3,9,2,8,11},
		{13,11,7,14,12,1,3,9,5,0,15,4,8,6,2,10},
		{6,15,14,9,11,3,0,8,12,2,13,7,1,4,10,5},
		{10,2,8,4,7,6,1,5,15,11,9,14,3,12,13,0}};
	uint32 State[16]{};
	for (int32 Index = 0; Index < 8; ++Index)
	{
		State[Index] = State[Index + 8] = Initial[Index];
	}
	State[0] ^= 0x01010004;
	State[12] ^= 28;
	State[14] = ~State[14];
	for (const uint8* Order : Schedule)
	{
		Mix(State,0,4,8,12,Message[Order[0]],Message[Order[1]]);
		Mix(State,1,5,9,13,Message[Order[2]],Message[Order[3]]);
		Mix(State,2,6,10,14,Message[Order[4]],Message[Order[5]]);
		Mix(State,3,7,11,15,Message[Order[6]],Message[Order[7]]);
		Mix(State,0,5,10,15,Message[Order[8]],Message[Order[9]]);
		Mix(State,1,6,11,12,Message[Order[10]],Message[Order[11]]);
		Mix(State,2,7,8,13,Message[Order[12]],Message[Order[13]]);
		Mix(State,3,4,9,14,Message[Order[14]],Message[Order[15]]);
	}
	return static_cast<uint16>((Initial[0] ^ 0x01010004) ^ State[0] ^ State[8]);
}

void AcSandstoneVariation::BindStatic(UStaticMeshComponent& Component, uint32 ModelId, uint32 LandblockWord,
	const FVector& LandblockLocalMeters)
{
	if (!IsSupported(ModelId))
	{
		return;
	}
	const float Seed = static_cast<float>(
		PlacementSeed(ModelId, NativeAbsoluteCentimetres(LandblockWord, LandblockLocalMeters)));
	const TArray<float>& Data = Component.GetCustomPrimitiveData().Data;
	if (!Data.IsValidIndex(AcPrimitiveDataSlots::SandstoneSeed) || Data[AcPrimitiveDataSlots::SandstoneSeed] != Seed)
	{
		Component.SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::SandstoneSeed, Seed);
	}
}
