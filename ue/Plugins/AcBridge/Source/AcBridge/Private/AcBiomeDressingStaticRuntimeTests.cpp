#include "AcBiomeDressingArtifact.h"
#include "AcBiomeDressingDomain.h"
#include "AcFrameContext.h"
#include "AcTeleportGate.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "AcBiomeDressingTestHelpers.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/UObjectGlobals.h"

#include <openssl/sha.h>

#include <type_traits>

#include "Editor.h"

static_assert(!std::is_default_constructible_v<FAcBiomePreparedArtifacts>,
	"validated ACBX/ACBD pairs must only be constructible through Parse");

namespace AcBiomeDressingTestsPrivate
{
static void AppendTestU16(TArray<uint8>& Out, uint16 Value)
{
	Out.Add(static_cast<uint8>(Value));
	Out.Add(static_cast<uint8>(Value >> 8));
}

static void AppendTestU32(TArray<uint8>& Out, uint32 Value)
{
	for (int32 Byte = 0; Byte < 4; ++Byte)
	{
		Out.Add(static_cast<uint8>(Value >> (Byte * 8)));
	}
}

static void AppendTestU64(TArray<uint8>& Out, uint64 Value)
{
	AppendTestU32(Out, static_cast<uint32>(Value));
	AppendTestU32(Out, static_cast<uint32>(Value >> 32));
}

static void RewritePlacementIdentity(uint8* Row, const ANSICHAR* Profile, const ANSICHAR* Species)
{
	TArray<uint8> Preimage;
	Preimage.Append(Row, 64);
	for (uint32 Offset : {64u, 68u, 72u, 76u})
	{
		AppendTestU32(Preimage, ReadTestU32(Row + Offset));
	}
	AppendTestU16(Preimage, static_cast<uint16>(Row[80] | (Row[81] << 8)));
	AppendTestU64(Preimage, ReadTestU64(Row + 84));
	const uint16 ProfileBytes = static_cast<uint16>(FCStringAnsi::Strlen(Profile));
	const uint16 SpeciesBytes = static_cast<uint16>(FCStringAnsi::Strlen(Species));
	AppendTestU16(Preimage, ProfileBytes);
	Preimage.Append(reinterpret_cast<const uint8*>(Profile), ProfileBytes);
	AppendTestU16(Preimage, SpeciesBytes);
	Preimage.Append(reinterpret_cast<const uint8*>(Species), SpeciesBytes);
	for (uint32 Offset : {100u, 104u, 108u, 112u})
	{
		AppendTestU32(Preimage, ReadTestU32(Row + Offset));
	}
	for (uint32 Offset : {116u, 118u, 120u})
	{
		AppendTestU16(Preimage, static_cast<uint16>(Row[Offset] | (Row[Offset + 1] << 8)));
	}
	for (uint32 Offset : {124u, 128u, 132u, 136u, 140u})
	{
		AppendTestU32(Preimage, ReadTestU32(Row + Offset));
	}
	static constexpr ANSICHAR PlacementDomain[] = "MattekarBiomePlacementV1";
	SHA256_CTX Context;
	SHA256_Init(&Context);
	SHA256_Update(&Context, PlacementDomain, sizeof(PlacementDomain));
	SHA256_Update(&Context, Preimage.GetData(), Preimage.Num());
	SHA256_Final(Row + 144, &Context);
	static constexpr ANSICHAR RankDomain[] = "MattekarBiomeQualityRankV1";
	SHA256_Init(&Context);
	SHA256_Update(&Context, RankDomain, sizeof(RankDomain));
	SHA256_Update(&Context, Row + 144, 32);
	SHA256_Final(Row + 176, &Context);
}

static void RehashAcbxSection(TArray<uint8>& Bytes, int32 SectionIndex)
{
	static constexpr int32 DirectoryStart = 336;
	static constexpr int32 DirectoryStride = 64;
	uint8* Entry = Bytes.GetData() + DirectoryStart + SectionIndex * DirectoryStride;
	const uint64 Offset = ReadTestU64(Entry + 8);
	const uint64 Size = ReadTestU64(Entry + 16);
	SHA256(Bytes.GetData() + Offset, static_cast<size_t>(Size), Entry + 32);
}

static void RehashAcbdPlacementAndBlockSections(TArray<uint8>& Bytes)
{
	static constexpr int32 DirectoryStart = 336;
	static constexpr int32 DirectoryStride = 64;
	static constexpr int32 TestPlacementStride = 216;
	uint8* PlacementEntry = Bytes.GetData() + DirectoryStart + DirectoryStride;
	const uint64 PlacementOffset = ReadTestU64(PlacementEntry + 8);
	const uint64 PlacementBytes = ReadTestU64(PlacementEntry + 16);
	SHA256(Bytes.GetData() + PlacementOffset, static_cast<size_t>(PlacementBytes),
		PlacementEntry + 32);
	uint8* BlockEntry = Bytes.GetData() + DirectoryStart;
	const uint64 BlockOffset = ReadTestU64(BlockEntry + 8);
	const uint32 BlockCount = ReadTestU32(BlockEntry + 4);
	for (uint32 BlockIndex = 0; BlockIndex < BlockCount; ++BlockIndex)
	{
		uint8* BlockRow = Bytes.GetData() + BlockOffset + BlockIndex * 88u;
		const uint32 Start = ReadTestU32(BlockRow + 40);
		const uint32 Count = ReadTestU32(BlockRow + 44);
		SHA256(Bytes.GetData() + PlacementOffset + Start * TestPlacementStride,
			static_cast<size_t>(Count) * TestPlacementStride, BlockRow + 56);
	}
	const uint64 BlockBytes = ReadTestU64(BlockEntry + 16);
	SHA256(Bytes.GetData() + BlockOffset, static_cast<size_t>(BlockBytes), BlockEntry + 32);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeDressingStaticRuntimeTest,
	"Mattekar.Biome.P1BStaticRuntime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace AcBiomeDressingTestsPrivate
{
static void CheckPlacementTransforms(
	FAutomationTestBase& Test, const FAcBiomeDressingBlock* Complete,
	const FAcBiomeDressingBlock* Failed)
{
	FAcBiomeDressingPlacement TiltedPlacement = Complete->Placements[0];
	TiltedPlacement.YawTurnI16 = 8192;
	TiltedPlacement.PitchTurnI16 = 4096;
	TiltedPlacement.RollTurnI16 = 0;
	const FVector TiltedUp = TiltedPlacement.MakeLocalTransform().GetRotation().RotateVector(
		FVector::UpVector);
	Test.TestTrue(TEXT("surface tilt maps local up while yaw remains tangent"),
		TiltedUp.Equals(FVector(-FMath::Sqrt(0.5), 0.0, FMath::Sqrt(0.5)), 0.001));
	TiltedPlacement.PitchTurnI16 = 0;
	TiltedPlacement.RollTurnI16 = 4096;
	const FVector RolledUp = TiltedPlacement.MakeLocalTransform().GetRotation().RotateVector(
		FVector::UpVector);
	Test.TestTrue(TEXT("surface roll maps local up while yaw remains tangent"),
		RolledUp.Equals(FVector(0.0, FMath::Sqrt(0.5), FMath::Sqrt(0.5)), 0.001));
	Test.TestEqual(TEXT("complete block status"), static_cast<uint8>(Complete->Status),
		static_cast<uint8>(EAcBiomeDressingBlockStatus::Complete));
	Test.TestEqual(TEXT("failed block status"), static_cast<uint8>(Failed->Status),
		static_cast<uint8>(EAcBiomeDressingBlockStatus::FailedEmpty));
	Test.TestEqual(TEXT("complete block placements"), Complete->Placements.Num(), 2);
	Test.TestEqual(TEXT("failed block is empty"), Failed->Placements.Num(), 0);
	Test.TestTrue(TEXT("variation zero is bounded"),
		Complete->Placements[0].Variation01 >= 0.0f &&
		Complete->Placements[0].Variation01 <= 1.0f);
	Test.TestTrue(TEXT("fixture variations differ"),
		!FMath::IsNearlyEqual(Complete->Placements[0].Variation01,
			Complete->Placements[1].Variation01));
	FAcBiomeDressingPlacement GrassVariation = Complete->Placements[0];
	GrassVariation.SpeciesKey = TEXT("species/short-grass");
	GrassVariation.ScaleQ16_16 = 65536;
	GrassVariation.PlacementKey.Bytes[4] = 0;
	GrassVariation.PlacementKey.Bytes[5] = 255;
	Test.TestTrue(TEXT("short grass receives stable independent width and height variation"),
		GrassVariation.MakeLocalTransform().GetScale3D().Equals(
			FVector(0.90, 0.90, 1.18), 0.001));
	GrassVariation.PlacementKey.Bytes[4] = 255;
	Test.TestTrue(TEXT("short grass width never exceeds the baked footprint"),
		GrassVariation.MakeLocalTransform().GetScale3D().Equals(
			FVector(1.0, 1.0, 1.18), 0.001));
	GrassVariation.PlacementKey.Bytes[5] = 0;
	Test.TestTrue(TEXT("short grass lower sward height stays bounded"),
		GrassVariation.MakeLocalTransform().GetScale3D().Equals(
			FVector(1.0, 1.0, 0.62), 0.001));
	GrassVariation.SpeciesKey = TEXT("species/desert-pebble");
	Test.TestTrue(TEXT("non-grass authored species keep their uniform scale"),
		GrassVariation.MakeLocalTransform().GetScale3D().Equals(FVector::OneVector));
}

static void CheckCorruptionFailsClosed(
	FAutomationTestBase& Test, const TArray<uint8>& Bytes, const TArray<uint8>& ExclusionBytes)
{
	FString Error;
	TArray<uint8> Truncated = Bytes;
	Truncated.SetNum(Truncated.Num() - 1);
	Error.Reset();
	Test.TestFalse(TEXT("truncated ACBD fails closed"),
		FAcBiomeDressingArtifact::Parse(Truncated, Error).IsValid());
	Test.TestFalse(TEXT("truncated ACBD reports a diagnostic"), Error.IsEmpty());
	TArray<uint8> Corrupt = Bytes;
	Corrupt[800] ^= 0x01;
	Error.Reset();
	Test.TestFalse(TEXT("corrupt ACBD fails closed"),
		FAcBiomeDressingArtifact::Parse(Corrupt, Error).IsValid());
	Test.TestFalse(TEXT("corrupt ACBD reports a diagnostic"), Error.IsEmpty());
	TArray<uint8> WrongDependency = Bytes;
	WrongDependency[200] ^= 0x01;
	Error.Reset();
	Test.TestFalse(TEXT("ACBD with wrong exact ACBX dependency fails paired validation"),
		FAcBiomePreparedArtifacts::Parse(
			ExclusionBytes, WrongDependency, Error).IsValid());
	Test.TestFalse(TEXT("wrong ACBX dependency reports a diagnostic"), Error.IsEmpty());
	TArray<uint8> CorruptExclusion = ExclusionBytes;
	CorruptExclusion[900] ^= 0x01;
	Error.Reset();
	Test.TestFalse(TEXT("corrupt ACBX fails paired validation"),
		FAcBiomePreparedArtifacts::Parse(CorruptExclusion, Bytes, Error).IsValid());
	Test.TestFalse(TEXT("corrupt ACBX reports a diagnostic"), Error.IsEmpty());
	TArray<uint8> SemanticNeighborTamper = ExclusionBytes;
	const uint8* NeighborDirectory = SemanticNeighborTamper.GetData() + 336 + 4 * 64;
	const uint64 NeighborOffset = ReadTestU64(NeighborDirectory + 8);
	SemanticNeighborTamper[NeighborOffset + 4] ^= 0x01;
	RehashAcbxSection(SemanticNeighborTamper, 4);
	Error.Reset();
	Test.TestFalse(TEXT("rehashed ACBX neighbor semantic tamper fails closed"),
		FAcBiomeExclusionArtifact::Parse(SemanticNeighborTamper, Error).IsValid());
	Test.TestFalse(TEXT("neighbor semantic tamper reports a diagnostic"), Error.IsEmpty());
	TArray<uint8> SemanticZoneTamper = ExclusionBytes;
	const uint8* ZoneDirectory = SemanticZoneTamper.GetData() + 336 + 1 * 64;
	const uint64 ZoneOffset = ReadTestU64(ZoneDirectory + 8);
	SemanticZoneTamper[ZoneOffset + 40] ^= 0x01;
	RehashAcbxSection(SemanticZoneTamper, 1);
	Error.Reset();
	Test.TestFalse(TEXT("rehashed ACBX zone identity tamper fails closed"),
		FAcBiomeExclusionArtifact::Parse(SemanticZoneTamper, Error).IsValid());
	Test.TestFalse(TEXT("zone identity tamper reports a diagnostic"), Error.IsEmpty());
	TArray<uint8> ExcludedPlacement = Bytes;
	uint8* PlacementDirectory = ExcludedPlacement.GetData() + 336 + 64;
	const uint64 PlacementOffset = ReadTestU64(PlacementDirectory + 8);
	uint8* PlacementRow = ExcludedPlacement.GetData() + PlacementOffset;
	WriteTestU32(PlacementRow + 72, 0);
	WriteTestU32(PlacementRow + 76, 1);
	RewritePlacementIdentity(PlacementRow, "profile/temperate", "species/grass-blade");
	RehashAcbdPlacementAndBlockSections(ExcludedPlacement);
	Error.Reset();
	Test.TestTrue(TEXT("excluded-placement ACBD remains internally valid"),
		FAcBiomeDressingArtifact::Parse(ExcludedPlacement, Error).IsValid());
	Test.TestFalse(TEXT("internally valid ACBD placement excluded by ACBX fails paired closure"),
		FAcBiomePreparedArtifacts::Parse(
			ExclusionBytes, ExcludedPlacement, Error).IsValid());
	Test.TestFalse(TEXT("excluded placement reports a paired diagnostic"), Error.IsEmpty());
}

static void CheckSpeciesCoverage(
	FAutomationTestBase& Test,
	const TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe>& Prepared,
	const TArray<FAcBiomeSpeciesBinding>& Bindings, const TArray<uint8>& Bytes)
{
	FString Error;
	TArray<FString> BoundSpeciesKeys;
	for (const FAcBiomeSpeciesBinding& Binding : Bindings)
	{
		BoundSpeciesKeys.Add(Binding.SpeciesKey);
	}
	Error.Reset();
	FAcBiomeUnboundSpeciesSummary Unbound;
	Test.TestTrue(TEXT("provider coverage accepts every emitted species"),
		Prepared->GetDressing()->ValidateSpeciesCoverage(
			BoundSpeciesKeys, true, 8, 32, Error, &Unbound));
	Test.TestEqual(TEXT("complete coverage drops zero placements"), Unbound.DroppedPlacementCount, 0);
	BoundSpeciesKeys.Pop();
	Error.Reset();
	Test.TestTrue(TEXT("provider coverage tolerates one unbound species when others are bound"),
		Prepared->GetDressing()->ValidateSpeciesCoverage(
			BoundSpeciesKeys, true, 8, 32, Error, &Unbound));
	Test.TestEqual(TEXT("partial coverage reports only the unbound species placements"),
		Unbound.DroppedPlacementCount, 1);
	Test.TestEqual(TEXT("partial coverage names the unbound species"),
		Unbound.PlacementCountsBySpecies.FindRef(TEXT("species/fern-clump")), 1);
	TArray<FString> UnrelatedSpeciesKeys = {TEXT("species/unrelated")};
	Error.Reset();
	Test.TestFalse(TEXT("provider coverage rejects an artifact when zero admitted placements match"),
		Prepared->GetDressing()->ValidateSpeciesCoverage(
			UnrelatedSpeciesKeys, true, 8, 32, Error, &Unbound));
	Test.TestFalse(TEXT("zero-match coverage rejection reports a diagnostic"), Error.IsEmpty());
	TArray<uint8> RestoredCoverageBytes = Bytes;
	uint8* RestoredPlacementDirectory = RestoredCoverageBytes.GetData() + 336 + 64;
	const uint64 RestoredPlacementOffset = ReadTestU64(RestoredPlacementDirectory + 8);
	uint8* RestoredOnlyPlacement = RestoredCoverageBytes.GetData() + RestoredPlacementOffset;
	WriteTestU32(RestoredOnlyPlacement + 212,
		AcBiomePlacementFlags::FineStaticClearance |
		AcBiomePlacementFlags::RemasteredOnly);
	RehashAcbdPlacementAndBlockSections(RestoredCoverageBytes);
	Error.Reset();
	TSharedPtr<const FAcBiomeDressingArtifact, ESPMode::ThreadSafe> RestoredCoverageArtifact =
		FAcBiomeDressingArtifact::Parse(RestoredCoverageBytes, Error);
	Test.TestTrue(TEXT("Restored coverage fixture parses"), RestoredCoverageArtifact.IsValid());
	TArray<FString> RestoredSpeciesKeys = {TEXT("species/fern-clump")};
	if (RestoredCoverageArtifact)
	{
		Error.Reset();
		Test.TestTrue(TEXT("Restored coverage skips an unbound Remastered-only species"),
			RestoredCoverageArtifact->ValidateSpeciesCoverage(
				RestoredSpeciesKeys, false, 8, 32, Error, &Unbound));
		Test.TestEqual(TEXT("Restored coverage drops zero placements for non-admitted Remastered-only species"),
			Unbound.DroppedPlacementCount, 0);
		Error.Reset();
		Test.TestTrue(TEXT("Remastered coverage reports the unbound admitted species without failing the whole provider"),
			RestoredCoverageArtifact->ValidateSpeciesCoverage(
				RestoredSpeciesKeys, true, 8, 32, Error, &Unbound));
		Test.TestEqual(TEXT("Remastered coverage records the unbound admitted placement"),
			Unbound.DroppedPlacementCount, 1);
		Test.TestEqual(TEXT("Remastered coverage names the unbound admitted species"),
			Unbound.PlacementCountsBySpecies.FindRef(TEXT("species/grass-blade")), 1);
	}
}

static void CheckDomainCommitValidation(
	FAutomationTestBase& Test, UAcBiomeDressingDomain* Domain,
	const TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe>& Prepared,
	const TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe>& DynamicBounds,
	const TArray<uint8>& DynamicBoundsBytes, const TArray<FAcBiomeSpeciesBinding>& Bindings)
{
	FString Error;
	Error.Reset();
	Test.TestFalse(TEXT("domain rejects a missing prepared pair"),
		Domain->CommitPreparedArtifact(nullptr, Bindings, 1, Error));
	Test.TestFalse(TEXT("missing prepared pair reports a diagnostic"), Error.IsEmpty());
	Error.Reset();
	Test.TestFalse(TEXT("domain rejects a zero provider generation"),
		Domain->CommitPreparedArtifact(Prepared, Bindings, 0, Error));
	Test.TestFalse(TEXT("zero provider generation reports a diagnostic"), Error.IsEmpty());
	Error.Reset();
	Test.TestFalse(TEXT("domain rejects a candidate without provider-supplied ACBO"),
		Domain->CommitPreparedArtifact(Prepared, Bindings, 1, Error));
	Test.TestFalse(TEXT("missing ACBO reports a diagnostic"), Error.IsEmpty());
	Test.TestEqual(TEXT("Setup model ids use the setup semantic namespace"),
		UAcBiomeDressingDomain::MakeDynamicBoundSemanticKey(0x02000001u),
		FString(TEXT("setup/0x02000001")));
	Test.TestEqual(TEXT("GfxObj model ids use the gfx semantic namespace"),
		UAcBiomeDressingDomain::MakeDynamicBoundSemanticKey(0x01002344u),
		FString(TEXT("gfx/0x01002344")));
	TArray<uint8> AlternateDynamicBoundsBytes = DynamicBoundsBytes;
	WriteTestU32(AlternateDynamicBoundsBytes.GetData() + 112, 2);
	TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe> AlternateDynamicBounds =
		FAcBiomeDynamicBoundsArtifact::Parse(AlternateDynamicBoundsBytes, Error);
	Test.TestTrue(TEXT("alternate valid ACBO parses"), AlternateDynamicBounds.IsValid());
	Error.Reset();
	Test.TestFalse(TEXT("Prepare validation rejects ACBO bytes not bound by the prepared ACBX"),
		Domain->ValidatePreparedArtifact(
			Prepared, AlternateDynamicBounds, Bindings, 1, Error));
	Test.TestTrue(TEXT("Prepare validation reports the ACBO binding"), Error.Contains(TEXT("bind")));
	Test.TestEqual(TEXT("failed Prepare validation does not publish a generation"),
		Domain->GetArtifactGeneration(), static_cast<uint64>(0));
	Error.Reset();
	Test.TestFalse(TEXT("atomic test commit rejects ACBO bytes not bound by the prepared ACBX"),
		Domain->CommitPreparedArtifactForTesting(
			Prepared, AlternateDynamicBounds, Bindings, 1, Error));
	Test.TestTrue(TEXT("ACBO identity mismatch reports the binding"), Error.Contains(TEXT("bind")));
	Test.TestEqual(TEXT("rejected atomic test commit leaves no artifact generation"),
		Domain->GetArtifactGeneration(), static_cast<uint64>(0));
	Error.Reset();
	Test.TestTrue(TEXT("prepared artifact commits"),
		Domain->CommitPreparedArtifactForTesting(
			Prepared, DynamicBounds, Bindings, 1, Error));
	Test.TestEqual(TEXT("commit diagnostic"), Error, FString());
	Error.Reset();
	Test.TestFalse(TEXT("failed atomic replacement rejects incompatible ACBO"),
		Domain->CommitPreparedArtifactForTesting(
			Prepared, AlternateDynamicBounds, Bindings, 2, Error));
	Test.TestEqual(TEXT("failed atomic replacement retains the committed generation"),
		Domain->GetArtifactGeneration(), static_cast<uint64>(1));
}
}

bool FAcBiomeDressingStaticRuntimeTest::RunTest(const FString&)
{
	const FString FixturePath = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("biome"), TEXT("p0"),
		TEXT("contracts_v1"), TEXT("biome_dressing.acbd")));
	const FString ExclusionFixturePath = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("biome"), TEXT("p0"),
		TEXT("contracts_v1"), TEXT("biome_exclusions.acbx")));
	const FString DynamicBoundsFixturePath = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("biome"), TEXT("p0"),
		TEXT("contracts_v1"), TEXT("dynamic_bounds.acbo")));
	TArray<uint8> Bytes;
	TArray<uint8> ExclusionBytes;
	TArray<uint8> DynamicBoundsBytes;
	TestTrue(TEXT("ACBD fixture loads"), FFileHelper::LoadFileToArray(Bytes, *FixturePath));
	TestTrue(TEXT("ACBX fixture loads"),
		FFileHelper::LoadFileToArray(ExclusionBytes, *ExclusionFixturePath));
	TestTrue(TEXT("ACBO fixture loads for the domain"),
		FFileHelper::LoadFileToArray(DynamicBoundsBytes, *DynamicBoundsFixturePath));
	FString Error;
	TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> Prepared =
		FAcBiomePreparedArtifacts::Parse(ExclusionBytes, Bytes, Error);
	TestTrue(TEXT("paired ACBX/ACBD fixture validates"), Prepared.IsValid());
	TestEqual(TEXT("paired validation diagnostic"), Error, FString());
	if (!Prepared)
	{
		return false;
	}
	TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe> DynamicBounds =
		FAcBiomeDynamicBoundsArtifact::Parse(DynamicBoundsBytes, Error);
	TestTrue(TEXT("domain ACBO fixture validates"), DynamicBounds.IsValid());
	if (!DynamicBounds)
	{
		return false;
	}
	TSharedPtr<const FAcBiomeDressingArtifact, ESPMode::ThreadSafe> Artifact =
		Prepared->GetDressing();
	TestTrue(TEXT("ACBD fixture parses"), Artifact.IsValid());
	TestEqual(TEXT("ACBD parse diagnostic"), Error, FString());
	if (!Artifact)
	{
		return false;
	}
	TArray<uint32> Landblocks;
	Artifact->GetLandblocks(Landblocks);
	TestEqual(TEXT("fixture block count"), Landblocks.Num(), 2);
	TestEqual(TEXT("first block"), Landblocks[0], 0x0F5Au);
	TestEqual(TEXT("second block"), Landblocks[1], 0x0F5Bu);
	TestEqual(TEXT("fixture placement count"), Artifact->GetPlacementCount(), 2);
	const FAcBiomeDressingBlock* Complete = Artifact->FindBlock(0x0F5A);
	const FAcBiomeDressingBlock* Failed = Artifact->FindBlock(0x0F5B);
	TestNotNull(TEXT("complete block exists"), Complete);
	TestNotNull(TEXT("failed-empty block exists"), Failed);
	if (!Complete || !Failed)
	{
		return false;
	}

	AcBiomeDressingTestsPrivate::CheckPlacementTransforms(*this, Complete, Failed);

	AcBiomeDressingTestsPrivate::CheckCorruptionFailsClosed(*this, Bytes, ExclusionBytes);

	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	TestNotNull(TEXT("editor world exists"), World);
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(
		nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	TestNotNull(TEXT("synthetic species mesh loads"), Mesh);
	if (!World || !Mesh)
	{
		return false;
	}
	TArray<FAcBiomeSpeciesBinding> Bindings;
	for (const TCHAR* Species : {TEXT("species/grass-blade"), TEXT("species/fern-clump")})
	{
		FAcBiomeSpeciesBinding& Binding = Bindings.AddDefaulted_GetRef();
		Binding.SpeciesKey = Species;
		Binding.Mesh = Mesh;
		Binding.MeshCandidateIdentity = FString::Printf(TEXT("test:%s:mesh"), Species);
		Binding.MaterialCandidateIdentity = FString::Printf(TEXT("test:%s:material"), Species);
		Binding.LodPolicy = TEXT("test-static");
	}

	AcBiomeDressingTestsPrivate::CheckSpeciesCoverage(*this, Prepared, Bindings, Bytes);
	UAcBiomeDressingDomain* Domain = NewObject<UAcBiomeDressingDomain>(World);
	TestNotNull(TEXT("biome domain creates"), Domain);

	AcBiomeDressingTestsPrivate::CheckDomainCommitValidation(
		*this, Domain, Prepared, DynamicBounds, DynamicBoundsBytes, Bindings);

	Domain->SetResidentLandblocksForTesting({0x0F5A});
	Domain->SetBuildInstancesPerTickForTesting(1);
	AcBiomeDressingTestsPrivate::FBiomeTestPresentationProvider PresentationProvider;
	FAcCoherentPresentationFrameV1 Presentation;
	Presentation.SourceEpoch = {1, 1, 1};
	Presentation.SourceFrameIndex = 1;
	Presentation.bCoherent = true;
	Presentation.bInWorld = true;
	Presentation.bObjectTableComplete = true;
	PresentationProvider.Publish(Presentation);
	FAcFrameContextV2 Context;
	Context.World = World;
	Context.bInWorld = true;
	Context.PresentationProvider.Provider = &PresentationProvider;
	TOptional<FVector> AbsoluteMesoLocationBeforeRebase;
	AcBiomeDressingTestsPrivate::CheckBuildAndCull(*this, Domain, Context, World, Complete,
		PresentationProvider, Presentation, AbsoluteMesoLocationBeforeRebase);

	AcBiomeDressingTestsPrivate::CheckStreamOutAndRebuild(
		*this, Domain, Context, World, AbsoluteMesoLocationBeforeRebase);

	UAcTeleportGate* CoveringGate = NewObject<UAcTeleportGate>();
	CoveringGate->bHolding = true;
	AcBiomeDressingTestsPrivate::CheckCoveredArrival(*this, Domain, Context, CoveringGate);

	AcBiomeDressingTestsPrivate::CheckResponseTablePressure(*this, Domain, Context);

	AcBiomeDressingTestsPrivate::CheckQualityAndOwnership(
		*this, Domain, Prepared, DynamicBounds, Bindings, Context);
	return true;
}

#endif
