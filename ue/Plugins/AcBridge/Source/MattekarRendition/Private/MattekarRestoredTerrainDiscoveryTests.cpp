#include "MattekarRenditionSubsystem.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "MattekarRenditionCatalog.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarRestoredTerrainDiscoveryTest,
	"Mattekar.Rendition.WorldArt.RestoredTerrainLocalDiscovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Issue #1682: the committed Base offers World Art at Classic and Remastered only (mask 0x05); the
// Local set the player's installer builds adds the DAT-derived Restored terrain record, so World Art
// becomes Restored-capable (0x07) and the Base authority's LOCAL_ONLY row projects that record.
bool FMattekarRestoredTerrainDiscoveryTest::RunTest(const FString&)
{
	const FString Base = FPaths::ProjectContentDir() / TEXT("Mattekar/Rendition/Base");
	const FString LocalFixture = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("fixtures"), TEXT("rendition"),
		TEXT("restored-terrain-local"), TEXT("rendition_catalog.bin")));
	TArray<uint8> EnvelopeBytes, BaseCatalogBytes, AuthorityBytes, LocalCatalogBytes;
	if (!FFileHelper::LoadFileToArray(EnvelopeBytes, *(Base / TEXT("rendition_pack.json"))) ||
		!FFileHelper::LoadFileToArray(BaseCatalogBytes, *(Base / TEXT("rendition_catalog.bin"))) ||
		!FFileHelper::LoadFileToArray(AuthorityBytes, *(Base / TEXT("rendition_authority.json"))) ||
		!FFileHelper::LoadFileToArray(LocalCatalogBytes, *LocalFixture))
	{
		AddError(TEXT("committed Base identity or the Restored terrain Local fixture is missing"));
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

	const int32 WorldArt = static_cast<int32>(EMattekarRenditionFamily::WorldArt);
	TestEqual(TEXT("Base alone offers World Art at Classic and Remastered"),
		FMattekarRenditionDiscovery::MergeAvailableMasks(
			MakeArrayView(Packs, 1), MakeArrayView(Catalogs, 1))[WorldArt], static_cast<uint8>(0x05));
	TestEqual(TEXT("the Local Restored terrain record makes World Art Restored-capable"),
		FMattekarRenditionDiscovery::MergeAvailableMasks(MakeArrayView(Packs), MakeArrayView(Catalogs))[WorldArt],
		static_cast<uint8>(0x07));
	Packs[1].State = EMattekarRenditionPackState::Rejected;
	TestEqual(TEXT("a rejected Local set offers no Restored World Art"),
		FMattekarRenditionDiscovery::MergeAvailableMasks(MakeArrayView(Packs), MakeArrayView(Catalogs))[WorldArt],
		static_cast<uint8>(0x05));
	Packs[1].State = EMattekarRenditionPackState::Accepted;

	TArray<FMattekarRenditionProviderRecord> Providers;
	if (!FMattekarRenditionDiscovery::BuildProviderSnapshotForTesting(
			MakeArrayView(Packs), MakeArrayView(Catalogs), false, Providers, Error, &Authority))
	{
		AddError(Error);
		return false;
	}
	const FMattekarRenditionProviderRecord* Terrain = Providers.FindByPredicate(
		[](const FMattekarRenditionProviderRecord& Provider)
		{
			return Provider.Family == EMattekarRenditionFamily::WorldArt &&
				Provider.Rendition == EMattekarRenditionChoiceV1::Restored;
		});
	if (!TestNotNull(TEXT("the committed Base authority projects the Local Restored terrain record"),
			Terrain))
	{
		return false;
	}
	TestEqual(TEXT("the Restored terrain provider comes from the Local pack"),
		static_cast<uint8>(Terrain->Role), static_cast<uint8>(EMattekarRenditionPackRole::Local));
	TestEqual(TEXT("the Restored terrain provider keeps its terrain-array contract"),
		Terrain->ProvidesContract, FString(TEXT("WorldArtTerrainArrayV1")));
	return true;
}

#endif
