#include "AcActionBar.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcActionBarDomain.h"
#include "AcHudLayoutTestViewport.h"
#include "AcUiWindowManager.h"
#include "Blueprint/WidgetTree.h"
#include "HAL/PlatformTime.h"
#include "Kit/AcUiCheckBox.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// #7443: the combat pane shows retail's Repeat Attacks and Auto Target ticks in melee and missile (not Keep in View,
// which only Original View's camera reads), each reading its player option and
// changing it on a click through the options screen's writer; the asked value holds until the option reports it (or
// the request lapses), a refused request shows the option's own value, and Repeat Attacks pulses while a repeat runs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarCombatOptionsTest,
	"Mattekar.UI.ActionBar.CombatTicks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarCombatOptionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("The combat ticks need a renderer to lay out; skipped."));
		return true;
	}
	UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	TMap<uint32, bool> Options;
	Options.Add(AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK, true);
	Options.Add(AC_PLAYER_OPTION_AUTO_TARGET, false);
	bool bKnown = true;
	Domain->TestCombatOptionReader = [&Options, &bKnown](uint32 Option, bool& bOutEnabled)
	{
		const bool* Value = bKnown ? Options.Find(Option) : nullptr;
		bOutEnabled = Value && *Value;
		return Value != nullptr;
	};
	TArray<TPair<uint32, bool>> Sent;
	bool bAccept = true;
	Domain->TestCombatOptionSender = [&Sent, &bAccept](uint32 Option, bool bEnabled)
	{
		if (bAccept)
		{
			Sent.Emplace(Option, bEnabled);
		}
		return bAccept;
	};
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcActionBarWidget* Bar = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
	if (!TestNotNull(TEXT("an action bar"), Bar))
	{
		return false;
	}
	ON_SCOPE_EXIT { Bar->RemoveFromParent(); };
	Manager->Present(Bar);
	Bar->SetActionBarDomain(Domain);
	FAcUiActionBarState State;
	State.bValid = true;
	State.bCombatValid = true;
	State.Presentation = EAcUiActionBarPresentation::Melee;
	Bar->ApplyActionBar(State);
	PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));

	UAcUiCheckBox* Repeat = Bar->WidgetTree->FindWidget<UAcUiCheckBox>(TEXT("CombatRepeatAttacks"));
	UAcUiCheckBox* AutoTarget = Bar->WidgetTree->FindWidget<UAcUiCheckBox>(TEXT("CombatAutoTarget"));
	if (!TestTrue(TEXT("retail's two ticks are on the combat pane"), Repeat && AutoTarget))
	{
		return false;
	}
	TestNull(TEXT("no Keep in View: the Remastered camera does not read it"),
		Bar->WidgetTree->FindWidget<UAcUiCheckBox>(TEXT("CombatKeepInView")));
	TestEqual(TEXT("retail's labels"), Repeat->GetLabel().ToString() + TEXT("|") + AutoTarget->GetLabel().ToString(),
		FString(TEXT("Repeat Attacks|Auto Target")));
	TestTrue(TEXT("melee: each shows its option"), Repeat->IsChecked() && !AutoTarget->IsChecked() &&
		Repeat->GetIsEnabled() && AutoTarget->GetIsEnabled());

	const auto Click = [](UAcUiCheckBox& Check, bool bChecked)
	{
		Check.SetIsChecked(bChecked);
		Check.OnCheckStateChanged.Broadcast(bChecked);
	};
	const double Now = FPlatformTime::Seconds();
	Click(*AutoTarget, true);
	TestTrue(TEXT("a click asks for the option"), Sent.Num() == 1 &&
		Sent[0] == TPair<uint32, bool>(AC_PLAYER_OPTION_AUTO_TARGET, true));
	Bar->RefreshCombatOptions(Now + 1.0);
	TestTrue(TEXT("the asked value shows while the option catches up"), AutoTarget->IsChecked());
	Options[AC_PLAYER_OPTION_AUTO_TARGET] = true;
	Bar->RefreshCombatOptions(Now + 1.5);
	TestTrue(TEXT("and stays once the option reports it"), AutoTarget->IsChecked());

	Click(*AutoTarget, false);
	Bar->RefreshCombatOptions(Now + 1.0);
	TestFalse(TEXT("cleared while the request is out"), AutoTarget->IsChecked());
	Bar->RefreshCombatOptions(Now + 10.0);
	TestTrue(TEXT("an unanswered request lapses to the option's value"), AutoTarget->IsChecked());

	bAccept = false;
	Click(*Repeat, false);
	TestTrue(TEXT("a refused request shows the option's own value"), Repeat->IsChecked());
	bAccept = true;

	// The screen changing an option shows on the bar.
	Options[AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK] = false;
	Bar->RefreshCombatOptions(Now + 20.0);
	TestFalse(TEXT("the options screen's change shows"), Repeat->IsChecked());
	Options[AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK] = true;

	// The pulse: a cosine once a second while a repeat runs, full at the start of a second, lowest at its middle.
	State.Combat.bRepeating = true;
	Bar->ApplyActionBar(State);
	Bar->RefreshCombatOptions(1000.0);
	TestEqual(TEXT("repeating: full at the pulse's top"), Repeat->GetRenderOpacity(), 1.0f, 0.01f);
	Bar->RefreshCombatOptions(1000.5);
	TestTrue(TEXT("and faded at its middle"), Repeat->GetRenderOpacity() < 0.5f);
	TestEqual(TEXT("only Repeat Attacks pulses"), AutoTarget->GetRenderOpacity(), 1.0f);
	State.Combat.bRepeating = false;
	Bar->ApplyActionBar(State);
	Bar->RefreshCombatOptions(1000.5);
	TestEqual(TEXT("paused (a move): steady"), Repeat->GetRenderOpacity(), 1.0f);

	State.Presentation = EAcUiActionBarPresentation::Missile;
	Bar->ApplyActionBar(State);
	TestTrue(TEXT("missile: the same ticks"), Repeat->IsChecked() && AutoTarget->IsChecked());

	bKnown = false;
	Bar->RefreshCombatOptions(Now + 30.0);
	TestFalse(TEXT("an option not yet known is off limits"), Repeat->GetIsEnabled() || AutoTarget->GetIsEnabled());
	return true;
}

#endif
