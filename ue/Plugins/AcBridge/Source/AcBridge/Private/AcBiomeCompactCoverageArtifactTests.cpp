#include "AcBiomeCompactCoverageArtifact.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace
{
	constexpr int32 AcbcFixtureHeaderBytes = 176;
	constexpr int32 AcbcFixtureEntryBytes = 64;
	constexpr int32 AcbcFixturePayloadOffset = AcbcFixtureHeaderBytes + AcbcFixtureEntryBytes;
	constexpr int32 AcbcFixtureHeightOffset = FAcBiomeCompactCoverageArtifact::MaskBytes +
		FAcBiomeCompactCoverageArtifact::SurfaceFrameBytes;

	void WriteU16(TArray<uint8>& Bytes, int32 Offset, uint16 Value)
	{
		Bytes[Offset] = static_cast<uint8>(Value);
		Bytes[Offset + 1] = static_cast<uint8>(Value >> 8);
	}

	void WriteU32(TArray<uint8>& Bytes, int32 Offset, uint32 Value)
	{
		for (int32 Index = 0; Index < 4; ++Index)
		{
			Bytes[Offset + Index] = static_cast<uint8>(Value >> (Index * 8));
		}
	}

	void WriteU64(TArray<uint8>& Bytes, int32 Offset, uint64 Value)
	{
		WriteU32(Bytes, Offset, static_cast<uint32>(Value));
		WriteU32(Bytes, Offset + 4, static_cast<uint32>(Value >> 32));
	}

	void WriteHash(TArray<uint8>& Bytes, int32 Offset, const uint8* Data, int32 Num)
	{
		SHA256(Data, Num, Bytes.GetData() + Offset);
	}

	/** One-block v3 fixture at 0xA0A0: two admitted candidates (bits 0 and 2), heights 0 and 321. */
	TArray<uint8> MakeCompactFixture()
	{
		constexpr uint32 Word = 0xA0A0;
		TArray<uint8> Bytes;
		Bytes.SetNumZeroed(AcbcFixturePayloadOffset + AcbcFixtureHeightOffset + 4);
		WriteU32(Bytes, 0, static_cast<uint32>('A') | (static_cast<uint32>('C') << 8) |
			(static_cast<uint32>('B') << 16) | (static_cast<uint32>('C') << 24));
		WriteU32(Bytes, 4, 3);
		WriteU32(Bytes, 8, AcbcFixtureHeaderBytes);
		WriteU64(Bytes, 12, Bytes.Num());
		WriteU32(Bytes, 20, Word);
		WriteU16(Bytes, 24, 1);
		WriteU16(Bytes, 26, FAcBiomeCompactCoverageArtifact::GridSide);
		WriteU32(Bytes, 28, 1);
		WriteU32(Bytes, 32, FAcBiomeCompactCoverageArtifact::RecipeRevision);
		WriteU32(Bytes, 36, AcbcFixtureEntryBytes);
		WriteU64(Bytes, 40, AcbcFixturePayloadOffset);
		FMemory::Memset(Bytes.GetData() + 48, 0x11, 32);
		FMemory::Memset(Bytes.GetData() + 80, 0x22, 32);
		FMemory::Memset(Bytes.GetData() + 112, 0x33, 32);

		WriteU32(Bytes, AcbcFixtureHeaderBytes, Word);
		WriteU32(Bytes, AcbcFixtureHeaderBytes + 4, static_cast<uint32>(-120));
		WriteU32(Bytes, AcbcFixtureHeaderBytes + 8, 2);
		WriteU32(Bytes, AcbcFixtureHeaderBytes + 12, 0);
		WriteU32(Bytes, AcbcFixtureHeaderBytes + 16, AcbcFixtureHeightOffset);
		WriteU32(Bytes, AcbcFixtureHeaderBytes + 20, 4);
		WriteU32(Bytes, AcbcFixtureHeaderBytes + 56, FAcBiomeCompactCoverageArtifact::EntryComplete);
		Bytes[AcbcFixturePayloadOffset] = 0x05;
		WriteU16(Bytes, AcbcFixturePayloadOffset + AcbcFixtureHeightOffset, 0);
		WriteU16(Bytes, AcbcFixturePayloadOffset + AcbcFixtureHeightOffset + 2, 321);
		TArray<uint8> BlockInput;
		BlockInput.Append(Bytes.GetData() + AcbcFixtureHeaderBytes, 12);
		BlockInput.Append(Bytes.GetData() + AcbcFixturePayloadOffset,
			AcbcFixtureHeightOffset + 4);
		WriteHash(Bytes, AcbcFixtureHeaderBytes + 24, BlockInput.GetData(), BlockInput.Num());
		WriteHash(Bytes, 144, Bytes.GetData() + AcbcFixturePayloadOffset,
			Bytes.Num() - AcbcFixturePayloadOffset);
		return Bytes;
	}

	void RehashPayload(TArray<uint8>& Bytes)
	{
		WriteHash(Bytes, 144, Bytes.GetData() + AcbcFixturePayloadOffset,
			Bytes.Num() - AcbcFixturePayloadOffset);
	}

	void RehashBlockAndPayload(TArray<uint8>& Bytes)
	{
		TArray<uint8> Input;
		Input.Append(Bytes.GetData() + AcbcFixtureHeaderBytes, 12);
		Input.Append(Bytes.GetData() + AcbcFixturePayloadOffset, Bytes.Num() - AcbcFixturePayloadOffset);
		WriteHash(Bytes, AcbcFixtureHeaderBytes + 24, Input.GetData(), Input.Num());
		RehashPayload(Bytes);
	}

	/** The same block as an Incomplete row: no admitted candidates, no heights, frames kept. */
	TArray<uint8> MakeIncompleteFixture()
	{
		TArray<uint8> Bytes = MakeCompactFixture();
		Bytes.SetNum(AcbcFixturePayloadOffset + AcbcFixtureHeightOffset);
		WriteU64(Bytes, 12, Bytes.Num());
		WriteU32(Bytes, AcbcFixtureHeaderBytes + 8, 0);
		WriteU32(Bytes, AcbcFixtureHeaderBytes + 20, 0);
		WriteU32(Bytes, AcbcFixtureHeaderBytes + 56, FAcBiomeCompactCoverageArtifact::EntryIncomplete);
		Bytes[AcbcFixturePayloadOffset] = 0x00;
		RehashBlockAndPayload(Bytes);
		return Bytes;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeCompactCoverageRuntimeTest,
	"Mattekar.Biome.P1BCompactCoverageRuntime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeCompactCoverageRuntimeTest::RunTest(const FString&)
{
	TArray<uint8> Bytes = MakeCompactFixture();
	FString Error;
	TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> Artifact =
		FAcBiomeCompactCoverageArtifact::Parse(Bytes, Error);
	TestTrue(TEXT("canonical ACBC parses"), Artifact.IsValid());
	TestTrue(TEXT("canonical ACBC has no diagnostic"), Error.IsEmpty());
	if (!Artifact)
	{
		return false;
	}
	TestEqual(TEXT("placement count projects"), Artifact->GetPlacementCount(), 2u);
	TestTrue(TEXT("complete block is available"), Artifact->HasBlock(0xA0A0));
	TestFalse(TEXT("absent block is unavailable"), Artifact->HasBlock(0xA0A1));
	TestFalse(TEXT("resident parse is not file backed"), Artifact->IsFileBacked());
	TArray<FAcBiomeDressingPlacement> Placements;
	TestTrue(TEXT("canonical ACBC expands"), Artifact->ExpandBlock(0xA0A0, Placements, Error));
	TestEqual(TEXT("two admitted rows expand"), Placements.Num(), 2);
	if (Placements.Num() == 2)
	{
		TestEqual(TEXT("first height expands"), Placements[0].LocalZcm, -120);
		TestEqual(TEXT("second height expands"), Placements[1].LocalZcm, 201);
		TestEqual(TEXT("golden local X matches producer"), Placements[0].LocalXcm, 39);
		TestEqual(TEXT("golden local Y matches producer"), Placements[0].LocalYcm, 76);
		TestEqual(TEXT("golden scale matches producer"), Placements[0].ScaleQ16_16, 68507);
		TestEqual(TEXT("golden yaw matches producer"), Placements[0].YawTurnI16, static_cast<int16>(-133));
		TestTrue(TEXT("flat baked frame stays upright"),
			Placements[0].MakeLocalTransform().GetRotation().GetUpVector().Equals(FVector::UpVector));
	}

	// Open() must expand the same bytes from disk to the same placements and identity,
	// reading the block payload lazily rather than holding it resident.
	{
		const FString Path = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"),
			TEXT("acbc_open_fixture.acbc"));
		TestTrue(TEXT("fixture written"), FFileHelper::SaveArrayToFile(Bytes, *Path));
		TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> Opened =
			FAcBiomeCompactCoverageArtifact::Open(Path, Bytes.Num(), Error);
		if (TestTrue(TEXT("canonical ACBC opens"), Opened.IsValid()))
		{
			TestTrue(TEXT("opened artifact is file backed"), Opened->IsFileBacked());
			TestTrue(TEXT("opened directory answers availability"), Opened->HasBlock(0xA0A0));
			TestTrue(TEXT("opened artifact holds no resident block"), Opened->FindBlock(0xA0A0) == nullptr);
			TArray<FAcBiomeDressingPlacement> Lazy;
			TestTrue(TEXT("opened ACBC expands lazily"), Opened->ExpandBlock(0xA0A0, Lazy, Error));
			TestTrue(TEXT("opened identity equals resident identity"),
				Opened->GetArtifactIdentity() == Artifact->GetArtifactIdentity());
			TestEqual(TEXT("lazy expansion row count"), Lazy.Num(), Placements.Num());
			for (int32 Index = 0; Index < FMath::Min(Lazy.Num(), Placements.Num()); ++Index)
			{
				TestTrue(TEXT("lazy placement key matches resident"),
					Lazy[Index].PlacementKey == Placements[Index].PlacementKey);
				TestEqual(TEXT("lazy placement Z matches resident"), Lazy[Index].LocalZcm, Placements[Index].LocalZcm);
			}
			TestFalse(TEXT("opened ACBC rejects an absent block"), Opened->ExpandBlock(0xA0A1, Lazy, Error));
		}
		FString WrongSize;
		TestFalse(TEXT("size mismatch with the accepted row fails closed"),
			FAcBiomeCompactCoverageArtifact::Open(Path, Bytes.Num() + 1, WrongSize).IsValid());
		Opened.Reset();
		IFileManager::Get().Delete(*Path);
	}

	// The shipped tier: chunk files named by region, routed and opened lazily.
	{
		uint32 Origin = 0;
		uint32 Side = 0;
		TestTrue(TEXT("chunk name parses"),
			FAcBiomeCompactCoverageArtifact::ParseChunkFileName(TEXT("acbc_a0a0_17.acbc"), Origin, Side));
		TestEqual(TEXT("chunk origin"), Origin, 0xA0A0u);
		TestEqual(TEXT("chunk side"), Side, 17u);
		for (const TCHAR* Bad : {TEXT("acbc_A0A0_17.acbc"), TEXT("acbc_a0a0_017.acbc"),
			TEXT("acbc_ff00_1.acbc"), TEXT("acbc_f000_16.acbc"), TEXT("notes.txt")})
		{
			TestFalse(FString::Printf(TEXT("%s is not a chunk name"), Bad),
				FAcBiomeCompactCoverageArtifact::ParseChunkFileName(Bad, Origin, Side));
		}
		const FString TierDir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"),
			TEXT("acbc_tier_fixture"));
		IFileManager::Get().DeleteDirectory(*TierDir, false, true);
		IFileManager::Get().MakeDirectory(*TierDir, true);
		// The one-block fixture is a side-1 chunk at 0xA0A0. A second chunk at 0xA0A1 has a
		// bad header and must fail to open on its own; a third at 0xA0A2 opens but carries a
		// corrupt payload, which Open mode catches at expansion.
		TestTrue(TEXT("tier chunk written"),
			FFileHelper::SaveArrayToFile(Bytes, *(TierDir / TEXT("acbc_a0a0_1.acbc"))));
		TArray<uint8> Broken = MakeCompactFixture();
		WriteU32(Broken, 4, 2);  // pre-status version: header rejected at open
		WriteU32(Broken, 20, 0xA0A1);
		WriteU32(Broken, AcbcFixtureHeaderBytes, 0xA0A1);
		TestTrue(TEXT("broken chunk written"),
			FFileHelper::SaveArrayToFile(Broken, *(TierDir / TEXT("acbc_a0a1_1.acbc"))));
		TArray<uint8> Corrupt = MakeCompactFixture();
		WriteU32(Corrupt, 20, 0xA0A2);
		WriteU32(Corrupt, AcbcFixtureHeaderBytes, 0xA0A2);
		Corrupt.Last() ^= 1;  // block digest no longer holds
		TestTrue(TEXT("corrupt chunk written"),
			FFileHelper::SaveArrayToFile(Corrupt, *(TierDir / TEXT("acbc_a0a2_1.acbc"))));
		FFileHelper::SaveStringToFile(TEXT("format=3\nrecipe=24\nchunk=1\ntier=compact-coverage\n"),
			*(TierDir / TEXT("biome_coverage_tier_version.txt")));
		FString TierError;
		TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> Tier =
			FAcBiomeCompactCoverageArtifact::OpenTier(TierDir, TierError);
		if (TestTrue(TEXT("tier opens"), Tier.IsValid()))
		{
			TestTrue(TEXT("tier mode"), Tier->IsTier());
			TestEqual(TEXT("tier chunk side"), Tier->GetTierChunkSide(), 1u);
			TestEqual(TEXT("tier chunk count"), Tier->GetTierChunkCount(), 3u);
			TestEqual(TEXT("no chunk opened yet"), Tier->GetOpenedChunkCount(), 0u);
			TestTrue(TEXT("tier routes to the good chunk"), Tier->HasBlock(0xA0A0));
			TestEqual(TEXT("one chunk opened on demand"), Tier->GetOpenedChunkCount(), 1u);
			TestFalse(TEXT("tier fails the broken chunk closed"), Tier->HasBlock(0xA0A1));
			TestFalse(TEXT("tier has no chunk for an uncovered block"), Tier->HasBlock(0xB0B0));
			TArray<FAcBiomeDressingPlacement> Routed;
			TestTrue(TEXT("corrupt chunk directory still answers availability"), Tier->HasBlock(0xA0A2));
			TestFalse(TEXT("corrupt chunk payload fails at expansion"), Tier->ExpandBlock(0xA0A2, Routed, TierError));
			TestTrue(TEXT("corrupt chunk names the digest"), TierError.Contains(TEXT("digest")));
			TestTrue(TEXT("tier expands through the chunk"), Tier->ExpandBlock(0xA0A0, Routed, TierError));
			TestEqual(TEXT("routed expansion row count"), Routed.Num(), Placements.Num());
			for (int32 Index = 0; Index < FMath::Min(Routed.Num(), Placements.Num()); ++Index)
			{
				TestTrue(TEXT("routed placement key matches resident"),
					Routed[Index].PlacementKey == Placements[Index].PlacementKey);
			}
			TestFalse(TEXT("tier refuses an uncovered block"), Tier->ExpandBlock(0xB0B0, Routed, TierError));
		}
		// A foreign entry, an off-grid chunk, or overlapping chunks refuse the whole tier.
		FFileHelper::SaveStringToFile(TEXT("x"), *(TierDir / TEXT("notes.txt")));
		TestFalse(TEXT("foreign entry refuses the tier"),
			FAcBiomeCompactCoverageArtifact::OpenTier(TierDir, TierError).IsValid());
		IFileManager::Get().Delete(*(TierDir / TEXT("notes.txt")));
		TestTrue(TEXT("off-grid chunk written"),
			FFileHelper::SaveArrayToFile(Bytes, *(TierDir / TEXT("acbc_a0a2_2.acbc"))));
		TestFalse(TEXT("mixed chunk side refuses the tier"),
			FAcBiomeCompactCoverageArtifact::OpenTier(TierDir, TierError).IsValid());
		Tier.Reset();
		IFileManager::Get().DeleteDirectory(*TierDir, false, true);
	}

	// An Incomplete block (footprint target failed closed) is present but never available.
	{
		TArray<uint8> Incomplete = MakeIncompleteFixture();
		TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> Parsed =
			FAcBiomeCompactCoverageArtifact::Parse(Incomplete, Error);
		if (TestTrue(TEXT("incomplete block parses"), Parsed.IsValid()))
		{
			TestEqual(TEXT("incomplete block carries its flag"), Parsed->GetBlockFlags(0xA0A0),
				FAcBiomeCompactCoverageArtifact::EntryIncomplete);
			TestFalse(TEXT("incomplete block is not available"), Parsed->HasBlock(0xA0A0));
			TestEqual(TEXT("incomplete block counts no placements"), Parsed->GetPlacementCount(), 0u);
			TestEqual(TEXT("no complete blocks"), Parsed->GetCompleteBlockCount(), 0u);
			TArray<FAcBiomeDressingPlacement> None;
			TestFalse(TEXT("incomplete block does not expand"), Parsed->ExpandBlock(0xA0A0, None, Error));
		}
		TArray<uint8> AdmittingIncomplete = MakeIncompleteFixture();
		AdmittingIncomplete[AcbcFixturePayloadOffset] = 0x01;
		RehashBlockAndPayload(AdmittingIncomplete);
		FString Rejected;
		TestFalse(TEXT("incomplete block that admits candidates fails closed"),
			FAcBiomeCompactCoverageArtifact::Parse(AdmittingIncomplete, Rejected).IsValid());
		// Open() never expands an Incomplete block, so it must verify the payload up front.
		const FString Path = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"),
			TEXT("acbc_open_incomplete.acbc"));
		TestTrue(TEXT("incomplete fixture written"), FFileHelper::SaveArrayToFile(AdmittingIncomplete, *Path));
		FString OpenRejected;
		TestFalse(TEXT("opened incomplete block that admits candidates fails closed"),
			FAcBiomeCompactCoverageArtifact::Open(Path, AdmittingIncomplete.Num(), OpenRejected).IsValid());
		// The popcount check (mask says 1, directory says 0) fires before the admits-candidates
		// check; either way the payload was read and refused up front.
		TestTrue(TEXT("open rejection names the mask"),
			OpenRejected.Contains(TEXT("mask")) || OpenRejected.Contains(TEXT("admits candidates")));
		TestTrue(TEXT("valid incomplete fixture written"), FFileHelper::SaveArrayToFile(Incomplete, *Path));
		FString OpenOk;
		TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> OpenedIncomplete =
			FAcBiomeCompactCoverageArtifact::Open(Path, Incomplete.Num(), OpenOk);
		if (TestTrue(TEXT("valid incomplete block opens"), OpenedIncomplete.IsValid()))
		{
			TestFalse(TEXT("opened incomplete block is unavailable"), OpenedIncomplete->HasBlock(0xA0A0));
		}
		OpenedIncomplete.Reset();
		IFileManager::Get().Delete(*Path);
	}

	// The same small grass can straddle either diagonal; select its actual triangle,
	// then compose local yaw without rotating the terrain normal away from the slope.
	constexpr int32 FrameStart = AcbcFixturePayloadOffset + FAcBiomeCompactCoverageArtifact::MaskBytes;
	for (bool bSplit : {false, true})
	{
		TArray<uint8> Sloped = MakeCompactFixture();
		Sloped[FrameStart] = bSplit ? 1 : 0;
		WriteU16(Sloped, FrameStart + 8, 434);  // gradient (200, -800), producer golden
		WriteU16(Sloped, FrameStart + 10, static_cast<uint16>(-1673));
		WriteU16(Sloped, FrameStart + 12, static_cast<uint16>(-434));
		WriteU16(Sloped, FrameStart + 14, 1673);
		RehashBlockAndPayload(Sloped);
		auto SlopedArtifact = FAcBiomeCompactCoverageArtifact::Parse(Sloped, Error);
		if (!TestTrue(TEXT("sloped ACBC parses"), SlopedArtifact.IsValid())) { return false; }
		SlopedArtifact->ExpandBlock(0xA0A0, Placements, Error);
		for (const auto& Placement : Placements)
		{
			const bool bFirst = bSplit ? Placement.LocalXcm + Placement.LocalYcm <= 2400 :
				Placement.LocalYcm <= Placement.LocalXcm;
			TestEqual(TEXT("baked triangle pitch selected"), Placement.PitchTurnI16,
				static_cast<int16>(bFirst ? 434 : -434));
			const FVector Normal = FVector(bFirst ? -200 : 200, bFirst ? -800 : 800, 2400).GetSafeNormal();
			const FTransform Transform = Placement.MakeLocalTransform();
			TestTrue(TEXT("yaw preserves baked surface normal"),
				Transform.GetRotation().GetUpVector().Equals(Normal, 0.0002));
			for (const FVector Root : {FVector(45, -30, 0), FVector(-40, 35, 0)})
			{
				TestTrue(TEXT("scaled grass roots stay on terrain plane"),
					FMath::Abs(FVector::DotProduct(Transform.TransformVector(Root), Normal)) < 0.02);
			}
		}
	}
	for (const TCHAR* Species : {TEXT("species/short-grass"), TEXT("species/grass-blade"), TEXT("species/grass-blade-b")})
	{
		TestTrue(TEXT("compact grass replaces redundant sparse grass"),
			FAcBiomeCompactCoverageArtifact::ReplacesSparseSpecies(Species));
	}
	for (const TCHAR* Species : {TEXT("species/fern"), TEXT("species/tall-fern"), TEXT("species/moss-rock"),
		TEXT("species/mushrooms"), TEXT("species/fallen-twigs")})
	{
		TestFalse(TEXT("compact grass preserves woodland accents"),
			FAcBiomeCompactCoverageArtifact::ReplacesSparseSpecies(Species));
	}

	auto ExpectRejected = [this](const TCHAR* Label, TArray<uint8> Candidate)
	{
		FString Failure;
		const TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> Rejected =
			FAcBiomeCompactCoverageArtifact::Parse(Candidate, Failure);
		TestFalse(FString::Printf(TEXT("%s fails closed"), Label), Rejected.IsValid());
		TestTrue(FString::Printf(TEXT("%s reports diagnostic"), Label), !Failure.IsEmpty());
	};

	TArray<uint8> CorruptPayload = MakeCompactFixture();
	CorruptPayload.Last() ^= 1;
	ExpectRejected(TEXT("corrupt payload"), MoveTemp(CorruptPayload));

	TArray<uint8> OldVersion = MakeCompactFixture();
	WriteU32(OldVersion, 4, 2);
	ExpectRejected(TEXT("pre-status version"), MoveTemp(OldVersion));

	TArray<uint8> UnknownFlag = MakeCompactFixture();
	WriteU32(UnknownFlag, AcbcFixtureHeaderBytes + 56, 4);
	ExpectRejected(TEXT("unknown block flag"), MoveTemp(UnknownFlag));

	TArray<uint8> RegionOverflow = MakeCompactFixture();
	WriteU16(RegionOverflow, 24, 96);  // origin x 0xA0 + 96 crosses the 255-block world edge
	WriteU32(RegionOverflow, 28, 96 * 96);
	ExpectRejected(TEXT("region past the world edge"), MoveTemp(RegionOverflow));

	TArray<uint8> BlockOutsideRegion = MakeCompactFixture();
	WriteU32(BlockOutsideRegion, AcbcFixtureHeaderBytes, 0xA0A1);
	RehashBlockAndPayload(BlockOutsideRegion);
	ExpectRejected(TEXT("block outside its region"), MoveTemp(BlockOutsideRegion));

	TArray<uint8> MissingFrames = MakeCompactFixture();
	WriteU32(MissingFrames, AcbcFixtureHeaderBytes + 16, FAcBiomeCompactCoverageArtifact::MaskBytes);
	ExpectRejected(TEXT("missing baked surface frames"), MoveTemp(MissingFrames));

	TArray<uint8> CorruptFrame = MakeCompactFixture();
	CorruptFrame[FrameStart + 8] ^= 1;
	RehashPayload(CorruptFrame);
	ExpectRejected(TEXT("frame covered by block digest"), MoveTemp(CorruptFrame));

	TArray<uint8> ZeroProvenance = MakeCompactFixture();
	FMemory::Memzero(ZeroProvenance.GetData() + 48, 32);
	ExpectRejected(TEXT("zero provenance"), MoveTemp(ZeroProvenance));

	TArray<uint8> NoncanonicalOffset = MakeCompactFixture();
	WriteU32(NoncanonicalOffset, AcbcFixtureHeaderBytes + 12, 1);
	ExpectRejected(TEXT("noncanonical mask offset"), MoveTemp(NoncanonicalOffset));

	TArray<uint8> PopcountMismatch = MakeCompactFixture();
	PopcountMismatch[AcbcFixturePayloadOffset] = 0x01;
	RehashPayload(PopcountMismatch);
	ExpectRejected(TEXT("mask popcount mismatch"), MoveTemp(PopcountMismatch));

	TArray<uint8> TrailingPayload = MakeCompactFixture();
	TrailingPayload.Add(0);
	WriteU64(TrailingPayload, 12, TrailingPayload.Num());
	RehashPayload(TrailingPayload);
	ExpectRejected(TEXT("trailing payload"), MoveTemp(TrailingPayload));
	return true;
}

#endif
