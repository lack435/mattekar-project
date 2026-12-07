#include "MattekarRenditionSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MattekarRenditionCatalog.h"
#include "MattekarRenditionProviderTestSupport.h"
#include "MattekarRenditionSubsystemInternal.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionSpellIconDiscoveryTest,
	"Mattekar.Rendition.P2.SpellIconDiscoveryFixture",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionSpellIconDiscoveryTest::RunTest(const FString&)
{
	const FString FixtureRoot = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("fixtures"),
		TEXT("rendition"), TEXT("p2-spell-icon-preview")));
	FMattekarRenditionDiscoveryRoots Roots;
	Roots.BaseRoot = FPaths::Combine(FixtureRoot, TEXT("missing-base"));
	Roots.LocalRoot = FPaths::Combine(FixtureRoot, TEXT("missing-local"));
	Roots.DevelopmentRoot = FixtureRoot;

	FMattekarRenditionStatusSnapshot Status;
	TArray<FMattekarRenditionProviderRecord> Providers;
	FString Error;
	TestTrue(TEXT("real fixture catalog discovers without a diagnostic"),
		FMattekarRenditionDiscovery::Discover(Roots, Status, Error, &Providers));
	TestTrue(TEXT("real fixture catalog discovery has no diagnostic"), Error.IsEmpty());
	TestEqual(TEXT("development catalog is not projected without explicit preview"),
		Providers.Num(), 0);

	Roots.bAllowDevelopmentPreview = true;
	TestTrue(TEXT("explicit preview still discovers the real fixture catalog"),
		FMattekarRenditionDiscovery::Discover(Roots, Status, Error, &Providers));
	TestTrue(TEXT("explicit preview discovery has no diagnostic"), Error.IsEmpty());
	TestEqual(TEXT("preview alone cannot bypass the immutable authority baseline"),
		Providers.Num(), 0);
	TArray<uint8> CatalogBytes;
	TestTrue(TEXT("spell icon fixture catalog loads"), FFileHelper::LoadFileToArray(
		CatalogBytes, *FPaths::Combine(FixtureRoot, TEXT("rendition_catalog.bin"))));
	FMattekarRenditionCatalogSummary Catalog;
	TestTrue(TEXT("spell icon fixture catalog parses"),
		FMattekarRenditionCatalog::Parse(CatalogBytes, Catalog, Error));
	const FMattekarRenditionCatalogSummary Catalogs[] = {Catalog};
	const FMattekarRenditionAuthorityPolicySummary Authority = MattekarRenditionProviderTestSupport::MakeTestAuthority(
		MakeArrayView(Catalogs), EMattekarRenditionAuthorityMode::DevelopmentOnly);
	Providers.Reset();
	TestTrue(TEXT("Development-authorized fixture projects"),
		FMattekarRenditionDiscovery::BuildProviderSnapshotForTesting(
			MakeArrayView(&Status.Packs[2], 1), MakeArrayView(Catalogs), true,
			Providers, Error, &Authority));
	TestEqual(TEXT("fixture projects exactly one authorized spell icon"),
		Providers.Num(), 1);
	if (Providers.Num() != 1)
	{
		return false;
	}
	TestEqual(TEXT("fixture provider pack identity"), Providers[0].PackId,
		FString(TEXT("p2-spell-icon-preview")));
	TestEqual(TEXT("fixture provider object path"), Providers[0].ObjectPaths[0],
		FString(TEXT("/Game/AcAssets/UI/SpellIcons/060029C7.060029C7")));

	TMap<uint64, FMattekarRenditionProviderRecord> ProviderIndex;
	FMattekarRenditionProviderPlan::BuildAcPortalIconIndex(
		Providers, ProviderIndex, Error);
	TestEqual(TEXT("fixture provider builds the bounded icon index"),
		ProviderIndex.Num(), 1);
	FMattekarRenditionAssetResolution Resolution;
	TestTrue(TEXT("fixture resolves through the production provider plan"),
		FMattekarRenditionProviderPlan::ResolveAcPortalIcon(
			ProviderIndex, 17, 0x060029C7, EMattekarRenditionIconUsage::Spell,
			EMattekarRenditionChoiceV1::Classic, Resolution));
	TestEqual(TEXT("fixture resolution preserves its object path"),
		Resolution.ObjectPath,
		FString(TEXT("/Game/AcAssets/UI/SpellIcons/060029C7.060029C7")));
	TestEqual(TEXT("fixture resolution binds the supplied catalog epoch"),
		Resolution.CatalogEpoch, 17ull);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionSetupMeshDiscoveryTest,
	"Mattekar.Rendition.P2.SetupMeshDiscoveryFixture",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionSetupMeshDiscoveryTest::RunTest(const FString&)
{
	const FString FixtureRoot = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("fixtures"),
		TEXT("rendition"), TEXT("p2-setup-mesh-preview")));
	FMattekarRenditionDiscoveryRoots Roots;
	Roots.BaseRoot = FPaths::Combine(FixtureRoot, TEXT("missing-base"));
	Roots.LocalRoot = FPaths::Combine(FixtureRoot, TEXT("missing-local"));
	Roots.DevelopmentRoot = FixtureRoot;
	Roots.bAllowDevelopmentPreview = true;

	FMattekarRenditionStatusSnapshot Status;
	TArray<FMattekarRenditionProviderRecord> Providers;
	FString Error;
	TestTrue(TEXT("Setup mesh fixture discovers without a diagnostic"),
		FMattekarRenditionDiscovery::Discover(Roots, Status, Error, &Providers));
	TestTrue(TEXT("Setup mesh fixture discovery has no diagnostic"), Error.IsEmpty());
	TestEqual(TEXT("Setup preview alone cannot bypass the immutable authority baseline"),
		Providers.Num(), 0);
	TArray<uint8> CatalogBytes;
	TestTrue(TEXT("Setup mesh fixture catalog loads"), FFileHelper::LoadFileToArray(
		CatalogBytes, *FPaths::Combine(FixtureRoot, TEXT("rendition_catalog.bin"))));
	FMattekarRenditionCatalogSummary Catalog;
	TestTrue(TEXT("Setup mesh fixture catalog parses"),
		FMattekarRenditionCatalog::Parse(CatalogBytes, Catalog, Error));
	const FMattekarRenditionCatalogSummary Catalogs[] = {Catalog};
	const FMattekarRenditionAuthorityPolicySummary Authority = MattekarRenditionProviderTestSupport::MakeTestAuthority(
		MakeArrayView(Catalogs), EMattekarRenditionAuthorityMode::DevelopmentOnly);
	Providers.Reset();
	TestTrue(TEXT("Development-authorized Setup fixture projects"),
		FMattekarRenditionDiscovery::BuildProviderSnapshotForTesting(
			MakeArrayView(&Status.Packs[2], 1), MakeArrayView(Catalogs), true,
			Providers, Error, &Authority));
	TestEqual(TEXT("fixture projects canonical and placement Setup meshes"),
		Providers.Num(), 2);

	TMap<FMattekarRenditionSetupMeshIndexKey,
		FMattekarRenditionProviderRecord> ProviderIndex;
	FMattekarRenditionProviderPlan::BuildAcPortalSetupMeshIndex(
		Providers, ProviderIndex, Error);
	TestEqual(TEXT("fixture builds the bounded Setup mesh index"),
		ProviderIndex.Num(), 2);
	FMattekarRenditionAssetResolution Resolution;
	TestTrue(TEXT("fixture canonical Setup mesh resolves through the production plan"),
		FMattekarRenditionProviderPlan::ResolveAcPortalSetupMesh(
			ProviderIndex, 29, 0x0200004E, {},
			EMattekarRenditionChoiceV1::Classic, Resolution));
	TestTrue(TEXT("fixture placement Setup mesh resolves through the production plan"),
		FMattekarRenditionProviderPlan::ResolveAcPortalSetupMesh(
			ProviderIndex, 29, 0x0200004E, 101,
			EMattekarRenditionChoiceV1::Classic, Resolution));
	TestTrue(TEXT("fixture placement path preserves the placement suffix"),
		Resolution.ObjectPath.Contains(TEXT("_p101")));
	TestEqual(TEXT("fixture resolution binds the supplied catalog epoch"),
		Resolution.CatalogEpoch, 29ull);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionWholeBundleProviderPlanTest,
	"Mattekar.Rendition.P2.WholeBundleProviderPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionWholeBundleProviderPlanTest::RunTest(const FString&)
{
	const FString FixturePath = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("fixtures"),
		TEXT("rendition"), TEXT("valid-full.mtrd")));
	TArray<uint8> Bytes;
	TestTrue(TEXT("dependency catalog fixture loads"),
		FFileHelper::LoadFileToArray(Bytes, *FixturePath));
	FMattekarRenditionCatalogSummary Catalog;
	FString Error;
	TestTrue(TEXT("dependency catalog fixture parses"),
		FMattekarRenditionCatalog::Parse(Bytes, Catalog, Error));
	TestTrue(TEXT("dependency fixture retains multiple candidates"),
		Catalog.RuntimeCandidates.Num() >= 2);
	bool bHasDependency = false;
	for (const FMattekarRenditionCatalogSummary::FRuntimeCandidate& Candidate :
		Catalog.RuntimeCandidates)
	{
		bHasDependency |= !Candidate.Dependencies.IsEmpty();
	}
	TestTrue(TEXT("dependency fixture retains its logical edge"), bHasDependency);

	FMattekarRenditionPackStatus Pack;
	Pack.Role = EMattekarRenditionPackRole::Development;
	Pack.State = EMattekarRenditionPackState::Accepted;
	Pack.PackId = TEXT("whole-bundle-fixture");
	Pack.ContentId = FString::ChrN(64, '1');
	TArray<FMattekarRenditionProviderRecord> Providers;
	const FMattekarRenditionCatalogSummary WholeCatalogs[] = {Catalog};
	const FMattekarRenditionAuthorityPolicySummary DevelopmentOnlyAuthority =
		MattekarRenditionProviderTestSupport::MakeTestAuthority(MakeArrayView(WholeCatalogs),
			EMattekarRenditionAuthorityMode::DevelopmentOnly);
	Error.Reset();
	TestTrue(TEXT("whole-snapshot provider planning succeeds"),
		FMattekarRenditionDiscovery::BuildProviderSnapshotForTesting(
			MakeArrayView(&Pack, 1), MakeArrayView(&Catalog, 1), true,
			Providers, Error, &DevelopmentOnlyAuthority));
	TestTrue(TEXT("whole-snapshot provider planning has no quarantine"), Error.IsEmpty());
	TestTrue(TEXT("dependency fixture projects target providers"), !Providers.IsEmpty());
	bool bHasCompleteClosure = false;
	bool bMatchedDependencyFreeIdentity = false;
	bool bMatchedDependencyBoundIdentity = false;
	for (const FMattekarRenditionProviderRecord& Provider : Providers)
	{
		TestEqual(TEXT("provider identity is lowercase SHA-256 hex"),
			Provider.ProviderCandidateId.Len(), 64);
		bHasCompleteClosure |= Provider.BundleObjects.Num() >= 2;
		if (Provider.BundleObjects.Num() == 1)
		{
			bMatchedDependencyFreeIdentity |= Provider.ProviderCandidateId ==
				TEXT("7d2a655288157cffbf49cbff8ecc071cc298cb91afadb68cbd05337f78e54bd3");
		}
		else if (Provider.BundleObjects.Num() >= 2)
		{
			bMatchedDependencyBoundIdentity |= Provider.ProviderCandidateId ==
				TEXT("51052629c3a16a943b1831bde8a23abfab9d2ba49c198d254bf60dbef83197f5");
		}
	}
	TestTrue(TEXT("dependency-bound provider carries its complete object closure"),
		bHasCompleteClosure);
	TestTrue(TEXT("dependency-free provider identity matches the Python reference"),
		bMatchedDependencyFreeIdentity);
	TestTrue(TEXT("dependency-bound provider identity matches the Python reference"),
		bMatchedDependencyBoundIdentity);

	// A production bundle may project hundreds of member records. Those records must
	// share one closure projection rather than deep-copying it once per member.
	FMattekarRenditionCatalogSummary SharedClosureCatalog = Catalog;
	bool bDuplicatedMember = false;
	for (auto& Candidate : SharedClosureCatalog.RuntimeCandidates)
	{
		if (!Candidate.Members.IsEmpty())
		{
			const auto DuplicatedMember = Candidate.Members[0];
			Candidate.Members.Add(DuplicatedMember);
			bDuplicatedMember = true;
			break;
		}
	}
	TestTrue(TEXT("shared-closure fixture duplicates one provider member"), bDuplicatedMember);
	const FMattekarRenditionAuthorityPolicySummary SharedClosureAuthority =
		MattekarRenditionProviderTestSupport::MakeTestAuthority(MakeArrayView(&SharedClosureCatalog, 1),
			EMattekarRenditionAuthorityMode::DevelopmentOnly);
	TArray<FMattekarRenditionProviderRecord> SharedClosureProviders;
	Error.Reset();
	TestTrue(TEXT("shared-closure provider planning succeeds"),
		FMattekarRenditionDiscovery::BuildProviderSnapshotForTesting(
			MakeArrayView(&Pack, 1), MakeArrayView(&SharedClosureCatalog, 1), true,
			SharedClosureProviders, Error, &SharedClosureAuthority));
	bool bFoundSharedClosure = false;
	for (int32 Left = 0; Left < SharedClosureProviders.Num(); ++Left)
	{
		for (int32 Right = Left + 1; Right < SharedClosureProviders.Num(); ++Right)
		{
			if (SharedClosureProviders[Left].ProviderCandidateId ==
				SharedClosureProviders[Right].ProviderCandidateId)
			{
				bFoundSharedClosure |= SharedClosureProviders[Left].BundleObjects.
					SharesStorageWith(SharedClosureProviders[Right].BundleObjects);
			}
		}
	}
	TestTrue(TEXT("member providers share one bundle closure allocation"), bFoundSharedClosure);
	if (SharedClosureProviders.Num() >= 2 &&
		SharedClosureProviders[0].BundleObjects.Num() > 0)
	{
		const FMattekarRenditionProviderRecord& Source = SharedClosureProviders[0];
		FMattekarRenditionProviderRecord Detached = Source;
		const FString OriginalClass = Source.BundleObjects[0].ExpectedClass;
		Detached.BundleObjects[0].ExpectedClass = TEXT("/Script/Engine.Texture2D");
		TestFalse(TEXT("mutating a copied provider detaches shared bundle storage"),
			Detached.BundleObjects.SharesStorageWith(Source.BundleObjects));
		TestEqual(TEXT("copy-on-write preserves the source closure"),
			Source.BundleObjects[0].ExpectedClass, OriginalClass);
	}

	// P2 admits produced Restored candidates. The fixture's exact core ids are not
	// re-derived here; this mutation isolates the runtime projection gate that used
	// to discard every non-Classic candidate before authority/compatibility ran.
	FMattekarRenditionCatalogSummary RestoredCatalog = Catalog;
	for (auto& Candidate : RestoredCatalog.RuntimeCandidates)
	{
		Candidate.Rendition = static_cast<uint8>(EMattekarRenditionChoiceV1::Restored);
		for (auto& Dependency : Candidate.Dependencies)
		{
			Dependency.MinimumRendition =
				static_cast<uint8>(EMattekarRenditionChoiceV1::Restored);
			Dependency.MaximumRendition =
				static_cast<uint8>(EMattekarRenditionChoiceV1::Restored);
		}
	}
	for (auto& Record : RestoredCatalog.RuntimeRecords)
	{
		Record.Rendition = static_cast<uint8>(EMattekarRenditionChoiceV1::Restored);
	}
	FMattekarRenditionPackStatus RestoredPack = Pack;
	RestoredPack.PackId = TEXT("whole-bundle-restored");
	RestoredPack.ContentId = FString::ChrN(64, '3');
	const FMattekarRenditionAuthorityPolicySummary RestoredAuthority =
		MattekarRenditionProviderTestSupport::MakeTestAuthority(MakeArrayView(&RestoredCatalog, 1),
			EMattekarRenditionAuthorityMode::DevelopmentOnly);
	Providers.Reset();
	Error.Reset();
	TestTrue(TEXT("produced Restored candidates pass runtime projection"),
		FMattekarRenditionDiscovery::BuildProviderSnapshotForTesting(
			MakeArrayView(&RestoredPack, 1), MakeArrayView(&RestoredCatalog, 1), true,
			Providers, Error, &RestoredAuthority));
	TestTrue(TEXT("Restored projection has no quarantine"), Error.IsEmpty());
	TestTrue(TEXT("Restored projection yields providers"), !Providers.IsEmpty());
	for (const FMattekarRenditionProviderRecord& Provider : Providers)
	{
		TestEqual(TEXT("Restored provider retains its rendition"), Provider.Rendition,
			EMattekarRenditionChoiceV1::Restored);
	}

	FMattekarRenditionCatalogSummary ParentCatalog = Catalog;
	ParentCatalog.RuntimeCandidates.RemoveAll([](const auto& Candidate)
	{
		return Candidate.Dependencies.IsEmpty();
	});
	FMattekarRenditionCatalogSummary ChildCatalog = Catalog;
	ChildCatalog.RuntimeCandidates.RemoveAll([](const auto& Candidate)
	{
		return !Candidate.Dependencies.IsEmpty();
	});
	FMattekarRenditionPackStatus ParentPack = Pack;
	ParentPack.Role = EMattekarRenditionPackRole::Local;
	ParentPack.PackId = TEXT("whole-bundle-parent");
	FMattekarRenditionPackStatus ChildPack = Pack;
	ChildPack.PackId = TEXT("whole-bundle-child");
	ChildPack.ContentId = FString::ChrN(64, '2');
	const FMattekarRenditionPackStatus SplitPacks[] = {ParentPack, ChildPack};
	const FMattekarRenditionCatalogSummary SplitCatalogs[] = {ParentCatalog, ChildCatalog};
	const FMattekarRenditionAuthorityPolicySummary SplitAuthority =
		MattekarRenditionProviderTestSupport::MakeTestAuthority(MakeArrayView(SplitCatalogs),
			EMattekarRenditionAuthorityMode::PreferDevelopmentAllowLocal);
	Providers.Reset();
	Error.Reset();
	TestTrue(TEXT("cross-pack dependency planning succeeds"),
		FMattekarRenditionDiscovery::BuildProviderSnapshotForTesting(
			MakeArrayView(SplitPacks), MakeArrayView(SplitCatalogs), true,
			Providers, Error, &SplitAuthority));
	TestTrue(TEXT("cross-pack dependency planning has no quarantine"), Error.IsEmpty());
	bool bMatchedCrossPackIdentity = false;
	for (const FMattekarRenditionProviderRecord& Provider : Providers)
	{
		if (Provider.Role == EMattekarRenditionPackRole::Local &&
			Provider.BundleObjects.Num() >= 2)
		{
			bMatchedCrossPackIdentity |= Provider.ProviderCandidateId ==
				TEXT("6aa30f919b7bd7d527e730e28e9d92800cb4bd1a82aaffeb63881c8036f7a048");
		}
	}
	TestTrue(TEXT("cross-pack provider identity binds the selected dependency pack"),
		bMatchedCrossPackIdentity);

	const FMattekarRenditionPackStatus AmbiguousPacks[] = {
		ParentPack, ChildPack, ChildPack,
	};
	const FMattekarRenditionCatalogSummary AmbiguousCatalogs[] = {
		ParentCatalog, ChildCatalog, ChildCatalog,
	};
	Providers.Reset();
	Error.Reset();
	TestTrue(TEXT("ambiguous dependency quarantines without rejecting the snapshot"),
		FMattekarRenditionDiscovery::BuildProviderSnapshotForTesting(
			MakeArrayView(AmbiguousPacks), MakeArrayView(AmbiguousCatalogs), true,
			Providers, Error, &SplitAuthority));
	TestTrue(TEXT("ambiguous dependency reports a bounded diagnostic"),
		Error.Contains(TEXT("ambiguous"), ESearchCase::CaseSensitive));
	bool bProjectedAmbiguousParent = false;
	for (const FMattekarRenditionProviderRecord& Provider : Providers)
	{
		bProjectedAmbiguousParent |= Provider.Role == EMattekarRenditionPackRole::Local;
	}
	TestFalse(TEXT("ambiguous dependency cannot project its parent provider"),
		bProjectedAmbiguousParent);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionAuthorityProviderSelectionTest,
	"Mattekar.Rendition.P2.AuthorityProviderSelection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionAuthorityProviderSelectionTest::RunTest(const FString&)
{
	const FString FixturePath = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("fixtures"),
		TEXT("rendition"), TEXT("valid-full.mtrd")));
	TArray<uint8> Bytes;
	TestTrue(TEXT("authority provider fixture loads"),
		FFileHelper::LoadFileToArray(Bytes, *FixturePath));
	FMattekarRenditionCatalogSummary Catalog;
	FString Error;
	TestTrue(TEXT("authority provider fixture parses"),
		FMattekarRenditionCatalog::Parse(Bytes, Catalog, Error));

	FMattekarRenditionPackStatus BasePack;
	BasePack.Role = EMattekarRenditionPackRole::Base;
	BasePack.State = EMattekarRenditionPackState::Accepted;
	BasePack.PackId = TEXT("authority-base");
	BasePack.ContentId = FString::ChrN(64, 'a');
	FMattekarRenditionPackStatus LocalPack = BasePack;
	LocalPack.Role = EMattekarRenditionPackRole::Local;
	LocalPack.PackId = TEXT("authority-local");
	LocalPack.ContentId = FString::ChrN(64, 'b');
	const FMattekarRenditionPackStatus Packs[] = {BasePack, LocalPack};
	const FMattekarRenditionCatalogSummary Catalogs[] = {Catalog, Catalog};
	FMattekarRenditionAuthorityPolicySummary Authority = MattekarRenditionProviderTestSupport::MakeTestAuthority(
		MakeArrayView(Catalogs), EMattekarRenditionAuthorityMode::PreferBaseAllowLocal);
	TArray<FMattekarRenditionProviderRecord> Providers;
	TestTrue(TEXT("Base-preferred provider snapshot succeeds"),
		FMattekarRenditionDiscovery::BuildProviderSnapshotForTesting(
			MakeArrayView(Packs), MakeArrayView(Catalogs), false, Providers, Error, &Authority));
	bool bSawPreferredBase = false;
	bool bSawAlternateLocal = false;
	for (const FMattekarRenditionProviderRecord& Provider : Providers)
	{
		bSawPreferredBase |= Provider.Role == EMattekarRenditionPackRole::Base &&
			Provider.AuthorityPriority == 1;
		bSawAlternateLocal |= Provider.Role == EMattekarRenditionPackRole::Local &&
			Provider.AuthorityPriority == 0;
	}
	TestTrue(TEXT("Base policy marks Base providers preferred"), bSawPreferredBase);
	TestTrue(TEXT("Base policy retains Local providers as alternates"), bSawAlternateLocal);

	TArray<FMattekarRenditionProviderRecord> IconProviders;
	IconProviders.Add(MattekarRenditionProviderTestSupport::MakeTestIconProvider(
		0x06001034, EMattekarRenditionPackRole::Base,
		EMattekarRenditionChoiceV1::Classic, TEXT("authority-base"), TEXT("authority-base-id"),
		TEXT("/Game/AcAssets/Test/Base.Base")));
	IconProviders.Add(MattekarRenditionProviderTestSupport::MakeTestIconProvider(
		0x06001034, EMattekarRenditionPackRole::Local,
		EMattekarRenditionChoiceV1::Classic, TEXT("authority-local"), TEXT("authority-local-id"),
		TEXT("/Game/AcAssets/Test/Local.Local")));
	IconProviders[0].AuthorityPriority = 1;
	IconProviders[1].AuthorityPriority = 0;
	TMap<uint64, FMattekarRenditionProviderRecord> ProviderIndex;
	FMattekarRenditionProviderPlan::BuildAcPortalIconIndex(IconProviders, ProviderIndex, Error);
	FMattekarRenditionAssetResolution Resolution;
	TestTrue(TEXT("authority-ranked icon resolves"),
		FMattekarRenditionProviderPlan::ResolveAcPortalIcon(
			ProviderIndex, 41, 0x06001034, EMattekarRenditionIconUsage::Spell,
			EMattekarRenditionChoiceV1::Classic, Resolution));
	TestEqual(TEXT("typed index selects Base when policy prefers Base"),
		Resolution.PackId, FString(TEXT("authority-base")));
	IconProviders[0].AuthorityPriority = 0;
	IconProviders[1].AuthorityPriority = 1;
	FMattekarRenditionProviderPlan::BuildAcPortalIconIndex(IconProviders, ProviderIndex, Error);
	TestTrue(TEXT("reversed authority-ranked icon resolves"),
		FMattekarRenditionProviderPlan::ResolveAcPortalIcon(
			ProviderIndex, 42, 0x06001034, EMattekarRenditionIconUsage::Spell,
			EMattekarRenditionChoiceV1::Classic, Resolution));
	TestEqual(TEXT("typed index selects Local when policy prefers Local"),
		Resolution.PackId, FString(TEXT("authority-local")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionBaseFixtureDiscoveryTest,
	"Mattekar.Rendition.P2.BaseFixtureDiscovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionBaseFixtureDiscoveryTest::RunTest(const FString&)
{
	FMattekarRenditionDiscoveryRoots Roots;
	Roots.BaseRoot = FPaths::Combine(
		FPaths::ProjectContentDir(), TEXT("Mattekar/Rendition/Base"));
	Roots.LocalRoot = FPaths::Combine(Roots.BaseRoot, TEXT("missing-local"));
	FMattekarRenditionStatusSnapshot Status;
	TArray<FMattekarRenditionProviderRecord> Providers;
	FString Error;
	TestTrue(TEXT("source-controlled Base fixture discovers"),
		FMattekarRenditionDiscovery::Discover(Roots, Status, Error, &Providers));
	TestTrue(TEXT("Base fixture discovery has no diagnostic"), Error.IsEmpty());
	const FMattekarRenditionPackStatus* Base = Status.Packs.FindByPredicate([](const auto& Pack)
	{
		return Pack.Role == EMattekarRenditionPackRole::Base;
	});
	TestTrue(TEXT("Base fixture status exists"), Base != nullptr);
	TestTrue(TEXT("Base fixture is accepted"),
		Base && Base->State == EMattekarRenditionPackState::Accepted);
	TestTrue(TEXT("Base fixture retains its pack identity"),
		Base && Base->PackId == TEXT("mattekar-p2-base"));
	TMap<FMattekarRenditionPreWorldArtIndexKey,
		FMattekarRenditionProviderRecord> ProviderIndex;
	FMattekarRenditionProviderPlan::BuildPreWorldArtIndex(Providers, ProviderIndex, Error);
	FMattekarRenditionAssetResolution Resolution;
	TestTrue(TEXT("Base fixture resolves its dedicated proof target"),
		FMattekarRenditionProviderPlan::ResolvePreWorldArt(
			ProviderIndex, 73,
			TEXT("99bdd901d0cee7954c0cb39d29ac8e9e13a208d682ba37db221c72bd43842c0e"),
			EMattekarRenditionChoiceV1::Classic, Resolution));
	TestEqual(TEXT("Base fixture resolution retains Base authority"),
		Resolution.PackId, FString(TEXT("mattekar-p2-base")));
	TestEqual(TEXT("Base fixture resolves the packaged Texture2D"),
		Resolution.ObjectPath,
		FString(TEXT("/Game/Mattekar/Rendition/BaseProof/T_P2BaseMap.T_P2BaseMap")));
	TestFalse(TEXT("Base fixture cannot replace the production pre-world map"),
		FMattekarRenditionProviderPlan::ResolvePreWorldArt(
			ProviderIndex, 73,
			TEXT("5501aaf0b1d5e5323e1bd2470668188b3201430d8de34ed08199d595639f1bb5"),
			EMattekarRenditionChoiceV1::Classic, Resolution));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionRepresentationPlanStatusTest,
	"Mattekar.Rendition.ADR0033.RepresentationPlanStatus",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionRepresentationPlanStatusTest::RunTest(const FString&)
{
	FMattekarRenditionCoordinator Coordinator;
	Coordinator.UpdateRepresentationPlanStatus(
		TEXT("plan-hash"), TEXT("selected-route"), TEXT("attempted-route"),
		EMattekarRepresentationFallbackReason::CookedFallback);
	const FMattekarRenditionStatusSnapshot& Status = Coordinator.GetStatus();
	TestEqual(TEXT("status exposes immutable representation plan hash"),
		Status.RepresentationPlanHash, FString(TEXT("plan-hash")));
	TestEqual(TEXT("status exposes selected representation route"),
		Status.RepresentationRouteId, FString(TEXT("selected-route")));
	TestEqual(TEXT("status exposes attempted runtime route"),
		Status.AttemptedRuntimeRouteId, FString(TEXT("attempted-route")));
	TestEqual(TEXT("status exposes typed representation reason"),
		Status.RepresentationPlanReason,
		static_cast<int32>(EMattekarRepresentationFallbackReason::CookedFallback));
	return true;
}

#endif
