#include "AcBakedTerrainReader.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcBridgeLog.h"
#include "Util/AcManifest.h"

#include "Dom/JsonObject.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

void FAcBakedTerrainReader::LoadTerrainWorld(UAcWorldStreamer& Streamer)
{
	ControlPrefetch.Reset();
	const FString Dir = FPaths::GetPath(AcUtil::AcLooseArtifactPath(TEXT("terrain_world.bin")));
	const FString WorldPath = Dir / TEXT("terrain_world.bin");
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *WorldPath))
	{
		UE_LOG(LogAcWorldStream, Log, TEXT("no terrain_world.bin at %s; runtime terrain off (run datpipe export-terrain-world)"), *WorldPath);
		return;
	}

	int64 P = 0;
	const int64 N = Bytes.Num();
	auto Need = [&](int64 Count) { return P + Count <= N; };
	auto Rd = [&](void* Out, int64 Count) { FMemory::Memcpy(Out, Bytes.GetData() + P, Count); P += Count; };
	// Fixed header is 22 bytes: magic(4)+version(4)+vertexDim(2)+cellSizeM(4)+count(4)+heightTableLen(4).
	if (!Need(22) || FMemory::Memcmp(Bytes.GetData(), "ACTW", 4) != 0)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("terrain_world.bin: bad magic/too short")); return;
	}
	P = 4;
	uint32 Version = 0; Rd(&Version, 4);
	uint16 VDim = 0;    Rd(&VDim, 2);
	float CellM = 0.f;  Rd(&CellM, 4);
	uint32 Count = 0;   Rd(&Count, 4);
	uint32 TableLen = 0; Rd(&TableLen, 4);
	if (Version != 1 || VDim == 0)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("terrain_world.bin: unsupported version %u / vertexDim %u"), Version, VDim); return;
	}
	Streamer.State().WorldVertexDim = VDim;
	Streamer.State().WorldCellSizeM = CellM;
	Streamer.State().WorldTerrainDeclaredCount = static_cast<int32>(Count);
	// Bounds-check BEFORE allocating, so a corrupt TableLen fails clean instead of attempting a huge alloc.
	if (!Need(static_cast<int64>(TableLen) * 4)) { UE_LOG(LogAcWorldStream, Warning, TEXT("terrain_world.bin truncated (table)")); return; }
	Streamer.State().WorldHeightTable.SetNumUninitialized(TableLen);
	Rd(Streamer.State().WorldHeightTable.GetData(), static_cast<int64>(TableLen) * 4);

	const int32 Verts = VDim * VDim;
	const int64 RecSize = 2 + Verts + Verts * 2;
	Streamer.State().WorldTerrain.Reserve(Count);
	++Streamer.State().TerrainSourceRevision;
	WorldControlIndex.Reserve(Count);
	for (uint32 i = 0; i < Count; ++i)
	{
		if (!Need(RecSize)) { UE_LOG(LogAcWorldStream, Warning, TEXT("terrain_world.bin truncated at record %u/%u"), i, Count); break; }
		const uint8 X = Bytes[P++], Y = Bytes[P++];
		const uint32 Word = (static_cast<uint32>(X) << 8) | Y;
		FAcLandblockTerrain T;
		T.Height.SetNumUninitialized(Verts); Rd(T.Height.GetData(), Verts);
		T.Terrain.SetNumUninitialized(Verts); Rd(T.Terrain.GetData(), Verts * 2);
		WorldControlIndex.Add(Word, static_cast<int32>(i));  // same sorted order as the control blob
		Streamer.State().WorldTerrain.Add(Word, MoveTemp(T));
	}

	// Control blob: read only the 14-byte header to learn the resolution; the body is read per
	// landblock. The handle is kept open for the domain's lifetime (closed in Deinitialize)
	// and seeked per spawn -- re-opening per landblock was ~225 open/close syscall pairs per
	// region crossing (Opus review, PR #64).
	WorldControlPath = Dir / TEXT("terrain_control.bin");
	IPlatformFile& Pf = FPlatformFileManager::Get().GetPlatformFile();
	// bAllowWrite=true only adds FILE_SHARE_WRITE to this READ handle, so an import copying a
	// regenerated blob while PIE runs doesn't hit a sharing violation. (The subsystem exists
	// only in Game/PIE worlds -- an idle editor never holds this handle at all.)
	TUniquePtr<IFileHandle> Fh(Pf.OpenRead(*WorldControlPath, /*bAllowWrite*/ true));
	if (Fh)
	{
		uint8 H[14];
		uint32 Ver = 0;
		if (Fh->Read(H, 14) && FMemory::Memcmp(H, "ACTC", 4) == 0 &&
			(FMemory::Memcpy(&Ver, H + 4, 4), Ver == 1 || Ver == 2 || Ver == 3))
		{
			uint16 Res = 0; FMemory::Memcpy(&Res, H + 8, 2); // magic(4)+ver(4) then res u16
			WorldControlRes = Res;
			// v1: RGBA planes (4 B/texel, B/A constant); v2: RG planes (2 B/texel) -- half the blob,
			// same data (the splat material samples only .R/.G). v3: RG planes behind a per-landblock
			// index with uniform-block and zlib-compressed records. See TerrainWorld.cs.
			WorldControlBytesPerTexel = (Ver >= 2) ? 2 : 4;
			if (Ver == 3)
			{
				WorldControlRecordSize = 0;   // records are indexed, not fixed-stride
				uint32 IdxCount = 0; FMemory::Memcpy(&IdxCount, H + 10, 4);
				TArray<uint8> Index;
				Index.SetNumUninitialized(static_cast<int64>(IdxCount) * 20);
				if (Fh->Read(Index.GetData(), Index.Num()))
				{
					WorldControlV3.Reserve(IdxCount);
					for (uint32 i = 0; i < IdxCount; ++i)
					{
						const uint8* E = Index.GetData() + static_cast<int64>(i) * 20;
						uint16 Word = 0; FMemory::Memcpy(&Word, E, 2);
						FAcControlV3Entry Entry;
						Entry.Kind = E[2];
						FMemory::Memcpy(Entry.Uniform, E + 4, 4);
						FMemory::Memcpy(&Entry.CompLen, E + 8, 4);
						FMemory::Memcpy(&Entry.Offset, E + 12, 8);
						WorldControlV3.Add(Word, Entry);
					}
					WorldControlFile = MoveTemp(Fh);
				}
				else
				{
					WorldControlRes = 0;
					UE_LOG(LogAcWorldStream, Warning, TEXT("terrain_control.bin: v3 index truncated; terrain will render untextured"));
				}
			}
			else
			{
				WorldControlRecordSize = 2 + static_cast<int64>(Res) * Res * WorldControlBytesPerTexel * 2;
				WorldControlFile = MoveTemp(Fh); // keep open; per-spawn reads just seek
			}
		}
		else
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("terrain_control.bin: bad/absent header or unknown version; terrain will render untextured"));
		}
	}
	UE_LOG(LogAcWorldStream, Log, TEXT("loaded terrain world: %d landblocks, vdim=%d cell=%.0fm; control res=%d (%s)"),
		Streamer.State().WorldTerrain.Num(), Streamer.State().WorldVertexDim, Streamer.State().WorldCellSizeM, WorldControlRes,
		WorldControlRes > 0 ? TEXT("ok") : TEXT("MISSING"));
}

void FAcBakedTerrainReader::LoadTerrainCutMask()
{
	const FString Path = AcUtil::AcLooseArtifactPath(TEXT("landblock_terrain_cut.bin"));
	IPlatformFile& PF = FPlatformFileManager::Get().GetPlatformFile();
	TUniquePtr<IFileHandle> File(PF.OpenRead(*Path, /*bAllowWrite*/ true));
	if (!File)
	{
		UE_LOG(LogAcWorldStream, Log, TEXT("no landblock_terrain_cut.bin; terrain cutout off (buildings on full terrain)"));
		return;
	}
	uint8 Hdr[12];
	if (!File->Read(Hdr, 12) || FMemory::Memcmp(Hdr, "ACTX", 4) != 0)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("landblock_terrain_cut.bin: bad magic/too short")); return;
	}
	uint32 Version = 0, Count = 0;
	FMemory::Memcpy(&Version, Hdr + 4, 4);
	FMemory::Memcpy(&Count, Hdr + 8, 4);
	if (Version != 5)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("landblock_terrain_cut.bin: unsupported version %u (want 5) -- re-export with datpipe"), Version); return;
	}
	TArray<uint8> Table;
	Table.SetNumUninitialized(static_cast<int32>(Count) * 18);
	if (Count > 0 && !File->Read(Table.GetData(), Table.Num()))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("landblock_terrain_cut.bin: truncated offset table")); return;
	}
	TerrainCutIndex.Reserve(Count);
	const uint8* P = Table.GetData();
	for (uint32 i = 0; i < Count; ++i, P += 18)
	{
		uint16 Word = 0; uint32 CompLen = 0, UncompLen = 0; uint64 Offset = 0;
		FMemory::Memcpy(&Word, P, 2);
		FMemory::Memcpy(&CompLen, P + 2, 4);
		FMemory::Memcpy(&UncompLen, P + 6, 4);
		FMemory::Memcpy(&Offset, P + 10, 8);
		TerrainCutIndex.Add(Word, { static_cast<int64>(Offset), CompLen, UncompLen });
	}
	TerrainCutFile = MoveTemp(File);
	UE_LOG(LogAcWorldStream, Log, TEXT("terrain cutout: %d landblocks indexed (clipped terrain streamed per block)"),
		TerrainCutIndex.Num());
}

bool FAcBakedTerrainReader::ReadControlPlanes(uint32 Word, TArray<uint8>& IdxPlane, TArray<uint8>& WtPlane)
{
	FAcControlReadScratch Scratch;
	return ReadControlPlanes(Word, IdxPlane, WtPlane, Scratch);
}

bool FAcBakedTerrainReader::ReadControlPlanes(uint32 Word, TArray<uint8>& IdxPlane, TArray<uint8>& WtPlane,
	FAcControlReadScratch& Scratch)
{
	const int64 Plane = static_cast<int64>(WorldControlRes) * WorldControlRes * WorldControlBytesPerTexel;
	if (WorldControlRes <= 0 || !WorldControlFile)
	{
		return false;
	}
	if (WorldControlV3.Num() > 0)
	{
		const FAcControlV3Entry* E = WorldControlV3.Find(Word);
		if (!E) { return false; }
		if (E->Kind == 0)
		{
			// Uniform: expand the four constant bytes to full planes (v3 is always 2 B/texel RG).
			IdxPlane.SetNumUninitialized(Plane, EAllowShrinking::No);
			WtPlane.SetNumUninitialized(Plane, EAllowShrinking::No);
			for (int64 i = 0; i < Plane; i += 2)
			{
				IdxPlane[i] = E->Uniform[0]; IdxPlane[i + 1] = E->Uniform[1];
				WtPlane[i] = E->Uniform[2]; WtPlane[i + 1] = E->Uniform[3];
			}
			return true;
		}
		if (E->Kind != 1 || E->CompLen == 0) { return false; }
		Scratch.Comp.SetNumUninitialized(E->CompLen, EAllowShrinking::No);
		Scratch.Raw.SetNumUninitialized(Plane * 2, EAllowShrinking::No);
		bool bRead = false;
		{
			FScopeLock Lock(&ControlFileLock);
			bRead = WorldControlFile->Seek(E->Offset) && WorldControlFile->Read(Scratch.Comp.GetData(), Scratch.Comp.Num());
		}
		if (!bRead ||
			!FCompression::UncompressMemory(NAME_Zlib, Scratch.Raw.GetData(), Scratch.Raw.Num(),
				Scratch.Comp.GetData(), Scratch.Comp.Num()))
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("terrain_control.bin: v3 record 0x%04X read/inflate failed"), Word);
			return false;
		}
		IdxPlane.SetNumUninitialized(Plane, EAllowShrinking::No);
		WtPlane.SetNumUninitialized(Plane, EAllowShrinking::No);
		FMemory::Memcpy(IdxPlane.GetData(), Scratch.Raw.GetData(), Plane);
		FMemory::Memcpy(WtPlane.GetData(), Scratch.Raw.GetData() + Plane, Plane);
		return true;
	}
	const int32* Index = WorldControlIndex.Find(Word);
	if (!Index || WorldControlRecordSize <= 0) { return false; }
	Scratch.Raw.SetNumUninitialized(WorldControlRecordSize, EAllowShrinking::No);
	{
		FScopeLock Lock(&ControlFileLock);
		if (!WorldControlFile->Seek(WorldControlDataStart + static_cast<int64>(*Index) * WorldControlRecordSize) ||
			!WorldControlFile->Read(Scratch.Raw.GetData(), WorldControlRecordSize))
		{
			return false;
		}
	}
	IdxPlane.SetNumUninitialized(Plane, EAllowShrinking::No);
	WtPlane.SetNumUninitialized(Plane, EAllowShrinking::No);
	FMemory::Memcpy(IdxPlane.GetData(), Scratch.Raw.GetData() + 2, Plane);
	FMemory::Memcpy(WtPlane.GetData(), Scratch.Raw.GetData() + 2 + Plane, Plane);
	return true;
}

bool FAcBakedTerrainReader::ReadTerrainCutPlan(uint32 LandblockWord, TArray<float>& OutMetres)
{
	OutMetres.Reset();
	const FAcTerrainCutEntry* CutEntry = TerrainCutFile ? TerrainCutIndex.Find(LandblockWord) : nullptr;
	if (!CutEntry || CutEntry->CompLen == 0 || CutEntry->UncompLen < 4)
	{
		return false;
	}
	TArray<uint8> Comp; Comp.SetNumUninitialized(CutEntry->CompLen);
	TArray<uint8> Raw; Raw.SetNumUninitialized(CutEntry->UncompLen);
	TerrainCutFile->Seek(CutEntry->Offset);
	if (!TerrainCutFile->Read(Comp.GetData(), Comp.Num()) ||
		!FCompression::UncompressMemory(NAME_Zlib, Raw.GetData(), Raw.Num(), Comp.GetData(), Comp.Num()))
	{
		return false;
	}
	uint32 FloatCount = 0; FMemory::Memcpy(&FloatCount, Raw.GetData(), 4);
	// >= one triangle, a whole number of triangles (6 floats each), and within the buffer.
	if (FloatCount < 6 || FloatCount % 6 != 0 || 4 + FloatCount * 4u > static_cast<uint32>(Raw.Num()))
	{
		return false;
	}
	OutMetres.SetNumUninitialized(static_cast<int32>(FloatCount));
	FMemory::Memcpy(OutMetres.GetData(), Raw.GetData() + 4, FloatCount * sizeof(float));
	return true;
}

void FAcBakedTerrainReader::LoadCoverageWorld()
{
	const FString Dir = FPaths::GetPath(
		AcUtil::AcLooseArtifactPath(TEXT("landblock_coverage.bin")));
	WorldCoveragePath = Dir / TEXT("landblock_coverage.bin");
	bCoverageWorldValid = false;
	WorldCoverageRes = 0;
	WorldCoverageV3.Reset();

	FString ManifestText;
	TSharedPtr<FJsonObject> Manifest;
	const FString ManifestPath = Dir / TEXT("landblock_coverage.json");
	if (!FFileHelper::LoadFileToString(ManifestText, *ManifestPath) ||
		!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ManifestText), Manifest) || !Manifest)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("coverage manifest missing/corrupt; weather surface response fails dry"));
		return;
	}
	double ManifestVersion = 0.0;
	double ManifestBytes = -1.0;
	bool bFullWorld = false;
	FString ManifestSha1;
	FString ManifestHeightAggregation;
	FString ManifestHeightQuantization;
	if (!Manifest->TryGetNumberField(TEXT("accv_version"), ManifestVersion) || ManifestVersion != 3.0 ||
		!Manifest->TryGetBoolField(TEXT("full_world_scan"), bFullWorld) || !bFullWorld ||
		!Manifest->TryGetStringField(TEXT("heightAggregation"), ManifestHeightAggregation) ||
		ManifestHeightAggregation != TEXT("minimum finite supersample per coarse texel") ||
		!Manifest->TryGetStringField(TEXT("heightQuantization"), ManifestHeightQuantization) ||
		ManifestHeightQuantization != TEXT("floor conservative") ||
		!Manifest->TryGetNumberField(TEXT("bytes"), ManifestBytes) ||
		!Manifest->TryGetStringField(TEXT("landblock_coverage_sha1"), ManifestSha1))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("coverage manifest is not a complete ACCV v3 export; weather surface response fails dry"));
		return;
	}
	TArray<uint8> Blob;
	if (!FFileHelper::LoadFileToArray(Blob, *WorldCoveragePath) ||
		static_cast<double>(Blob.Num()) != ManifestBytes ||
		!FSHA1::HashBuffer(Blob.GetData(), Blob.Num()).ToString().Equals(ManifestSha1, ESearchCase::IgnoreCase))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("coverage blob size/hash mismatch; weather surface response fails dry"));
		return;
	}
	IPlatformFile& Pf = FPlatformFileManager::Get().GetPlatformFile();
	TUniquePtr<IFileHandle> Fh(Pf.OpenRead(*WorldCoveragePath, /*bAllowWrite*/ true));
	if (!Fh)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("coverage blob cannot be opened; weather surface response fails dry"));
		return;
	}
	uint8 H[14];
	uint32 Ver = 0;
	if (!(Fh->Read(H, 14) && FMemory::Memcmp(H, "ACCV", 4) == 0 &&
	      (FMemory::Memcpy(&Ver, H + 4, 4), Ver == 3)))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("coverage blob is not ACCV v3; weather surface response fails dry"));
		return;
	}
	uint16 Res = 0; FMemory::Memcpy(&Res, H + 8, 2);   // magic(4)+ver(4) then res u16
	uint32 IdxCount = 0; FMemory::Memcpy(&IdxCount, H + 10, 4);
	if (Res == 0 || Res > 4096 || IdxCount > 65536 ||
		14 + static_cast<int64>(IdxCount) * 28 > Blob.Num())
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("coverage v3 header is out of bounds; weather surface response fails dry"));
		return;
	}
	WorldCoverageRes = Res;
	constexpr int32 EntryBytes = 28;
	TArray<uint8> Index;
	Index.SetNumUninitialized(static_cast<int64>(IdxCount) * EntryBytes);
	if (!Fh->Read(Index.GetData(), Index.Num()))
	{
		WorldCoverageRes = 0;
		UE_LOG(LogAcWorldStream, Warning, TEXT("coverage v3 index truncated; weather surface response fails dry"));
		return;
	}
	WorldCoverageV3.Reserve(IdxCount);
	for (uint32 i = 0; i < IdxCount; ++i)
	{
		const uint8* E = Index.GetData() + static_cast<int64>(i) * EntryBytes;
		uint16 Word = 0; FMemory::Memcpy(&Word, E, 2);
		FAcCoverageEntry Entry;
		Entry.Kind = E[2];
		FMemory::Memcpy(Entry.Uniform, E + 4, 4);
		FMemory::Memcpy(&Entry.CompLen, E + 8, 4);
		FMemory::Memcpy(&Entry.Offset, E + 12, 8);
		FMemory::Memcpy(&Entry.RoofBaseM, E + 20, 4);
		FMemory::Memcpy(&Entry.RoofRangeM, E + 24, 4);
		Entry.RoofRangeM = FMath::Max(Entry.RoofRangeM, 0.1f);
		Entry.bHasHeight = true;
		const int64 PayloadStart = 14 + static_cast<int64>(IdxCount) * 28;
		const bool bPayloadValid = Entry.Kind == 0 ||
			(Entry.Kind == 1 && Entry.CompLen > 0 && Entry.CompLen <= static_cast<uint32>(Blob.Num()) &&
			 Entry.Offset >= PayloadStart && Entry.Offset <= static_cast<int64>(Blob.Num() - Entry.CompLen));
		if (!bPayloadValid || WorldCoverageV3.Contains(Word))
		{
			WorldCoverageRes = 0;
			WorldCoverageV3.Reset();
			UE_LOG(LogAcWorldStream, Warning, TEXT("coverage v3 index has invalid/duplicate record; weather surface response fails dry"));
			return;
		}
		WorldCoverageV3.Add(Word, Entry);
	}
	WorldCoverageFile = MoveTemp(Fh);
	bCoverageWorldValid = true;
	UE_LOG(LogAcWorldStream, Log, TEXT("loaded complete coverage v3: %d roofed landblocks, res=%d"),
		WorldCoverageV3.Num(), WorldCoverageRes);
}

bool FAcBakedTerrainReader::ReadCoveragePlane(uint32 Word, TArray<uint8>& Plane)
{
	if (!bCoverageWorldValid || WorldCoverageRes <= 0 || !WorldCoverageFile)
	{
		return false;
	}
	const FAcCoverageEntry* E = WorldCoverageV3.Find(Word);
	if (E == nullptr)
	{
		return false;   // no entry -> this block is fully sky-open
	}
	const int64 PlaneBytes = static_cast<int64>(WorldCoverageRes) * WorldCoverageRes * 4;
	if (E->Kind == 0)
	{
		// Uniform: every texel is the stored RGBA value.
		Plane.SetNumUninitialized(PlaneBytes);
		for (int64 i = 0; i < PlaneBytes; i += 4)
		{
			FMemory::Memcpy(Plane.GetData() + i, E->Uniform, 4);
		}
		return true;
	}
	if (E->Kind != 1 || E->CompLen == 0)
	{
		return false;
	}
	IFileHandle* Fh = WorldCoverageFile.Get();
	TArray<uint8> Comp; Comp.SetNumUninitialized(E->CompLen);
	Plane.SetNumUninitialized(PlaneBytes);
	Fh->Seek(E->Offset);
	if (!Fh->Read(Comp.GetData(), Comp.Num()) ||
	    !FCompression::UncompressMemory(NAME_Zlib, Plane.GetData(), Plane.Num(), Comp.GetData(), Comp.Num()))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("landblock_coverage.bin: record 0x%04X read/inflate failed"), Word);
		return false;
	}
	return true;
}

void FAcBakedTerrainReader::CloseRuntimeTerrainFiles()
{
	ControlPrefetch.Reset();
	WorldControlFile.Reset();
	WorldControlV3.Empty();
	TerrainCutFile.Reset();
}

void FAcBakedTerrainReader::CloseCoverageWorld()
{
	WorldCoverageFile.Reset();
	WorldCoverageV3.Empty();
	bCoverageWorldValid = false;
}

void FAcBakedTerrainReader::ResetGeometrySource()
{
	ControlPrefetch.Reset();
	WorldControlFile.Reset();
	WorldControlV3.Empty();
	WorldControlIndex.Empty();
	TerrainCutFile.Reset();
	TerrainCutIndex.Empty();
}
