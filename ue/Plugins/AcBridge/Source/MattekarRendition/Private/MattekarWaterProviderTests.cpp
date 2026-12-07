#include "MattekarRenditionSubsystem.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "MattekarRenditionCatalog.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace
{
	FMattekarRenditionRequestVector WaterRequest(EMattekarRenditionChoiceV1 Choice)
	{
		FMattekarRenditionRequestVector Request =
			FMattekarRenditionRequestVector::Uniform(EMattekarRenditionChoiceV1::Classic);
		Request.Set(EMattekarRenditionFamily::Water, Choice);
		return Request;
	}

	void AddWaterObject(
		FMattekarRenditionProviderRecord& Provider,
		const TCHAR* Contract, const TCHAR* ExpectedClass, const TCHAR* Path)
	{
		FMattekarRenditionProviderObject& Object = Provider.BundleObjects.AddDefaulted_GetRef();
		Object.TargetKey = Provider.TargetKey;
		Object.ExpectedClass = ExpectedClass;
		Object.ObjectPaths.Add(Path);
		Object.ProvidesContract = Contract;
		Object.ProvidesContractRevision = 1;
		Object.Relation = 2;
		Object.Family = EMattekarRenditionFamily::Water;
		Object.Rendition = Provider.Rendition;
		Object.bRequired = true;
	}

	FMattekarRenditionProviderRecord MakeWaterProvider(
		EMattekarRenditionChoiceV1 Rendition, const TCHAR* CandidateIdentity)
	{
		FMattekarRenditionProviderRecord Provider;
		Provider.TargetKey = {1, 7, 3, 1, 0, 0, 0, 1};
		Provider.ProvidesContract = TEXT("WaterPresentationBundleV1");
		Provider.ProvidesContractRevision = 1;
		Provider.Relation = 2;
		Provider.PackId = TEXT("water-provider-test");
		Provider.ProviderCandidateId = CandidateIdentity;
		Provider.Recipe = TEXT("water-provider-test-v1");
		Provider.RecipeRevision = 1;
		Provider.BundleFamilyMask =
			1u << static_cast<uint8>(EMattekarRenditionFamily::Water);
		Provider.Role = EMattekarRenditionPackRole::Base;
		Provider.Family = EMattekarRenditionFamily::Water;
		Provider.Rendition = Rendition;
		Provider.AuthorityPriority = 0;
		FMattekarRenditionCompatibilityTuple Exact;
		Exact.Requested = WaterRequest(Rendition);
		Exact.Effective = WaterRequest(Rendition);
		Provider.Compatibility.Add(Exact);
		if (Rendition == EMattekarRenditionChoiceV1::Restored)
		{
			FMattekarRenditionCompatibilityTuple Fallback;
			Fallback.Requested = WaterRequest(EMattekarRenditionChoiceV1::Remastered);
			Fallback.Effective = WaterRequest(EMattekarRenditionChoiceV1::Restored);
			Provider.Compatibility.Add(Fallback);
		}
		AddWaterObject(Provider, TEXT("WaterRouteDefinitionV1"),
			TEXT("/Script/Engine.DataAsset"), TEXT("/Game/Water/DA_Route.DA_Route"));
		AddWaterObject(Provider, TEXT("WaterSurfaceMaterialV1"),
			TEXT("/Script/Engine.MaterialInterface"), TEXT("/Game/Water/M_Surface.M_Surface"));
		AddWaterObject(Provider, TEXT("WaterSurfaceResponseV1"),
			TEXT("/Script/Engine.MaterialInterface"), TEXT("/Game/Water/M_Response.M_Response"));
		return Provider;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarWaterProviderPlanTest,
	"Mattekar.Rendition.WaterProviderPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarWaterProviderPlanTest::RunTest(const FString&)
{
	const FMattekarRenditionProviderRecord Restored = MakeWaterProvider(
		EMattekarRenditionChoiceV1::Restored, TEXT("water-restored"));
	const FMattekarRenditionProviderRecord Remastered = MakeWaterProvider(
		EMattekarRenditionChoiceV1::Remastered, TEXT("water-remastered"));
	const TArray<FMattekarRenditionProviderRecord> Providers{Restored, Remastered};
	TMap<FString, TArray<FMattekarRenditionProviderRecord>> Index;
	FString Error;
	FMattekarRenditionProviderPlan::BuildWaterPresentationIndex(Providers, Index, Error);
	TestEqual(TEXT("one exact water target is indexed"), Index.Num(), 1);
	TestEqual(TEXT("complete water bundles have no quarantine diagnostic"), Error, FString());

	FMattekarWaterPresentationResolution Resolution;
	TestTrue(TEXT("Restored request resolves the complete Restored bundle"),
		FMattekarRenditionProviderPlan::ResolveWaterPresentation(
			Index, 17, Restored.TargetKey, WaterRequest(EMattekarRenditionChoiceV1::Restored),
			Resolution));
	TestEqual(TEXT("Restored candidate identity"), Resolution.ProviderCandidateId,
		FString(TEXT("water-restored")));
	TestEqual(TEXT("provider authority role projects"), Resolution.ProviderRole,
		EMattekarRenditionPackRole::Base);
	TestEqual(TEXT("route definition projects"), Resolution.RouteDefinitionPath,
		FString(TEXT("/Game/Water/DA_Route.DA_Route")));
	TestEqual(TEXT("route material projects"), Resolution.RouteMaterialPath,
		FString(TEXT("/Game/Water/M_Surface.M_Surface")));
	TestEqual(TEXT("surface response material projects"),
		Resolution.SurfaceResponseMaterialPath,
		FString(TEXT("/Game/Water/M_Response.M_Response")));

	TestTrue(TEXT("Remastered request selects the exact Remastered candidate"),
		FMattekarRenditionProviderPlan::ResolveWaterPresentation(
			Index, 18, Restored.TargetKey, WaterRequest(EMattekarRenditionChoiceV1::Remastered),
			Resolution));
	TestEqual(TEXT("Remastered candidate identity"), Resolution.ProviderCandidateId,
		FString(TEXT("water-remastered")));
	TSet<FString> Excluded{TEXT("water-remastered")};
	TestTrue(TEXT("excluded Remastered candidate falls downward to Restored"),
		FMattekarRenditionProviderPlan::ResolveWaterPresentation(
			Index, 19, Restored.TargetKey, WaterRequest(EMattekarRenditionChoiceV1::Remastered),
			Resolution, &Excluded));
	TestEqual(TEXT("downward fallback identity"), Resolution.ProviderCandidateId,
		FString(TEXT("water-restored")));
	TestFalse(TEXT("Classic request cannot resolve a dedicated water candidate"),
		FMattekarRenditionProviderPlan::ResolveWaterPresentation(
			Index, 20, Restored.TargetKey, WaterRequest(EMattekarRenditionChoiceV1::Classic),
			Resolution));
	TestFalse(TEXT("zero catalog epoch fails closed"),
		FMattekarRenditionProviderPlan::ResolveWaterPresentation(
			Index, 0, Restored.TargetKey, WaterRequest(EMattekarRenditionChoiceV1::Restored),
			Resolution));
	const TArray<uint8> UnknownTarget{9, 9, 9};
	TestFalse(TEXT("different exact target cannot reuse the indexed bundle"),
		FMattekarRenditionProviderPlan::ResolveWaterPresentation(
			Index, 21, UnknownTarget, WaterRequest(EMattekarRenditionChoiceV1::Restored),
			Resolution));
	TMap<FString, TArray<FMattekarRenditionProviderRecord>> TamperedIndex = Index;
	FMattekarRenditionProviderObjectCollection& TamperedObjects =
		TamperedIndex.CreateIterator().Value()[0].BundleObjects;
	TamperedObjects.RemoveAt(TamperedObjects.Num() - 1);
	TestFalse(TEXT("mutated incomplete indexed bundle fails closed"),
		FMattekarRenditionProviderPlan::ResolveWaterPresentation(
			TamperedIndex, 22, Restored.TargetKey,
			WaterRequest(EMattekarRenditionChoiceV1::Restored), Resolution));
	TestTrue(TEXT("failed resolution leaves no partial object paths"),
		Resolution.RouteDefinitionPath.IsEmpty() && Resolution.RouteMaterialPath.IsEmpty() &&
		Resolution.SurfaceResponseMaterialPath.IsEmpty());

	FMattekarRenditionProviderRecord Unrelated = Restored;
	Unrelated.ProvidesContract = TEXT("WaterRouteMetadataV1");
	FMattekarRenditionProviderPlan::BuildWaterPresentationIndex(
		MakeArrayView(&Unrelated, 1), Index, Error);
	TestTrue(TEXT("other Water-family contracts are ignored without quarantine"),
		Index.IsEmpty() && Error.IsEmpty());

	FMattekarRenditionProviderRecord Incomplete = Restored;
	Incomplete.BundleObjects.RemoveAt(Incomplete.BundleObjects.Num() - 1);
	FMattekarRenditionProviderPlan::BuildWaterPresentationIndex(
		MakeArrayView(&Incomplete, 1), Index, Error);
	TestTrue(TEXT("incomplete water bundle is quarantined"), Index.IsEmpty());
	TestTrue(TEXT("incomplete water bundle reports a diagnostic"),
		Error.Contains(TEXT("incomplete")));
	return true;
}

// ADR 0031 P5C follow-up: the packaged proof reaches dedicated-timeout because the Water family
// resolves to Classic with an empty WaterPresentationProviders index. The synthetic plan test above
// proves a well-formed Base-role water provider IS admitted, so the fault is upstream, in the
// discovery PROJECTION of the real committed Base catalog. This runs that exact projection
// (ParseEnvelope -> BuildProviderRecords -> BuildWaterPresentationIndex) against the committed
// ue/Content/Mattekar/Rendition/Base bytes, with no cook. If it reproduces the empty index, the
// fault is in the committed data/projection and reproduces everywhere; if it admits water, the
// committed data is sound and the packaged fault is staging/mount-specific (publish_base_identity,
// IoStore) rather than the provider projection.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarCommittedBaseWaterDiscoveryTest,
	"Mattekar.Rendition.P5C.CommittedBaseWaterDiscovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarCommittedBaseWaterDiscoveryTest::RunTest(const FString&)
{
	const FString BaseDir = FPaths::Combine(
		FPaths::ProjectContentDir(), TEXT("Mattekar"), TEXT("Rendition"), TEXT("Base"));
	const FString EnvelopePath = FPaths::Combine(BaseDir, TEXT("rendition_pack.json"));
	const FString CatalogPath = FPaths::Combine(BaseDir, TEXT("rendition_catalog.bin"));
	const FString AuthorityPath = FPaths::Combine(BaseDir, TEXT("rendition_authority.json"));

	TArray<uint8> EnvelopeBytes;
	TArray<uint8> CatalogBytes;
	TArray<uint8> AuthorityBytes;
	// These are source-controlled Base sidecars, so they are always present in an editor checkout
	// (this is an EditorContext test). Absence is a real misconfiguration, not a reason to pass
	// silently -- fail so a missing/desynced Base pack is caught rather than vacuously green.
	if (!FFileHelper::LoadFileToArray(EnvelopeBytes, *EnvelopePath) ||
		!FFileHelper::LoadFileToArray(CatalogBytes, *CatalogPath) ||
		!FFileHelper::LoadFileToArray(AuthorityBytes, *AuthorityPath))
	{
		AddError(FString::Printf(
			TEXT("committed Base rendition sidecars are missing under %s"), *BaseDir));
		return false;
	}

	FString Error;
	FMattekarRenditionEnvelopeSummary Envelope;
	FMattekarRenditionCatalogSummary Catalog;
	if (!FMattekarRenditionCatalog::ParseEnvelope(
			EnvelopeBytes, CatalogBytes, /*ExpectedRole=*/0, Envelope, Error, &Catalog))
	{
		AddError(FString::Printf(TEXT("committed Base envelope/catalog did not parse: %s"), *Error));
		return false;
	}
	FMattekarRenditionAuthorityPolicySummary Authority;
	if (!FMattekarRenditionRecords::ParseAuthorityPolicy(
			AuthorityBytes, /*bForShipping=*/false, Error, &Authority))
	{
		AddError(FString::Printf(TEXT("committed Base authority did not parse: %s"), *Error));
		return false;
	}

	FMattekarRenditionPackStatus Pack;
	Pack.Role = EMattekarRenditionPackRole::Base;
	Pack.State = EMattekarRenditionPackState::Accepted;
	Pack.PackId = Envelope.PackId;
	Pack.ContentId = Envelope.PackContentId;
	Pack.CatalogHash = Envelope.CatalogHash;

	TArray<FMattekarRenditionProviderRecord> Providers;
	FString Diagnostic;
	const bool bProjected = FMattekarRenditionDiscovery::BuildProviderSnapshotForTesting(
		MakeArrayView(&Pack, 1), MakeArrayView(&Catalog, 1),
		/*bAllowDevelopmentPreview=*/false, Providers, Diagnostic, &Authority);
	AddInfo(FString::Printf(
		TEXT("committed Base projection: accepted=%d total_providers=%d diagnostic='%s'"),
		bProjected ? 1 : 0, Providers.Num(),
		Diagnostic.IsEmpty() ? TEXT("<none>") : *Diagnostic));
	TestTrue(TEXT("committed Base catalog projects its provider snapshot"), bProjected);
	TestEqual(TEXT("committed Base projection has no quarantine diagnostic"),
		Diagnostic, FString());

	int32 DiscoveredWaterProviders = 0;
	for (const FMattekarRenditionProviderRecord& Provider : Providers)
	{
		if (Provider.Family != EMattekarRenditionFamily::Water)
		{
			continue;
		}
		++DiscoveredWaterProviders;
		AddInfo(FString::Printf(
			TEXT("committed Base water provider: rendition=%d contract='%s' contract_rev=%u "
				 "relation=%u family_mask=0x%x candidate='%s' compatibility=%d "
				 "authority_priority=%d bundle_objects=%d"),
			static_cast<int32>(Provider.Rendition), *Provider.ProvidesContract,
			Provider.ProvidesContractRevision, static_cast<uint32>(Provider.Relation),
			Provider.BundleFamilyMask,
			Provider.ProviderCandidateId.IsEmpty()
				? TEXT("<empty>") : *Provider.ProviderCandidateId,
			Provider.Compatibility.Num(), static_cast<int32>(Provider.AuthorityPriority),
			Provider.BundleObjects.Num()));
	}

	TMap<FString, TArray<FMattekarRenditionProviderRecord>> WaterIndex;
	FString WaterError;
	FMattekarRenditionProviderPlan::BuildWaterPresentationIndex(
		Providers, WaterIndex, WaterError);
	AddInfo(FString::Printf(
		TEXT("committed Base water index: discovered_water=%d index_targets=%d plan_error='%s'"),
		DiscoveredWaterProviders, WaterIndex.Num(),
		WaterError.IsEmpty() ? TEXT("<none>") : *WaterError));

	// The correct end-state: the committed Base catalog projects at least one dedicated water
	// provider and the water index admits exactly the one shared target. This is the self-contained
	// guard that dedicated water stays wired into the shipped Base catalog (a future build_p2_base
	// change dropping water fails here).
	TestTrue(TEXT("committed Base catalog projects a dedicated water provider"),
		DiscoveredWaterProviders > 0);
	TestEqual(TEXT("committed Base water index admits the single water target"),
		WaterIndex.Num(), 1);
	TestEqual(TEXT("committed Base water index has no quarantine diagnostic"),
		WaterError, FString());
	return true;
}

#endif
