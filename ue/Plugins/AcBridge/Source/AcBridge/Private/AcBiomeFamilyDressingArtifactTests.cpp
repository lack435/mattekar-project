#include "AcBiomeFamilyDressingArtifact.h"
#include "AcTestScratch.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace
{
	/** The golden artifact and its expectations, shared with tools/harness/test_biome_family_dressing_v1.py. */
	FString GoldenDirectory()
	{
		return FPaths::ConvertRelativePathToFull(FPaths::Combine(
			FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("biome"), TEXT("p0"), TEXT("family_dressing_v1")));
	}

	uint16 ReadU16(const TArray<uint8>& Bytes, int32 Offset)
	{
		return static_cast<uint16>(Bytes[Offset]) | static_cast<uint16>(Bytes[Offset + 1]) << 8;
	}

	uint32 ReadU32(const TArray<uint8>& Bytes, int32 Offset)
	{
		return static_cast<uint32>(ReadU16(Bytes, Offset)) | static_cast<uint32>(ReadU16(Bytes, Offset + 2)) << 16;
	}

	void WriteFamilyDressingU16(TArray<uint8>& Bytes, int32 Offset, uint16 Value)
	{
		Bytes[Offset] = static_cast<uint8>(Value);
		Bytes[Offset + 1] = static_cast<uint8>(Value >> 8);
	}

	void WriteFamilyDressingU32(TArray<uint8>& Bytes, int32 Offset, uint32 Value)
	{
		for (int32 Index = 0; Index < 4; ++Index)
		{
			Bytes[Offset + Index] = static_cast<uint8>(Value >> (Index * 8));
		}
	}

	FString HexOf(const uint8* Data, int32 Num)
	{
		return BytesToHex(Data, Num).ToLower();
	}

	/** Layout of the one-block golden artifact, derived from its own header. */
	struct FGoldenLayout
	{
		int32 EntryOffset = 0;
		int32 PayloadOffset = 0;
		int32 Records = 0;

		explicit FGoldenLayout(const TArray<uint8>& Bytes)
		{
			EntryOffset = FAcBiomeFamilyDressingArtifact::HeaderBytes + static_cast<int32>(ReadU32(Bytes, 38));
			PayloadOffset = static_cast<int32>(ReadU32(Bytes, 42));
			Records = PayloadOffset + FAcBiomeFamilyDressingArtifact::SurfaceFrameBytes;
		}
	};

	/** Re-sign the single block entry and the payload digest after a mutation. */
	void Resign(TArray<uint8>& Bytes)
	{
		const FGoldenLayout Layout(Bytes);
		TArray<uint8> Input;
		Input.Append(Bytes.GetData() + Layout.EntryOffset, 12);
		Input.Append(Bytes.GetData() + Layout.PayloadOffset, Bytes.Num() - Layout.PayloadOffset);
		SHA256(Input.GetData(), Input.Num(), Bytes.GetData() + Layout.EntryOffset + 24);
		SHA256(Bytes.GetData() + Layout.PayloadOffset, Bytes.Num() - Layout.PayloadOffset, Bytes.GetData() + 210);
	}

	void WriteRecord(TArray<uint8>& Bytes, int32 Offset, uint8 Kit, uint8 Species, uint16 X, uint16 Y,
		uint16 ZDelta, int16 Yaw, uint16 Scale)
	{
		Bytes[Offset] = Kit;
		Bytes[Offset + 1] = Species;
		WriteFamilyDressingU16(Bytes, Offset + 2, X);
		WriteFamilyDressingU16(Bytes, Offset + 4, Y);
		WriteFamilyDressingU16(Bytes, Offset + 6, ZDelta);
		WriteFamilyDressingU16(Bytes, Offset + 8, static_cast<uint16>(Yaw));
		WriteFamilyDressingU16(Bytes, Offset + 10, Scale);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeFamilyDressingRuntimeTest,
	"Mattekar.Biome.FamilyDressingRuntime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeFamilyDressingRuntimeTest::RunTest(const FString&)
{
	TArray<uint8> Bytes;
	FString ExpectedText;
	if (!TestTrue(TEXT("golden artifact loads"),
			FFileHelper::LoadFileToArray(Bytes, *(GoldenDirectory() / TEXT("golden_v1.acbk")))) ||
		!TestTrue(TEXT("golden expectations load"),
			FFileHelper::LoadFileToString(ExpectedText, *(GoldenDirectory() / TEXT("golden_v1.json")))))
	{
		return false;
	}
	TSharedPtr<FJsonObject> Expected;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ExpectedText);
	if (!TestTrue(TEXT("golden expectations parse"), FJsonSerializer::Deserialize(Reader, Expected) && Expected.IsValid()))
	{
		return false;
	}
	uint8 FileSha[32];
	SHA256(Bytes.GetData(), Bytes.Num(), FileSha);
	TestEqual(TEXT("golden file digest"), HexOf(FileSha, 32), Expected->GetStringField(TEXT("file_sha256")));

	FString Error;
	TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe> Artifact =
		FAcBiomeFamilyDressingArtifact::Parse(Bytes, Error);
	if (!TestTrue(TEXT("canonical ACBK parses"), Artifact.IsValid()))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("kits decoded"), Artifact->GetKits().Num(), 23);
	TestEqual(TEXT("species decoded"), Artifact->GetSpecies().Num(), 107);
	TestEqual(TEXT("first kit"), Artifact->GetKits()[0].Key, FString(TEXT("kit/temperate-fine-base")));
	TestEqual(TEXT("first kit family"), Artifact->GetKits()[0].Family, FString(TEXT("family/temperate")));
	TestEqual(TEXT("pebble is surface-following"), Artifact->GetSpecies()[4].Alignment,
		FAcBiomeFamilyDressingArtifact::AlignSurface);
	TestEqual(TEXT("forest grass mat is surface-following"), Artifact->GetSpecies()[0].Alignment,
		FAcBiomeFamilyDressingArtifact::AlignSurface);
	TestEqual(TEXT("placement count projects"), Artifact->GetPlacementCount(),
		static_cast<uint32>(Expected->GetIntegerField(TEXT("record_count"))));
	TestTrue(TEXT("block available"), Artifact->HasBlock(0xA0A0));
	TestFalse(TEXT("other block absent"), Artifact->HasBlock(0xA0A1));

	TArray<FAcBiomeDressingPlacement> Placements;
	TestTrue(TEXT("block expands"), Artifact->ExpandBlock(0xA0A0, Placements, Error));
	if (TestEqual(TEXT("two placements"), Placements.Num(), 2))
	{
		const TSharedPtr<FJsonObject> First = Expected->GetObjectField(TEXT("first_record"));
		const FAcBiomeDressingPlacement& Grass = Placements[0];
		TestEqual(TEXT("golden placement key"),
			HexOf(Grass.PlacementKey.Bytes.GetData(), 32), Expected->GetStringField(TEXT("first_placement_key")));
		TestEqual(TEXT("golden temperate zone"),
			HexOf(Grass.ZoneId.Bytes.GetData(), 32), Expected->GetStringField(TEXT("temperate_zone_id")));
		TestEqual(TEXT("profile is the family"), Grass.ProfileKey, FString(TEXT("family/temperate")));
		TestEqual(TEXT("species decoded"), Grass.SpeciesKey, First->GetStringField(TEXT("species")));
		TestEqual(TEXT("x"), Grass.LocalXcm, static_cast<int32>(First->GetIntegerField(TEXT("x_cm"))));
		TestEqual(TEXT("y"), Grass.LocalYcm, static_cast<int32>(First->GetIntegerField(TEXT("y_cm"))));
		TestEqual(TEXT("z is base plus delta"), Grass.LocalZcm, static_cast<int32>(First->GetIntegerField(TEXT("z_cm"))));
		TestEqual(TEXT("yaw stored"), static_cast<int32>(Grass.YawTurnI16),
			static_cast<int32>(First->GetIntegerField(TEXT("yaw_turn_i16"))));
		TestEqual(TEXT("scale x4096 -> Q16.16"), Grass.ScaleQ16_16,
			static_cast<uint32>(First->GetIntegerField(TEXT("scale_x4096"))) * 16u);
		TestEqual(TEXT("candidate cell x"), Grass.CandidateCellX, 0u);
		TestEqual(TEXT("candidate cell y"), Grass.CandidateCellY, 3u);
		TestEqual(TEXT("flat golden surface frame gives no tilt"), Grass.PitchTurnI16, static_cast<int16>(0));
		TestTrue(TEXT("required fine remastered flags"),
			Grass.Flags == (AcBiomePlacementFlags::Required | AcBiomePlacementFlags::FineStaticClearance |
				AcBiomePlacementFlags::RemasteredOnly));
		TestTrue(TEXT("flags valid for the layer"), AcBiomePlacementContract::FlagsValid(Grass.Flags, Grass.Layer));

		const TSharedPtr<FJsonObject> Second = Expected->GetObjectField(TEXT("second_record"));
		const FAcBiomeDressingPlacement& Pebble = Placements[1];
		TestEqual(TEXT("desert profile"), Pebble.ProfileKey, FString(TEXT("family/desert")));
		TestEqual(TEXT("pebble species"), Pebble.SpeciesKey, Second->GetStringField(TEXT("species")));
		TestEqual(TEXT("pebble z"), Pebble.LocalZcm, static_cast<int32>(Second->GetIntegerField(TEXT("z_cm"))));
		TestFalse(TEXT("zones differ by family"), Pebble.ZoneId == Grass.ZoneId);
		TestFalse(TEXT("keys differ by record"), Pebble.PlacementKey == Grass.PlacementKey);
	}

	// Open() mode: tables and directory resident, payload read at expansion, same identities.
	const FString Dir = FPaths::Combine(AcTestScratch::Dir(), TEXT("acbk_fixture"));
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
	IFileManager::Get().MakeDirectory(*Dir, true);
	const FString Path = Dir / TEXT("acbk_a0a0_1.acbk");
	TestTrue(TEXT("fixture written"), FFileHelper::SaveArrayToFile(Bytes, *Path));
	TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe> Opened =
		FAcBiomeFamilyDressingArtifact::Open(Path, Bytes.Num(), Error);
	if (TestTrue(TEXT("file-backed open"), Opened.IsValid()))
	{
		TestTrue(TEXT("open mode is file backed"), Opened->IsFileBacked());
		TestTrue(TEXT("open mode has no resident block"), Opened->FindBlock(0xA0A0) == nullptr);
		TArray<FAcBiomeDressingPlacement> Lazy;
		TestTrue(TEXT("open mode expands"), Opened->ExpandBlock(0xA0A0, Lazy, Error));
		TestEqual(TEXT("open mode row count"), Lazy.Num(), Placements.Num());
		for (int32 Index = 0; Index < FMath::Min(Lazy.Num(), Placements.Num()); ++Index)
		{
			TestTrue(TEXT("open mode key matches resident"), Lazy[Index].PlacementKey == Placements[Index].PlacementKey);
		}
		TestEqual(TEXT("identity is the whole-file digest"),
			HexOf(Opened->GetArtifactIdentity().Bytes.GetData(), 32), Expected->GetStringField(TEXT("file_sha256")));
	}
	TestFalse(TEXT("size mismatch rejected"),
		FAcBiomeFamilyDressingArtifact::Open(Path, Bytes.Num() + 1, Error).IsValid());

	// Tier routing over the same chunk file.
	{
		uint32 Origin = 0, Side = 0;
		TestTrue(TEXT("chunk name parses"),
			FAcBiomeFamilyDressingArtifact::ParseChunkFileName(TEXT("acbk_a0a0_17.acbk"), Origin, Side));
		TestEqual(TEXT("chunk origin"), Origin, 0xA0A0u);
		TestEqual(TEXT("chunk side"), Side, 17u);
		for (const TCHAR* Bad : {TEXT("acbc_a0a0_17.acbc"), TEXT("acbk_A0A0_17.acbk"), TEXT("acbk_a0a0_017.acbk")})
		{
			TestFalse(FString::Printf(TEXT("%s is not a chunk name"), Bad),
				FAcBiomeFamilyDressingArtifact::ParseChunkFileName(Bad, Origin, Side));
		}
		FFileHelper::SaveStringToFile(TEXT("format=1\nrecipe=x\nchunk=1\ntier=family-dressing\n"),
			*(Dir / TEXT("biome_family_dressing_tier_version.txt")));
		TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe> Tier =
			FAcBiomeFamilyDressingArtifact::OpenTier(Dir, Error);
		if (TestTrue(TEXT("tier opens"), Tier.IsValid()))
		{
			TestTrue(TEXT("tier mode"), Tier->IsTier());
			TestEqual(TEXT("no chunk opened yet"), Tier->GetOpenedChunkCount(), 0u);
			TestTrue(TEXT("tier routes"), Tier->HasBlock(0xA0A0));
			TestEqual(TEXT("one chunk opened"), Tier->GetOpenedChunkCount(), 1u);
			TestFalse(TEXT("uncovered block"), Tier->HasBlock(0xB0B0));
			TArray<FAcBiomeDressingPlacement> Routed;
			TestTrue(TEXT("tier expands"), Tier->ExpandBlock(0xA0A0, Routed, Error));
			TestEqual(TEXT("routed rows"), Routed.Num(), Placements.Num());
		}
		FFileHelper::SaveStringToFile(TEXT("x"), *(Dir / TEXT("notes.txt")));
		TestFalse(TEXT("foreign entry refuses the tier"),
			FAcBiomeFamilyDressingArtifact::OpenTier(Dir, Error).IsValid());
	}
	Opened.Reset();
	IFileManager::Get().DeleteDirectory(*Dir, false, true);

	// Malformed artifacts are rejected, never partially trusted.
	const FGoldenLayout Layout(Bytes);
	const auto ExpectRejected = [this](const TCHAR* What, TArray<uint8> Mutated, bool bResign)
	{
		if (bResign) { Resign(Mutated); }
		FString RejectError;
		TestFalse(What, FAcBiomeFamilyDressingArtifact::Parse(Mutated, RejectError).IsValid());
	};
	{
		TArray<uint8> Truncated = Bytes; Truncated.Pop();
		ExpectRejected(TEXT("truncated file"), Truncated, false);
		TArray<uint8> Trailing = Bytes; Trailing.Add(0);
		ExpectRejected(TEXT("trailing bytes"), Trailing, false);
		TArray<uint8> Magic = Bytes; Magic[3] = 'C';
		ExpectRejected(TEXT("wrong magic"), Magic, false);
		TArray<uint8> Digest = Bytes; Digest.Last() ^= 1;
		ExpectRejected(TEXT("payload digest"), Digest, false);
		TArray<uint8> Swapped = Bytes;
		WriteRecord(Swapped, Layout.Records, 2, 4, 9000, 9000, 321, 100, 3072);
		WriteRecord(Swapped, Layout.Records + FAcBiomeFamilyDressingArtifact::RecordBytes, 0, 0, 1447, 8072, 0, -15752, 4504);
		ExpectRejected(TEXT("records out of order"), Swapped, true);
		TArray<uint8> BadKit = Bytes; BadKit[Layout.Records] = 255;
		ExpectRejected(TEXT("kit index out of table"), BadKit, true);
		TArray<uint8> BadSpecies = Bytes; BadSpecies[Layout.Records + 1] = 255;
		ExpectRejected(TEXT("species index out of table"), BadSpecies, true);
		TArray<uint8> OutOfBlock = Bytes; WriteFamilyDressingU16(OutOfBlock, Layout.Records + 2, 19200);
		ExpectRejected(TEXT("position outside the block"), OutOfBlock, true);
		TArray<uint8> ZeroScale = Bytes; WriteFamilyDressingU16(ZeroScale, Layout.Records + 10, 0);
		ExpectRejected(TEXT("zero scale"), ZeroScale, true);
		TArray<uint8> IncompleteWithRows = Bytes;
		WriteFamilyDressingU32(IncompleteWithRows, Layout.EntryOffset + 20, FAcBiomeFamilyDressingArtifact::EntryIncomplete);
		ExpectRejected(TEXT("incomplete block with records"), IncompleteWithRows, true);
		TArray<uint8> Overflow = Bytes;
		WriteFamilyDressingU32(Overflow, Layout.EntryOffset + 4, static_cast<uint32>(MAX_int32 - 0xFFFE));
		ExpectRejected(TEXT("base height that could overflow int32"), Overflow, true);
		TArray<uint8> TooMany = Bytes;
		WriteFamilyDressingU32(TooMany, Layout.EntryOffset + 8, FAcBiomeFamilyDressingArtifact::MaximumRecordsPerBlock + 1);
		ExpectRejected(TEXT("record count over the per-block cap"), TooMany, true);
		// The kit table is outside the payload digest, so a hostile family string is caught by
		// the allow-list alone: "family/desert" -> "family/marsss" (same length).
		TArray<uint8> BadFamily = Bytes;
		const ANSICHAR* Marker = "family/desert";
		for (int32 Offset = FAcBiomeFamilyDressingArtifact::HeaderBytes; Offset < Layout.EntryOffset - 13; ++Offset)
		{
			if (FMemory::Memcmp(BadFamily.GetData() + Offset, Marker, 13) == 0)
			{
				FMemory::Memcpy(BadFamily.GetData() + Offset, "family/marsss", 13);
				break;
			}
		}
		ExpectRejected(TEXT("kit family outside the vocabulary"), BadFamily, false);
	}
	return true;
}

#endif
