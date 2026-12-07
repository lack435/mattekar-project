#include "AcInventoryDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderTestAccess.h"
#include "AcUiInventoryModel.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "ac_bridge_protocol.h"

#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/UniquePtr.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"

// ADR 0046 P3-18a, the vendor session's close (ADR 0017 s19). The Vendor window's close (its Close
// hook: Escape, ac_ui close, P3-18's frame) asks the bridge to end the session through the client, as
// retail's close does; the window collapses when the snapshot says the session ended. A close that
// cannot go yet waits for the request slot, a refresh that raced it is sent again, and a running trade
// holds it back. The domain has no bridge: its requests go to a list and the test answers them.

namespace AcInventoryVendorCloseTests
{
	using namespace AcInventoryWidgetTests;

	constexpr int64 VendorIid = 0x7A9B4026;
	constexpr int64 AxeIid = 0x80000101;

	void PublishVendor(UAcUiInventoryModel& Model, int32 Session, bool bActive = true)
	{
		static int64 Generation = 1;
		FAcUiVendor View;
		View.bValid = true;
		View.bComplete = true;
		View.bActive = bActive;
		View.Generation = ++Generation;
		View.VendorIid = VendorIid;
		View.CurrencyWcid = 273;
		View.SessionGeneration = Session;
		View.ResponseGeneration = Session;
		View.CloseReason = bActive ? AC_VENDOR_CLOSE_NONE : AC_VENDOR_CLOSE_USER;
		View.VendorName = TEXT("Sedor Wystan the Blacksmith");
		Model.ReplaceVendorSnapshot(View, {});
	}

	void PublishPack(UAcUiInventoryModel& Model)
	{
		Publish(Model, {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 1)});
	}

	/** The Vendor window's Close hook, as Escape and ac_ui close run it. */
	FAcUiControlOutcome CloseVendorWindow(UAcUiWindowManager& WindowManager, bool& bOutRan)
	{
		FAcUiControlOutcome Outcome;
		bOutRan = WindowManager.RunWindowHook(TEXT("Vendor"), EAcUiControlDecision::CallClose, INDEX_NONE, Outcome);
		return Outcome;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryVendorFallbackWaitsTest,
	"Mattekar.NativeCore.Gameplay.Commerce.VendorFallbackWaits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryVendorFallbackWaitsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TUniquePtr<AcBridgeShared> Shared = MakeUnique<AcBridgeShared>();
	AcInventoryExtension& Extension = Shared->inventory_extension;
	Extension.header.magic = AC_INVENTORY_EXTENSION_MAGIC;
	Extension.header.schema = AC_INVENTORY_EXTENSION_SCHEMA;
	Extension.header.byte_size = sizeof(Extension);
	Extension.header.bridge_epoch = 1u;
	Extension.header.vendor_offset = offsetof(AcInventoryExtension, vendor);
	Extension.header.vendor_size = sizeof(AcVendorSnapshot);
	AcVendorSnapshotHeader& Header = Extension.vendor.header;
	Header.seq = 11u;
	Header.schema = AC_VENDOR_SNAPSHOT_SCHEMA;
	Header.byte_size = sizeof(AcVendorSnapshot);
	Header.flags = AC_VENDOR_SNAPSHOT_VALID | AC_VENDOR_SNAPSHOT_COMPLETE;
	Header.player_epoch = 1u;
	Header.generation_lo = 8u;
	Header.close_reason = AC_VENDOR_CLOSE_USER;

	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared.Get());
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	uint32 Sequence = 9u;
	FAcVendorSnapshotState View;
	View.bActive = true;
	bool bSourceChanged = false;
	TestFalse(TEXT("A write in progress is not a vendor update"), Reader.ReadVendor(Sequence, View, bSourceChanged));
	TestTrue(TEXT("The prior view stays active"), View.bActive);
	TestEqual(TEXT("The core cursor stays pending"), Sequence, 9u);
	TestFalse(TEXT("The source did not change"), bSourceChanged);

	Header.seq = 12u;
	TestTrue(TEXT("A complete bridge close is delivered"), Reader.ReadVendor(Sequence, View, bSourceChanged));
	TestFalse(TEXT("The vendor is now inactive"), View.bActive);
	TestEqual(TEXT("The close keeps its retail reason"), View.CloseReason, static_cast<uint32>(AC_VENDOR_CLOSE_USER));
	TestEqual(TEXT("The bridge cursor replaces the core cursor"), Sequence, 12u);
	TestTrue(TEXT("The source switched"), bSourceChanged);
	return true;
}

// The close is one request: the open vendor and its session, nothing else. A second close while it is
// on its way sends nothing and keeps the Escape; once the session ended and another opened, the next
// close names the new session.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryVendorCloseRequestTest,
	"Mattekar.UI.Inventory.VendorCloseRequest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryVendorCloseRequestTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryVendorCloseTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	PublishPack(Window.Model());
	TestTrue(TEXT("with no vendor open there is nothing to close"),
		Window.Domain->RequestVendorClose() == EAcVendorCloseRequest::Refused && Window.Sent.Num() == 0);
	TestTrue(TEXT("the Vendor is a close-only window"),
		AcUiPanels::FindDescriptor(TEXT("Vendor")) != nullptr &&
		AcUiPanels::FindDescriptor(TEXT("Vendor"))->Control == EAcUiPanelControl::CloseOnly);

	PublishVendor(Window.Model(), 3);
	bool bRan = false;
	FAcUiControlOutcome Outcome = CloseVendorWindow(*Window.WindowManager, bRan);
	if (!TestTrue(TEXT("the Vendor's Close hook runs"), bRan) ||
		!TestTrue(TEXT("and the close goes to the client"), Outcome.bHasSubmitted && Outcome.bSubmitted) ||
		!TestEqual(TEXT("as one request"), Window.Sent.Num(), 1))
	{
		return false;
	}
	const FAcInventoryOperationRequest Close = Window.Sent[0];
	TestTrue(TEXT("VENDOR_CLOSE names the vendor and its session"),
		Close.Action == AC_INVENTORY_ACTION_VENDOR_CLOSE && Close.SourceIid == static_cast<uint32>(VendorIid) &&
		Close.VendorSessionGeneration == 3u);
	TestTrue(TEXT("and binds the inventory it saw, as every request does"),
		Close.InventoryGeneration == static_cast<uint64>(Window.Model().GetGeneration()) && Close.PlayerEpoch != 0u);
	TestTrue(TEXT("and carries nothing else"),
		Close.Flags == 0u && Close.TargetIid == 0u && Close.DestinationIid == 0u &&
		Close.OrdinalOrWieldLocation == 0u && Close.Quantity == 0u && Close.VendorLines.Num() == 0 &&
		Close.VendorCurrencyWcid == 0u && Close.VendorTotal == 0u && Close.VendorGeneration == 0u &&
		Close.ExternalGeneration == 0u);

	Outcome = CloseVendorWindow(*Window.WindowManager, bRan);
	TestTrue(TEXT("a second close while it is on its way keeps the Escape and sends nothing"),
		Outcome.bRequestPending && !Outcome.bSubmitted && Window.Sent.Num() == 1);
	TestTrue(TEXT("nothing else goes while it runs"), !Window.Domain->UseItem(AxeIid) && Window.Sent.Num() == 1);

	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Close, AC_INVENTORY_OPERATION_SUCCEEDED));
	TestFalse(TEXT("done once the client ended the session"), Window.Domain->IsVendorClosePending());
	PublishVendor(Window.Model(), 3, false);
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestEqual(TEXT("an ended session sends nothing more"), Window.Sent.Num(), 1);
	TestTrue(TEXT("and the Vendor has nothing to close"),
		Window.Domain->RequestVendorClose() == EAcVendorCloseRequest::Refused);

	PublishVendor(Window.Model(), 4);
	TestTrue(TEXT("talking to the vendor again opens the next session, whose close names it"),
		Window.Domain->RequestVendorClose() == EAcVendorCloseRequest::Submitted && Window.Sent.Num() == 2 &&
		Window.Sent[1].VendorSessionGeneration == 4u);
	return true;
}

// A close that cannot go yet (another request holds the game's one request slot) waits and goes once
// the slot clears; a refresh that raced it is sent again with the session the window shows then; a
// refusal says so in the window; a close still waiting after a few seconds lapses, and one whose
// session ended another way is dropped.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryVendorCloseWaitsTest,
	"Mattekar.UI.Inventory.VendorCloseWaits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryVendorCloseWaitsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryVendorCloseTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	PublishPack(Window.Model());
	PublishVendor(Window.Model(), 7);

	Window.Model().MarkOperationSubmitted(77u, AC_INVENTORY_ACTION_USE, static_cast<uint32>(AxeIid));
	bool bRan = false;
	const FAcUiControlOutcome Outcome = CloseVendorWindow(*Window.WindowManager, bRan);
	TestTrue(TEXT("with the request slot taken the close waits, keeping the Escape"),
		bRan && Outcome.bRequestPending && !Outcome.bSubmitted && Window.Sent.Num() == 0);
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestEqual(TEXT("it does not go while the slot is taken"), Window.Sent.Num(), 0);
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain,
		Result(77, AC_INVENTORY_ACTION_USE, AC_INVENTORY_OPERATION_SUCCEEDED));
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	if (!TestEqual(TEXT("it goes once the slot clears"), Window.Sent.Num(), 1))
	{
		return false;
	}

	// The answer to a buy started the next session before the bridge saw the close.
	PublishVendor(Window.Model(), 8);
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain,
		Answer(Window.Sent[0], AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_STALE_GENERATION));
	TestTrue(TEXT("a refresh that raced the close keeps it waiting"), Window.Domain->IsVendorClosePending());
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestTrue(TEXT("and it is sent again for the session the window shows"),
		Window.Sent.Num() == 2 && Window.Sent[1].VendorSessionGeneration == 8u);

	FAcInventoryDomainTestAccess::Deliver(*Window.Domain,
		Answer(Window.Sent[1], AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED));
	TestFalse(TEXT("a refusal ends the ask"), Window.Domain->IsVendorClosePending());
	TestEqual(TEXT("and the window says so"), Window.Domain->GetVendorTransactionStatus().Message,
		FString(TEXT("Couldn't close the vendor: the game wouldn't allow it.")));
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestEqual(TEXT("nothing is sent again after a refusal"), Window.Sent.Num(), 2);

	Window.Model().MarkOperationSubmitted(78u, AC_INVENTORY_ACTION_USE, static_cast<uint32>(AxeIid));
	TestTrue(TEXT("a close asked again waits for the slot"),
		Window.Domain->RequestVendorClose() == EAcVendorCloseRequest::Deferred);
	FAcInventoryDomainTestAccess::ExpireVendorClose(*Window.Domain);
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestFalse(TEXT("after a few seconds the waiting close lapses"), Window.Domain->IsVendorClosePending());

	TestTrue(TEXT("asked again, it waits again"),
		Window.Domain->RequestVendorClose() == EAcVendorCloseRequest::Deferred);
	PublishVendor(Window.Model(), 8, false);
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestFalse(TEXT("a session that ended another way (a walk away) leaves nothing to close"),
		Window.Domain->IsVendorClosePending());
	TestTrue(TEXT("and the next session starts with a clean status line"),
		Window.Domain->GetVendorTransactionStatus().Message.IsEmpty());
	TestEqual(TEXT("nothing more was sent"), Window.Sent.Num(), 2);
	return true;
}

// While a trade with the vendor runs the session cannot end: the close sends nothing and keeps the
// Escape (P3-18 says why in the window); once the trade is over the same close goes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryVendorCloseBlockedByTradeTest,
	"Mattekar.UI.Inventory.VendorCloseBlockedByTrade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryVendorCloseBlockedByTradeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryVendorCloseTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	PublishPack(Window.Model());
	PublishVendor(Window.Model(), 2);
	FAcInventoryDomainTestAccess::SetVendorTradeRunning(*Window.Domain, true);
	bool bRan = false;
	const FAcUiControlOutcome Outcome = CloseVendorWindow(*Window.WindowManager, bRan);
	TestTrue(TEXT("a running trade holds the close back and keeps the Escape"),
		bRan && Outcome.bRequestPending && !Outcome.bSubmitted && Window.Sent.Num() == 0);
	TestTrue(TEXT("as Blocked"), Window.Domain->RequestVendorClose() == EAcVendorCloseRequest::Blocked);
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestTrue(TEXT("and does not queue it"), Window.Sent.Num() == 0 && !Window.Domain->IsVendorClosePending());
	FAcInventoryDomainTestAccess::SetVendorTradeRunning(*Window.Domain, false);
	TestTrue(TEXT("once the trade is over the close goes"),
		Window.Domain->RequestVendorClose() == EAcVendorCloseRequest::Submitted && Window.Sent.Num() == 1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
