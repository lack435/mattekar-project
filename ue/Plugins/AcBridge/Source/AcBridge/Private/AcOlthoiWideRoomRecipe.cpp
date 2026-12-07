#include "AcOlthoiWideRoomRecipe.h"

#include "AcOlthoiWideRoomGeneratorMath.h"
#include "Containers/StringConv.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

#include <cmath>

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

static constexpr uint32 RecipeVersion = 1;
static constexpr int64 RecipeLimit = 512ll * 1024 * 1024;

template <typename ValueType>
static bool ReadRecipeValue(const TArray<uint8>& Data, int64& Cursor, ValueType& OutValue)
{
	if (Cursor < 0 || Cursor + static_cast<int64>(sizeof(ValueType)) > Data.Num()) { return false; }
	FMemory::Memcpy(&OutValue, Data.GetData() + Cursor, sizeof(ValueType));
	Cursor += sizeof(ValueType);
	return true;
}

double FAcOlthoiWideRoomRecipe::FRelief::Sample(double U, double V) const
{
	using namespace AcOlthoiGeneratorMath;
	const double X = Modulo(U, 1) * (Width - 1);
	const double Y = Modulo(V, 1) * (Height - 1);
	const int64 IndexX = static_cast<int64>(std::floor(X));
	const int64 IndexY = static_cast<int64>(std::floor(Y));
	const double FractionX = X - static_cast<double>(IndexX);
	const double FractionY = Y - static_cast<double>(IndexY);
	double Values[4] = {};
	for (int32 DY = 0; DY < 2; ++DY)
	{
		for (int32 DX = 0; DX < 2; ++DX)
		{
			const int64 Column = FMath::Min<int64>(IndexX + DX, Width - 1);
			const int64 Row = FMath::Min<int64>(IndexY + DY, Height - 1);
			Values[DY * 2 + DX] = Green[Row * Width + Column] / 255.0;
		}
	}
	// The source's macro channel, at its accepted physical repeat.
	return (Values[0] * (1 - FractionX) + Values[1] * FractionX) * (1 - FractionY) +
		(Values[2] * (1 - FractionX) + Values[3] * FractionX) * FractionY;
}

FString FAcOlthoiWideRoomRecipe::DefaultPath()
{
	const FString Staged = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Mattekar/OlthoiWideRooms/recipe_payload.bin"));
#if !UE_BUILD_SHIPPING
	// Development reads the checkout's payload, so a rebake shows without restaging.
	const FString Source = FPaths::Combine(FPaths::ProjectDir(),
		TEXT("SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiWideRooms/recipe_payload.bin"));
	// A clone without the LFS object holds a pointer file there; read the checkout only when it is a payload.
	if (const TUniquePtr<IFileHandle> Handle{FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Source)})
	{
		uint8 Magic[4] = {};
		if (Handle->Read(Magic, sizeof(Magic)) && FMemory::Memcmp(Magic, "ACOR", 4) == 0)
		{
			return Source;
		}
	}
#endif
	return Staged;
}

bool FAcOlthoiWideRoomRecipe::Load(const FString& Path)
{
	TArray<uint8> Data;
	return FFileHelper::LoadFileToArray(Data, *Path, FILEREAD_Silent) && Parse(MoveTemp(Data));
}

bool FAcOlthoiWideRoomRecipe::Parse(TArray<uint8>&& Data)
{
	FScopeLock Guard(&Lock);
	Bytes.Reset(); Sections.Reset(); Reliefs.Reset(); Meshes.Reset(); Texts.Reset(); Numbers.Reset(); BodyOffset = 0;
	int64 Cursor = 4;
	uint32 Version = 0, Count = 0, Reserved = 0;
	if (Data.Num() < 16 || FMemory::Memcmp(Data.GetData(), "ACOR", 4) || !ReadRecipeValue(Data, Cursor, Version) ||
		!ReadRecipeValue(Data, Cursor, Count) || !ReadRecipeValue(Data, Cursor, Reserved) || Version != RecipeVersion ||
		Count == 0 || Count > 4096)
	{
		return false;
	}
	TMap<FString, FSection> Parsed;
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		uint8 Kind = 0, Length = 0;
		if (!ReadRecipeValue(Data, Cursor, Kind) || !ReadRecipeValue(Data, Cursor, Length) || Kind < 1 || Kind > 4 ||
			Length == 0 || Cursor + Length > Data.Num())
		{
			return false;
		}
		const FString Name(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(Data.GetData() + Cursor), Length));
		Cursor += Length;
		FSection Section;
		Section.Kind = static_cast<EKind>(Kind);
		uint64 Offset = 0, Stored = 0, Raw = 0;
		if (!ReadRecipeValue(Data, Cursor, Offset) || !ReadRecipeValue(Data, Cursor, Stored) || !ReadRecipeValue(Data, Cursor, Raw) ||
			Stored == 0 || Raw > static_cast<uint64>(RecipeLimit) || Parsed.Contains(Name))
		{
			return false;
		}
		Section.Offset = static_cast<int64>(Offset);
		Section.Stored = static_cast<int64>(Stored);
		Section.Raw = static_cast<int64>(Raw);
		Parsed.Add(Name, Section);
	}
	for (const TPair<FString, FSection>& Pair : Parsed)
	{
		if (Pair.Value.Offset < 0 || Pair.Value.Offset > Data.Num() - Cursor ||
			Pair.Value.Stored > Data.Num() - Cursor - Pair.Value.Offset)
		{
			return false;
		}
	}
	BodyOffset = Cursor;
	Sections = MoveTemp(Parsed);
	Bytes = MoveTemp(Data);
	return true;
}

bool FAcOlthoiWideRoomRecipe::Decompress(const FString& Name, EKind Kind, TArray<uint8>& OutRaw) const
{
	const FSection* Section = Sections.Find(Name);
	if (!Section || Section->Kind != Kind) { return false; }
	OutRaw.SetNumUninitialized(Section->Raw);
	return Section->Raw == 0 || FCompression::UncompressMemory(NAME_Zlib, OutRaw.GetData(), Section->Raw,
		Bytes.GetData() + BodyOffset + Section->Offset, Section->Stored);
}

TSharedPtr<const FAcOlthoiWideRoomRecipe::FRelief> FAcOlthoiWideRoomRecipe::FindRelief(const FString& Name) const
{
	FScopeLock Guard(&Lock);
	if (const TSharedPtr<const FRelief>* Found = Reliefs.Find(Name)) { return *Found; }
	TArray<uint8> Raw;
	int64 Cursor = 0;
	uint32 Width = 0, Height = 0;
	if (!Decompress(Name, EKind::Relief, Raw) || !ReadRecipeValue(Raw, Cursor, Width) || !ReadRecipeValue(Raw, Cursor, Height) ||
		Width < 2 || Height < 2 || Width > 16384 || Height > 16384 || Raw.Num() - Cursor != static_cast<int64>(Width) * Height)
	{
		return nullptr;
	}
	const TSharedRef<FRelief> Relief = MakeShared<FRelief>();
	Relief->Width = static_cast<int32>(Width);
	Relief->Height = static_cast<int32>(Height);
	Relief->Green.Append(Raw.GetData() + Cursor, Raw.Num() - Cursor);
	Reliefs.Add(Name, Relief);
	return Relief;
}

TSharedPtr<const TArray<FAcOlthoiWideRoomRecipe::FLevel>> FAcOlthoiWideRoomRecipe::FindLevels(const FString& Name) const
{
	FScopeLock Guard(&Lock);
	if (const TSharedPtr<const TArray<FLevel>>* Found = Meshes.Find(Name)) { return *Found; }
	TArray<uint8> Raw;
	int64 Cursor = 0;
	uint32 LevelCount = 0;
	if (!Decompress(Name, EKind::Levels, Raw) || !ReadRecipeValue(Raw, Cursor, LevelCount) || LevelCount == 0 || LevelCount > 16)
	{
		return nullptr;
	}
	const TSharedRef<TArray<FLevel>> Levels = MakeShared<TArray<FLevel>>();
	for (uint32 Level = 0; Level < LevelCount; ++Level)
	{
		uint8 Channels = 0;
		if (!ReadRecipeValue(Raw, Cursor, Channels)) { return nullptr; }
		FLevel& Out = Levels->AddDefaulted_GetRef();
		for (uint8 Channel = 0; Channel < Channels; ++Channel)
		{
			uint8 Length = 0, Type = 0, Stride = 0;
			uint32 Scalars = 0;
			if (!ReadRecipeValue(Raw, Cursor, Length) || Cursor + Length > Raw.Num()) { return nullptr; }
			const FString ChannelName(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(Raw.GetData() + Cursor), Length));
			Cursor += Length;
			if (!ReadRecipeValue(Raw, Cursor, Type) || !ReadRecipeValue(Raw, Cursor, Stride) || !ReadRecipeValue(Raw, Cursor, Scalars) ||
				Stride == 0 || Scalars % Stride || Type < 1 || Type > 3 || Out.Contains(ChannelName))
			{
				return nullptr;
			}
			const int64 Width = Type == 2 ? 8 : 4;
			if (Cursor + Width * Scalars > Raw.Num()) { return nullptr; }
			FChannel& Values = Out.Add(ChannelName);
			Values.Stride = Stride;
			const uint8* Data = Raw.GetData() + Cursor;
			if (Type == 3)
			{
				Values.Indices.SetNumUninitialized(Scalars);
				FMemory::Memcpy(Values.Indices.GetData(), Data, Scalars * 4ull);
			}
			else
			{
				Values.Values.SetNumUninitialized(Scalars);
				for (uint32 Index = 0; Index < Scalars; ++Index)
				{
					if (Type == 1)
					{
						float Narrow = 0.0f;
						FMemory::Memcpy(&Narrow, Data + Index * 4ull, 4);
						Values.Values[Index] = Narrow;
					}
					else
					{
						FMemory::Memcpy(&Values.Values[Index], Data + Index * 8ull, 8);
					}
				}
			}
			Cursor += Width * Scalars;
		}
	}
	if (Cursor != Raw.Num()) { return nullptr; }
	Meshes.Add(Name, Levels);
	return Levels;
}

TSharedPtr<const FString> FAcOlthoiWideRoomRecipe::FindJson(const FString& Name) const
{
	FScopeLock Guard(&Lock);
	if (const TSharedPtr<const FString>* Found = Texts.Find(Name)) { return *Found; }
	TArray<uint8> Raw;
	if (!Decompress(Name, EKind::Json, Raw)) { return nullptr; }
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Raw.GetData()), Raw.Num());
	const TSharedRef<FString> Result = MakeShared<FString>(Text.Length(), Text.Get());
	Texts.Add(Name, Result);
	return Result;
}

TSharedPtr<const TArray<double>> FAcOlthoiWideRoomRecipe::FindDoubles(const FString& Name) const
{
	FScopeLock Guard(&Lock);
	if (const TSharedPtr<const TArray<double>>* Found = Numbers.Find(Name)) { return *Found; }
	TArray<uint8> Raw;
	int64 Cursor = 0;
	uint32 Count = 0;
	if (!Decompress(Name, EKind::Doubles, Raw) || !ReadRecipeValue(Raw, Cursor, Count) || Raw.Num() - Cursor != Count * 8ll)
	{
		return nullptr;
	}
	const TSharedRef<TArray<double>> Values = MakeShared<TArray<double>>();
	Values->SetNumUninitialized(Count);
	FMemory::Memcpy(Values->GetData(), Raw.GetData() + Cursor, Count * 8ull);
	Numbers.Add(Name, Values);
	return Values;
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
