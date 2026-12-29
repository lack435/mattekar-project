#include "AcCoreHousingProjection.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcBridgeReaderTypes.h"
#include "AcCore/AcDatNames.h"
#include "AcCore/AcHousingEvents.h"
#include "AcHousingPaymentRules.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <memory>

// #9047: a server may waive a row, lower a rent already paid, or let more guests in than the bridge's 64.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeHousingProjectionTest,
	"Mattekar.UI.Housing.NativeCustomHouse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeHousingProjectionTest::RunTest(const FString&)
{
	TArray<FAcHousingPaymentState> Rows;
	AcProjectNativeHousePayments({{0, 0, 273, "Pyreal", "Pyreals"}, {100, 250, 273, "Pyreal", "Pyreals"}}, Rows);
	if (!TestEqual(TEXT("both rows are kept"), Rows.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("the free row asks nothing"), Rows[0].Required, 0u);
	TestTrue(TEXT("the overpaid row keeps its numbers"), Rows[1].Required == 100u && Rows[1].Paid == 250u);
	FAcHousingPaymentValue Overpaid;
	Overpaid.Required = Rows[1].Required;
	Overpaid.Paid = Rows[1].Paid;
	TestEqual(TEXT("and owes nothing"), Overpaid.Remaining(), int64(0));

	// Classic GDL leaves the plural names empty.
	TArray<FAcHousingPaymentState> NoPlural;
	AcProjectNativeHousePayments({{300000, 0, 273, "Pyreal", ""}, {2, 0, 3672, "Iron Heart", ""}}, NoPlural);
	TestTrue(TEXT("pyreals get their plural name"), NoPlural.Num() == 2 && NoPlural[0].Plural == TEXT("Pyreals"));
	TestTrue(TEXT("and another item its only one"), NoPlural.Num() == 2 && NoPlural[1].Plural == TEXT("Iron Heart"));

	AcCore::FHouseAccessRestrictions Access;
	constexpr int32 GuestCount = 100;
	for (uint32 Index = 0; Index < GuestCount; ++Index)
	{
		Access.Guests.push_back({0x50001000u + Index, static_cast<int32>(Index % 2u), "Guest"});
	}
	Access.Guests.back().Name.clear();
	FAcHousingAccessState State;
	AcProjectNativeHouseAccess(Access, State);
	TestTrue(TEXT("a long guest list is complete"), State.bValid && State.bComplete);
	TestEqual(TEXT("with every guest"), State.Guests.Num(), GuestCount);
	TestTrue(TEXT("a guest's storage is kept"), State.Guests[1].bStorage && !State.Guests[2].bStorage);
	return true;
}

// Retail's HouseSystem_IsTradeNote asks the DAT's table, whatever the item is called.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHousingDatTradeNoteTest,
	"Mattekar.UI.Housing.DatTradeNotes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHousingDatTradeNoteTest::RunTest(const FString&)
{
	using namespace AcHousingPaymentRules;
	const std::shared_ptr<const AcCore::FDatNames> Before = AcCore::GetSessionDatNames();
	ON_SCOPE_EXIT { AcCore::SetSessionDatNames(Before); };
	FAcHousingPaymentValue Pyreals;
	Pyreals.Wcid = 273;
	Pyreals.Required = 1000000;
	const TArray<FAcHousingPaymentValue> Requirements{Pyreals};
	FAcUiInventoryItem Writ;
	Writ.Wcid = 70001;
	Writ.Name = TEXT("Platinum Writ");
	Writ.StackSize = 2;
	FAcUiInventoryItem Fake;
	Fake.Wcid = 70002;
	Fake.Name = TEXT("Torn Trade Note");
	Fake.StackSize = 1;
	Fake.BaseValue = 100;
	FItemPayment Payment;

	AcCore::SetSessionDatNames(nullptr);
	TestFalse(TEXT("without the DATs a writ is no Trade Note"), ClassifyItem(Writ, Requirements, Payment));
	TestTrue(TEXT("and the name decides"), ClassifyItem(Fake, Requirements, Payment) && Payment.UnitValue == 100);

	const std::shared_ptr<AcCore::FDatNames> Names = std::make_shared<AcCore::FDatNames>();
	Names->TradeNoteValues = {{70001, 500000}};
	AcCore::SetSessionDatNames(Names);
	TestTrue(TEXT("a note the table lists pays"), ClassifyItem(Writ, Requirements, Payment) && Payment.bTradeNote);
	TestTrue(TEXT("what the table says, for each in the stack"), Payment.UnitValue == 500000 && Payment.Quantity == 2);
	TestFalse(TEXT("an item only named like one doesn't"), ClassifyItem(Fake, Requirements, Payment));
	AcCore::SetSessionDatNames(std::make_shared<const AcCore::FDatNames>());
	TestFalse(TEXT("nor when the DATs have no table"), ClassifyItem(Fake, Requirements, Payment));
	return true;
}
#endif
