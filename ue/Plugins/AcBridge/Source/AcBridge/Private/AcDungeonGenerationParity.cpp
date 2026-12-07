#if WITH_EDITOR
#include "AcDungeonGenerationParity.h"

#include "Algo/Reverse.h"
#include "Containers/Set.h"
#include "Dom/JsonValue.h"
#include "Math/RandomStream.h"

namespace
{
	struct FParityTolerance
	{
		double Absolute = 0.0;
		double Relative = 1e-12;
	};
}

namespace AcDungeonGenerationParity
{
bool IsBlockOrder(const FString& Order)
{
	return Order == TEXT("file") || Order == TEXT("reverse") || Order == TEXT("shuffle");
}

void OrderBlocks(TArray<uint32>& Words, const FString& Order, int32 Seed)
{
	if (Order == TEXT("reverse")) { Algo::Reverse(Words); }
	else if (Order == TEXT("shuffle"))
	{
		FRandomStream Stream(Seed);
		for (int32 Index = Words.Num() - 1; Index > 0; --Index) { Words.Swap(Index, Stream.RandRange(0, Index)); }
	}
}

// The reference's numbers are float64 JSON text; anything not named below must match to rounding.
static FParityTolerance ToleranceFor(const FString& Path)
{
	if (Path.Contains(TEXT("lights"))) { return {1e-3, 0.0}; }
	if (Path.EndsWith(TEXT("swaps_cm"))) { return {0.0, 1e-3}; }
	return {};
}

static bool SameNumber(double Expected, double Actual, const FParityTolerance& Tolerance)
{
	const double Apart = FMath::Abs(Expected - Actual);
	return Apart <= Tolerance.Absolute || Apart <= Tolerance.Relative * FMath::Max(FMath::Abs(Expected), FMath::Abs(Actual));
}

static bool SameJson(const TSharedPtr<FJsonValue>& Expected, const TSharedPtr<FJsonValue>& Actual, const FString& Path, FString& OutDetail);

static bool SameObject(const FJsonObject& Expected, const FJsonObject& Actual, const FString& Path, FString& OutDetail)
{
	// The geometry's storage differs by design; the levels are compared separately.
	static const TSet<FString> Storage{TEXT("offset"), TEXT("size"), TEXT("raw_size"), TEXT("generated_levels")};
	for (const auto& Field : Expected.Values)
	{
		const FString Key(*Field.Key);
		if (Storage.Contains(Key)) { continue; }
		const TSharedPtr<FJsonValue> Other = Actual.TryGetField(Key);
		if (!Other) { OutDetail = Path + TEXT(".") + Key + TEXT(" missing"); return false; }
		if (!SameJson(Field.Value, Other, Path + TEXT(".") + Key, OutDetail)) { return false; }
	}
	for (const auto& Field : Actual.Values)
	{
		const FString Key(*Field.Key);
		if (!Storage.Contains(Key) && !Expected.HasField(Key))
		{
			OutDetail = Path + TEXT(".") + Key + TEXT(" unexpected");
			return false;
		}
	}
	return true;
}

static bool SameJson(const TSharedPtr<FJsonValue>& Expected, const TSharedPtr<FJsonValue>& Actual, const FString& Path, FString& OutDetail)
{
	if (!Expected || !Actual || Expected->Type != Actual->Type) { OutDetail = Path + TEXT(" type"); return false; }
	switch (Expected->Type)
	{
	case EJson::Number:
		if (!SameNumber(Expected->AsNumber(), Actual->AsNumber(), ToleranceFor(Path)))
		{
			OutDetail = FString::Printf(TEXT("%s %.17g != %.17g"), *Path, Expected->AsNumber(), Actual->AsNumber());
			return false;
		}
		return true;
	case EJson::String:
	case EJson::Boolean:
		if (Expected->AsString() != Actual->AsString()) { OutDetail = Path + TEXT(" value"); return false; }
		return true;
	case EJson::Array:
	{
		const TArray<TSharedPtr<FJsonValue>>& Left = Expected->AsArray();
		const TArray<TSharedPtr<FJsonValue>>& Right = Actual->AsArray();
		if (Left.Num() != Right.Num()) { OutDetail = FString::Printf(TEXT("%s length %d != %d"), *Path, Left.Num(), Right.Num()); return false; }
		for (int32 Index = 0; Index < Left.Num(); ++Index)
		{
			if (!SameJson(Left[Index], Right[Index], FString::Printf(TEXT("%s[%d]"), *Path, Index), OutDetail)) { return false; }
		}
		return true;
	}
	case EJson::Object:
		return SameObject(*Expected->AsObject(), *Actual->AsObject(), Path, OutDetail);
	default:
		return true;
	}
}

// Positions within 0.01 cm, UVs 1e-4, colours 1/255; counts and indices identical.
static bool SameLevels(const TArray<uint8>& Expected, const TArray<uint8>& Actual, FString& OutDetail)
{
	if (Expected.Num() != Actual.Num()) { OutDetail = FString::Printf(TEXT("level bytes %d != %d"), Expected.Num(), Actual.Num()); return false; }
	int64 Cursor = 0;
	for (int32 Level = 0; Level < 4 && Cursor + 8 <= Expected.Num(); ++Level)
	{
		uint32 Counts[2] = {};
		uint32 Other[2] = {};
		FMemory::Memcpy(Counts, Expected.GetData() + Cursor, 8);
		FMemory::Memcpy(Other, Actual.GetData() + Cursor, 8);
		if (Counts[0] != Other[0] || Counts[1] != Other[1] || Cursor + 8 + Counts[0] * 36ll + Counts[1] * 4ll > Expected.Num())
		{
			OutDetail = FString::Printf(TEXT("level %d counts %u/%u != %u/%u"), Level, Counts[0], Counts[1], Other[0], Other[1]);
			return false;
		}
		Cursor += 8;
		for (uint32 Vertex = 0; Vertex < Counts[0]; ++Vertex)
		{
			float Left[9] = {};
			float Right[9] = {};
			FMemory::Memcpy(Left, Expected.GetData() + Cursor, 36);
			FMemory::Memcpy(Right, Actual.GetData() + Cursor, 36);
			Cursor += 36;
			for (int32 Value = 0; Value < 9; ++Value)
			{
				const double Tolerance = Value < 3 ? .01 : Value < 5 ? 1e-4 : 1.0 / 255.0;
				if (FMath::Abs(static_cast<double>(Left[Value]) - Right[Value]) > Tolerance)
				{
					OutDetail = FString::Printf(TEXT("level %d vertex %u value %d %.9g != %.9g"), Level, Vertex, Value, Left[Value], Right[Value]);
					return false;
				}
			}
		}
		if (FMemory::Memcmp(Expected.GetData() + Cursor, Actual.GetData() + Cursor, Counts[1] * 4ull))
		{
			OutDetail = FString::Printf(TEXT("level %d indices differ"), Level);
			return false;
		}
		Cursor += Counts[1] * 4ll;
	}
	return true;
}

bool SameRecord(const FJsonObject& Expected, FLevelReader ReadExpected, const FJsonObject& Actual, FLevelReader ReadActual,
	FString& OutDetail)
{
	if (!SameObject(Expected, Actual, TEXT("record"), OutDetail)) { return false; }
	const TArray<TSharedPtr<FJsonValue>>& Pieces = Expected.GetArrayField(TEXT("pieces"));
	const TArray<TSharedPtr<FJsonValue>>& Generated = Actual.GetArrayField(TEXT("pieces"));
	for (int32 Index = 0; Index < Pieces.Num(); ++Index)
	{
		if (Pieces[Index]->AsObject()->HasField(TEXT("asset"))) { continue; }
		TArray<uint8> Left, Right;
		if (!ReadExpected(*Pieces[Index]->AsObject(), Left) || !ReadActual(*Generated[Index]->AsObject(), Right))
		{
			OutDetail = FString::Printf(TEXT("piece %d levels unreadable"), Index);
			return false;
		}
		FString Detail;
		if (!SameLevels(Left, Right, Detail))
		{
			OutDetail = Pieces[Index]->AsObject()->GetStringField(TEXT("name")) + TEXT(" ") + Detail;
			return false;
		}
	}
	return true;
}
}
#endif
