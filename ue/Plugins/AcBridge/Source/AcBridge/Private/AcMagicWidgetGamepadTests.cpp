#include "AcMagicWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderTypes.h"
#include "AcGamepadPanelTest.h"
#include "AcGamepadWindow.h"
#include "AcHudLayoutTestViewport.h"
#include "AcLayoutProfileStore.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcUiModelTestAccess.h"
#include "AcUiWindowManager.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiWindowFrame.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

static UAcUiListRow* FindGamepadRow(const UAcMagicWidget& Magic, const TCHAR* Name)
{
	return Cast<UAcUiListRow>(Magic.WidgetTree->FindWidget(FName(Name)));
}

// #9506: what a gamepad's buttons do to a row. Without a bridge there is no spell bar to put one on and nothing to cast.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicGamepadTest, "Mattekar.UI.Magic.GamepadButtons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicGamepadTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	TArray<FAcMagicEffectValue> Effects;
	for (int32 Index = 0; Index <= AcLayoutProfileFormat::MaxEffectPins; ++Index)
	{
		FAcMagicEffectValue& Effect = Effects.AddDefaulted_GetRef();
		Effect.RawEnchantmentId = 500 + Index;
		Effect.SpellId = 2000 + Index;
		Effect.Name = FString::Printf(TEXT("Effect %d"), Index);
	}
	TArray<FAcMagicSpellValue> Spells;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FAcMagicSpellValue& Spell = Spells.AddDefaulted_GetRef();
		Spell.SpellId = 1000 + Index;
		Spell.School = 1 + Index;
		Spell.Level = 1 + Index;
		Spell.bLearned = true;
		Spell.Name = FString::Printf(TEXT("Test spell %d"), Index);
	}
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), MoveTemp(Spells), MoveTemp(Effects));
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	NewObject<UAcUiWindowManager>()->Present(Magic);
	Magic->SetMagicDomain(Domain);
	Magic->SetMagicOpen(true);
	const auto Describe = [Magic](const TCHAR* Row)
	{
		FAcGamepadWindow Offer;
		Magic->DescribeForGamepad(Offer);
		const UAcUiListRow* Found = FindGamepadRow(*Magic, Row);
		return Found && Offer.RowPress ? Offer.RowPress(*Found) : FAcGamepadWindow::FItemPress();
	};
	FAcGamepadWindow::FItemPress Press = Describe(TEXT("MagicSpellRow1"));
	TestTrue(TEXT("a spell has a menu and no cast"), Press.Act && Press.Options && !Press.Main);
	Press.Options();
	UAcUiContextMenu* Menu = Cast<UAcUiContextMenu>(Magic->WidgetTree->FindWidget(TEXT("MagicSpellMenu")));
	if (TestTrue(TEXT("which opens"), Menu && Menu->IsOpen() && Menu->GetItems().Num() == 1))
	{
		const FAcUiPayload Chosen = Menu->GetItems()[0].Payload;
		Menu->Close();
		Menu->OnItemChosen().Broadcast(*Menu, Chosen);
		TestEqual(TEXT("Examine shows the spell's detail"), Magic->GetSelectedSpellId(), FindGamepadRow(*Magic, TEXT("MagicSpellRow1"))->GetPayload().Id);
		Press.Options();
		Magic->SetMagicOpen(false);
		TestFalse(TEXT("closing the window closes it"), Menu->IsOpen());
		Magic->SetMagicOpen(true);
	}

	Magic->SetActiveTabForVerification(1);
	Press = Describe(TEXT("MagicEffectRow0"));
	TestEqual(TEXT("an effect is pinned"), Press.Label.ToString(), TEXT("Pin to HUD"));
	Press.Act();
	TestTrue(TEXT("to the HUD"), Domain->GetEffectPins().Num() == 1 && Describe(TEXT("MagicEffectRow0")).Label.ToString() == TEXT("Unpin from HUD"));
	Describe(TEXT("MagicEffectRow0")).Act();
	TestTrue(TEXT("and unpinned"), Domain->GetEffectPins().IsEmpty());
	for (int32 Index = 0; Index <= AcLayoutProfileFormat::MaxEffectPins; ++Index)
	{
		Describe(*FString::Printf(TEXT("MagicEffectRow%d"), Index)).Act();
	}
	TestEqual(TEXT("no more than there is room for"), Domain->GetEffectPins().Num(), AcLayoutProfileFormat::MaxEffectPins);
	const UAcUiWindowFrame* Frame = Magic->GetWindowFrame();
	TestTrue(TEXT("and the window says why"), Frame && Frame->GetStatusTone() == EAcUiTone::Negative);
	Describe(TEXT("MagicEffectRow0")).Act();
	TestTrue(TEXT("until one is unpinned"), Frame && Frame->GetStatusTone() == EAcUiTone::Muted);
	return true;
}

// #9857: with ac.Gamepad on, the pad reaches the Spellbook's target filter in SpellControls just like the other filters.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicGamepadTargetFilterTest, "Mattekar.UI.Magic.GamepadTargetFilter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicGamepadTargetFilterTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted window is not stepped through"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	TArray<FAcMagicSpellValue> Spells;
	{
		FAcMagicSpellValue& SelfSpell = Spells.AddDefaulted_GetRef();
		SelfSpell.SpellId = 2;
		SelfSpell.School = 4;
		SelfSpell.Level = 1;
		SelfSpell.Bitfield = 0x04 | 0x08;
		SelfSpell.bHelpful = true;
		SelfSpell.TargetType = 0x10;
		SelfSpell.bLearned = true;
		SelfSpell.Name = TEXT("Strength Self I");

		FAcMagicSpellValue& OtherSpell = Spells.AddDefaulted_GetRef();
		OtherSpell.SpellId = 1;
		OtherSpell.School = 4;
		OtherSpell.Level = 1;
		OtherSpell.Bitfield = 0x04;
		OtherSpell.bHelpful = true;
		OtherSpell.TargetType = 0x10;
		OtherSpell.bLearned = true;
		OtherSpell.Name = TEXT("Strength Other I");

		FAcMagicSpellValue& WarSpell = Spells.AddDefaulted_GetRef();
		WarSpell.SpellId = 27;
		WarSpell.School = 1;
		WarSpell.Level = 1;
		WarSpell.TargetType = 0x10;
		WarSpell.bLearned = true;
		WarSpell.Name = TEXT("Flame Bolt I");
	}
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), MoveTemp(Spells), {});
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	NewObject<UAcUiWindowManager>()->Present(Magic);
	Magic->SetMagicDomain(Domain);
	Magic->SetMagicOpen(true);
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };

	UAcUiTabStrip* TargetStrip = Cast<UAcUiTabStrip>(Magic->WidgetTree->FindWidget(TEXT("MagicTargetFilter")));
	UButton* SelfButton = TargetStrip ? TargetStrip->GetTabButton(static_cast<int32>(EAcSpellTargetFilter::Self)) : nullptr;
	if (!TestTrue(TEXT("target strip and Self segment exist"), TargetStrip && SelfButton))
	{
		return false;
	}

	FAcGamepadPanelTest Pad(Viewport, *Magic, {TEXT("MagicForgetPrompt")});
	// Pane 1 starts on the spell list; step to pane 0 (SpellControls), then down from Search onto MagicTargetFilter
	// and left/right across its segments to reach Self.
	Pad.Press(EKeys::Gamepad_LeftTrigger);
	Pad.Press(EKeys::Gamepad_DPad_Down);
	bool bReachedSelf = Pad.IsOn(SelfButton->GetCachedWidget());
	for (int32 Step = 0; Step < 4 && !bReachedSelf; ++Step)
	{
		Pad.Press(EKeys::Gamepad_DPad_Left);
		bReachedSelf = Pad.IsOn(SelfButton->GetCachedWidget());
	}
	for (int32 Step = 0; Step < 4 && !bReachedSelf; ++Step)
	{
		Pad.Press(EKeys::Gamepad_DPad_Right);
		bReachedSelf = Pad.IsOn(SelfButton->GetCachedWidget());
	}
	TestTrue(TEXT("gamepad reaches the Self target filter segment"), bReachedSelf);
	if (bReachedSelf)
	{
		Pad.Sent->Take();
		Pad.Press(EKeys::Gamepad_FaceButton_Bottom);
		TestEqual(TEXT("pressing A sends a click to the Self segment"), Pad.Sent->Take(), FString(TEXT("down up")));
		SelfButton->OnClicked.Broadcast();
		Pad.Frames(4);
		TestTrue(TEXT("activating Self filters the spellbook"), Magic->GetTargetFilter() == EAcSpellTargetFilter::Self);
		const UAcUiListRow* FirstRow = FindGamepadRow(*Magic, TEXT("MagicSpellRow0"));
		const UAcUiListRow* SecondRow = FindGamepadRow(*Magic, TEXT("MagicSpellRow1"));
		TestTrue(TEXT("only the Self spell remains visible"),
			FirstRow && FirstRow->IsVisible() && FirstRow->GetPayload().Id == 2 && (!SecondRow || !SecondRow->IsVisible()));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
