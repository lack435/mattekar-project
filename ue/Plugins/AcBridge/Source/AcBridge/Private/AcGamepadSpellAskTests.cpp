#include "AcGamepadSpellAsk.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcActionBarDomain.h"
#include "AcNativePlayerState.h"
#include "AcUiModel.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

// #9506: the button a spell goes on, asked of a gamepad's player.
namespace AcGamepadSpellAskTests
{
	FAcUiActionBarTab Tab(std::initializer_list<int64> Ids)
	{
		FAcUiActionBarTab Out;
		for (const int64 Id : Ids)
		{
			FAcUiActionBarSpell& Spell = Out.Spells.AddDefaulted_GetRef();
			Spell.SpellId = Id;
			Spell.Name = FString::Printf(TEXT("Spell %lld"), Id);
		}
		Out.SourceCount = Out.Spells.Num();
		return Out;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadSpellAskTest, "Mattekar.Input.Gamepad.SpellOnAButton",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadSpellAskTest::RunTest(const FString&)
{
	using ESet = EAcGamepadCrossSet;
	using AcGamepadSpellAskTests::Tab;
	FAcUiActionBarState Bar;
	Bar.bValid = true;
	Bar.bSpellsValid = true;
	Bar.ActiveTab = 0;
	Bar.Tabs = {Tab({10, 20, 30}), Tab({40})};
	UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	Domain->BindForTesting(nullptr, &Bar);
	TArray<FString> Sent;
	bool bSends = true;
	Domain->TestNativeFavoriteSender = [&Sent, &bSends](const FAcNativeFavoriteEdit& Edit)
	{
		Sent.Add(FString::Printf(TEXT("%u for %u on %d"), Edit.SpellId, Edit.ReplacedId, Edit.Bar));
		return bSends;
	};
	FAcGamepadSpellAsk Ask;
	const auto Put = [&](int64 SpellId, ESet Set, int32 Button)
	{
		Sent.Reset();
		Ask.Start(SpellId, TEXT("New"), *Domain);
		Ask.Press({Set, Button}, *Domain, 100.0);
		return FString::Join(Sent, TEXT(", "));
	};

	TestEqual(TEXT("a used button's spell gives way"), Put(50, ESet::Right, 1), TEXT("50 for 20 on 0"));
	TestEqual(TEXT("and is named"), Ask.GetNote().ToString(), TEXT("Replaces Spell 20"));
	TestTrue(TEXT("which shows for a moment"), Ask.IsAnswered() && !Ask.IsOver(101.0) && Ask.IsOver(102.0));
	TestTrue(TEXT("with the answer's set, whatever is held"), Ask.FindShownSet(ESet::None) == ESet::Right);
	TestTrue(TEXT("a bar that never shows it says it failed"), Ask.HasFailed(*Domain));
	Bar.Tabs[0] = Tab({10, 50, 30});
	TestFalse(TEXT("one that does, not"), Ask.HasFailed(*Domain));
	Ask.Press({ESet::Right, 0}, *Domain, 100.5);
	TestEqual(TEXT("one answer is all"), Sent.Num(), 1);

	TestEqual(TEXT("a spell of the tab trades places"), Put(10, ESet::Right, 2), TEXT("10 for 30 on 0"));
	TestEqual(TEXT("as it says"), Ask.GetNote().ToString(), TEXT("Trades places with Spell 30"));
	TestTrue(TEXT("on its own button nothing is sent"), Put(10, ESet::Right, 0).IsEmpty() && Ask.IsAnswered() && !Ask.HasFailed(*Domain));
	TestEqual(TEXT("the next free button takes a new one"), Put(60, ESet::Right, 3), TEXT("60 for 0 on 0"));
	TestTrue(TEXT("a button past it does not, and waits for another"), Put(60, ESet::Both, 0).IsEmpty() && !Ask.IsAnswered() &&
		!Ask.GetNote().IsEmpty());
	TestTrue(TEXT("nor is it offered"), Ask.IsOffered(ESet::Right, 3, *Domain) && !Ask.IsOffered(ESet::Right, 4, *Domain));

	bSends = false;
	TestTrue(TEXT("a request that can't go leaves it asking"), !Put(60, ESet::Right, 0).IsEmpty() && !Ask.IsAnswered());
	bSends = true;
	Sent.Reset();
	Ask.Press({ESet::None, FAcGamepadCrosses::NextTab}, *Domain, 100.0);
	TestTrue(TEXT("a shoulder button steps the tab"), Ask.GetTab() == 1 && Ask.GetNote().IsEmpty() && Sent.IsEmpty());
	Ask.Press({ESet::Right, 0}, *Domain, 100.0);
	TestEqual(TEXT("which the answer is for"), FString::Join(Sent, TEXT(", ")), TEXT("60 for 40 on 1"));
	TestTrue(TEXT("Cancel sends nothing"), Put(60, ESet::None, FAcGamepadCrosses::Cancel).IsEmpty() && Ask.IsOver(100.0) &&
		!Ask.HasFailed(*Domain));
	return true;
}

#endif
