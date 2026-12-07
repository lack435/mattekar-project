#include "MattekarRenditionSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MattekarRenditionProviderTestSupport.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionCharacterSkinProviderPlanTest,
	"Mattekar.Rendition.P2.CharacterSkinProviderPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Restored Characters skins (issue #2718): Characters SkeletalMesh providers on a canonical Setup
// key resolve request-constrained and never leak into the World Art Setup mesh owner.
bool FMattekarRenditionCharacterSkinProviderPlanTest::RunTest(const FString&)
{
	constexpr uint32 SetupDid = 0x020007DD;
	auto Skin = [](TOptional<uint32> Placement, EMattekarRenditionChoiceV1 Rendition, const TCHAR* Candidate)
	{
		FMattekarRenditionProviderRecord Provider = MattekarRenditionProviderTestSupport::MakeTestSetupMeshProvider(
			SetupDid, Placement, EMattekarRenditionPackRole::Local, Rendition, TEXT("local"),
			Candidate, TEXT("/Game/AcAssets/RuntimeRestored/CharacterSkins/020007DD.020007DD"));
		Provider.Family = EMattekarRenditionFamily::Characters;
		Provider.ExpectedClass = TEXT("/Script/Engine.SkeletalMesh");
		return Provider;
	};
	TArray<FMattekarRenditionProviderRecord> Providers;
	Providers.Add(Skin({}, EMattekarRenditionChoiceV1::Restored, TEXT("skin-restored")));
	Providers.Add(Skin({}, EMattekarRenditionChoiceV1::Classic, TEXT("rig-classic")));
	Providers.Add(Skin(7u, EMattekarRenditionChoiceV1::Restored, TEXT("skin-placement")));
	Providers.Add(MattekarRenditionProviderTestSupport::MakeTestSetupMeshProvider(
		SetupDid, {}, EMattekarRenditionPackRole::Local, EMattekarRenditionChoiceV1::Restored,
		TEXT("local"), TEXT("world-art-mesh"), TEXT("/Game/AcAssets/Test/Setup.Setup")));

	TMap<uint64, FMattekarRenditionProviderRecord> Index;
	FString Error;
	FMattekarRenditionProviderPlan::BuildAcPortalCharacterSkinIndex(Providers, Index, Error);
	TestEqual(TEXT("only canonical Characters SkeletalMesh providers are indexed"), Index.Num(), 2);
	TestTrue(TEXT("the skin index has no diagnostic"), Error.IsEmpty());

	FMattekarRenditionAssetResolution Resolution;
	TestTrue(TEXT("a Restored request resolves the skin"),
		FMattekarRenditionProviderPlan::ResolveAcPortalCharacterSkin(
			Index, 5, SetupDid, EMattekarRenditionChoiceV1::Restored, Resolution));
	TestEqual(TEXT("the skin is Restored"), Resolution.EffectiveRendition, EMattekarRenditionChoiceV1::Restored);
	TestEqual(TEXT("the skin keeps its provider"), Resolution.ProviderCandidateId, FString(TEXT("skin-restored")));
	TestTrue(TEXT("a Remastered request without a Remastered skin walks down to Restored"),
		FMattekarRenditionProviderPlan::ResolveAcPortalCharacterSkin(
			Index, 5, SetupDid, EMattekarRenditionChoiceV1::Remastered, Resolution) &&
		Resolution.EffectiveRendition == EMattekarRenditionChoiceV1::Restored);
	TestTrue(TEXT("a Classic request never promotes to the skin"),
		FMattekarRenditionProviderPlan::ResolveAcPortalCharacterSkin(
			Index, 5, SetupDid, EMattekarRenditionChoiceV1::Classic, Resolution) &&
		Resolution.EffectiveRendition == EMattekarRenditionChoiceV1::Classic);
	TestFalse(TEXT("another Setup has no skin"),
		FMattekarRenditionProviderPlan::ResolveAcPortalCharacterSkin(
			Index, 5, 0x020007DE, EMattekarRenditionChoiceV1::Restored, Resolution));
	TestFalse(TEXT("no catalog epoch resolves nothing"),
		FMattekarRenditionProviderPlan::ResolveAcPortalCharacterSkin(
			Index, 0, SetupDid, EMattekarRenditionChoiceV1::Restored, Resolution));

	TMap<FMattekarRenditionSetupMeshIndexKey, FMattekarRenditionProviderRecord> SetupMeshIndex;
	FMattekarRenditionProviderPlan::BuildAcPortalSetupMeshIndex(Providers, SetupMeshIndex, Error);
	TestEqual(TEXT("skins never enter the World Art Setup mesh owner"), SetupMeshIndex.Num(), 1);

	TArray<FMattekarRenditionProviderRecord> Ambiguous;
	Ambiguous.Add(Providers[0]);
	Ambiguous.Add(Providers[0]);
	FMattekarRenditionProviderPlan::BuildAcPortalCharacterSkinIndex(Ambiguous, Index, Error);
	TestTrue(TEXT("an ambiguous skin is quarantined with a diagnostic"), Index.IsEmpty() && !Error.IsEmpty());
	return true;
}

#endif
