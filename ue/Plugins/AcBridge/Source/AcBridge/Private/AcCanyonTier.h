#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

enum class EAcCanyonKind : uint8
{
	Gold, Olive, Sage, Rust, Rosette, Wood, Lichen, Gravel, Grass, Chips
};

struct FAcCanyonPlacement
{
	FVector2f PositionMeters = FVector2f::ZeroVector;
	FVector3f Scale = FVector3f::OneVector;
	float YawDegrees = 0.0f;
	EAcCanyonKind Kind = EAcCanyonKind::Grass;
	uint8 Variant = 0;
};

struct FAcCanyonPlate
{
	FVector2f PositionMeters = FVector2f::ZeroVector;
	FVector2f RadiiMeters = FVector2f::ZeroVector;
	float RiseMeters = 0.0f;
	float YawDegrees = 0.0f;
	uint32 Seed = 0;
};

struct FAcCanyonTile
{
	static constexpr int32 Resolution = 128;
	TArray<uint8> Paint;
	TArray<uint8> Banks;
	TArray<uint8> Weight;
	TArray<FAcCanyonPlacement> Placements;
	TArray<FAcCanyonPlate> Plates;
};

/** The resident block loader reads the index once and inflates just the requested block. */
class FAcCanyonTier final
{
public:
	bool Open(const FString& Filename);
	bool Contains(uint32 Landblock) const { return Entries.Contains(Landblock); }
	bool Read(uint32 Landblock, FAcCanyonTile& OutTile) const;
	// Add two texels of the neighboring raster on each side for the warped material sampling.
	bool ReadFieldsWithBorder(uint32 Landblock, const FAcCanyonTile& Center, FAcCanyonTile& OutFields) const;

private:
	struct FEntry
	{
		uint32 Offset = 0;
		uint32 Stored = 0;
		uint32 Raw = 0;
	};
	FString Path;
	TMap<uint32, FEntry> Entries;
};
