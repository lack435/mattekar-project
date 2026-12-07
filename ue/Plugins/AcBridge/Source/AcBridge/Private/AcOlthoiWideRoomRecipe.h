#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "Templates/SharedPointer.h"

/**
 * The wide Olthoi room generator's authored, DAT-free inputs (#4432): ACOR v1 as written by
 * tools/world_art/olthoi_recipe_payload.py. Sections decode on first use and stay cached;
 * every accessor is safe from the generator's worker threads.
 */
class FAcOlthoiWideRoomRecipe final
{
public:
	/** One blurred relief map: audition_olthoi_room.height_sampler's green channel. */
	struct FRelief
	{
		int32 Width = 0;
		int32 Height = 0;
		TArray<uint8> Green;
		/** height_sampler's bilinear read at a wrapped (U, V), in [0, 1]. */
		double Sample(double U, double V) const;
	};

	/** One named per-vertex or index channel of an authored mesh level, widened to double. */
	struct FChannel
	{
		int32 Stride = 1;
		TArray<double> Values;
		TArray<uint32> Indices;
	};
	using FLevel = TMap<FString, FChannel>;

	/** The development checkout's SourceArt payload, else the staged Content copy. */
	static FString DefaultPath();
	bool Load(const FString& Path);
	bool Parse(TArray<uint8>&& Data);
	bool IsLoaded() const { return !Sections.IsEmpty(); }
	int32 Num() const { return Sections.Num(); }

	TSharedPtr<const FRelief> FindRelief(const FString& Name) const;
	TSharedPtr<const TArray<FLevel>> FindLevels(const FString& Name) const;
	/** A JSON section's text. */
	TSharedPtr<const FString> FindJson(const FString& Name) const;
	TSharedPtr<const TArray<double>> FindDoubles(const FString& Name) const;

private:
	enum class EKind : uint8 { Relief = 1, Levels = 2, Json = 3, Doubles = 4 };
	struct FSection
	{
		EKind Kind = EKind::Json;
		int64 Offset = 0;
		int64 Stored = 0;
		int64 Raw = 0;
	};
	bool Decompress(const FString& Name, EKind Kind, TArray<uint8>& OutRaw) const;
	TArray<uint8> Bytes;
	int64 BodyOffset = 0;
	TMap<FString, FSection> Sections;
	mutable FCriticalSection Lock;
	mutable TMap<FString, TSharedPtr<const FRelief>> Reliefs;
	mutable TMap<FString, TSharedPtr<const TArray<FLevel>>> Meshes;
	mutable TMap<FString, TSharedPtr<const FString>> Texts;
	mutable TMap<FString, TSharedPtr<const TArray<double>>> Numbers;
};
