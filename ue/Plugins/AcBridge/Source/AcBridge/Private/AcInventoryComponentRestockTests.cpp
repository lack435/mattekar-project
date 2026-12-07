#include "AcInventoryDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcComponentRestock.h"
#include "AcVendorWidgetTestFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryComponentRestockTest,
	"Mattekar.UI.Inventory.ComponentRestock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryComponentRestockTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTests;
	UAcInventoryDomain* Domain = NewObject<UAcInventoryDomain>();
	UAcUiInventoryModel& Model = FAcInventoryDomainTestAccess::EnsureModel(*Domain);
	FAcUiInventoryItem Scarab = MakeItem(30, TEXT("Lead Scarab"), PlayerIid, 0, 1);
	Scarab.Wcid = 691;
	FAcUiInventoryItem Taper = MakeItem(31, TEXT("Blue Taper"), PackIid, 0, 1);
	Taper.Wcid = 1643;
	Publish(Model, {MakePack(PackIid, TEXT("Pack"), 0), Scarab, Taper});
	FAcUiVendor View = MakeVendor(3, true, false, 100000);
	View.SellPriceMultiplier = 1.55f;
	Model.ReplaceVendorSnapshot(View, {MakeUnlimitedStock(10, 1643, TEXT("Blue Taper"), 10),
		MakeUnlimitedStock(11, 691, TEXT("Lead Scarab"), 20), MakeSellCandidate(30, 691, TEXT("Lead Scarab"), 1, 1, 1)});
	TestTrue(TEXT("an existing sell line is staged"), Model.StageVendorItem(30, true, 1));
	AcCore::FComponentRestockRequest Request;
	Request.PlayerId = PlayerIid;
	Request.VendorId = VendorIid;
	Request.VendorGeneration = 3;
	Request.Targets = {{1643, 12, 5, "Blue Taper"}, {691, 5, 0, "Lead Scarab"}};
	const auto Apply = [&]()
	{
		Domain->QueueComponentRestock(MakeShared<const AcCore::FComponentRestockRequest, ESPMode::ThreadSafe>(Request));
		FAcInventoryDomainTestAccess::ApplyComponentRestocks(*Domain);
	};
	Apply();
	TestEqual(TEXT("restock keeps sell line and adds two buy lines"), Model.GetVendorStage().Num(), 3);
	TestEqual(TEXT("ordinary quote rounds the additions as retail does"), Model.GetVendorBuyTotal(), int64{295});
	Apply();
	TestEqual(TEXT("repeated restock has the same quote"), Model.GetVendorBuyTotal(), int64{295});
	TestFalse(TEXT("staging does not submit a transaction"), Model.IsOperationPending());
	Model.ClearVendorStage();
	++Request.VendorGeneration;
	Apply();
	TestTrue(TEXT("a request from a previous vendor session cannot stage"), Model.GetVendorStage().IsEmpty());
	--Request.VendorGeneration;
	++Request.PlayerId;
	Apply();
	TestTrue(TEXT("a request for another player cannot stage"), Model.GetVendorStage().IsEmpty());
	return true;
}

#endif
