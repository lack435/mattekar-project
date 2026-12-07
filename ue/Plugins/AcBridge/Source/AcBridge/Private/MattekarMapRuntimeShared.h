#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

THIRD_PARTY_INCLUDES_START
#include "zlib.h"
THIRD_PARTY_INCLUDES_END

namespace MattekarMapRuntimePrivate
{
	constexpr uint64 MaxPackBytes = 1536ull * 1024ull * 1024ull;
	constexpr int64 MaxManifestBytes = 1024 * 1024;
	constexpr int64 MaxIdentityBytes = 4 * 1024 * 1024;
	constexpr int32 MaxLandblocks = 255 * 255;
	constexpr uint64 MaxPlacements = 5000000;
	constexpr int32 MapHeaderBytes = 64;
	constexpr int32 TilePixels = 128;
	constexpr int32 ControlBytes = TilePixels * TilePixels * 4;
	constexpr uint32 MaxCompressedControlBytes = 128 * 1024;

	/**
	 * Every terrain type's colour, by the region's own terrain list (ADR 0026). A drawn atlas's conventions, so it reads
	 * without a legend: growing ground green (darker the denser), bare earth tan to brown (mud darker, a wet bank), rock
	 * a neutral stone grey, sand pale, snow and ice white to blue, volcanic ground ash.
	 */
	inline const FColor Palette[] = {
		FColor(148, 144, 136), // 0 BarrenRock: stone
		FColor(122, 156, 86), // 1 Grassland
		FColor(206, 226, 232), // 2 Ice
		FColor(84, 138, 68), // 3 LushGrass
		FColor(94, 122, 96), // 4 MarshSparseSwamp
		FColor(106, 96, 66), // 5 MudRichDirt: a wet bank
		FColor(72, 62, 70), // 6 ObsidianPlain: the newcomers' lands' dotted line
		FColor(164, 136, 96), // 7 PackedDirt
		FColor(142, 134, 92), // 8 PatchyDirt
		FColor(132, 152, 90), // 9 PatchyGrassland
		FColor(205, 184, 112), // 10 sand-yellow
		FColor(192, 186, 168), // 11 sand-grey
		FColor(176, 166, 140), // 12 sand-rockStrewn
		FColor(156, 148, 132), // 13 SedimentaryRock
		FColor(134, 138, 116), // 14 SemiBarrenRock: stone with scrub
		FColor(240, 243, 245), // 15 Snow
		FColor(69, 133, 170), // 16 WaterRunning
		FColor(67, 126, 157), // 17 WaterStandingFresh
		FColor(78, 143, 178), // 18 WaterShallowSea
		FColor(66, 130, 166), // 19 WaterShallowStillSea
		FColor(45, 96, 139), // 20 WaterDeepSea
		FColor(56, 96, 56), // 21 forestfloor: woods
		FColor(69, 133, 170), // 22 FauxWaterRunning
		FColor(92, 104, 90), // 23 SeaSlime: a slimed rock
		FColor(170, 114, 82), // 24 Argila: clay
		FColor(78, 72, 70), // 25 Volcano1: ash
		FColor(86, 62, 54), // 26 Volcano2: scorched rock
		FColor(172, 210, 228), // 27 BlueIce
		FColor(110, 134, 72), // 28 Moss
		FColor(74, 98, 58), // 29 DarkMoss
		FColor(132, 122, 84), // 30 olthoi: the hives' blighted ground
		FColor(152, 140, 122), // 31 DesolateLands
	};
	static_assert(UE_ARRAY_COUNT(Palette) == 32, "a colour for each of the region's 32 terrain types");
	inline const FColor UnknownColor(120, 120, 120);
	inline const FColor RoadColor(205, 184, 132);
	inline const FColor BuildingFill(225, 216, 194);
	inline const FColor BuildingOutline(75, 68, 61);

	class FMapSha256
	{
	public:
		FMapSha256()
		{
			State[0] = 0x6a09e667u; State[1] = 0xbb67ae85u;
			State[2] = 0x3c6ef372u; State[3] = 0xa54ff53au;
			State[4] = 0x510e527fu; State[5] = 0x9b05688cu;
			State[6] = 0x1f83d9abu; State[7] = 0x5be0cd19u;
		}

		void Update(const uint8* Input, uint64 Bytes)
		{
			for (uint64 Index = 0; Index < Bytes; ++Index)
			{
				Data[DataBytes++] = Input[Index];
				if (DataBytes == 64)
				{
					Transform();
					BitCount += 512;
					DataBytes = 0;
				}
			}
		}

		void Final(uint8 Out[32])
		{
			uint32 Index = DataBytes;
			Data[Index++] = 0x80;
			if (Index > 56)
			{
				while (Index < 64) Data[Index++] = 0;
				Transform();
				Index = 0;
			}
			while (Index < 56) Data[Index++] = 0;
			BitCount += static_cast<uint64>(DataBytes) * 8;
			for (int32 Byte = 0; Byte < 8; ++Byte)
			{
				Data[63 - Byte] = static_cast<uint8>(BitCount >> (Byte * 8));
			}
			Transform();
			for (int32 Word = 0; Word < 8; ++Word)
			{
				Out[Word * 4] = static_cast<uint8>(State[Word] >> 24);
				Out[Word * 4 + 1] = static_cast<uint8>(State[Word] >> 16);
				Out[Word * 4 + 2] = static_cast<uint8>(State[Word] >> 8);
				Out[Word * 4 + 3] = static_cast<uint8>(State[Word]);
			}
		}

	private:
		static uint32 RotateRight(uint32 Value, uint32 Count)
		{
			return (Value >> Count) | (Value << (32 - Count));
		}

		void Transform()
		{
			static constexpr uint32 K[64] = {
				0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
				0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
				0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
				0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
				0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
				0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
				0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
				0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u};
			uint32 Words[64];
			for (int32 Index = 0; Index < 16; ++Index)
			{
				Words[Index] = (static_cast<uint32>(Data[Index * 4]) << 24) |
					(static_cast<uint32>(Data[Index * 4 + 1]) << 16) |
					(static_cast<uint32>(Data[Index * 4 + 2]) << 8) | Data[Index * 4 + 3];
			}
			for (int32 Index = 16; Index < 64; ++Index)
			{
				const uint32 S0 = RotateRight(Words[Index - 15], 7) ^ RotateRight(Words[Index - 15], 18) ^
					(Words[Index - 15] >> 3);
				const uint32 S1 = RotateRight(Words[Index - 2], 17) ^ RotateRight(Words[Index - 2], 19) ^
					(Words[Index - 2] >> 10);
				Words[Index] = Words[Index - 16] + S0 + Words[Index - 7] + S1;
			}
			uint32 A = State[0], B = State[1], C = State[2], D = State[3];
			uint32 E = State[4], F = State[5], G = State[6], H = State[7];
			for (int32 Index = 0; Index < 64; ++Index)
			{
				const uint32 S1 = RotateRight(E, 6) ^ RotateRight(E, 11) ^ RotateRight(E, 25);
				const uint32 Choice = (E & F) ^ (~E & G);
				const uint32 T1 = H + S1 + Choice + K[Index] + Words[Index];
				const uint32 S0 = RotateRight(A, 2) ^ RotateRight(A, 13) ^ RotateRight(A, 22);
				const uint32 Majority = (A & B) ^ (A & C) ^ (B & C);
				const uint32 T2 = S0 + Majority;
				H = G; G = F; F = E; E = D + T1; D = C; C = B; B = A; A = T1 + T2;
			}
			State[0] += A; State[1] += B; State[2] += C; State[3] += D;
			State[4] += E; State[5] += F; State[6] += G; State[7] += H;
		}

		uint8 Data[64] = {};
		uint32 DataBytes = 0;
		uint64 BitCount = 0;
		uint32 State[8] = {};
	};

	inline void HashLittle16(FMapSha256& Hasher, uint16 Value)
	{
		const uint8 Bytes[] = {
			static_cast<uint8>(Value), static_cast<uint8>(Value >> 8)};
		Hasher.Update(Bytes, UE_ARRAY_COUNT(Bytes));
	}

	inline void HashLittle32(FMapSha256& Hasher, uint32 Value)
	{
		const uint8 Bytes[] = {
			static_cast<uint8>(Value), static_cast<uint8>(Value >> 8),
			static_cast<uint8>(Value >> 16), static_cast<uint8>(Value >> 24)};
		Hasher.Update(Bytes, UE_ARRAY_COUNT(Bytes));
	}

	inline void WriteLittle32(uint8* Target, uint32 Value)
	{
		Target[0] = static_cast<uint8>(Value);
		Target[1] = static_cast<uint8>(Value >> 8);
		Target[2] = static_cast<uint8>(Value >> 16);
		Target[3] = static_cast<uint8>(Value >> 24);
	}

	inline void WriteLittle64(uint8* Target, uint64 Value)
	{
		for (int32 Index = 0; Index < 8; ++Index)
		{
			Target[Index] = static_cast<uint8>(Value >> (Index * 8));
		}
	}

	inline FString FinishHex(FMapSha256& Hasher)
	{
		uint8 Digest[32];
		Hasher.Final(Digest);
		return BytesToHex(Digest, UE_ARRAY_COUNT(Digest)).ToLower();
	}

	template <typename T>
	T ReadValue(const uint8* Data)
	{
		T Value;
		FMemory::Memcpy(&Value, Data, sizeof(T));
		return Value;
	}

	inline bool ReadAt(IFileHandle& File, uint64 Offset, void* Data, int64 Bytes)
	{
		return Bytes >= 0 && File.Seek(Offset) && File.Read(static_cast<uint8*>(Data), Bytes);
	}

	inline bool InflateExact(const uint8* Compressed, int32 CompressedBytes,
		uint8* Raw, int32 RawBytes)
	{
		if (Compressed == nullptr || Raw == nullptr || CompressedBytes <= 0 || RawBytes <= 0)
		{
			return false;
		}
		z_stream Stream{};
		Stream.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(Compressed));
		Stream.avail_in = static_cast<uInt>(CompressedBytes);
		Stream.next_out = reinterpret_cast<Bytef*>(Raw);
		Stream.avail_out = static_cast<uInt>(RawBytes);
		if (inflateInit(&Stream) != Z_OK)
		{
			return false;
		}
		const int Result = inflate(&Stream, Z_FINISH);
		const bool bExact = Result == Z_STREAM_END && Stream.avail_in == 0 &&
			Stream.total_out == static_cast<uLong>(RawBytes);
		const int EndResult = inflateEnd(&Stream);
		return bExact && EndResult == Z_OK;
	}

	inline FString DigestHex(const uint8 Digest[32])
	{
		return BytesToHex(Digest, 32).ToLower();
	}

	inline bool IsMapCancelled(const TAtomic<bool>* CancelRequested)
	{
		return CancelRequested != nullptr && CancelRequested->Load();
	}

	inline bool HashRange(IFileHandle& File, uint64 Offset, uint64 Bytes, FString& Out,
		const TAtomic<bool>* CancelRequested)
	{
		FMapSha256 Hasher;
		TArray<uint8> Buffer;
		Buffer.SetNumUninitialized(1024 * 1024);
		if (!File.Seek(Offset))
		{
			return false;
		}
		uint64 Remaining = Bytes;
		while (Remaining > 0)
		{
			if (IsMapCancelled(CancelRequested))
			{
				return false;
			}
			const int64 Count = static_cast<int64>(FMath::Min<uint64>(Remaining, Buffer.Num()));
			if (!File.Read(Buffer.GetData(), Count))
			{
				return false;
			}
			Hasher.Update(Buffer.GetData(), Count);
			Remaining -= Count;
		}
		uint8 Digest[32];
		Hasher.Final(Digest);
		Out = DigestHex(Digest);
		return true;
	}

	inline bool IsSha256(const FString& Value)
	{
		if (Value.Len() != 64 || Value != Value.ToLower())
		{
			return false;
		}
		for (TCHAR Character : Value)
		{
			if (!FChar::IsHexDigit(Character))
			{
				return false;
			}
		}
		return true;
	}

	inline bool ValidateJsonEnvelope(const uint8* Data, int64 Bytes, FString& Error)
	{
		constexpr int32 MaximumJsonDepth = 32;
		int32 Depth = 0;
		bool bInString = false;
		bool bEscape = false;
		for (int64 Index = 0; Index < Bytes; ++Index)
		{
			const uint8 Byte = Data[Index];
			if (Byte == 0 || Byte > 0x7f)
			{
				Error = TEXT("JSON input is not bounded ASCII text");
				return false;
			}
			if (bInString)
			{
				if (Byte < 0x20)
				{
					Error = TEXT("JSON string contains a control byte");
					return false;
				}
				if (bEscape)
				{
					bEscape = false;
				}
				else if (Byte == '\\')
				{
					bEscape = true;
				}
				else if (Byte == '"')
				{
					bInString = false;
				}
				continue;
			}
			if (Byte == '"')
			{
				bInString = true;
			}
			else if (Byte == '{' || Byte == '[')
			{
				if (++Depth > MaximumJsonDepth)
				{
					Error = TEXT("JSON nesting exceeds the compiled safety bound");
					return false;
				}
			}
			else if (Byte == '}' || Byte == ']')
			{
				if (--Depth < 0)
				{
					Error = TEXT("JSON delimiters are unbalanced");
					return false;
				}
			}
		}
		if (Depth != 0 || bInString || bEscape)
		{
			Error = TEXT("JSON input is incomplete");
			return false;
		}
		return true;
	}

	inline bool ReadJsonFile(const FString& Path, int64 Limit, TSharedPtr<FJsonObject>& Out,
		FString& Error)
	{
		// ADR 0026 identities are installed as loose files beside the packaged
		// game tree. Packaged builds wrap the active platform file with a sandbox
		// that cannot see that sibling install root, so read through the physical
		// platform file just like the pack payload itself.
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformPhysical();
		FFileOpenResult OpenResult = PlatformFile.OpenRead(*Path,
			IPlatformFile::EOpenReadFlags::AllowDelete);
		if (OpenResult.HasError())
		{
			Error = FString::Printf(TEXT("%s is unavailable"), *Path);
			return false;
		}
		TUniquePtr<IFileHandle> File = OpenResult.StealValue();
		const int64 Size = File->Size();
		if (Size < 2 || Size > Limit)
		{
			Error = FString::Printf(TEXT("%s length is outside safety bounds"), *Path);
			return false;
		}
		TArray<uint8> Data;
		Data.SetNumUninitialized(static_cast<int32>(Size));
		if (!File->Seek(0) || !File->Read(Data.GetData(), Data.Num()) ||
			!ValidateJsonEnvelope(Data.GetData(), Data.Num(), Error))
		{
			if (Error.IsEmpty()) Error = FString::Printf(TEXT("%s cannot be read"), *Path);
			return false;
		}
		Data.Add(0);
		const FString Text = UTF8_TO_TCHAR(reinterpret_cast<const char*>(Data.GetData()));
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Out) || !Out.IsValid())
		{
			Error = FString::Printf(TEXT("%s is not valid JSON"), *Path);
			return false;
		}
		return true;
	}

	inline bool ExactNumber(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name, double Expected)
	{
		double Value = 0.0;
		return Object.IsValid() && Object->TryGetNumberField(Name, Value) &&
			FMath::IsFinite(Value) && Value == Expected;
	}

	inline bool ExactString(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name,
		const TCHAR* Expected)
	{
		FString Value;
		return Object.IsValid() && Object->TryGetStringField(Name, Value) && Value == Expected;
	}

	inline FColor BlendColor(const FColor& A, const FColor& B, uint8 Weight)
	{
		const int32 Inverse = 255 - Weight;
		return FColor(
			static_cast<uint8>((A.R * Inverse + B.R * Weight) / 255),
			static_cast<uint8>((A.G * Inverse + B.G * Weight) / 255),
			static_cast<uint8>((A.B * Inverse + B.B * Weight) / 255), 255);
	}

	inline FColor ControlColor(uint8 First, uint8 Second, uint8 BlendWeight,
		uint8 RoadWeight)
	{
		FColor Color = BlendColor(
			First < UE_ARRAY_COUNT(Palette) ? Palette[First] : UnknownColor,
			Second < UE_ARRAY_COUNT(Palette) ? Palette[Second] : UnknownColor,
			BlendWeight);
		return BlendColor(Color, RoadColor,
			static_cast<uint8>((static_cast<int32>(RoadWeight) * 209) / 255));
	}

	inline FColor ControlColorAt(const uint8* Control, int32 PixelX, int32 PixelY)
	{
		const int32 Pixel = PixelY * TilePixels + PixelX;
		const int32 IndexOffset = Pixel * 2;
		const int32 WeightOffset = TilePixels * TilePixels * 2 + Pixel * 2;
		return ControlColor(Control[IndexOffset], Control[IndexOffset + 1],
			Control[WeightOffset], Control[WeightOffset + 1]);
	}

	/** The terrain type of an ACTW terrain word. The word is the raw CellLandblock.Terrain
	 * value: bits 0-1 are the road flag, bits 2-6 the terrain type, bits 11-15 the scenery. */
	inline int32 TerrainType(uint16 Word)
	{
		return (Word >> 2) & 0x1f;
	}

	/** The fallback colour of a terrain type (not a terrain word: see TerrainType). */
	inline FColor TerrainColor(uint16 Type)
	{
		const int32 Index = Type & 0x1f;
		return Index < UE_ARRAY_COUNT(Palette) ? Palette[Index] : UnknownColor;
	}

	/** Averages the detailed colour under each terrain vertex per terrain type; the result is
	 * the palette the coarse tile levels (5-8) draw from. */
	class FCoarsePaletteAccumulator
	{
	public:
		void Add(uint16 TerrainWord, const FColor& Color)
		{
			const int32 Type = TerrainType(TerrainWord);
			Red[Type] += Color.R;
			Green[Type] += Color.G;
			Blue[Type] += Color.B;
			++Samples[Type];
		}

		/** A type with no samples keeps its fallback colour. */
		void Resolve(TStaticArray<FColor, 32>& OutPalette) const
		{
			for (int32 Type = 0; Type < 32; ++Type)
			{
				OutPalette[Type] = Samples[Type] > 0
					? FColor(
						static_cast<uint8>((Red[Type] + Samples[Type] / 2) / Samples[Type]),
						static_cast<uint8>((Green[Type] + Samples[Type] / 2) / Samples[Type]),
						static_cast<uint8>((Blue[Type] + Samples[Type] / 2) / Samples[Type]), 255)
					: TerrainColor(static_cast<uint16>(Type));
			}
		}

	private:
		uint64 Red[32] = {};
		uint64 Green[32] = {};
		uint64 Blue[32] = {};
		uint64 Samples[32] = {};
	};

	inline FColor Shade(FColor Color, float Factor)
	{
		Color.R = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Color.R * Factor), 0, 255));
		Color.G = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Color.G * Factor), 0, 255));
		Color.B = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Color.B * Factor), 0, 255));
		return Color;
	}
}
