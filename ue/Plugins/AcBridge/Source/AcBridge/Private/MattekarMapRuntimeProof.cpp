#include "MattekarMapRuntimeProof.h"
#include "MattekarMapRuntime.h"
#include "MattekarMapRuntimeShared.h"

#include "Misc/Paths.h"

bool RunMattekarMapRuntimeProof(FString& OutResult)
{
	const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("fixtures"), TEXT("map")));
	const FString PackPath = FPaths::Combine(Fixture, TEXT("synthetic.acmap"));
	const FString IdentityPath = FPaths::Combine(Fixture, TEXT("synthetic.identity.json"));
	FString Error;
	bool bUnsupported = false;
	TSharedPtr<FMattekarMapPack, ESPMode::ThreadSafe> Pack = FMattekarMapPack::Load(
		PackPath, IdentityPath, Error, bUnsupported);
	if (!Pack)
	{
		OutResult = FString::Printf(TEXT("FAIL load=%s unsupported=%d"), *Error, bUnsupported ? 1 : 0);
		return false;
	}
	uint64 LegacyPaletteError = 0;
	uint64 DerivedPaletteError = 0;
	int32 RemappedPaletteEntries = 0;
	for (int32 Index = 0; Index < 32; ++Index)
	{
		RemappedPaletteEntries += Pack->CoarsePalette[Index] !=
			MattekarMapRuntimePrivate::TerrainColor(static_cast<uint16>(Index)) ? 1 : 0;
	}
	auto ColorError = [](const FColor& A, const FColor& B)
	{
		return static_cast<uint64>(FMath::Abs(static_cast<int32>(A.R) - B.R) +
			FMath::Abs(static_cast<int32>(A.G) - B.G) +
			FMath::Abs(static_cast<int32>(A.B) - B.B));
	};
	for (const TPair<uint16, FMattekarMapPack::FControlEntry>& Pair : Pack->ControlEntries)
	{
		const FMattekarMapPack::FWorldRecord* World = Pack->WorldRecords.Find(Pair.Key);
		TArray<uint8> Control;
		if (World == nullptr || (Pair.Value.Kind == 1 &&
			!Pack->DecodeControl(Pair.Key, Control, Error, nullptr)))
		{
			OutResult = FString::Printf(TEXT("FAIL coarse palette proof decode=%s"), *Error);
			return false;
		}
		for (int32 X = 0; X < 9; ++X)
		{
			for (int32 Y = 0; Y < 9; ++Y)
			{
				const int32 TerrainIndex = MattekarMapRuntimePrivate::TerrainType(World->Terrain[X * 9 + Y]);
				const FColor Detailed = Pair.Value.Kind == 1
					? MattekarMapRuntimePrivate::ControlColorAt(Control.GetData(),
						(X * (MattekarMapRuntimePrivate::TilePixels - 1) + 4) / 8,
						(Y * (MattekarMapRuntimePrivate::TilePixels - 1) + 4) / 8)
					: MattekarMapRuntimePrivate::ControlColor(Pair.Value.Uniform[0], Pair.Value.Uniform[1],
						Pair.Value.Uniform[2], Pair.Value.Uniform[3]);
				LegacyPaletteError += ColorError(Detailed,
					MattekarMapRuntimePrivate::TerrainColor(static_cast<uint16>(TerrainIndex)));
				DerivedPaletteError += ColorError(Detailed, Pack->CoarsePalette[TerrainIndex]);
			}
		}
	}
	if (RemappedPaletteEntries == 0 || DerivedPaletteError >= LegacyPaletteError)
	{
		OutResult = FString::Printf(
			TEXT("FAIL coarse palette did not reduce transition error remapped=%d legacy=%llu derived=%llu"),
			RemappedPaletteEntries, static_cast<unsigned long long>(LegacyPaletteError),
			static_cast<unsigned long long>(DerivedPaletteError));
		return false;
	}
	uint32 CombinedCrc = 0;
	int32 RenderedTiles = 0;
	for (int32 Level = 0; Level <= 8; ++Level)
	{
		const int32 Span = 1 << Level;
		const int32 Count = 256 / Span;
		if (Count * Span != 256)
		{
			OutResult = FString::Printf(TEXT("FAIL hierarchy level=%d span=%d count=%d"),
				Level, Span, Count);
			return false;
		}
		const FMattekarMapTileKey Keys[] = {{Level, 0, 0}, {Level, Count - 1, Count - 1}};
		for (const FMattekarMapTileKey& Key : Keys)
		{
			TArray<FColor> Pixels;
			if (!Pack->RenderTile(Key, Pixels, Error) || Pixels.Num() != 128 * 128)
			{
				OutResult = FString::Printf(TEXT("FAIL level=%d x=%d y=%d error=%s pixels=%d"),
					Level, Key.X, Key.Y, *Error, Pixels.Num());
				return false;
			}
			CombinedCrc = FCrc::MemCrc32(Pixels.GetData(), Pixels.Num() * sizeof(FColor), CombinedCrc);
			++RenderedTiles;
		}
	}
	TArray<FColor> RootPixels;
	TArray<FColor> LevelSevenPixels;
	TArray<FColor> LevelOnePixels;
	if (!Pack->RenderTile({8, 0, 0}, RootPixels, Error) ||
		!Pack->RenderTile({7, 0, 0}, LevelSevenPixels, Error) ||
		!Pack->RenderTile({1, 0, 0}, LevelOnePixels, Error))
	{
		OutResult = FString::Printf(TEXT("FAIL overview coverage render error=%s"), *Error);
		return false;
	}
	int32 LevelOneTerrainPixels = 0;
	TSet<uint32> LevelOneColors;
	for (const FColor& Pixel : LevelOnePixels)
	{
		LevelOneTerrainPixels += Pixel != MattekarMapRuntimePrivate::Palette[20] ? 1 : 0;
		LevelOneColors.Add(Pixel.DWColor());
	}
	if (LevelOneTerrainPixels < MattekarMapRuntimePrivate::TilePixels * MattekarMapRuntimePrivate::TilePixels / 4 || LevelOneColors.Num() < 8)
	{
		OutResult = FString::Printf(
			TEXT("FAIL level-one fractional footprints collapsed terrain to %d pixels/%d colors"),
			LevelOneTerrainPixels, LevelOneColors.Num());
		return false;
	}
	auto AverageFour = [](const FColor& A, const FColor& B, const FColor& C, const FColor& D)
	{
		return FColor(
			static_cast<uint8>((static_cast<int32>(A.R) + B.R + C.R + D.R + 2) / 4),
			static_cast<uint8>((static_cast<int32>(A.G) + B.G + C.G + D.G + 2) / 4),
			static_cast<uint8>((static_cast<int32>(A.B) + B.B + C.B + D.B + 2) / 4), 255);
	};
	const FColor ExpectedOverviewCorner = AverageFour(
		LevelSevenPixels[127 * MattekarMapRuntimePrivate::TilePixels], LevelSevenPixels[126 * MattekarMapRuntimePrivate::TilePixels],
		LevelSevenPixels[127 * MattekarMapRuntimePrivate::TilePixels + 1], LevelSevenPixels[126 * MattekarMapRuntimePrivate::TilePixels + 1]);
	if (RootPixels[127 * MattekarMapRuntimePrivate::TilePixels] != ExpectedOverviewCorner)
	{
		OutResult = TEXT("FAIL overview pixel did not aggregate its complete 2x2 landblock footprint");
		return false;
	}
	double LeftSeam = 0.0;
	double RightSeam = 0.0;
	double DownSeam = 0.0;
	double UpSeam = 0.0;
	constexpr double SeamEpsilon = 1.0e-6;
	if (!Pack->TrySampleWorldHeight(1.0 - SeamEpsilon, 0.5, LeftSeam) ||
		!Pack->TrySampleWorldHeight(1.0 + SeamEpsilon, 0.5, RightSeam) ||
		!Pack->TrySampleWorldHeight(0.5, 1.0 - SeamEpsilon, DownSeam) ||
		!Pack->TrySampleWorldHeight(0.5, 1.0 + SeamEpsilon, UpSeam) ||
		FMath::Abs(LeftSeam - RightSeam) > 0.001 || FMath::Abs(DownSeam - UpSeam) > 0.001)
	{
		OutResult = TEXT("FAIL detailed height sampling is discontinuous across a landblock boundary");
		return false;
	}
	for (const FMattekarMapTileKey& Key : {
		FMattekarMapTileKey{0, 0, 1}, FMattekarMapTileKey{0, 1, 1}})
	{
		TArray<FColor> Pixels;
		if (!Pack->RenderTile(Key, Pixels, Error) || Pixels.Num() != 128 * 128)
		{
			OutResult = FString::Printf(TEXT("FAIL compressed/detail x=%d y=%d error=%s pixels=%d"),
				Key.X, Key.Y, *Error, Pixels.Num());
			return false;
		}
		const bool bHasTerrain = Pixels.ContainsByPredicate([](const FColor& Pixel)
		{
			return Pixel != MattekarMapRuntimePrivate::Palette[20];
		});
		const bool bHasBuilding = Pixels.Contains(MattekarMapRuntimePrivate::BuildingFill) || Pixels.Contains(MattekarMapRuntimePrivate::BuildingOutline);
		if (!bHasTerrain || (Key.X == 1 && Key.Y == 1 && !bHasBuilding))
		{
			OutResult = FString::Printf(TEXT("FAIL detail content x=%d y=%d terrain=%d building=%d"),
				Key.X, Key.Y, bHasTerrain ? 1 : 0, bHasBuilding ? 1 : 0);
			return false;
		}
		CombinedCrc = FCrc::MemCrc32(Pixels.GetData(), Pixels.Num() * sizeof(FColor), CombinedCrc);
		++RenderedTiles;
	}
	TArray<FColor> InvalidPixels;
	if (Pack->RenderTile({8, 1, 0}, InvalidPixels, Error) || Error.IsEmpty())
	{
		OutResult = TEXT("FAIL out-of-world tile did not fail closed");
		return false;
	}
	TAtomic<bool> Cancelled{true};
	Error.Reset();
	if (Pack->RenderTile({8, 0, 0}, InvalidPixels, Error, &Cancelled) ||
		!Error.Contains(TEXT("cancelled")))
	{
		OutResult = TEXT("FAIL cancelled tile did not stop");
		return false;
	}
	Error.Reset();
	bUnsupported = false;
	if (FMattekarMapPack::Load(PackPath, IdentityPath, Error, bUnsupported, &Cancelled).IsValid() ||
		!Error.Contains(TEXT("cancelled")))
	{
		OutResult = TEXT("FAIL cancelled load did not stop");
		return false;
	}

	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *PackPath) || Bytes.Num() <= 96)
	{
		OutResult = TEXT("FAIL fixture bytes unavailable for truncation proof");
		return false;
	}
	const FString TempDir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MapP2Proof"));
	IFileManager::Get().MakeDirectory(*TempDir, true);
	auto RejectsPair = [&Error, &bUnsupported](const FString& CandidatePack,
		const FString& CandidateIdentity)
	{
		Error.Reset();
		bUnsupported = false;
		return !FMattekarMapPack::Load(CandidatePack, CandidateIdentity, Error, bUnsupported).IsValid() &&
			!bUnsupported && !Error.IsEmpty() && Error.Len() <= 1024;
	};
	auto SaveRejectedPack = [&OutResult, &IdentityPath, &RejectsPair](
		const TArray<uint8>& Candidate, const FString& Path, const TCHAR* Label)
	{
		if (!FFileHelper::SaveArrayToFile(Candidate, *Path))
		{
			OutResult = FString::Printf(TEXT("FAIL %s fixture could not be written"), Label);
			return false;
		}
		const bool bRejected = RejectsPair(Path, IdentityPath);
		IFileManager::Get().Delete(*Path, false, true, true);
		if (!bRejected)
		{
			OutResult = FString::Printf(TEXT("FAIL %s pack did not fail closed"), Label);
		}
		return bRejected;
	};

	TArray<uint8> Candidate = Bytes;
	Candidate.SetNum(96);
	if (!SaveRejectedPack(Candidate, FPaths::Combine(TempDir, TEXT("truncated.acmap")),
		TEXT("truncated")))
	{
		return false;
	}
	Candidate = Bytes;
	Candidate.Last() ^= 0x5a;
	if (!SaveRejectedPack(Candidate, FPaths::Combine(TempDir, TEXT("corrupt.acmap")),
		TEXT("corrupt")))
	{
		return false;
	}

	const FString BadIdentityPath = FPaths::Combine(TempDir, TEXT("bad.identity.json"));
	if (!FFileHelper::SaveStringToFile(TEXT("{}\n"), *BadIdentityPath,
		FFileHelper::EEncodingOptions::ForceAnsi) || !RejectsPair(PackPath, BadIdentityPath))
	{
		IFileManager::Get().Delete(*BadIdentityPath, false, true, true);
		OutResult = TEXT("FAIL malformed identity did not fail closed");
		return false;
	}
	IFileManager::Get().Delete(*BadIdentityPath, false, true, true);
	FString DeepIdentity;
	for (int32 Index = 0; Index < 40; ++Index) DeepIdentity += TEXT("[");
	for (int32 Index = 0; Index < 40; ++Index) DeepIdentity += TEXT("]");
	if (!FFileHelper::SaveStringToFile(DeepIdentity, *BadIdentityPath,
		FFileHelper::EEncodingOptions::ForceAnsi) || !RejectsPair(PackPath, BadIdentityPath))
	{
		IFileManager::Get().Delete(*BadIdentityPath, false, true, true);
		OutResult = TEXT("FAIL deeply nested identity did not fail closed");
		return false;
	}
	IFileManager::Get().Delete(*BadIdentityPath, false, true, true);

	const uint32 OriginalManifestBytes = MattekarMapRuntimePrivate::ReadValue<uint32>(Bytes.GetData() + 12);
	Candidate = Bytes;
	Candidate[MattekarMapRuntimePrivate::MapHeaderBytes] = 0;
	MattekarMapRuntimePrivate::FMapSha256 NulManifestHasher;
	NulManifestHasher.Update(Candidate.GetData() + MattekarMapRuntimePrivate::MapHeaderBytes, OriginalManifestBytes);
	uint8 NulManifestDigest[32];
	NulManifestHasher.Final(NulManifestDigest);
	FMemory::Memcpy(Candidate.GetData() + 32, NulManifestDigest, 32);
	if (!SaveRejectedPack(Candidate, FPaths::Combine(TempDir, TEXT("nul-manifest.acmap")),
		TEXT("NUL-manifest")))
	{
		return false;
	}

	TArray<uint8> ManifestTextBytes;
	ManifestTextBytes.Append(Bytes.GetData() + MattekarMapRuntimePrivate::MapHeaderBytes, OriginalManifestBytes);
	ManifestTextBytes.Add(0);
	FString HugeManifest = UTF8_TO_TCHAR(
		reinterpret_cast<const char*>(ManifestTextBytes.GetData()));
	if (HugeManifest.ReplaceInline(TEXT("\"relative_offset\":0"),
		TEXT("\"relative_offset\":1e309"), ESearchCase::CaseSensitive) != 1)
	{
		OutResult = TEXT("FAIL oversized-number fixture could not be constructed");
		return false;
	}
	FTCHARToUTF8 HugeUtf8(*HugeManifest);
	const uint32 HugeManifestBytes = static_cast<uint32>(HugeUtf8.Length());
	Candidate.SetNumUninitialized(MattekarMapRuntimePrivate::MapHeaderBytes + HugeManifestBytes +
		(Bytes.Num() - MattekarMapRuntimePrivate::MapHeaderBytes - OriginalManifestBytes));
	FMemory::Memcpy(Candidate.GetData(), Bytes.GetData(), MattekarMapRuntimePrivate::MapHeaderBytes);
	FMemory::Memcpy(Candidate.GetData() + MattekarMapRuntimePrivate::MapHeaderBytes, HugeUtf8.Get(), HugeManifestBytes);
	FMemory::Memcpy(Candidate.GetData() + MattekarMapRuntimePrivate::MapHeaderBytes + HugeManifestBytes,
		Bytes.GetData() + MattekarMapRuntimePrivate::MapHeaderBytes + OriginalManifestBytes,
		Bytes.Num() - MattekarMapRuntimePrivate::MapHeaderBytes - OriginalManifestBytes);
	MattekarMapRuntimePrivate::WriteLittle32(Candidate.GetData() + 12, HugeManifestBytes);
	MattekarMapRuntimePrivate::WriteLittle64(Candidate.GetData() + 24, Candidate.Num());
	MattekarMapRuntimePrivate::FMapSha256 HugeManifestHasher;
	HugeManifestHasher.Update(Candidate.GetData() + MattekarMapRuntimePrivate::MapHeaderBytes, HugeManifestBytes);
	uint8 HugeManifestDigest[32];
	HugeManifestHasher.Final(HugeManifestDigest);
	FMemory::Memcpy(Candidate.GetData() + 32, HugeManifestDigest, 32);
	if (!SaveRejectedPack(Candidate, FPaths::Combine(TempDir, TEXT("huge-number.acmap")),
		TEXT("oversized-number")))
	{
		return false;
	}

	TArray<uint8> Raw;
	Raw.Init(0, MattekarMapRuntimePrivate::ControlBytes);
	uLongf CompressedCapacity = compressBound(static_cast<uLong>(Raw.Num()));
	TArray<uint8> Compressed;
	Compressed.SetNumUninitialized(static_cast<int32>(CompressedCapacity));
	if (compress2(Compressed.GetData(), &CompressedCapacity, Raw.GetData(),
		static_cast<uLong>(Raw.Num()),
		Z_BEST_COMPRESSION) != Z_OK)
	{
		OutResult = TEXT("FAIL exact-zlib fixture could not be constructed");
		return false;
	}
	Compressed.SetNum(static_cast<int32>(CompressedCapacity));
	TArray<uint8> Inflated;
	Inflated.SetNumUninitialized(MattekarMapRuntimePrivate::ControlBytes);
	if (!MattekarMapRuntimePrivate::InflateExact(Compressed.GetData(), Compressed.Num(), Inflated.GetData(), Inflated.Num()))
	{
		OutResult = TEXT("FAIL valid zlib fixture did not inflate");
		return false;
	}
	Compressed.Add(0);
	if (MattekarMapRuntimePrivate::InflateExact(Compressed.GetData(), Compressed.Num(), Inflated.GetData(), Inflated.Num()))
	{
		OutResult = TEXT("FAIL trailing zlib bytes were accepted");
		return false;
	}
	// The fixture's tiles as the renderer draws them, its buildings included: a change to the look (the smoothed terrain,
	// its shading and contours, the building outlines, the terrain palette, the inked coastline) or to the fixture moves
	// it on purpose.
	constexpr uint32 ExpectedFixtureCrc = 0xf6830287u;
	if (CombinedCrc != ExpectedFixtureCrc)
	{
		OutResult = FString::Printf(TEXT("FAIL renderer CRC expected=%08x actual=%08x"),
			ExpectedFixtureCrc, CombinedCrc);
		return false;
	}

	OutResult = FString::Printf(
		TEXT("PASS format=%d landblocks=%d zooms=9 tiles=%d invalid_cases=10 pixels_per_tile=16384 overview_coverage=4 height_seams=2 palette_remaps=%d crc=%08x"),
		Pack->GetFormat(), Pack->GetLandblockCount(), RenderedTiles,
		RemappedPaletteEntries, CombinedCrc);
	return true;
}
