#include "AcEffectsIndicatorWidget.h"
#include "AcMagicEffectOrder.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterModel.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcMagicWidget.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiHudZones.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"
#include "AcVitalsHud.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiTabStrip.h"

#include "Blueprint/WidgetTree.h"
#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "Kit/AcUiListRow.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// ADR 0046 P4-6 (#2220): the order the Effects tab lists the player's effects in, and the HUD's
// helpful and harmful indicators under the vitals that open it.

namespace AcEffectsIndicatorTests
{
	using EKind = EAcMagicEffectClassification;
	using ELife = EAcMagicEffectLifetime;

	FAcMagicEffectValue Effect(int64 Id, EKind Kind, ELife Life, float Remaining, const TCHAR* Name)
	{
		FAcMagicEffectValue Value;
		Value.RawEnchantmentId = Id;
		Value.SpellId = Id;
		Value.Classification = Kind;
		Value.Lifetime = Life;
		Value.DurationSeconds = Life == ELife::Timed ? 3600.0f : 0.0f;
		Value.RemainingSeconds = Life == ELife::Timed ? Remaining : 0.0f;
		Value.Name = Name;
		return Value;
	}

	/** The effects' RawEnchantmentIds in display order. */
	TArray<int64> OrderedIds(const TArray<FAcMagicEffectValue>& Effects)
	{
		TArray<int32> Order;
		AcMagicEffectOrder::Sort(Effects, Order);
		TArray<int64> Ids;
		for (const int32 Index : Order)
		{
			Ids.Add(Effects[Index].RawEnchantmentId);
		}
		return Ids;
	}

	FString Join(const TArray<int64>& Ids)
	{
		FString Text;
		for (const int64 Id : Ids)
		{
			Text += FString::Printf(TEXT("%s%lld"), Text.IsEmpty() ? TEXT("") : TEXT(","), Id);
		}
		return Text;
	}

	/** Count effects, alternating beneficial and harmful, every third one timed. */
	TArray<FAcMagicEffectValue> Many(int32 Count)
	{
		TArray<FAcMagicEffectValue> Effects;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Effects.Add(Effect(1000 + Index, Index % 2 == 0 ? EKind::Beneficial : EKind::Harmful,
				Index % 3 == 0 ? ELife::Timed : ELife::Unknown, 100.0f + Index, *FString::Printf(TEXT("Effect %d"), Index)));
		}
		return Effects;
	}
}

// Beneficial, then harmful, then unclassified; inside each, timed soonest first, then unknown, then
// item-sustained; ties by name (case aside), then by enchantment id.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicEffectOrderKeysTest,
	"Mattekar.UI.Magic.EffectOrder.Keys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicEffectOrderKeysTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEffectsIndicatorTests;
	const TArray<FAcMagicEffectValue> Effects = {
		Effect(1, EKind::Unclassified, ELife::Timed, 5.0f, TEXT("Odd")),
		Effect(2, EKind::Harmful, ELife::SourceSustained, 0.0f, TEXT("Curse")),
		Effect(3, EKind::Beneficial, ELife::SourceSustained, 0.0f, TEXT("Ring")),
		Effect(4, EKind::Harmful, ELife::Timed, 30.0f, TEXT("Vuln")),
		Effect(5, EKind::Beneficial, ELife::Unknown, 0.0f, TEXT("Aura")),
		Effect(6, EKind::Beneficial, ELife::Timed, 600.0f, TEXT("Armor")),
		Effect(7, EKind::Beneficial, ELife::Timed, 60.0f, TEXT("Strength")),
		Effect(8, EKind::Harmful, ELife::Unknown, 0.0f, TEXT("Hex")),
		Effect(9, EKind::Beneficial, ELife::Timed, 60.0f, TEXT("agility")),
		Effect(10, EKind::Beneficial, ELife::Timed, 60.0f, TEXT("Agility")),
	};
	// Group: 3,5,6,7,9,10 then 2,4,8 then 1. Lifetime: timed (60 x3, 600), unknown, sustained.
	// The three at 60 s: the names agility and Agility tie (case aside), so 9 before 10; Strength last.
	TestEqual(TEXT("groups, lifetimes, time left, names, ids"), Join(OrderedIds(Effects)),
		FString(TEXT("9,10,7,6,5,3,4,8,2,1")));
	TestEqual(TEXT("an empty list has no order"), OrderedIds({}).Num(), 0);
	// Time left orders only timed effects: an unknown lifetime's remaining field is not read.
	TArray<FAcMagicEffectValue> Unknown = {Effect(1, EKind::Beneficial, ELife::Unknown, 0.0f, TEXT("B")),
		Effect(2, EKind::Beneficial, ELife::Unknown, 0.0f, TEXT("A"))};
	Unknown[0].RemainingSeconds = 1.0f;
	Unknown[1].RemainingSeconds = 99.0f;
	TestEqual(TEXT("untimed effects go by name"), Join(OrderedIds(Unknown)), FString(TEXT("2,1")));
	return true;
}

// Every index once, a sorted list sorts to itself, and the Magic window lists its rows in that order
// under every filter.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicEffectOrderStableTest,
	"Mattekar.UI.Magic.EffectOrder.Stable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicEffectOrderStableTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEffectsIndicatorTests;
	TArray<FAcMagicEffectValue> Effects = Many(AC_MAGIC_MAX_EFFECTS);
	TArray<int32> Order;
	AcMagicEffectOrder::Sort(Effects, Order);
	TSet<int32> Seen(Order);
	TestTrue(TEXT("every effect once"), Order.Num() == Effects.Num() && Seen.Num() == Effects.Num());
	TArray<FAcMagicEffectValue> Sorted;
	for (const int32 Index : Order)
	{
		Sorted.Add(Effects[Index]);
	}
	TArray<int32> Again;
	AcMagicEffectOrder::Sort(Sorted, Again);
	bool bIdentity = Again.Num() == Sorted.Num();
	for (int32 Index = 0; bIdentity && Index < Again.Num(); ++Index)
	{
		bIdentity = Again[Index] == Index;
	}
	TestTrue(TEXT("a sorted list sorts to itself"), bIdentity);
	// Two effects equal on every key keep the snapshot's order.
	const TArray<FAcMagicEffectValue> Twins = {Effect(5, EKind::Harmful, ELife::Unknown, 0.0f, TEXT("Twin")),
		Effect(5, EKind::Harmful, ELife::Unknown, 0.0f, TEXT("Twin"))};
	TArray<int32> TwinOrder;
	AcMagicEffectOrder::Sort(Twins, TwinOrder);
	TestTrue(TEXT("equal effects keep their order"), TwinOrder == TArray<int32>({0, 1}));

	// The window: a harmful timed effect first in the snapshot lists after the beneficial ones under All.
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	TArray<FAcMagicEffectValue> Shown = {Effect(41, EKind::Harmful, ELife::Timed, 10.0f, TEXT("Vuln")),
		Effect(42, EKind::Beneficial, ELife::SourceSustained, 0.0f, TEXT("Ring")),
		Effect(43, EKind::Beneficial, ELife::Timed, 900.0f, TEXT("Armor")),
		Effect(44, EKind::Harmful, ELife::Timed, 5.0f, TEXT("Hex"))};
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), {}, MoveTemp(Shown));
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	Manager->Present(Magic);
	Magic->SetMagicDomain(Domain);
	Magic->ShowEffects(0);
	const auto RowIds = [Magic]()
	{
		TArray<int64> Ids;
		for (int32 Slot = 0; Slot < 8; ++Slot)
		{
			const UAcUiListRow* Row = Cast<UAcUiListRow>(Magic->WidgetTree->FindWidget(
				FName(*FString::Printf(TEXT("MagicEffectRow%d"), Slot))));
			if (Row && Row->IsVisible())
			{
				Ids.Add(Row->GetPayload().Id);
			}
		}
		return Ids;
	};
	TestEqual(TEXT("All lists beneficial first, each soonest-ending first"), Join(RowIds()), FString(TEXT("43,42,44,41")));
	Magic->ShowEffects(2);
	TestEqual(TEXT("Harmful keeps the order"), Join(RowIds()), FString(TEXT("44,41")));
	return true;
}

// The counts: none, a mix, unclassified effects (in neither), and the 512 a snapshot can carry; each
// group's soonest-ending timed effect.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectsIndicatorCountsTest,
	"Mattekar.UI.Magic.EffectsIndicator.Counts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEffectsIndicatorCountsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEffectsIndicatorTests;
	const AcMagicEffectOrder::FCounts None = AcMagicEffectOrder::Count({});
	TestTrue(TEXT("no effects: 0 and 0, no soonest"), None.Beneficial == 0 && None.Harmful == 0 &&
		None.SoonestBeneficial == INDEX_NONE && None.SoonestHarmful == INDEX_NONE);
	const TArray<FAcMagicEffectValue> Mixed = {
		Effect(1, EKind::Beneficial, ELife::Timed, 300.0f, TEXT("Armor")),
		Effect(2, EKind::Harmful, ELife::SourceSustained, 0.0f, TEXT("Curse")),
		Effect(3, EKind::Beneficial, ELife::Timed, 30.0f, TEXT("Strength")),
		Effect(4, EKind::Unclassified, ELife::Timed, 1.0f, TEXT("Odd")),
		Effect(5, EKind::Beneficial, ELife::Unknown, 0.0f, TEXT("Aura")),
		Effect(6, EKind::Unclassified, ELife::Unknown, 0.0f, TEXT("Other")),
	};
	const AcMagicEffectOrder::FCounts Counts = AcMagicEffectOrder::Count(Mixed);
	TestEqual(TEXT("three beneficial"), Counts.Beneficial, 3);
	TestEqual(TEXT("one harmful (the unclassified count in neither)"), Counts.Harmful, 1);
	TestEqual(TEXT("the beneficial one ending soonest"), Counts.SoonestBeneficial, 2);
	TestEqual(TEXT("no harmful timed effect"), Counts.SoonestHarmful, static_cast<int32>(INDEX_NONE));
	const AcMagicEffectOrder::FCounts Full = AcMagicEffectOrder::Count(Many(AC_MAGIC_MAX_EFFECTS));
	TestTrue(TEXT("512 effects: 256 and 256"), Full.Beneficial == 256 && Full.Harmful == 256);
	TestTrue(TEXT("the soonest of each kind is its first timed one"), Full.SoonestBeneficial == 0 && Full.SoonestHarmful == 3);

	// The widget: hidden with no model or an invalid one, dimmed at zero, the counts on its indicators.
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcEffectsIndicatorWidget* Widget = CreateWidget<UAcEffectsIndicatorWidget>(Viewport.World,
		UAcEffectsIndicatorWidget::StaticClass());
	if (!TestNotNull(TEXT("the indicator is created"), Widget))
	{
		return false;
	}
	ON_SCOPE_EXIT { Widget->RemoveFromParent(); };
	Manager->Present(Widget);
	TestFalse(TEXT("with no model it is hidden"), Widget->IsVisible());
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	Widget->SetMagicDomain(Domain);
	TestFalse(TEXT("an invalid model hides it"), Widget->IsVisible());
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), {}, {});
	UAcUiButton* Beneficial = Widget->GetIndicator(UAcEffectsIndicatorWidget::BeneficialFilter);
	UAcUiButton* Harmful = Widget->GetIndicator(UAcEffectsIndicatorWidget::HarmfulFilter);
	if (!TestTrue(TEXT("a valid model shows both indicators"), Widget->IsVisible() && Beneficial && Harmful))
	{
		return false;
	}
	TestTrue(TEXT("under their tooling names"), Beneficial->GetFName() == FName(TEXT("EffectsBeneficial")) &&
		Harmful->GetFName() == FName(TEXT("EffectsHarmful")));
	TestTrue(TEXT("kit buttons take no keyboard focus"), !Beneficial->GetIsFocusable() && !Harmful->GetIsFocusable());
	TestTrue(TEXT("0 and 0, both dimmed"), Beneficial->GetLabel().ToString() == TEXT("0") &&
		Harmful->GetLabel().ToString() == TEXT("0") &&
		Widget->IsIndicatorDimmed(UAcEffectsIndicatorWidget::BeneficialFilter) &&
		Widget->IsIndicatorDimmed(UAcEffectsIndicatorWidget::HarmfulFilter));
	TestTrue(TEXT("a dimmed count is muted"), Beneficial->GetLabelText()->GetColorAndOpacity().GetSpecifiedColor().Equals(
		AcTextStyle::Color(AcTextStyle::EAcPaletteRole::TextMuted)));
	TestEqual(TEXT("its tooltip says so"), Widget->GetIndicatorTooltip(UAcEffectsIndicatorWidget::HarmfulFilter).ToString(),
		FString(TEXT("No harmful effects\nClick to see your effects.")));

	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), {}, Mixed);
	TestTrue(TEXT("mixed: 3 and 1"), Beneficial->GetLabel().ToString() == TEXT("3") && Harmful->GetLabel().ToString() == TEXT("1"));
	TestFalse(TEXT("neither dimmed"), Widget->IsIndicatorDimmed(UAcEffectsIndicatorWidget::BeneficialFilter) ||
		Widget->IsIndicatorDimmed(UAcEffectsIndicatorWidget::HarmfulFilter));
	TestFalse(TEXT("a lit count takes the button's own colour"), Beneficial->GetLabelText()->GetColorAndOpacity().IsColorSpecified());
	const FString BeneficialTip = Widget->GetIndicatorTooltip(UAcEffectsIndicatorWidget::BeneficialFilter).ToString();
	TestTrue(FString::Printf(TEXT("the tooltip gives the count and the soonest-ending effect (%s)"), *BeneficialTip),
		BeneficialTip.StartsWith(TEXT("3 beneficial effects\nEnds soonest: Strength, 0:")) &&
		BeneficialTip.EndsWith(TEXT("\nClick to see your effects.")));
	TestEqual(TEXT("one harmful effect, untimed"), Widget->GetIndicatorTooltip(UAcEffectsIndicatorWidget::HarmfulFilter).ToString(),
		FString(TEXT("1 harmful effect\nClick to see your effects.")));
	TestEqual(TEXT("the tooltip is the button's accessible label"), Beneficial->GetAccessibleLabel().ToString(), BeneficialTip);

	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), {}, Many(AC_MAGIC_MAX_EFFECTS));
	TestTrue(TEXT("512: 256 and 256"), Beneficial->GetLabel().ToString() == TEXT("256") &&
		Harmful->GetLabel().ToString() == TEXT("256"));
	FAcUiModelTestAccess::SetMagicUnavailable(*Domain->GetModel(), TEXT("Your spellbook has not arrived yet."));
	TestFalse(TEXT("the model going invalid hides it again"), Widget->IsVisible());
	return true;
}

// A click on an indicator opens Magic on its Effects tab with that indicator's filter; a click while it
// shows that filter closes it; the other indicator switches the filter instead.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectsIndicatorClickTest,
	"Mattekar.UI.Magic.EffectsIndicator.ClickOpensFilteredEffects",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEffectsIndicatorClickTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEffectsIndicatorTests;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Effects"));
	if (!TestNotNull(TEXT("registered"), Descriptor))
	{
		return false;
	}
	TestTrue(TEXT("a read-only HUD element in the player column, with no key"),
		Descriptor->Tier == EAcUiTier::Hud && Descriptor->Control == EAcUiPanelControl::ReadOnly &&
		Descriptor->DefaultZone == EAcUiZone::PlayerColumn && Descriptor->ToggleAction.IsNone());
	TestFalse(TEXT("its zone is no longer reserved"), AcUiHudZones::IsReservedId(TEXT("Effects")));
	TestEqual(TEXT("its own HUD row"), UAcUiWindowManager::ResolvePanelZ(TEXT("Effects"), EAcUiPresentSource::FirstParty).Normal,
		AcUiZBands::HudZ(AcUiZBands::EHudRow::Effects));

	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), {}, {
		Effect(1, EKind::Beneficial, ELife::Timed, 300.0f, TEXT("Armor")),
		Effect(2, EKind::Harmful, ELife::Timed, 30.0f, TEXT("Vuln"))});
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	UAcEffectsIndicatorWidget* Widget = CreateWidget<UAcEffectsIndicatorWidget>(Viewport.World,
		UAcEffectsIndicatorWidget::StaticClass());
	if (!TestTrue(TEXT("the window and the indicator are created"), Magic && Widget))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Widget->RemoveFromParent();
		Magic->RemoveFromParent();
	};
	Manager->Present(Magic);
	Magic->SetMagicDomain(Domain);
	Magic->SetMagicOpen(false);
	FAcUiModelTestAccess::SetMagicWidget(*Domain, Magic);
	Manager->Present(Widget);
	Widget->SetMagicDomain(Domain);
	UAcUiButton* Beneficial = Widget->GetIndicator(UAcEffectsIndicatorWidget::BeneficialFilter);
	UAcUiButton* Harmful = Widget->GetIndicator(UAcEffectsIndicatorWidget::HarmfulFilter);
	const UAcUiTabStrip* Filter = Cast<UAcUiTabStrip>(Magic->WidgetTree->FindWidget(TEXT("MagicEffectFilter")));
	if (!TestTrue(TEXT("both indicators and the window's filter exist"), Beneficial && Harmful && Filter))
	{
		return false;
	}
	Magic->SetActiveTabForVerification(0);

	Harmful->OnClicked.Broadcast();
	TestTrue(TEXT("Harmful opens Magic on Effects, filtered to harmful"), Magic->IsMagicOpen() &&
		Magic->IsShowingEffects(UAcEffectsIndicatorWidget::HarmfulFilter) && Filter->GetSelectedIndex() == 2);
	Beneficial->OnClicked.Broadcast();
	TestTrue(TEXT("Beneficial switches the open window to beneficial"), Magic->IsMagicOpen() &&
		Magic->IsShowingEffects(UAcEffectsIndicatorWidget::BeneficialFilter) && Filter->GetSelectedIndex() == 1);
	Beneficial->OnClicked.Broadcast();
	TestFalse(TEXT("a second click on Beneficial closes it"), Magic->IsMagicOpen());
	Beneficial->OnClicked.Broadcast();
	TestTrue(TEXT("and a third opens it again"), Magic->IsShowingEffects(UAcEffectsIndicatorWidget::BeneficialFilter));
	// Magic open on the spellbook: the click shows the effects rather than closing.
	Magic->SetActiveTabForVerification(0);
	Beneficial->OnClicked.Broadcast();
	TestTrue(TEXT("from the Spellbook tab a click shows the effects"), Magic->IsShowingEffects(UAcEffectsIndicatorWidget::BeneficialFilter));
	return true;
}

// The indicator sits in its zone under the vitals and clear of them, at Text Scale 1.0 and 1.5 (the
// vitals grow to 160 there), at 1920x1080 and 1280x720.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectsIndicatorClearOfVitalsTest,
	"Mattekar.UI.Magic.EffectsIndicator.ClearOfVitalsAtTextScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEffectsIndicatorClearOfVitalsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted indicator is not measured"));
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), {}, AcEffectsIndicatorTests::Many(AC_MAGIC_MAX_EFFECTS));
	UAcVitalsWidget* Vitals = CreateWidget<UAcVitalsWidget>(Viewport.World, UAcVitalsWidget::StaticClass());
	UAcEffectsIndicatorWidget* Widget = CreateWidget<UAcEffectsIndicatorWidget>(Viewport.World,
		UAcEffectsIndicatorWidget::StaticClass());
	if (!TestTrue(TEXT("the vitals and the indicator are created"), Vitals && Widget))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Widget->RemoveFromParent();
		Vitals->RemoveFromParent();
	};
	Manager->Present(Vitals);
	Vitals->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Manager->Present(Widget);
	Widget->SetMagicDomain(Domain);
	for (const float Scale : {1.0f, 1.5f})
	{
		AcUiPresentation::SetTextScaleOverride(Scale);
		for (const FIntPoint Size : {FIntPoint(1920, 1080), FIntPoint(1280, 720)})
		{
			const FString Case = FString::Printf(TEXT("%dx%d at Text Scale %.1f"), Size.X, Size.Y, Scale);
			for (int32 Frame = 0; Frame < 3; ++Frame)
			{
				PaintHudLayoutTestViewport(Viewport, Size);
			}
			const FAcHudPanelLayoutFacts VitalsFacts = Vitals->MeasureLayoutFacts();
			const FAcHudPanelLayoutFacts Facts = Widget->MeasureLayoutFacts();
			if (!TestTrue(Case + TEXT(": both are laid out"), Facts.bHasLiveRect && VitalsFacts.bHasLiveRect &&
				Facts.LiveParentSize.Equals(FVector2D(Size), 0.5)))
			{
				return false;
			}
			const FBox2D Rect = Facts.LiveRectLocal;
			FBox2D Zone(ForceInit);
			AcUiHudZones::FindReservedRect(TEXT("Effects"), FVector2D(Size), Zone);
			TestTrue(FString::Printf(TEXT("%s: inside its zone (%.1f,%.1f %.1fx%.1f; zone %.1f,%.1f %.1fx%.1f)"), *Case,
				Rect.Min.X, Rect.Min.Y, Rect.GetSize().X, Rect.GetSize().Y, Zone.Min.X, Zone.Min.Y, Zone.GetSize().X,
				Zone.GetSize().Y), Rect.Min.X >= Zone.Min.X - 0.5 && Rect.Min.Y >= Zone.Min.Y - 0.5 &&
				Rect.Max.X <= Zone.Max.X + 0.5 && Rect.Max.Y <= Zone.Max.Y + 0.5);
			TestTrue(FString::Printf(TEXT("%s: under the vitals, clear of them (vitals end %.1f, indicator starts %.1f)"),
				*Case, VitalsFacts.LiveRectLocal.Max.Y, Rect.Min.Y), VitalsFacts.LiveRectLocal.Max.Y <= Rect.Min.Y + 0.01);
		}
	}
	return true;
}

// #3311: retail's figures from the bridge's (the share lost rounded as gmVitaeUI rounds it, the XP still
// needed never below zero), and the vitae chip after the two indicators: shown only while the player
// carries vitae, its share lost on it and retail's Vitae panel in its tooltip, gone when vitae clears.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectsIndicatorVitaeTest,
	"Mattekar.UI.Magic.EffectsIndicator.Vitae",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEffectsIndicatorVitaeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestFalse(TEXT("no vitae from the bridge is none"), FAcCharacterVitae::FromBridge(false, 0.0f, 0u, 0u).bPresent);
	const FAcCharacterVitae Fifteen = FAcCharacterVitae::FromBridge(true, 0.85f, 1000u, 62744u);
	TestTrue(TEXT("0.85 is 15% lost, 61,744 to go"), Fifteen.bPresent && Fifteen.PercentLost == 15 &&
		Fifteen.XpToNextPercent == 61744);
	TestEqual(TEXT("0.8549 rounds to 15% lost"), FAcCharacterVitae::FromBridge(true, 0.8549f, 0u, 0u).PercentLost, 15);
	TestFalse(TEXT("0.996 rounds to 0% lost, which shows nothing"), FAcCharacterVitae::FromBridge(true, 0.996f, 0u, 0u).bPresent);
	TestEqual(TEXT("a pool past its threshold leaves nothing to earn"),
		FAcCharacterVitae::FromBridge(true, 0.9f, 500u, 400u).XpToNextPercent, static_cast<int64>(0));

	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcEffectsIndicatorWidget* Widget = CreateWidget<UAcEffectsIndicatorWidget>(Viewport.World,
		UAcEffectsIndicatorWidget::StaticClass());
	if (!TestNotNull(TEXT("the indicator is created"), Widget))
	{
		return false;
	}
	ON_SCOPE_EXIT { Widget->RemoveFromParent(); };
	Manager->Present(Widget);
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	Widget->SetMagicDomain(Domain);
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), {}, {});
	UAcCharacterModel* Character = NewObject<UAcCharacterModel>();
	Widget->SetCharacterModel(Character);
	TestFalse(TEXT("no character, no vitae chip"), Widget->IsVitaeIndicatorShown());
	FAcUiModelTestAccess::SetCharacter(*Character, 275, 0, 0, 0, {}, {}, {}, {}, {});
	TestFalse(TEXT("a character with no vitae has none"), Widget->IsVitaeIndicatorShown());

	FAcUiModelTestAccess::SetCharacter(*Character, 275, 0, 0, 0, {}, {}, {}, {}, {}, Fifteen);
	UWidget* Chip = Widget->GetVitaeIndicator();
	if (!TestTrue(TEXT("vitae shows the chip"), Widget->IsVitaeIndicatorShown() && Chip))
	{
		return false;
	}
	TestTrue(TEXT("under its tooling name"), Chip->GetFName() == FName(TEXT("EffectsVitae")));
	TestFalse(TEXT("it is not a button"), Chip->IsA<UButton>());
	TestEqual(TEXT("it shows the share lost"), Widget->GetVitaeLabel().ToString(), FString(TEXT("-15%")));
	TestEqual(TEXT("its tooltip is retail's Vitae panel"), Widget->GetVitaeTooltip().ToString(), FString(TEXT(
		"Vitae: 15% lost\nDue to your recent death, your health, stamina, mana and skills are reduced by 15%.\n"
		"You will regain 1% of your Vitae once you earn 61,744 more experience.")));
	TestEqual(TEXT("the tooltip is on the chip"), UAcTooltipWidget::GetText(Chip).ToString(), Widget->GetVitaeTooltip().ToString());

	FAcUiModelTestAccess::SetCharacter(*Character, 275, 0, 0, 0, {}, {}, {}, {}, {},
		FAcCharacterVitae::FromBridge(true, 0.86f, 400u, 400u));
	TestEqual(TEXT("earning experience updates it"), Widget->GetVitaeLabel().ToString(), FString(TEXT("-14%")));
	TestTrue(TEXT("nothing left to earn says the next experience returns it"),
		Widget->GetVitaeTooltip().ToString().EndsWith(TEXT("with the next experience you earn.")));

	FAcUiModelTestAccess::SetCharacter(*Character, 275, 0, 0, 0, {}, {}, {}, {}, {});
	TestFalse(TEXT("vitae clearing hides the chip"), Widget->IsVitaeIndicatorShown());
	TestTrue(TEXT("and its words"), Widget->GetVitaeTooltip().IsEmpty() && Widget->GetVitaeLabel().IsEmpty());

	// Vitae shows before the spellbook does: the panel is up for it alone.
	FAcUiModelTestAccess::SetMagicUnavailable(*Domain->GetModel(), TEXT("Your spellbook has not arrived yet."));
	FAcUiModelTestAccess::SetCharacter(*Character, 275, 0, 0, 0, {}, {}, {}, {}, {}, Fifteen);
	TestTrue(TEXT("vitae alone shows the panel"), Widget->IsVisible() && Widget->IsVitaeIndicatorShown());
	Widget->SetCharacterModel(nullptr);
	TestFalse(TEXT("detaching the character hides it"), Widget->IsVisible() || Widget->IsVitaeIndicatorShown());
	return true;
}

#endif
