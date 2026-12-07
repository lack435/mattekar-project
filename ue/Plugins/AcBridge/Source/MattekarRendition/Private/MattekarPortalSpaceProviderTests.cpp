#include "MattekarRenditionSubsystem.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "MattekarRenditionCatalog.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarPortalSpaceProviderTest,
	"Mattekar.Rendition.Effects.PortalSpaceProvider",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarPortalSpaceProviderTest::RunTest(const FString&)
{
	const FString Base = FPaths::ProjectContentDir() / TEXT("Mattekar/Rendition/Base");
	TArray<uint8> EnvelopeBytes, CatalogBytes, AuthorityBytes;
	if (!FFileHelper::LoadFileToArray(EnvelopeBytes, *(Base / TEXT("rendition_pack.json"))) ||
		!FFileHelper::LoadFileToArray(CatalogBytes, *(Base / TEXT("rendition_catalog.bin"))) ||
		!FFileHelper::LoadFileToArray(AuthorityBytes, *(Base / TEXT("rendition_authority.json"))))
	{
		AddError(TEXT("Committed Base identity is missing"));
		return false;
	}
	FString Error;
	FMattekarRenditionEnvelopeSummary Envelope;
	FMattekarRenditionCatalogSummary Catalog;
	FMattekarRenditionAuthorityPolicySummary Authority;
	if (!FMattekarRenditionCatalog::ParseEnvelope(EnvelopeBytes, CatalogBytes, 0, Envelope, Error, &Catalog) ||
		!FMattekarRenditionRecords::ParseAuthorityPolicy(AuthorityBytes, false, Error, &Authority))
	{
		AddError(Error);
		return false;
	}
	FMattekarRenditionPackStatus Pack;
	Pack.Role = EMattekarRenditionPackRole::Base;
	Pack.State = EMattekarRenditionPackState::Accepted;
	Pack.PackId = Envelope.PackId;
	Pack.ContentId = Envelope.PackContentId;
	Pack.CatalogHash = Envelope.CatalogHash;
	TArray<FMattekarRenditionProviderRecord> Providers;
	if (!FMattekarRenditionDiscovery::BuildProviderSnapshotForTesting(
		MakeArrayView(&Pack, 1), MakeArrayView(&Catalog, 1), false, Providers, Error, &Authority))
	{
		AddError(Error);
		return false;
	}
	const FString Root = TEXT("/Game/Mattekar/RuntimeContent/");
	TArray<FString> Paths = {
		Root + TEXT("Effects/PortalSpace/SM_RemasteredPortalSpace_Prototype.SM_RemasteredPortalSpace_Prototype"),
		Root + TEXT("M_AcPortalBackdrop.M_AcPortalBackdrop"),
		Root + TEXT("M_AcPortalComposite.M_AcPortalComposite"),
		Root + TEXT("M_AcPortalWarp.M_AcPortalWarp"),
		Root + TEXT("M_AcPortalDissolve.M_AcPortalDissolve")};
	TestTrue(TEXT("Committed Base admits the complete portal bundle"),
		FMattekarRenditionProviderPlan::HasPortalSpaceProvider(Providers, Paths));
	const FString WarpPath = Paths[3];
	Paths[3] = Root + TEXT("WrongWarp.WrongWarp");
	TestFalse(TEXT("Loose sidecar paths cannot bypass the provider"),
		FMattekarRenditionProviderPlan::HasPortalSpaceProvider(Providers, Paths));
	Paths[3] = WarpPath;
	for (FMattekarRenditionProviderRecord& Provider : Providers)
	{
		if (Provider.ProvidesContract == TEXT("PortalSpaceTunnelV1"))
		{
			for (int32 Index = Provider.BundleObjects.Num() - 1; Index >= 0; --Index)
			{
				if (Provider.BundleObjects[Index].ProvidesContract == TEXT("PortalSpaceWarpV1"))
				{
					Provider.BundleObjects.RemoveAt(Index);
				}
			}
		}
	}
	TestFalse(TEXT("An incomplete portal bundle cannot publish Remastered"),
		FMattekarRenditionProviderPlan::HasPortalSpaceProvider(Providers, Paths));
	Providers.RemoveAll([](const FMattekarRenditionProviderRecord& Provider)
	{
		return Provider.ProvidesContract == TEXT("PortalSpaceTunnelV1");
	});
	TestFalse(TEXT("Unrelated providers cannot publish portal space"),
		FMattekarRenditionProviderPlan::HasPortalSpaceProvider(Providers, Paths));
	return true;
}

#endif
