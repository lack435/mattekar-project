#include "MattekarRenditionSubsystem.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "MattekarRenditionCatalog.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarRestoredEnvironmentDiscoveryTest,
	"Mattekar.Rendition.Environment.RestoredLocalDiscovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Issue #1682: the committed Base offers Environment at Classic and Remastered only (mask 0x05);
// the Local set the player's installer builds adds the Restored biome bundle (three retail Setups
// plus the placement-set parent), so Environment becomes Restored-capable (0x07), the Base
// authority's LOCAL_ONLY rows project it, and a Restored request resolves each species to its
// retail Setup. The Local catalog bytes are the tools/rendition/make_fixtures.py fixture.
bool FMattekarRestoredEnvironmentDiscoveryTest::RunTest(const FString&)
{
	const FString Base = FPaths::ProjectContentDir() / TEXT("Mattekar/Rendition/Base");
	const FString LocalFixture = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("fixtures"), TEXT("rendition"),
		TEXT("restored-environment-local"), TEXT("rendition_catalog.bin")));
	TArray<uint8> EnvelopeBytes, BaseCatalogBytes, AuthorityBytes, LocalCatalogBytes;
	if (!FFileHelper::LoadFileToArray(EnvelopeBytes, *(Base / TEXT("rendition_pack.json"))) ||
		!FFileHelper::LoadFileToArray(BaseCatalogBytes, *(Base / TEXT("rendition_catalog.bin"))) ||
		!FFileHelper::LoadFileToArray(AuthorityBytes, *(Base / TEXT("rendition_authority.json"))) ||
		!FFileHelper::LoadFileToArray(LocalCatalogBytes, *LocalFixture))
	{
		AddError(TEXT("committed Base identity or the Restored Environment Local fixture is missing"));
		return false;
	}
	FString Error;
	FMattekarRenditionEnvelopeSummary Envelope;
	FMattekarRenditionCatalogSummary Catalogs[2];
	FMattekarRenditionAuthorityPolicySummary Authority;
	if (!FMattekarRenditionCatalog::ParseEnvelope(
			EnvelopeBytes, BaseCatalogBytes, 0, Envelope, Error, &Catalogs[0]) ||
		!FMattekarRenditionRecords::ParseAuthorityPolicy(AuthorityBytes, false, Error, &Authority) ||
		!FMattekarRenditionCatalog::Parse(LocalCatalogBytes, Catalogs[1], Error))
	{
		AddError(Error);
		return false;
	}
	FMattekarRenditionPackStatus Packs[2];
	Packs[0].Role = EMattekarRenditionPackRole::Base;
	Packs[0].State = EMattekarRenditionPackState::Accepted;
	Packs[0].PackId = Envelope.PackId;
	Packs[0].ContentId = Envelope.PackContentId;
	Packs[0].CatalogHash = Envelope.CatalogHash;
	Packs[1].Role = EMattekarRenditionPackRole::Local;
	Packs[1].State = EMattekarRenditionPackState::Accepted;
	Packs[1].PackId = TEXT("classic-dat-local");
	// Any Local content identity: provider candidate ids bind to it, nothing here compares it.
	Packs[1].ContentId = FString::ChrN(64, TEXT('1'));

	const int32 Environment = static_cast<int32>(EMattekarRenditionFamily::Environment);
	TestEqual(TEXT("Base alone offers Environment at Classic and Remastered"),
		FMattekarRenditionDiscovery::MergeAvailableMasks(
			MakeArrayView(Packs, 1), MakeArrayView(Catalogs, 1))[Environment],
		static_cast<uint8>(0x05));
	TestEqual(TEXT("the Local Restored biome bundle makes Environment Restored-capable"),
		FMattekarRenditionDiscovery::MergeAvailableMasks(
			MakeArrayView(Packs), MakeArrayView(Catalogs))[Environment],
		static_cast<uint8>(0x07));

	TArray<FMattekarRenditionProviderRecord> Providers;
	if (!FMattekarRenditionDiscovery::BuildProviderSnapshotForTesting(
			MakeArrayView(Packs), MakeArrayView(Catalogs), false, Providers, Error, &Authority))
	{
		AddError(Error);
		return false;
	}
	const int32 RestoredEnvironmentProviders = Providers.FilterByPredicate(
		[](const FMattekarRenditionProviderRecord& Provider)
		{
			return Provider.Family == EMattekarRenditionFamily::Environment &&
				Provider.Rendition == EMattekarRenditionChoiceV1::Restored &&
				Provider.Role == EMattekarRenditionPackRole::Local;
		}).Num();
	TestEqual(TEXT("the committed Base authority projects the smaller Local composition"),
		RestoredEnvironmentProviders, 4);

	TMap<FString, TArray<FMattekarRenditionProviderRecord>> Index;
	FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(Providers, Index, Error);
	TestTrue(TEXT("no biome bundle is quarantined"), Error.IsEmpty());
	const FMattekarRenditionProviderRecord* Parent = Providers.FindByPredicate(
		[](const FMattekarRenditionProviderRecord& Provider)
		{
			return Provider.ProvidesContract == TEXT("BiomePlacementSetV1");
		});
	if (!TestNotNull(TEXT("the Restored placement-set parent is a provider"), Parent))
	{
		return false;
	}
	FMattekarRenditionRequestVector Request =
		FMattekarRenditionRequestVector::Uniform(EMattekarRenditionChoiceV1::Classic);
	Request.Set(EMattekarRenditionFamily::Environment, EMattekarRenditionChoiceV1::Restored);
	FMattekarBiomePresentationResolution Resolution;
	if (!TestTrue(TEXT("a Restored request resolves the Local biome bundle"),
			FMattekarRenditionProviderPlan::ResolveBiomePresentation(
				Index, 7, Parent->TargetKey, Request, Resolution)))
	{
		return false;
	}
	TestEqual(TEXT("the resolved bundle is Local"), static_cast<uint8>(Resolution.ProviderRole),
		static_cast<uint8>(EMattekarRenditionPackRole::Local));
	TestEqual(TEXT("three visible species resolve"), Resolution.Species.Num(), 3);
	const TMap<FString, uint32> ExpectedSetups = {
		{TEXT("species/desert-pebble"), 0x020003E0u},
		{TEXT("species/grass-blade"), 0x02001292u},
		{TEXT("species/obsidian-chip"), 0x020003E3u},
	};
	for (const TPair<FString, uint32>& Expected : ExpectedSetups)
	{
		const FMattekarBiomeSpeciesResolution* Species = Resolution.Species.FindByPredicate(
			[&Expected](const FMattekarBiomeSpeciesResolution& Candidate)
			{
				return Candidate.SpeciesKey == Expected.Key;
			});
		TestTrue(*FString::Printf(TEXT("%s resolves to its reviewed retail Setup"), *Expected.Key),
			Species != nullptr && Species->SetupId == Expected.Value && Species->MeshPath.IsEmpty());
	}
	return true;
}

#endif
