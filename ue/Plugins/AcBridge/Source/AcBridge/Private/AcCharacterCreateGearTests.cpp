#include "AcCharacterCreateGear.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterStartingArms.h"
#include "AcCore/AcStartingGear.h"
#include "AcNativeCharacterLook.h"
#include "AcUiSlateTestHost.h"

#include "Blueprint/WidgetTree.h"
#include "Components/ScrollBox.h"
#include "Components/VerticalBox.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

// #9476: every weapon, shield and piece of ammunition a new character can be given has a look to hold it in.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterStartingArmsTest, "Mattekar.UI.PreWorld.StartingArmsInHand",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterStartingArmsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	static constexpr uint32 ShieldSkill = 48;
	static constexpr uint32 LastSkill = 54;
	for (uint32 Heritage = 1; Heritage <= 13; ++Heritage)
	{
		for (uint32 Skill = 1; Skill <= LastSkill; ++Skill)
		{
			const AcCore::FStartingArms Arms = AcCore::ChooseStartingArms(Heritage, {ShieldSkill}, {Skill});
			const TArray<FAcNativeHeldLook> Held = AcCharacterStartingArms::MakeHeld(Arms);
			const int32 Wanted = (Arms.WeaponClassId != 0u ? 1 : 0) + (Arms.bShield ? 1 : 0) + (Arms.AmmunitionClassId != 0u ? 1 : 0);
			if (Held.Num() != Wanted || (Wanted > 0 && Held[0].Object.WeenieClassId != Arms.WeaponClassId))
			{
				AddError(FString::Printf(TEXT("heritage %u, skill %u: %d of %d in hand"), Heritage, Skill, Held.Num(), Wanted));
			}
		}
	}
	TestTrue(TEXT("no arms, empty hands"), AcCharacterStartingArms::MakeHeld(AcCore::FStartingArms()).IsEmpty());
	return true;
}

// #9476: the gear takes the room the attributes leave: line by line, else in a few words, else those at the end of the scroll.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterCreateGearTest, "Mattekar.UI.PreWorld.StartingGearFits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterCreateGearTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the gear panel is skipped"));
		return true;
	}
	TStrongObjectPtr<UWidgetTree> Tree(NewObject<UWidgetTree>(GetTransientPackage()));
	UVerticalBox* Column = Tree->ConstructWidget<UVerticalBox>();
	Tree->RootWidget = Column;
	TStrongObjectPtr<UAcCharacterCreateGear> Gear(NewObject<UAcCharacterCreateGear>());
	Gear->Build(*Tree, *Column);
	FAcUiSlateTestHost Host(Column->TakeWidget(), FVector2D(480.0, 1000.0));
	const auto IsUp = [&Tree](const TCHAR* Name)
	{
		const UWidget* Widget = Tree->FindWidget(Name);
		return Widget && Widget->GetVisibility() != ESlateVisibility::Collapsed;
	};
	const auto FitIn = [&](float Room)
	{
		// What it measures of its words counts from the next time.
		for (int32 Pass = 0; Pass < 3; ++Pass)
		{
			// Room is what the scroll's own rows leave; the page counts the gear in it as well.
			const UWidget* InScroll = Tree->FindWidget(TEXT("PreWorldCreateGearInScroll"));
			Gear->Fit(Room - (InScroll && InScroll->IsVisible() ? static_cast<float>(InScroll->GetDesiredSize().Y) : 0.0f));
			Host.Prepass();
		}
	};
	TArray<FAcCharacterCreateGearItem> Items;
	for (const TCHAR* Name : {TEXT("Training Shortbow"), TEXT("250 Arrows"), TEXT("Training Knife"), TEXT("Round Shield")})
	{
		Items.Add({FText::FromString(Name)});
	}
	Gear->Show(Items);
	FitIn(1000.0f);
	TestTrue(TEXT("with room, a line for each"), IsUp(TEXT("PreWorldCreateGearPanel")) && IsUp(TEXT("PreWorldCreateGearList")) &&
		IsUp(TEXT("PreWorldCreateGearLine3")) && !IsUp(TEXT("PreWorldCreateGearWords")));
	const float Whole = static_cast<float>(Column->GetDesiredSize().Y);
	FitIn(Whole);
	TestTrue(TEXT("as much room as it takes is enough"), IsUp(TEXT("PreWorldCreateGearList")));
	FitIn(Whole - 20.0f);
	TestTrue(TEXT("with less, a few words"), IsUp(TEXT("PreWorldCreateGearPanel")) && IsUp(TEXT("PreWorldCreateGearWords")) &&
		!IsUp(TEXT("PreWorldCreateGearList")));
	TestTrue(TEXT("which take less"), Column->GetDesiredSize().Y < Whole - 20.0f);
	FitIn(60.0f);
	TestFalse(TEXT("with none, nothing"), IsUp(TEXT("PreWorldCreateGearPanel")));
	FitIn(1000.0f);
	TestTrue(TEXT("it comes back"), IsUp(TEXT("PreWorldCreateGearList")));

	UScrollBox* Scroll = Tree->ConstructWidget<UScrollBox>();
	Column->AddChildToVerticalBox(Scroll);
	Gear->SetScroll(*Scroll);
	FitIn(60.0f);
	TestTrue(TEXT("with a scroll, the words go to its end"), IsUp(TEXT("PreWorldCreateGearInScroll")) &&
		IsUp(TEXT("PreWorldCreateGearWords")) && !IsUp(TEXT("PreWorldCreateGearPanel")) &&
		Scroll->GetDesiredSize().Y > 60.0);
	FitIn(1000.0f);
	TestTrue(TEXT("and come out of it with room"), IsUp(TEXT("PreWorldCreateGearPanel")) &&
		IsUp(TEXT("PreWorldCreateGearList")) && !IsUp(TEXT("PreWorldCreateGearInScroll")));
	Gear->Show({});
	FitIn(1000.0f);
	TestFalse(TEXT("no gear, no panel"), IsUp(TEXT("PreWorldCreateGearPanel")));
	return true;
}

#endif
