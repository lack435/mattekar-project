#include "AcEffectPinsWidget.h"
#include "AcMagicEffectPins.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcMagicWidget.h"
#include "AcUiHudZones.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiRichTooltip.h"

#include "Blueprint/WidgetTree.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"

// #2190 S2: the HUD's pinned effects. Resolve matches a pin to the player's effects (by category, else spell) and
// says how full it is; the HUD row shows the pins, in greys while inactive; the Effects window's Pin
// button records the pin in the layout profile.

namespace AcEffectPinsTests
{
	using EKind = EAcMagicEffectClassification;
	using ELife = EAcMagicEffectLifetime;

	FAcMagicEffectValue Effect(int64 Id, int64 SpellId, int64 Category, int32 PowerLevel, ELife Life, float Duration,
		float Remaining, const TCHAR* Name, EKind Kind = EKind::Beneficial)
	{
		FAcMagicEffectValue Value;
		Value.RawEnchantmentId = Id;
		Value.SpellId = SpellId;
		Value.Category = Category;
		Value.PowerLevel = PowerLevel;
		Value.Classification = Kind;
		Value.Lifetime = Life;
		Value.DurationSeconds = Duration;
		Value.RemainingSeconds = Remaining;
		Value.Name = Name;
		Value.Description = FString::Printf(TEXT("%s's description."), Name);
		Value.IconId = 0x06001000 + SpellId;
		return Value;
	}

	FAcMagicSpellValue Spell(int64 SpellId, const TCHAR* Name, bool bLearned = true)
	{
		FAcMagicSpellValue Value;
		Value.SpellId = SpellId;
		Value.Name = Name;
		Value.Description = FString::Printf(TEXT("%s, from the book."), Name);
		Value.IconId = 0x06002000 + SpellId;
		Value.School = 4;
		Value.Level = 1;
		Value.bLearned = bLearned;
		return Value;
	}

	FAcLayoutEffectPin Pin(int64 Category, int64 SpellId, const TCHAR* Name = TEXT(""))
	{
		FAcLayoutEffectPin Value;
		Value.Category = Category;
		Value.SpellId = SpellId;
		Value.Name = Name;
		Value.IconId = 77;
		return Value;
	}

	/** A window manager with a writable profile active under its own transient folder. */
	struct FProfile
	{
		FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("EffectPins"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();

		FProfile()
		{
			WindowManager->GetLayoutProfiles().SetRoot(Root);
			FAcLocalAccountScope Scope;
			Scope.Token = TEXT("v1-00000000000000ef");
			Scope.bWritable = true;
			WindowManager->ActivateLayoutProfile(Scope, 0x50000021u);
		}

		~FProfile()
		{
			WindowManager->GetLayoutProfiles().Deactivate();
			IFileManager::Get().DeleteDirectory(*Root, false, true);
		}
	};

	/** Force ac.HudLayoutUnlocked (Edit HUD's look) for a scope, then put it back. */
	struct FUnlockedScope
	{
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.HudLayoutUnlocked"));
		int32 Prior = Variable ? Variable->GetInt() : -1;
		EConsoleVariableFlags SetBy = Variable
			? static_cast<EConsoleVariableFlags>(Variable->GetFlags() & ECVF_SetByMask) : ECVF_SetByCode;

		explicit FUnlockedScope(int32 Value)
		{
			if (Variable)
			{
				Variable->Set(Value, SetBy);
			}
		}

		~FUnlockedScope()
		{
			if (Variable)
			{
				Variable->Set(Prior, SetBy);
			}
		}
	};
}

// Resolve: a timed fraction, a sustained effect full, an absent one inactive from its cache, a recast at another
// level matched by category, a category-0 pin by spell, and two effects of one category giving the winner.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectPinsResolveTest,
	"Mattekar.UI.Magic.EffectPins.Resolve",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEffectPinsResolveTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEffectPinsTests;
	const TArray<FAcMagicEffectValue> Effects = {
		Effect(1, 0x0532, 1, 150, ELife::Timed, 1800.0f, 900.0f, TEXT("Strength Self IV")),
		Effect(2, 0x0601, 7, 100, ELife::SourceSustained, 0.0f, 0.0f, TEXT("Ring of Focus")),
		Effect(3, 0x0700, 0, 50, ELife::Timed, 600.0f, 60.0f, TEXT("Odd Charm")),
	};
	const TArray<FAcMagicSpellValue> Spells = {Spell(0x0101, TEXT("Heal Self I")), Spell(0x0102, TEXT("Hidden"), false)};
	TArray<AcMagicEffectPins::FResolvedPin> Resolved = AcMagicEffectPins::Resolve(
		{Pin(1, 0x0002, TEXT("Strength Self I")), Pin(7, 0x0601), Pin(0, 0x0700), Pin(9, 0x0101, TEXT("Cached Heal")),
			Pin(11, 0x0999, TEXT("Long Gone"))}, Effects, Spells, 300.0f);
	if (!TestEqual(TEXT("one resolved pin per pin"), Resolved.Num(), 5))
	{
		return false;
	}
	const AcMagicEffectPins::FResolvedPin& Timed = Resolved[0];
	TestTrue(TEXT("a pin made at level I matches the level IV recast by its category"), Timed.IsActive() &&
		Timed.EffectIndex == 0 && Timed.ShownSpellId == 0x0532 && Timed.Name == TEXT("Strength Self IV"));
	TestTrue(FString::Printf(TEXT("timed: (900 - 300) / 1800 left (%.4f), 600 s"), Timed.Fill),
		FMath::IsNearlyEqual(Timed.Fill, 1.0f / 3.0f, 0.0001f) && FMath::IsNearlyEqual(Timed.RemainingSeconds, 600.0f));
	TestTrue(TEXT("sustained: always full"), Resolved[1].IsActive() && Resolved[1].Fill == 1.0f &&
		Resolved[1].Lifetime == ELife::SourceSustained);
	TestTrue(TEXT("a category-0 pin matches by its spell"), Resolved[2].EffectIndex == 2);
	TestTrue(TEXT("its time ran out since the snapshot: still active, empty"), Resolved[2].Fill == 0.0f);
	const AcMagicEffectPins::FResolvedPin& Learned = Resolved[3];
	TestTrue(TEXT("absent: inactive, unfilled, the catalog's name over the cache, learned"), !Learned.IsActive() &&
		Learned.Fill == 0.0f && Learned.Name == TEXT("Heal Self I") && Learned.bLearned && Learned.IconId == 0x06002000 + 0x0101);
	const AcMagicEffectPins::FResolvedPin& Gone = Resolved[4];
	TestTrue(TEXT("absent and unknown to the catalog: the cached name and icon, not learned"), !Gone.IsActive() &&
		Gone.Name == TEXT("Long Gone") && Gone.IconId == 77 && !Gone.bLearned);

	// Two effects of one category: the higher power level wins; at equal power, the most time left (untimed most).
	const TArray<FAcMagicEffectValue> Layered = {
		Effect(10, 0x0530, 1, 100, ELife::Timed, 1800.0f, 1700.0f, TEXT("Strength Self II")),
		Effect(11, 0x0533, 1, 200, ELife::Timed, 1800.0f, 20.0f, TEXT("Strength Self V")),
		Effect(12, 0x0534, 1, 200, ELife::Timed, 1800.0f, 40.0f, TEXT("Strength Self V (later)")),
	};
	TestEqual(TEXT("the higher power level, then the most time left"),
		AcMagicEffectPins::FindWinner(Pin(1, 0x0002), Layered, 0.0f), 2);
	const TArray<FAcMagicEffectValue> Tied = {
		Effect(20, 0x0533, 1, 200, ELife::Timed, 1800.0f, 999.0f, TEXT("Timed")),
		Effect(21, 0x0533, 1, 200, ELife::SourceSustained, 0.0f, 0.0f, TEXT("Sustained")),
	};
	TestEqual(TEXT("an untimed effect outlasts any timed one"), AcMagicEffectPins::FindWinner(Pin(1, 0x0002), Tied, 0.0f), 1);
	TestEqual(TEXT("a category pin never matches an effect with another category"),
		AcMagicEffectPins::FindWinner(Pin(5, 0x0533), Tied, 0.0f), static_cast<int32>(INDEX_NONE));
	const FAcLayoutEffectPin Made = AcMagicEffectPins::MakePin(Effects[0]);
	TestTrue(TEXT("a pin made from an effect keys and caches it"), Made.Category == 1 && Made.SpellId == 0x0532 &&
		Made.Name == TEXT("Strength Self IV") && Made.IconId == Effects[0].IconId);
	return true;
}

// The row: hidden with nothing pinned (shown in Edit HUD as its placeholder), an active pin filled by its time left,
// draining from the top, an inactive one in greys with no scrim (#2408), each tooltip saying which; the registry row, zone and HUD row.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectPinsWidgetTest,
	"Mattekar.UI.Magic.EffectPins.Widget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEffectPinsWidgetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEffectPinsTests;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("EffectPins"));
	if (!TestNotNull(TEXT("registered"), Descriptor))
	{
		return false;
	}
	TestTrue(TEXT("a read-only HUD element in the player column, with no key"), Descriptor->Tier == EAcUiTier::Hud &&
		Descriptor->Control == EAcUiPanelControl::ReadOnly && Descriptor->DefaultZone == EAcUiZone::PlayerColumn &&
		Descriptor->ToggleAction.IsNone());
	TestEqual(TEXT("Edit HUD names it"), AcUiPanels::GetDisplayName(TEXT("EffectPins")).ToString(), FString(TEXT("Pinned effects")));
	TestEqual(TEXT("its own HUD row, over the effects indicator's"),
		UAcUiWindowManager::ResolvePanelZ(TEXT("EffectPins"), EAcUiPresentSource::FirstParty).Normal,
		AcUiZBands::HudZ(AcUiZBands::EHudRow::EffectPins));

	const FUnlockedScope Locked(0);
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), {Spell(0x0101, TEXT("Heal Self I"))}, {
		Effect(1, 0x0532, 1, 150, ELife::Timed, 1800.0f, 900.0f, TEXT("Strength Self IV")),
		Effect(2, 0x0601, 7, 100, ELife::SourceSustained, 0.0f, 0.0f, TEXT("Curse of Folly"), EKind::Harmful)});
	UAcEffectPinsWidget* Widget = CreateWidget<UAcEffectPinsWidget>(Viewport.World, UAcEffectPinsWidget::StaticClass());
	if (!TestNotNull(TEXT("the row is created"), Widget))
	{
		return false;
	}
	ON_SCOPE_EXIT { Widget->RemoveFromParent(); };
	Manager->Present(Widget);
	Widget->SetMagicDomain(Domain);
	TestFalse(TEXT("nothing pinned: hidden"), Widget->IsVisible());
	{
		const FUnlockedScope Editing(1);
		Widget->SetMagicDomain(Domain);
		TestTrue(TEXT("in Edit HUD it shows as its placeholder"), Widget->IsVisible());
		UAcUiItemSlot* First = Widget->GetPinSlot(0);
		UAcUiItemSlot* Last = Widget->GetPinSlot(AcLayoutProfileFormat::MaxEffectPins - 1);
		TestTrue(TEXT("a row of empty wells that take no press"), First && Last && First->IsEmpty() &&
			First->GetVisibility() == ESlateVisibility::HitTestInvisible && Last->GetVisibility() == ESlateVisibility::HitTestInvisible);
	}
	Widget->SetMagicDomain(Domain);
	TestFalse(TEXT("leaving Edit HUD hides it again"), Widget->IsVisible());

	Domain->PoseEffectPinsForTooling(TArray<int64>{0x0532, 0x0601, 0x0101});
	if (!TestTrue(TEXT("pinned: shown, three pins"), Widget->IsVisible() && Widget->GetResolvedPins().Num() == 3))
	{
		return false;
	}
	UAcUiItemSlot* Timed = Widget->GetPinSlot(0);
	UAcUiItemSlot* Sustained = Widget->GetPinSlot(1);
	UAcUiItemSlot* Inactive = Widget->GetPinSlot(2);
	UAcUiItemSlot* Unused = Widget->GetPinSlot(3);
	if (!TestTrue(TEXT("its slots are built under their tooling names"), Timed && Sustained && Inactive && Unused &&
		Timed->GetFName() == FName(TEXT("EffectPin0"))))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("a timed pin is half spent (scrim %.3f), lit in colour"), Timed->GetCooldownRatio()),
		FMath::IsNearlyEqual(Timed->GetCooldownRatio(), 0.5f, 0.01f) && !Timed->IsDimmed() && !Timed->IsDesaturated());
	// #2408 (review 25): a pin drains from the top, and an inactive one reads in greys with no scrim over it.
	TestTrue(TEXT("a pin's drain comes down from the top, greying the spent band (no scrim, #2486)"),
		Timed->GetCooldownEdge() == EAcUiItemSlotCooldownEdge::Top && Inactive->GetCooldownEdge() == EAcUiItemSlotCooldownEdge::Top &&
		Timed->IsCooldownGreyed() && Inactive->IsCooldownGreyed());
	TestTrue(TEXT("a sustained pin is full"), Sustained->GetCooldownRatio() == 0.0f && !Sustained->IsDesaturated());
	TestTrue(TEXT("an inactive pin is in greys, not dimmed, with no scrim"), Inactive->IsDesaturated() &&
		!Inactive->IsDimmed() && Inactive->GetCooldownRatio() == 0.0f);
	TestTrue(TEXT("the unused slots are not shown"), Unused->GetVisibility() == ESlateVisibility::Collapsed);

	const FString ActiveTip = Widget->GetPinTooltip(0).ToText().ToString();
	TestTrue(FString::Printf(TEXT("an active pin's tooltip: name, kind and time left, description, hint (%s)"), *ActiveTip),
		ActiveTip.StartsWith(TEXT("Strength Self IV\nBeneficial, 15:00 left\nStrength Self IV's description.\n")) ||
		ActiveTip.StartsWith(TEXT("Strength Self IV\nBeneficial, 14:59 left\nStrength Self IV's description.\n")));
	TestTrue(TEXT("and how to act on it"), ActiveTip.EndsWith(TEXT("Click to see it in your effects. Right-click to unpin.")));
	TestTrue(TEXT("a harmful sustained pin says so, with no time"),
		Widget->GetPinTooltip(1).ToText().ToString().StartsWith(TEXT("Curse of Folly\nHarmful\n")));
	TestEqual(TEXT("an inactive pin's tooltip says it is not active"), Widget->GetPinTooltip(2).ToText().ToString(),
		FString(TEXT("Heal Self I\nNot active\nHeal Self I, from the book.\n")
			TEXT("Click to find it in your spellbook. Right-click to unpin.")));
	TestTrue(TEXT("no tooltip for an unused slot"), Widget->GetPinTooltip(3).IsEmpty());

	// Right click: Unpin.
	Widget->OpenPinMenu(1, FVector2D(100.0, 100.0));
	UAcUiContextMenu* Menu = Cast<UAcUiContextMenu>(Widget->WidgetTree->FindWidget(TEXT("EffectPinMenu")));
	if (TestTrue(TEXT("the pin's menu opens with Unpin"), Menu && Menu->GetItemCount() == 1 &&
		Menu->GetItems()[0].Label.ToString() == TEXT("Unpin")))
	{
		Menu->OnItemChosen().Broadcast(*Menu, Menu->GetItems()[0].Payload);
		TestTrue(TEXT("Unpin takes the pin off"), Domain->GetEffectPins().Num() == 2 && Widget->GetResolvedPins().Num() == 2 &&
			Domain->GetEffectPins()[1].SpellId == 0x0101);
		Menu->Close();
	}
	FAcUiModelTestAccess::SetMagicUnavailable(*Domain->GetModel(), TEXT("Your spellbook has not arrived yet."));
	TestFalse(TEXT("an invalid model hides the row"), Widget->IsVisible());
	return true;
}

// The Effects window: Pin records the selected effect's category in the profile, the label flips, a click on the
// HUD pin opens Magic on it, and at eight pins Pin is off with the reason.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectPinsMagicWindowTest,
	"Mattekar.UI.Magic.EffectPins.PinButton",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEffectPinsMagicWindowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEffectPinsTests;
	FProfile Profile;
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	Domain->BindWindowManagerForTesting(Profile.WindowManager);
	TArray<FAcMagicEffectValue> Effects;
	for (int32 Index = 0; Index < 10; ++Index)
	{
		Effects.Add(Effect(100 + Index, 0x0400 + Index, 40 + Index, 100, ELife::Timed, 600.0f, 500.0f,
			*FString::Printf(TEXT("Buff %d"), Index)));
	}
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), {Spell(0x0101, TEXT("Heal Self I"))}, Effects);
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Magic->RemoveFromParent();
		Domain->BindWindowManagerForTesting(nullptr);
	};
	Profile.WindowManager->Present(Magic);
	Magic->SetMagicDomain(Domain);
	FAcUiModelTestAccess::SetMagicWidget(*Domain, Magic);
	Magic->ShowEffects(0);
	UAcUiButton* PinButton = Cast<UAcUiButton>(Magic->WidgetTree->FindWidget(TEXT("MagicEffectPin")));
	if (!TestNotNull(TEXT("the Pin button is built"), PinButton))
	{
		return false;
	}
	TestFalse(TEXT("with nothing selected it is not shown"), PinButton->IsVisible());
	Magic->ActivateRow(100, true);
	TestTrue(TEXT("a selected effect shows Pin to HUD"), PinButton->IsVisible() && PinButton->GetIsEnabled() &&
		PinButton->GetLabel().ToString() == TEXT("Pin to HUD"));
	PinButton->OnClicked.Broadcast();
	TArray<FAcLayoutEffectPin> Recorded;
	TestTrue(TEXT("Pin records the effect's category and spell in the profile"),
		Profile.WindowManager->GetEffectPins(Recorded) && Recorded.Num() == 1 && Recorded[0].Category == 40 &&
		Recorded[0].SpellId == 0x0400 && Recorded[0].Name == TEXT("Buff 0"));
	TestEqual(TEXT("the label flips"), PinButton->GetLabel().ToString(), FString(TEXT("Unpin from HUD")));

	// A click on the HUD pin opens Magic on the effect.
	Magic->SetMagicOpen(false);
	TestTrue(TEXT("a pin's click opens Magic"), Domain->OpenEffectPin(0));
	TestTrue(TEXT("on its Effects tab with the effect selected"), Magic->IsShowingEffectsTab() &&
		Magic->GetSelectedEffectId() == 100);

	PinButton->OnClicked.Broadcast();
	TestTrue(TEXT("Unpin takes it off the profile"), !Profile.WindowManager->GetEffectPins(Recorded) || Recorded.IsEmpty());
	TestEqual(TEXT("and flips the label back"), PinButton->GetLabel().ToString(), FString(TEXT("Pin to HUD")));

	for (int32 Index = 0; Index < AcLayoutProfileFormat::MaxEffectPins; ++Index)
	{
		Domain->ToggleEffectPin(Effects[Index]);
	}
	TestEqual(TEXT("eight pinned"), Domain->GetEffectPins().Num(), AcLayoutProfileFormat::MaxEffectPins);
	Magic->ActivateRow(109, true);
	TestFalse(TEXT("a ninth: Pin is off"), PinButton->GetIsEnabled());
	TestEqual(TEXT("and says why"), PinButton->GetTooltipText().ToString(),
		FString(TEXT("You can pin up to 8 effects. Unpin one to pin this.")));
	TestFalse(TEXT("the domain refuses a ninth too"), Domain->ToggleEffectPin(Effects[9]));
	Magic->ActivateRow(103, true);
	TestTrue(TEXT("a pinned one can still be unpinned at eight"), PinButton->GetIsEnabled() &&
		PinButton->GetLabel().ToString() == TEXT("Unpin from HUD"));

	// A profile push replaces the pins (Reset HUD Layout clears them).
	FString Error;
	TestTrue(TEXT("reset to game default"), Profile.WindowManager->GetLayoutProfiles().ResetToGameDefault(Error));
	Profile.WindowManager->PushLayoutProfile();
	TestEqual(TEXT("after the push nothing is pinned"), Domain->GetEffectPins().Num(), 0);
	return true;
}

#endif
