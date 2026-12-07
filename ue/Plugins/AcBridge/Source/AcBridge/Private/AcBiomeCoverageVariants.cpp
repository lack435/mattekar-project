#include "AcBiomeCoverageVariants.h"

namespace AcBiomeCoverageVariants
{
// A stand is one cell of this lattice. Neighbouring stands of one variant merge, so the shares
// set how often stands join into larger drifts.
static constexpr double StandCm = 800.0;
// A world-absolute warp bends the lattice's straight edges; a per-key scatter interleaves the
// tufts along them, so no stand reads as a square.
static constexpr double WarpCm = 260.0;
static constexpr double WarpScaleCm = 900.0;
static constexpr double EdgeScatterCm = 70.0;

static uint32 LatticeHash(int32 X, int32 Y, uint32 Salt)
{
	uint32 Hash = static_cast<uint32>(X) * 0x8da6b343u ^ static_cast<uint32>(Y) * 0xd8163841u ^ Salt;
	Hash ^= Hash >> 16;
	Hash *= 0x7feb352du;
	Hash ^= Hash >> 15;
	Hash *= 0x846ca68bu;
	Hash ^= Hash >> 16;
	return Hash;
}

static double ValueNoise(double X, double Y, uint32 Salt)
{
	const int32 CellX = FMath::FloorToInt32(X);
	const int32 CellY = FMath::FloorToInt32(Y);
	const double FractionX = X - CellX;
	const double FractionY = Y - CellY;
	const double BlendX = FractionX * FractionX * (3.0 - 2.0 * FractionX);
	const double BlendY = FractionY * FractionY * (3.0 - 2.0 * FractionY);
	const auto Value = [Salt](int32 LatticeX, int32 LatticeY)
	{
		return static_cast<double>(LatticeHash(LatticeX, LatticeY, Salt) & 0xffffu) / 65535.0;
	};
	return FMath::Lerp(
		FMath::Lerp(Value(CellX, CellY), Value(CellX + 1, CellY), BlendX),
		FMath::Lerp(Value(CellX, CellY + 1), Value(CellX + 1, CellY + 1), BlendX), BlendY);
}

const TCHAR* SpeciesKey(int32 Variant)
{
	static const TCHAR* const Keys[Variants] = {
		TEXT("species/short-grass-dense"), TEXT("species/short-grass-spreading"),
		TEXT("species/short-grass-bent")};
	return Keys[Variant];
}

const TCHAR* ShareChannel(int32 Variant)
{
	static const TCHAR* const Channels[Variants] = {
		TEXT("coverage.dense_share"), TEXT("coverage.spreading_share"), TEXT("coverage.bent_share")};
	return Channels[Variant];
}

int32 Choose(const FAcBiomeDigest& PlacementKey, double Xcm, double Ycm,
	const TStaticArray<double, Variants>& Shares)
{
	constexpr double ScatterPerGrain = EdgeScatterCm * 2.0 / 255.0;
	const double WarpX = (ValueNoise(Xcm / WarpScaleCm, Ycm / WarpScaleCm, 0x5a17c3e1u) - 0.5) * 2.0 * WarpCm;
	const double WarpY = (ValueNoise(Xcm / WarpScaleCm, Ycm / WarpScaleCm, 0x3c91e7b5u) - 0.5) * 2.0 * WarpCm;
	const double StandX = Xcm + WarpX + (PlacementKey.Bytes[9] - 127.5) * ScatterPerGrain;
	const double StandY = Ycm + WarpY + (PlacementKey.Bytes[10] - 127.5) * ScatterPerGrain;
	const uint32 Stand = LatticeHash(FMath::FloorToInt32(StandX / StandCm),
		FMath::FloorToInt32(StandY / StandCm), 0x26720b1du);
	const double Roll = static_cast<double>(Stand >> 8) / 16777216.0;
	double Upper = 0.0;
	for (int32 Variant = 0; Variant < Variants; ++Variant)
	{
		Upper += FMath::Clamp(Shares[Variant], 0.0, 1.0);
		if (Roll < Upper)
		{
			return Variant;
		}
	}
	return INDEX_NONE;
}
}
