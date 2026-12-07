#if WITH_DEV_AUTOMATION_TESTS

#include "AcInventoryTestAccess.h"
#include "AcPresentationFrame.h"
#include "AcUiModelTestAccess.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDeathTest,
	"Mattekar.UI.Inventory.DeathClosesWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDeathTest::RunTest(const FString&)
{
	AcInventoryWidgetTests::FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcFrameContextV2 Context;
	Context.bInWorld = true;
	Context.PlayerGuid = static_cast<uint32>(AcInventoryWidgetTests::PlayerIid);
	FAcUiVitals Vitals;
	Vitals.bValid = true;
	Vitals.PlayerIid = Context.PlayerGuid;
	Vitals.HealthMax = 100;
	Vitals.HealthCurrent = 100;
	const auto Observe = [&]()
	{
		FAcUiModelTestAccess::SetVitals(FAcInventoryDomainTestAccess::UiModel(*Window.Domain), Vitals);
		FAcInventoryDomainTestAccess::ObservePlayerLife(*Window.Domain, Context);
	};
	Observe();
	TestTrue(TEXT("an alive observation keeps Inventory open"), Window.Inventory->IsInventoryOpen());
	Vitals.bValid = false;
	Vitals.HealthCurrent = 0;
	Observe();
	TestTrue(TEXT("unknown zero health is not death"), Window.Inventory->IsInventoryOpen());
	Vitals.bValid = true;
	FAcInventoryDomainTestAccess::RememberBothViewsOpen(*Window.Domain);
	Observe();
	TestFalse(TEXT("death closes the actual carried Inventory"), Window.Inventory->IsInventoryOpen());
	TestFalse(TEXT("neither view restores its pre-death Inventory"),
		FAcInventoryDomainTestAccess::IsEitherViewRememberedOpen(*Window.Domain));
	Window.Inventory->SetInventoryOpen(true);
	Observe();
	TestTrue(TEXT("another dead sample does not undo an explicit reopen"), Window.Inventory->IsInventoryOpen());
	Vitals.HealthCurrent = 75;
	Observe();
	Vitals.HealthCurrent = 0;
	Observe();
	TestFalse(TEXT("a later death closes Inventory again"), Window.Inventory->IsInventoryOpen());
	Window.Inventory->SetInventoryOpen(true);
	Vitals.HealthCurrent = 75;
	Observe();
	Context.bInWorld = false;
	FAcInventoryDomainTestAccess::ObservePlayerLife(*Window.Domain, Context);
	Context.bInWorld = true;
	Vitals.HealthCurrent = 0;
	Observe();
	TestTrue(TEXT("a new world has no previous alive observation"), Window.Inventory->IsInventoryOpen());
	Vitals.HealthCurrent = 75;
	Observe();
	++Context.PlayerGuid;
	Vitals.PlayerIid = Context.PlayerGuid;
	Vitals.HealthCurrent = 0;
	Observe();
	TestTrue(TEXT("another player cannot inherit the death edge"), Window.Inventory->IsInventoryOpen());
	return true;
}

#endif
