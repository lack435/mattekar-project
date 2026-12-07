#include "AcSettingsWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcPlayerOptionCatalog.h"
#include "AcSettingsModel.h"
#include "Kit/AcUiCheckBox.h"
#include "MattekarSettingsSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Engine/GameInstance.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcSettingsWidgetTestAccess.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// #7156: Show Helm and Show Cloak on the Settings Gameplay page are retail's character options 47 and 50, read from
// and written to the same option bits as Original View's Options > Character check boxes.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsShowHelmCloakTest,
	"Mattekar.UI.Settings.Gameplay.ShowHelmAndCloak",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * Each row is checked exactly when its own option bit is set, follows a new snapshot, and a click makes a pending
 * change of that option alone for Apply, which sends the bit as is (no inverted polarity).
 */
bool FAcSettingsShowHelmCloakTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FName HelmId(TEXT("gameplay.show_helm"));
	const FName CloakId(TEXT("gameplay.show_cloak"));
	const FAcPlayerOptionDefinition* Helm = AcPlayerOptionCatalog::Find(HelmId);
	const FAcPlayerOptionDefinition* Cloak = AcPlayerOptionCatalog::Find(CloakId);
	if (!TestNotNull(TEXT("the catalog has Show Helm"), Helm) || !TestNotNull(TEXT("the catalog has Show Cloak"), Cloak))
	{
		return false;
	}
	TestEqual(TEXT("Show Helm is option 47"), Helm->NativeOptionId, 47u);
	TestEqual(TEXT("Show Cloak is option 50"), Cloak->NativeOptionId, 50u);
	TestEqual(TEXT("Show Helm's label"), Helm->DisplayName.ToString(), FString(TEXT("Show Helm")));
	TestEqual(TEXT("Show Cloak's label"), Cloak->DisplayName.ToString(), FString(TEXT("Show Cloak")));
	TestTrue(TEXT("on shows the helm"), AcPlayerOptionCatalog::ToNativeValue(*Helm, true));
	TestTrue(TEXT("on shows the cloak"), AcPlayerOptionCatalog::ToNativeValue(*Cloak, true));

	FHudLayoutTestViewport Viewport;
	UAcSettingsWidget* Widget = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
	if (!TestNotNull(TEXT("the Settings shell is built"), Widget))
	{
		return false;
	}
	FAcSettingsWidgetTestAccess::Initialize(*Widget);
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	Model->SetCommitted(FMattekarLocalSettingsValues{});
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	Widget->SetSettingsSubsystem(Settings);
	ON_SCOPE_EXIT
	{
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
		Widget->SetSettingsSubsystem(nullptr);
	};

	const uint64 Supported = (static_cast<uint64>(AC_PLAYER_OPTION_SUPPORTED_HI) << 32) | AC_PLAYER_OPTION_SUPPORTED_LO;
	const uint64 HelmBit = uint64{1} << 47;
	const uint64 CloakBit = uint64{1} << 50;
	TestTrue(TEXT("both options are writable"), (Supported & (HelmBit | CloakBit)) == (HelmBit | CloakBit));

	// The helm shown, the cloak hidden.
	Model->SetGameplaySnapshot(7u, 3u, 0x50000016u, 11u, Supported, HelmBit, 0u);
	Widget->ShowSettings(false, TEXT("Gameplay"));
	UAcUiCheckBox* HelmCheck = Cast<UAcUiCheckBox>(Widget->WidgetTree->FindWidget(TEXT("gameplay_show_helmCheck")));
	UAcUiCheckBox* CloakCheck = Cast<UAcUiCheckBox>(Widget->WidgetTree->FindWidget(TEXT("gameplay_show_cloakCheck")));
	if (!TestNotNull(TEXT("the Gameplay page has Show Helm"), HelmCheck) ||
		!TestNotNull(TEXT("the Gameplay page has Show Cloak"), CloakCheck))
	{
		return false;
	}
	TestTrue(TEXT("Show Helm reads bit 47 on"), HelmCheck->IsChecked());
	TestFalse(TEXT("Show Cloak reads bit 50 off"), CloakCheck->IsChecked());

	// Changed in Original View (or another session): the rows follow the snapshot.
	Model->SetGameplaySnapshot(7u, 3u, 0x50000016u, 12u, Supported, CloakBit, 0u);
	TestFalse(TEXT("Show Helm follows bit 47 off"), HelmCheck->IsChecked());
	TestTrue(TEXT("Show Cloak follows bit 50 on"), CloakCheck->IsChecked());

	// A click on Show Helm is a pending change of option 47 alone.
	HelmCheck->SetIsChecked(true);
	HelmCheck->OnCheckStateChanged.Broadcast(true);
	bool bDraft = false;
	TestTrue(TEXT("the click sets Show Helm's draft"), Model->GetGameplayDraftValue(HelmId, bDraft) && bDraft);
	const TArray<FName> Changed = Model->GetChangedGameplayOptions();
	TestEqual(TEXT("Apply has one change"), Changed.Num(), 1);
	TestTrue(TEXT("and it is Show Helm"), Changed.Contains(HelmId));
	return true;
}

#endif
