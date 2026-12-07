#include "AcSettingsModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarPresentationDraftTransactionTest,
	"Mattekar.Presentation.Settings.DraftTransaction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarPresentationDraftTransactionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>();
	FMattekarLocalSettingsValues Baseline;
	Baseline.Renditions = FMattekarRenditionSelection::Uniform(
		EMattekarRendition::Restored);
	Baseline.AudioFidelity = EAcAudioFidelity::Faithful;
	Baseline.MattekarEffectsVolume = 0.35f;
	Baseline.bReduceEnvironmentalMotion = false;
	Model->SetCommitted(Baseline);

	TestTrue(TEXT("named Remastered draft profile is accepted"),
		Model->SetDraftPresentationProfile(
			EMattekarPresentationProfile::Remastered));
	TestEqual(TEXT("named profile atomically writes all eight draft children"),
		Model->GetDraft().Renditions,
		FMattekarRenditionSelection::Uniform(EMattekarRendition::Remastered));
	TestEqual(TEXT("named profile leaves audio fidelity unchanged"),
		Model->GetDraft().AudioFidelity, EAcAudioFidelity::Faithful);
	TestEqual(TEXT("named profile leaves audio mix unchanged"),
		Model->GetDraft().MattekarEffectsVolume, 0.35f);
	TestTrue(TEXT("named profile dirties the transaction"), Model->IsDirty());

	const FMattekarRenditionSelection BeforeCustom = Model->GetDraft().Renditions;
	TestFalse(TEXT("Custom is derived and cannot be selected"),
		Model->SetDraftPresentationProfile(EMattekarPresentationProfile::Custom));
	TestEqual(TEXT("rejected Custom leaves all children unchanged"),
		Model->GetDraft().Renditions, BeforeCustom);

	Model->EditDraft().Renditions.Water = EMattekarRendition::Classic;
	Model->RefreshDirty();
	TestEqual(TEXT("one family override derives Custom"),
		Model->GetDraftPresentationProfile(),
		EMattekarPresentationProfile::Custom);
	Model->RestoreDraft();
	TestEqual(TEXT("Cancel restores the committed rendition baseline"),
		Model->GetDraft().Renditions, Baseline.Renditions);
	TestFalse(TEXT("Cancel clears rendition dirtiness"), Model->IsDirty());

	Model->EditDraft().bReduceEnvironmentalMotion = true;
	Model->RefreshDirty();
	TestTrue(TEXT("environmental motion is an independent draft"),
		Model->GetDraft().bReduceEnvironmentalMotion);
	TestEqual(TEXT("environmental motion does not change the profile"),
		Model->GetDraftPresentationProfile(),
		EMattekarPresentationProfile::Restored);
	Model->RestoreDraft();
	TestFalse(TEXT("Cancel restores environmental motion"),
		Model->GetDraft().bReduceEnvironmentalMotion);

	Model->SetDraftOverallPreset(0);
	TestEqual(TEXT("Overall Quality never mutates presentation intent"),
		Model->GetDraft().Renditions, Baseline.Renditions);
	TestEqual(TEXT("Overall Quality never mutates audio fidelity"),
		Model->GetDraft().AudioFidelity, EAcAudioFidelity::Faithful);
	TestEqual(TEXT("Overall Quality never mutates audio mix"),
		Model->GetDraft().MattekarEffectsVolume, 0.35f);
	return true;
}

#endif
