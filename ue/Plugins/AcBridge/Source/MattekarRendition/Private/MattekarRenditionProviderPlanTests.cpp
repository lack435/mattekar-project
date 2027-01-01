#include "MattekarRenditionSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MattekarRenditionCatalog.h"
#include "MattekarRenditionProviderTestSupport.h"
#include "MattekarRenditionSubsystemInternal.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionCachePressurePolicyTest,
	"Mattekar.Rendition.P2.CachePressurePolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionCachePressurePolicyTest::RunTest(const FString&)
{
	FMattekarRenditionCacheBudget Budget;
	Budget.Entries = 3;
	Budget.StrongReferenceBytes = 100;
	Budget.PendingLoads = 2;
	Budget.NegativeEntries = 2;
	Budget.EvictionsPerPass = 2;
	FMattekarRenditionCacheUsage Usage;
	Usage.Entries = 2;
	Usage.StrongReferenceBytes = 60;
	Usage.PendingLoads = 1;
	Usage.NegativeEntries = 1;
	FMattekarRenditionCacheUsage Addition;
	Addition.Entries = 1;
	Addition.StrongReferenceBytes = 40;
	Addition.PendingLoads = 1;
	Addition.NegativeEntries = 1;
	TestTrue(TEXT("cache budget admits an exact-boundary addition"),
		FMattekarRenditionCachePolicy::CheckAdmission(Usage, Addition, Budget) ==
			EMattekarRenditionCachePressure::None);
	Addition.Entries = 2;
	TestTrue(TEXT("cache budget rejects entry pressure"),
		FMattekarRenditionCachePolicy::CheckAdmission(Usage, Addition, Budget) ==
			EMattekarRenditionCachePressure::EntryLimit);
	Addition.Entries = 1;
	Addition.StrongReferenceBytes = 41;
	TestTrue(TEXT("cache budget rejects strong-reference byte pressure"),
		FMattekarRenditionCachePolicy::CheckAdmission(Usage, Addition, Budget) ==
			EMattekarRenditionCachePressure::StrongReferenceByteLimit);
	Addition.StrongReferenceBytes = 40;
	Addition.PendingLoads = 2;
	TestTrue(TEXT("cache budget rejects pending-load pressure"),
		FMattekarRenditionCachePolicy::CheckAdmission(Usage, Addition, Budget) ==
			EMattekarRenditionCachePressure::PendingLoadLimit);
	Addition.PendingLoads = 1;
	Addition.NegativeEntries = 2;
	TestTrue(TEXT("cache budget rejects negative-cache pressure"),
		FMattekarRenditionCachePolicy::CheckAdmission(Usage, Addition, Budget) ==
			EMattekarRenditionCachePressure::NegativeEntryLimit);
	TestEqual(TEXT("eviction work is capped per pass"),
		FMattekarRenditionCachePolicy::BoundedEvictionCount(10, 3, Budget), 2ull);
	TestEqual(TEXT("eviction stops at the target"),
		FMattekarRenditionCachePolicy::BoundedEvictionCount(4, 3, Budget), 1ull);
	TestTrue(TEXT("exact candidate and epoch are reusable"),
		FMattekarRenditionCachePolicy::IsReusable(TEXT("provider-bytes-a"), 7,
			TEXT("provider-bytes-a"), 7));
	TestFalse(TEXT("same target with different provider bytes is not reusable"),
		FMattekarRenditionCachePolicy::IsReusable(TEXT("provider-bytes-a"), 7,
			TEXT("provider-bytes-b"), 7));
	TestFalse(TEXT("same provider after catalog repair is not reusable"),
		FMattekarRenditionCachePolicy::IsReusable(TEXT("provider-bytes-a"), 7,
			TEXT("provider-bytes-a"), 8));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionSpellIconProviderPlanTest,
	"Mattekar.Rendition.P2.SpellIconProviderPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionSpellIconProviderPlanTest::RunTest(const FString&)
{
	constexpr uint32 IconDid = 0x06001034;
	TArray<FMattekarRenditionProviderRecord> Providers;
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestIconProvider(
		IconDid, EMattekarRenditionPackRole::Local,
		EMattekarRenditionChoiceV1::Remastered, TEXT("base-remastered"),
		TEXT("provider-remastered"), TEXT("/Game/Mattekar/Test/Remastered.Remastered")));
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestIconProvider(
		IconDid, EMattekarRenditionPackRole::Local,
		EMattekarRenditionChoiceV1::Classic, TEXT("base-classic"),
		TEXT("provider-base-classic"), TEXT("/Game/AcAssets/Test/BaseClassic.BaseClassic")));

	TMap<uint64, FMattekarRenditionProviderRecord> ProviderIndex;
	FString Error;
	FMattekarRenditionProviderPlan::BuildAcPortalIconIndex(
		Providers, ProviderIndex, Error);
	TestEqual(TEXT("authorized providers build an unambiguous icon index"),
		ProviderIndex.Num(), 2);
	TestTrue(TEXT("index build has no diagnostic"), Error.IsEmpty());
	FMattekarRenditionAssetResolution Resolution;
	TestTrue(TEXT("Restored request falls through to an installed Classic provider"),
		FMattekarRenditionProviderPlan::ResolveAcPortalIcon(
			ProviderIndex, 9, IconDid, EMattekarRenditionIconUsage::Spell,
			EMattekarRenditionChoiceV1::Restored, Resolution));
	TestEqual(TEXT("Classic authority-selected provider is retained"),
		Resolution.PackId, FString(TEXT("base-classic")));
	TestEqual(TEXT("fallback remains Classic"), Resolution.EffectiveRendition,
		EMattekarRenditionChoiceV1::Classic);
	TestEqual(TEXT("resolution binds catalog epoch"), Resolution.CatalogEpoch, 9ull);

	TestTrue(TEXT("Remastered request selects the higher rendition"),
		FMattekarRenditionProviderPlan::ResolveAcPortalIcon(
			ProviderIndex, 9, IconDid, EMattekarRenditionIconUsage::Spell,
			EMattekarRenditionChoiceV1::Remastered, Resolution));
	TestEqual(TEXT("higher rendition beats provider role"), Resolution.PackId,
		FString(TEXT("base-remastered")));

	TestFalse(TEXT("missing semantic target falls back to its existing owner"),
		FMattekarRenditionProviderPlan::ResolveAcPortalIcon(
			ProviderIndex, 9, IconDid + 1, EMattekarRenditionIconUsage::Spell,
			EMattekarRenditionChoiceV1::Restored, Resolution));
	Providers[1].ExpectedClass = TEXT("/Script/Engine.StaticMesh");
	FMattekarRenditionProviderPlan::BuildAcPortalIconIndex(
		MakeArrayView(&Providers[1], 1), ProviderIndex, Error);
	TestTrue(TEXT("wrong-class row is excluded while building the index"),
		ProviderIndex.IsEmpty());
	TestFalse(TEXT("wrong-class provider is unavailable rather than partially trusted"),
		FMattekarRenditionProviderPlan::ResolveAcPortalIcon(
			ProviderIndex, 9, IconDid, EMattekarRenditionIconUsage::Spell,
			EMattekarRenditionChoiceV1::Classic, Resolution));
	Providers[1].ExpectedClass = TEXT("/Script/Engine.Texture2D");
	TArray<FMattekarRenditionProviderRecord> OverlayProviders;
	OverlayProviders.Add(Providers[1]);
	OverlayProviders.Add(MattekarRenditionProviderTestSupport::MakeTestIconProvider(
		IconDid, EMattekarRenditionPackRole::Development,
		EMattekarRenditionChoiceV1::Classic, TEXT("development-preview"),
		TEXT("provider-development-preview"),
		TEXT("/Game/Mattekar/Test/DevelopmentPreview.DevelopmentPreview")));
	FMattekarRenditionProviderPlan::BuildAcPortalIconIndex(
		OverlayProviders, ProviderIndex, Error);
	TestTrue(TEXT("cross-role overlay is not an ambiguity"), Error.IsEmpty());
	TestTrue(TEXT("overlay target remains resolvable"),
		FMattekarRenditionProviderPlan::ResolveAcPortalIcon(
			ProviderIndex, 9, IconDid, EMattekarRenditionIconUsage::Spell,
			EMattekarRenditionChoiceV1::Classic, Resolution));
	TestEqual(TEXT("Development preview wins over Local authority"),
		Resolution.PackId, FString(TEXT("development-preview")));
	TArray<FMattekarRenditionProviderRecord> MixedRoleProviders;
	MixedRoleProviders.Add(Providers[1]);
	MixedRoleProviders.Add(Providers[1]);
	MixedRoleProviders.Add(OverlayProviders[1]);
	FMattekarRenditionProviderPlan::BuildAcPortalIconIndex(
		MixedRoleProviders, ProviderIndex, Error);
	TestTrue(TEXT("higher-role overlay reports the masked lower-role ambiguity"),
		Error.Contains(TEXT("ignored ambiguous lower-priority role")));
	TestTrue(TEXT("higher-role overlay resolves after lower-role duplicates"),
		FMattekarRenditionProviderPlan::ResolveAcPortalIcon(
			ProviderIndex, 9, IconDid, EMattekarRenditionIconUsage::Spell,
			EMattekarRenditionChoiceV1::Classic, Resolution));
	TestEqual(TEXT("higher-role overlay wins after lower-role duplicates"),
		Resolution.PackId, FString(TEXT("development-preview")));
	MixedRoleProviders.Reset();
	MixedRoleProviders.Add(OverlayProviders[1]);
	MixedRoleProviders.Add(Providers[1]);
	MixedRoleProviders.Add(Providers[1]);
	FMattekarRenditionProviderPlan::BuildAcPortalIconIndex(
		MixedRoleProviders, ProviderIndex, Error);
	TestTrue(TEXT("provider input order preserves the masked-ambiguity diagnostic"),
		Error.Contains(TEXT("ignored ambiguous lower-priority role")));
	TestTrue(TEXT("provider input order preserves the winning overlay"),
		FMattekarRenditionProviderPlan::ResolveAcPortalIcon(
			ProviderIndex, 9, IconDid, EMattekarRenditionIconUsage::Spell,
			EMattekarRenditionChoiceV1::Classic, Resolution));
	TestEqual(TEXT("provider input order preserves the same pack"),
		Resolution.PackId, FString(TEXT("development-preview")));

	TArray<FMattekarRenditionProviderRecord> AmbiguousProviders;
	AmbiguousProviders.Add(Providers[1]);
	AmbiguousProviders.Add(Providers[1]);
	AmbiguousProviders.Add(MattekarRenditionProviderTestSupport::MakeTestIconProvider(
		IconDid + 1, EMattekarRenditionPackRole::Local,
		EMattekarRenditionChoiceV1::Classic, TEXT("other-local"),
		TEXT("provider-other-local"), TEXT("/Game/AcAssets/Test/Other.Other")));
	FMattekarRenditionProviderPlan::BuildAcPortalIconIndex(
		AmbiguousProviders, ProviderIndex, Error);
	TestFalse(TEXT("quarantined provider has a diagnostic"), Error.IsEmpty());
	TestFalse(TEXT("ambiguous target is absent from the usable plan"),
		FMattekarRenditionProviderPlan::ResolveAcPortalIcon(
			ProviderIndex, 9, IconDid, EMattekarRenditionIconUsage::Spell,
			EMattekarRenditionChoiceV1::Classic, Resolution));
	TestTrue(TEXT("unrelated target survives component quarantine"),
		FMattekarRenditionProviderPlan::ResolveAcPortalIcon(
			ProviderIndex, 9, IconDid + 1, EMattekarRenditionIconUsage::Spell,
			EMattekarRenditionChoiceV1::Classic, Resolution));
	FMattekarRenditionProviderRecord BundledIcon = Providers[1];
	const FMattekarRenditionProviderObject ExtraIconObject = BundledIcon.BundleObjects[0];
	BundledIcon.BundleObjects.Add(ExtraIconObject);
	FMattekarRenditionProviderPlan::BuildAcPortalIconIndex(
		MakeArrayView(&BundledIcon, 1), ProviderIndex, Error);
	TestTrue(TEXT("atomic icon owner excludes a multi-object bundle"),
		ProviderIndex.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionWaveProviderPlanTest,
	"Mattekar.Rendition.P1.WaveProviderPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionWaveProviderPlanTest::RunTest(const FString&)
{
	constexpr uint32 WaveDid = 0x0A001234;
	TArray<FMattekarRenditionProviderRecord> Providers;
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestWaveProvider(
		WaveDid, EMattekarRenditionChoiceV1::Classic,
		TEXT("classic-wave"), TEXT("/Game/AcAssets/Audio/Test.Test")));
	TMap<uint64, FMattekarRenditionProviderRecord> Index;
	FString Error;
	FMattekarRenditionProviderPlan::BuildAcPortalWaveIndex(Providers, Index, Error);
	TestTrue(TEXT("wave index accepts one exact SoundWave owner"), Error.IsEmpty());
	FMattekarRenditionAssetResolution Resolution;
	TestTrue(TEXT("Classic wave resolves through the shared provider plan"),
		FMattekarRenditionProviderPlan::ResolveAcPortalWave(
			Index, 23, WaveDid, EMattekarRenditionChoiceV1::Classic, Resolution));
	TestEqual(TEXT("wave resolution preserves candidate identity"),
		Resolution.ProviderCandidateId, FString(TEXT("classic-wave")));
	TestEqual(TEXT("wave resolution binds catalog epoch"), Resolution.CatalogEpoch, 23ull);
	TArray<FMattekarRenditionProviderRecord> UpwardOnly;
	UpwardOnly.Add(MattekarRenditionProviderTestSupport::MakeTestWaveProvider(
		WaveDid, EMattekarRenditionChoiceV1::Remastered,
		TEXT("remastered-wave"), TEXT("/Game/Mattekar/Audio/Test.Test")));
	FMattekarRenditionProviderPlan::BuildAcPortalWaveIndex(UpwardOnly, Index, Error);
	TestFalse(TEXT("wave resolution never promotes Classic upward"),
		FMattekarRenditionProviderPlan::ResolveAcPortalWave(
			Index, 23, WaveDid, EMattekarRenditionChoiceV1::Classic, Resolution));
	Providers[0] = MattekarRenditionProviderTestSupport::MakeTestWaveProvider(
		WaveDid, EMattekarRenditionChoiceV1::Classic,
		TEXT("classic-wave"), TEXT("/Game/AcAssets/Audio/Test.Test"));
	Providers[0].ExpectedClass = TEXT("/Script/Engine.Texture2D");
	Providers[0].BundleObjects[0].ExpectedClass = Providers[0].ExpectedClass;
	FMattekarRenditionProviderPlan::BuildAcPortalWaveIndex(Providers, Index, Error);
	TestTrue(TEXT("wrong-class wave owner is excluded atomically"), Index.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionParticleTextureProviderPlanTest,
	"Mattekar.Rendition.P3.ParticleTextureProviderPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionParticleTextureProviderPlanTest::RunTest(const FString&)
{
	constexpr uint32 GfxDid = 0x01000FC4;
	TArray<FMattekarRenditionProviderRecord> Providers;
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestParticleTextureProvider(
		GfxDid, EMattekarRenditionChoiceV1::Classic,
		TEXT("classic-particle"), TEXT("/Game/AcAssets/Particles/06003AB4.06003AB4")));
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestParticleTextureProvider(
		GfxDid, EMattekarRenditionChoiceV1::Restored,
		TEXT("restored-particle"),
		TEXT("/Game/AcAssets/Restored/Effects/Particles/06003AB4.06003AB4")));
	TMap<uint64, FMattekarRenditionProviderRecord> Index;
	FString Error;
	FMattekarRenditionProviderPlan::BuildAcPortalParticleTextureIndex(
		Providers, Index, Error);
	TestTrue(TEXT("particle texture index accepts exact Effects owners"), Error.IsEmpty());
	FMattekarRenditionAssetResolution Resolution;
	TestTrue(TEXT("Restored request selects the restored particle"),
		FMattekarRenditionProviderPlan::ResolveAcPortalParticleTexture(
			Index, 31, GfxDid, EMattekarRenditionChoiceV1::Restored, Resolution));
	TestEqual(TEXT("Restored particle identity"), Resolution.ProviderCandidateId,
		FString(TEXT("restored-particle")));
	Providers.RemoveAt(1);
	FMattekarRenditionProviderPlan::BuildAcPortalParticleTextureIndex(
		Providers, Index, Error);
	TestTrue(TEXT("Restored request falls downward to Classic"),
		FMattekarRenditionProviderPlan::ResolveAcPortalParticleTexture(
			Index, 31, GfxDid, EMattekarRenditionChoiceV1::Restored, Resolution));
	TestEqual(TEXT("downward particle identity"), Resolution.ProviderCandidateId,
		FString(TEXT("classic-particle")));
	Providers[0].Family = EMattekarRenditionFamily::WorldArt;
	FMattekarRenditionProviderPlan::BuildAcPortalParticleTextureIndex(
		Providers, Index, Error);
	TestTrue(TEXT("wrong-family particle owner is excluded"), Index.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionCelestialTextureProviderPlanTest,
	"Mattekar.Rendition.P3.CelestialTextureProviderPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionCelestialTextureProviderPlanTest::RunTest(const FString&)
{
	constexpr uint32 StarsGfx = 0x010015EF;
	TArray<FMattekarRenditionProviderRecord> Providers;
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestCelestialTextureProvider(
		StarsGfx, EMattekarRenditionChoiceV1::Restored, TEXT("restored-stars"),
		TEXT("/Game/AcAssets/RuntimeRestored/Sky/010015EF.010015EF")));
	// A particle-usage owner for the same DID belongs to the Effects index, never this one.
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestParticleTextureProvider(
		StarsGfx, EMattekarRenditionChoiceV1::Restored, TEXT("particle-usage"),
		TEXT("/Game/AcAssets/RuntimeRestored/Particles/010015EF.010015EF")));
	TMap<uint64, FMattekarRenditionProviderRecord> Index;
	FString Error;
	FMattekarRenditionProviderPlan::BuildAcPortalCelestialTextureIndex(Providers, Index, Error);
	TestTrue(TEXT("celestial index accepts the one Environment owner"), Error.IsEmpty() && Index.Num() == 1);
	uint32 ParsedGfx = 0;
	TestTrue(TEXT("celestial key parses to its GfxObj"),
		FMattekarRenditionProviderPlan::ParseAcPortalCelestialTextureKey(Providers[0].TargetKey, ParsedGfx) &&
		ParsedGfx == StarsGfx);
	TestFalse(TEXT("particle-usage key is not a celestial key"),
		FMattekarRenditionProviderPlan::ParseAcPortalCelestialTextureKey(Providers[1].TargetKey, ParsedGfx));
	FMattekarRenditionAssetResolution Resolution;
	TestTrue(TEXT("Remastered request falls downward to the Restored stars"),
		FMattekarRenditionProviderPlan::ResolveAcPortalCelestialTexture(
			Index, 7, StarsGfx, EMattekarRenditionChoiceV1::Remastered, Resolution));
	TestEqual(TEXT("Restored stars identity"), Resolution.ProviderCandidateId, FString(TEXT("restored-stars")));
	TestEqual(TEXT("effective rendition reported"), Resolution.EffectiveRendition, EMattekarRenditionChoiceV1::Restored);
	TestFalse(TEXT("Classic request never promotes to Restored"),
		FMattekarRenditionProviderPlan::ResolveAcPortalCelestialTexture(
			Index, 7, StarsGfx, EMattekarRenditionChoiceV1::Classic, Resolution));
	Providers[0].Family = EMattekarRenditionFamily::Effects;
	FMattekarRenditionProviderPlan::BuildAcPortalCelestialTextureIndex(Providers, Index, Error);
	TestTrue(TEXT("wrong-family celestial owner is excluded"), Index.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionSetupMeshProviderPlanTest,
	"Mattekar.Rendition.P2.SetupMeshProviderPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionSetupMeshProviderPlanTest::RunTest(const FString&)
{
	constexpr uint32 SetupDid = 0x02001034;
	constexpr uint32 Placement = 101;
	TArray<FMattekarRenditionProviderRecord> Providers;
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestSetupMeshProvider(
		SetupDid, {}, EMattekarRenditionPackRole::Local,
		EMattekarRenditionChoiceV1::Classic, TEXT("local-classic"),
		TEXT("provider-canonical"), TEXT("/Game/AcAssets/Test/Setup.Setup")));
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestSetupMeshProvider(
		SetupDid, Placement, EMattekarRenditionPackRole::Local,
		EMattekarRenditionChoiceV1::Classic, TEXT("local-classic"),
		TEXT("provider-placement"), TEXT("/Game/AcAssets/Test/Setup_p101.Setup_p101")));
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestSetupMeshProvider(
		SetupDid, {}, EMattekarRenditionPackRole::Local,
		EMattekarRenditionChoiceV1::Remastered, TEXT("local-remastered"),
		TEXT("provider-remastered"), TEXT("/Game/Mattekar/Test/Setup.Setup")));

	TMap<FMattekarRenditionSetupMeshIndexKey,
		FMattekarRenditionProviderRecord> ProviderIndex;
	FString Error;
	FMattekarRenditionProviderPlan::BuildAcPortalSetupMeshIndex(
		Providers, ProviderIndex, Error);
	TestEqual(TEXT("canonical and placement Setup providers build one typed index"),
		ProviderIndex.Num(), 3);
	TestTrue(TEXT("Setup mesh index build has no diagnostic"), Error.IsEmpty());

	FMattekarRenditionAssetResolution Resolution;
	TestTrue(TEXT("Restored request falls through to canonical Classic Setup mesh"),
		FMattekarRenditionProviderPlan::ResolveAcPortalSetupMesh(
			ProviderIndex, 23, SetupDid, {},
			EMattekarRenditionChoiceV1::Restored, Resolution));
	TestEqual(TEXT("canonical fallback remains Classic"), Resolution.EffectiveRendition,
		EMattekarRenditionChoiceV1::Classic);
	TestEqual(TEXT("canonical resolution binds catalog epoch"), Resolution.CatalogEpoch, 23ull);
	TestEqual(TEXT("canonical resolution preserves the semantic candidate core identity"),
		Resolution.SemanticCandidateCoreId, Providers[0].SemanticCandidateCoreId);
	TestTrue(TEXT("placement variant resolves independently from the canonical mesh"),
		FMattekarRenditionProviderPlan::ResolveAcPortalSetupMesh(
			ProviderIndex, 23, SetupDid, Placement,
			EMattekarRenditionChoiceV1::Classic, Resolution));
	TestEqual(TEXT("placement variant preserves its provider identity"),
		Resolution.ProviderCandidateId, FString(TEXT("provider-placement")));
	TestTrue(TEXT("Remastered request selects the higher canonical rendition"),
		FMattekarRenditionProviderPlan::ResolveAcPortalSetupMesh(
			ProviderIndex, 23, SetupDid, {},
			EMattekarRenditionChoiceV1::Remastered, Resolution));
	TestEqual(TEXT("higher canonical rendition is selected"),
		Resolution.PackId, FString(TEXT("local-remastered")));
	TSet<FString> ExcludedCandidates;
	ExcludedCandidates.Add(TEXT("provider-remastered"));
	TestTrue(TEXT("failed higher candidate falls through to the lower catalog rendition"),
		FMattekarRenditionProviderPlan::ResolveAcPortalSetupMesh(
			ProviderIndex, 23, SetupDid, {},
			EMattekarRenditionChoiceV1::Remastered, Resolution, &ExcludedCandidates));
	TestEqual(TEXT("excluded Remastered candidate selects Classic catalog art"),
		Resolution.ProviderCandidateId, FString(TEXT("provider-canonical")));
	TestFalse(TEXT("missing placement target remains owner-local fallback"),
		FMattekarRenditionProviderPlan::ResolveAcPortalSetupMesh(
			ProviderIndex, 23, SetupDid, Placement + 1,
			EMattekarRenditionChoiceV1::Classic, Resolution));

	TArray<FMattekarRenditionProviderRecord> Ambiguous;
	Ambiguous.Add(Providers[0]);
	Ambiguous.Add(Providers[0]);
	FMattekarRenditionProviderPlan::BuildAcPortalSetupMeshIndex(
		Ambiguous, ProviderIndex, Error);
	TestTrue(TEXT("ambiguous Setup provider has a diagnostic"), !Error.IsEmpty());
	TestTrue(TEXT("ambiguous Setup target is quarantined"), ProviderIndex.IsEmpty());

	Providers[0].ExpectedClass = TEXT("/Script/Engine.Texture2D");
	FMattekarRenditionProviderPlan::BuildAcPortalSetupMeshIndex(
		MakeArrayView(&Providers[0], 1), ProviderIndex, Error);
	TestTrue(TEXT("wrong-class Setup provider is excluded"), ProviderIndex.IsEmpty());
	FMattekarRenditionProviderRecord BundledSetup = MattekarRenditionProviderTestSupport::MakeTestSetupMeshProvider(
		SetupDid, {}, EMattekarRenditionPackRole::Local,
		EMattekarRenditionChoiceV1::Classic, TEXT("bundled-setup"),
		TEXT("provider-bundled"), TEXT("/Game/AcAssets/Test/Bundled.Bundled"));
	const FMattekarRenditionProviderObject ExtraSetupObject = BundledSetup.BundleObjects[0];
	BundledSetup.BundleObjects.Add(ExtraSetupObject);
	FMattekarRenditionProviderPlan::BuildAcPortalSetupMeshIndex(
		MakeArrayView(&BundledSetup, 1), ProviderIndex, Error);
	TestTrue(TEXT("atomic Setup owner excludes a multi-object bundle"),
		ProviderIndex.IsEmpty());

	// Direct GfxObj scenery uses the same static-mesh owner, under its own
	// semantic key. It must not disappear merely because no Setup wraps it.
	constexpr uint32 DirectDid = 0x01000F9F;
	FMattekarRenditionProviderRecord Direct = MattekarRenditionProviderTestSupport::MakeTestSetupMeshProvider(
		DirectDid, {}, EMattekarRenditionPackRole::Base,
		EMattekarRenditionChoiceV1::Remastered, TEXT("base-sandstone"),
		TEXT("direct-sandstone"), TEXT("/Game/Mattekar/Test/Sandstone.Sandstone"));
	Direct.TargetKey[3] = 1; // GfxObj semantic kind, after version and uint16 namespace.
	FMattekarRenditionProviderPlan::BuildAcPortalSetupMeshIndex(
		MakeArrayView(&Direct, 1), ProviderIndex, Error);
	TestTrue(TEXT("direct scenery resolves through the static mesh owner"),
		FMattekarRenditionProviderPlan::ResolveAcPortalSetupMesh(
			ProviderIndex, 23, DirectDid, {}, EMattekarRenditionChoiceV1::Remastered, Resolution));
	TestEqual(TEXT("direct scenery retains its catalog semantic key"), Resolution.TargetKey, Direct.TargetKey);
	uint32 ParsedDid = 0;
	TOptional<uint32> ParsedVariant;
	TestFalse(TEXT("character Setup parsing does not admit direct scenery"),
		FMattekarRenditionProviderPlan::ParseAcPortalSetupKey(Direct.TargetKey, ParsedDid, ParsedVariant));
	Direct.TargetKey[13] = 2;
	FMattekarRenditionProviderPlan::BuildAcPortalSetupMeshIndex(
		MakeArrayView(&Direct, 1), ProviderIndex, Error);
	TestTrue(TEXT("mismatched direct semantic kind and DID table are rejected"), ProviderIndex.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionContextualMeshProviderPlanTest,
	"Mattekar.Rendition.P2.ContextualMeshProviderPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionContextualMeshProviderPlanTest::RunTest(const FString&)
{
	constexpr uint32 Landblock = 0xA9B4;
	constexpr uint32 Shape = 0x12345678;
	TArray<FMattekarRenditionProviderRecord> Providers;
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestContextualMeshProvider(
		EMattekarRenditionContextualMeshKind::Landblock, Landblock,
		EMattekarRenditionPackRole::Local, TEXT("local-context"),
		TEXT("landblock-provider"), TEXT("/Game/Test/Landblock.Landblock")));
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestContextualMeshProvider(
		EMattekarRenditionContextualMeshKind::EnvCellShape, Shape,
		EMattekarRenditionPackRole::Local, TEXT("local-context"),
		TEXT("envcell-provider"), TEXT("/Game/Test/EnvCell.EnvCell")));
	FMattekarRenditionProviderObject Dependency;
	Dependency.ExpectedClass = TEXT("/Script/Engine.Texture2D");
	Dependency.ObjectPaths.Add(TEXT("/Game/Test/Dependency.Dependency"));
	Dependency.bRequired = true;
	Providers[0].BundleObjects.Add(Dependency);

	EMattekarRenditionContextualMeshKind ParsedKind =
		EMattekarRenditionContextualMeshKind::EnvCellShape;
	uint32 ParsedSource = 0;
	TestTrue(TEXT("landblock composite preimage parses"),
		FMattekarRenditionProviderPlan::ParseContextualMeshPreimage(
			Providers[0].TargetCompositePreimage, ParsedKind, ParsedSource));
	TestEqual(TEXT("landblock preimage preserves kind"), ParsedKind,
		EMattekarRenditionContextualMeshKind::Landblock);
	TestEqual(TEXT("landblock preimage preserves source"), ParsedSource, Landblock);
	TArray<uint8> TrailingGarbage = Providers[0].TargetCompositePreimage;
	TrailingGarbage.Add(0);
	TestFalse(TEXT("noncanonical composite preimage is rejected"),
		FMattekarRenditionProviderPlan::ParseContextualMeshPreimage(
			TrailingGarbage, ParsedKind, ParsedSource));

	TMap<FMattekarRenditionContextualMeshIndexKey,
		FMattekarRenditionProviderRecord> ProviderIndex;
	FString Error;
	FMattekarRenditionProviderPlan::BuildContextualMeshIndex(
		Providers, ProviderIndex, Error);
	TestTrue(TEXT("contextual providers build without diagnostics"), Error.IsEmpty());
	TestEqual(TEXT("both contextual kinds are indexed"), ProviderIndex.Num(), 2);
	FMattekarRenditionAssetResolution Resolution;
	TestTrue(TEXT("Restored request falls through to Classic landblock provider"),
		FMattekarRenditionProviderPlan::ResolveContextualMesh(
			ProviderIndex, 31, EMattekarRenditionContextualMeshKind::Landblock,
			Landblock, EMattekarRenditionChoiceV1::Restored, Resolution));
	TestEqual(TEXT("contextual resolution retains complete bundle closure"),
		Resolution.BundleObjects.Num(), 2);
	TestEqual(TEXT("contextual resolution binds catalog epoch"), Resolution.CatalogEpoch, 31ull);

	TSet<FString> Excluded;
	Excluded.Add(TEXT("landblock-provider"));
	TestFalse(TEXT("failed contextual candidate is excluded"),
		FMattekarRenditionProviderPlan::ResolveContextualMesh(
			ProviderIndex, 31, EMattekarRenditionContextualMeshKind::Landblock,
			Landblock, EMattekarRenditionChoiceV1::Classic, Resolution, &Excluded));
	const FMattekarRenditionProviderRecord DuplicateLandblock = Providers[0];
	Providers.Add(DuplicateLandblock);
	FMattekarRenditionProviderPlan::BuildContextualMeshIndex(
		Providers, ProviderIndex, Error);
	TestTrue(TEXT("ambiguous contextual target reports a diagnostic"),
		Error.Contains(TEXT("ambiguous"), ESearchCase::CaseSensitive));
	TestFalse(TEXT("ambiguous landblock target is quarantined"),
		FMattekarRenditionProviderPlan::ResolveContextualMesh(
			ProviderIndex, 31, EMattekarRenditionContextualMeshKind::Landblock,
			Landblock, EMattekarRenditionChoiceV1::Classic, Resolution));
	TestTrue(TEXT("unrelated EnvCell target survives quarantine"),
		FMattekarRenditionProviderPlan::ResolveContextualMesh(
			ProviderIndex, 31, EMattekarRenditionContextualMeshKind::EnvCellShape,
			Shape, EMattekarRenditionChoiceV1::Classic, Resolution));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionPreWorldArtProviderPlanTest,
	"Mattekar.Rendition.P2.PreWorldArtProviderPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionPreWorldArtProviderPlanTest::RunTest(const FString&)
{
	static constexpr ANSICHAR PointerHash[] =
		"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
	TArray<FMattekarRenditionProviderRecord> Providers;
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestPreWorldArtProvider(
		PointerHash, EMattekarRenditionChoiceV1::Classic,
		EMattekarRenditionPackRole::Local, TEXT("local-classic"),
		TEXT("preworld-classic"), TEXT("/Game/Test/PreWorldClassic.PreWorldClassic")));
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestPreWorldArtProvider(
		PointerHash, EMattekarRenditionChoiceV1::Remastered,
		EMattekarRenditionPackRole::Local, TEXT("local-remastered"),
		TEXT("preworld-remastered"),
		TEXT("/Game/Test/PreWorldRemastered.PreWorldRemastered")));
	FMattekarRenditionProviderObject Dependency;
	Dependency.ExpectedClass = TEXT("/Script/Engine.Texture2D");
	Dependency.ObjectPaths.Add(TEXT("/Game/Test/PreWorldDependency.PreWorldDependency"));
	Dependency.bRequired = true;
	Providers[1].BundleObjects.Add(Dependency);

	FString ParsedHash;
	TestTrue(TEXT("pre-world composite preimage parses"),
		FMattekarRenditionProviderPlan::ParsePreWorldArtPreimage(
			Providers[0].TargetCompositePreimage, ParsedHash));
	TestEqual(TEXT("pre-world preimage preserves pointer hash"),
		ParsedHash, FString(UTF8_TO_TCHAR(PointerHash)));
	TArray<uint8> Trailing = Providers[0].TargetCompositePreimage;
	Trailing.Add(0);
	TestFalse(TEXT("pre-world preimage rejects trailing bytes"),
		FMattekarRenditionProviderPlan::ParsePreWorldArtPreimage(Trailing, ParsedHash));

	TMap<FMattekarRenditionPreWorldArtIndexKey,
		FMattekarRenditionProviderRecord> ProviderIndex;
	FString Error;
	FMattekarRenditionProviderPlan::BuildPreWorldArtIndex(
		Providers, ProviderIndex, Error);
	TestTrue(TEXT("pre-world providers build without diagnostics"), Error.IsEmpty());
	TestEqual(TEXT("both pre-world renditions are indexed"), ProviderIndex.Num(), 2);
	FMattekarRenditionAssetResolution Resolution;
	TestTrue(TEXT("Restored request falls through to Classic pre-world art"),
		FMattekarRenditionProviderPlan::ResolvePreWorldArt(
			ProviderIndex, 41, UTF8_TO_TCHAR(PointerHash),
			EMattekarRenditionChoiceV1::Restored, Resolution));
	TestEqual(TEXT("pre-world fallback remains Classic"),
		Resolution.EffectiveRendition, EMattekarRenditionChoiceV1::Classic);
	TestEqual(TEXT("pre-world resolution binds catalog epoch"),
		Resolution.CatalogEpoch, 41ull);
	TestTrue(TEXT("Remastered pre-world request selects the higher rendition"),
		FMattekarRenditionProviderPlan::ResolvePreWorldArt(
			ProviderIndex, 41, UTF8_TO_TCHAR(PointerHash),
			EMattekarRenditionChoiceV1::Remastered, Resolution));
	TestEqual(TEXT("pre-world resolution retains the whole bundle"),
		Resolution.BundleObjects.Num(), 2);
	TSet<FString> Excluded;
	Excluded.Add(TEXT("preworld-remastered"));
	TestTrue(TEXT("failed pre-world candidate falls through to Classic catalog art"),
		FMattekarRenditionProviderPlan::ResolvePreWorldArt(
			ProviderIndex, 41, UTF8_TO_TCHAR(PointerHash),
			EMattekarRenditionChoiceV1::Remastered, Resolution, &Excluded));
	TestEqual(TEXT("excluded pre-world candidate selects Classic"),
		Resolution.ProviderCandidateId, FString(TEXT("preworld-classic")));

	const FMattekarRenditionProviderRecord DuplicateClassic = Providers[0];
	Providers.Add(DuplicateClassic);
	FMattekarRenditionProviderPlan::BuildPreWorldArtIndex(
		Providers, ProviderIndex, Error);
	TestTrue(TEXT("ambiguous pre-world target reports a diagnostic"),
		Error.Contains(TEXT("ambiguous"), ESearchCase::CaseSensitive));
	TestFalse(TEXT("ambiguous Classic pre-world target is quarantined"),
		FMattekarRenditionProviderPlan::ResolvePreWorldArt(
			ProviderIndex, 41, UTF8_TO_TCHAR(PointerHash),
			EMattekarRenditionChoiceV1::Classic, Resolution));
	TestTrue(TEXT("unambiguous Remastered target survives quarantine"),
		FMattekarRenditionProviderPlan::ResolvePreWorldArt(
			ProviderIndex, 41, UTF8_TO_TCHAR(PointerHash),
			EMattekarRenditionChoiceV1::Remastered, Resolution));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionSetupMeshVariantCountTest,
	"Mattekar.Rendition.SetupMesh.VariantCount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionSetupMeshVariantCountTest::RunTest(const FString&)
{
	constexpr uint32 MultiDid = 0x0200129A;
	constexpr uint32 SingleDid = 0x0200129B;
	constexpr uint32 DirectDid = 0x010043DE;
	constexpr uint32 WieldDid = 0x0200004E;

	TArray<FMattekarRenditionProviderRecord> Providers;
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestSetupMeshProvider(
		MultiDid, {}, EMattekarRenditionPackRole::Base,
		EMattekarRenditionChoiceV1::Remastered, TEXT("base-multi"),
		TEXT("multi-v0"), TEXT("/Game/AcAssets/Test/Multi0.Multi0")));
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestSetupMeshProvider(
		MultiDid, 1u, EMattekarRenditionPackRole::Base,
		EMattekarRenditionChoiceV1::Remastered, TEXT("base-multi"),
		TEXT("multi-v1"), TEXT("/Game/AcAssets/Test/Multi1.Multi1")));
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestSetupMeshProvider(
		MultiDid, 2u, EMattekarRenditionPackRole::Base,
		EMattekarRenditionChoiceV1::Remastered, TEXT("base-multi"),
		TEXT("multi-v2"), TEXT("/Game/AcAssets/Test/Multi2.Multi2")));
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestSetupMeshProvider(
		SingleDid, {}, EMattekarRenditionPackRole::Base,
		EMattekarRenditionChoiceV1::Remastered, TEXT("base-single"),
		TEXT("single-v0"), TEXT("/Game/AcAssets/Test/Single0.Single0")));
	for (uint32 Variant = 0; Variant < 2; ++Variant)
	{
		const TOptional<uint32> Placement = Variant ? TOptional<uint32>(Variant) : TOptional<uint32>();
		FMattekarRenditionProviderRecord& Direct = Providers.Add_GetRef(
			MattekarRenditionProviderTestSupport::MakeTestSetupMeshProvider(
				DirectDid, Placement, EMattekarRenditionPackRole::Base,
				EMattekarRenditionChoiceV1::Remastered, TEXT("base-direct"),
				Variant ? TEXT("direct-v1") : TEXT("direct-v0"),
				Variant ? TEXT("/Game/Test/B.B") : TEXT("/Game/Test/A.A")));
		TestTrue(TEXT("direct scenery key encodes"),
			MattekarRenditionSubsystemInternal::TryMakeAcPortalWorldArtModelKey(
				DirectDid, Direct.TargetKey, Placement));
		uint32 ParsedDid = 0;
		TOptional<uint32> ParsedVariant;
		TestFalse(TEXT("Setup-only callers reject direct scenery"),
			MattekarRenditionSubsystemInternal::ParseAcPortalSetupKeyImpl(
				Direct.TargetKey, ParsedDid, ParsedVariant));
	}
	// Non-consecutive Classic wield pose variant must never trigger scenery variant splitting.
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestSetupMeshProvider(
		WieldDid, {}, EMattekarRenditionPackRole::Local,
		EMattekarRenditionChoiceV1::Classic, TEXT("local-classic"),
		TEXT("wield-canonical"), TEXT("/Game/AcAssets/Test/Wield0.Wield0")));
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestSetupMeshProvider(
		WieldDid, 101u, EMattekarRenditionPackRole::Local,
		EMattekarRenditionChoiceV1::Classic, TEXT("local-classic"),
		TEXT("wield-p101"), TEXT("/Game/AcAssets/Test/Wield101.Wield101")));

	TMap<FMattekarRenditionSetupMeshIndexKey, FMattekarRenditionProviderRecord> Index;
	FString Error;
	FMattekarRenditionProviderPlan::BuildAcPortalSetupMeshIndex(Providers, Index, Error);
	TestTrue(TEXT("variant count index builds cleanly"), Error.IsEmpty());

	TestEqual(TEXT("Remastered direct scenery keeps its placement variant"),
		FMattekarRenditionProviderPlan::CountAcPortalSetupMeshVariants(
			Index, DirectDid, EMattekarRenditionChoiceV1::Remastered), 2u);
	TestEqual(TEXT("Remastered multi-variant setup reports 3 variants"),
		FMattekarRenditionProviderPlan::CountAcPortalSetupMeshVariants(
			Index, MultiDid, EMattekarRenditionChoiceV1::Remastered), 3u);
	TestEqual(TEXT("Classic request on multi-variant setup stays 1"),
		FMattekarRenditionProviderPlan::CountAcPortalSetupMeshVariants(
			Index, MultiDid, EMattekarRenditionChoiceV1::Classic), 1u);
	TestEqual(TEXT("Canonical-only Remastered setup reports 1"),
		FMattekarRenditionProviderPlan::CountAcPortalSetupMeshVariants(
			Index, SingleDid, EMattekarRenditionChoiceV1::Remastered), 1u);
	TestEqual(TEXT("Classic wield-pose setup reports 1 in Remastered"),
		FMattekarRenditionProviderPlan::CountAcPortalSetupMeshVariants(
			Index, WieldDid, EMattekarRenditionChoiceV1::Remastered), 1u);
	TestEqual(TEXT("Unknown setup reports 1"),
		FMattekarRenditionProviderPlan::CountAcPortalSetupMeshVariants(
			Index, 0x02009999u, EMattekarRenditionChoiceV1::Remastered), 1u);
	return true;
}

#endif
