#include "AcUiAppraisalTestListener.h"

#include "AcUiAppraisals.h"

void UAcUiAppraisalTestListener::HandleAppraisalFinished(const FAcUiAppraisalResult& Result)
{
	Results.Add(Result);
	if (ObservedAppraisal)
	{
		WasPendingAtCallback.Add(ObservedAppraisal->IsPending(Result.Iid));
		FAcUiAppraisalResult Cached;
		WasCachedAtCallback.Add(ObservedAppraisal->GetCached(Result.Iid, Cached));
	}
}

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterModel.h"
#include "AcHudLayoutTestViewport.h"
#include "AcMagicModel.h"
#include "AcNativeUiEvent.h"
#include "AcTargetHud.h"
#include "AcTargetHudTestAccess.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "AcUiModelTestAccess.h"
#include "AcUiWindowManager.h"
#include "Blueprint/WidgetTree.h"
#include "Containers/Set.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/UnrealType.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

static FAcUiAppraisal MakeItemAppraisal(int64 Iid, const TCHAR* Name, bool bSuccess = true)
{
	FAcUiAppraisal Appraisal;
	Appraisal.Iid = Iid;
	Appraisal.bSuccess = bSuccess;
	Appraisal.bHasName = true;
	Appraisal.Name = Name;
	Appraisal.bHasItemType = true;
	Appraisal.ItemType = 0x1;
	if (bSuccess)
	{
		Appraisal.bHasValue = true;
		Appraisal.Value = 5000;
		Appraisal.bHasEncumbrance = true;
		Appraisal.Encumbrance = 250;
		Appraisal.bHasWorkmanship = true;
		Appraisal.Workmanship = 8;
	}
	return Appraisal;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiAppraisalQueueOrderTest,
	"Mattekar.UI.Appraisal.QueueOrderPacingAndLimit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiAppraisalQueueOrderTest::RunTest(const FString&)
{
	UAcUiModel* UiModel = NewObject<UAcUiModel>(GetTransientPackage());
	UAcUiAppraisals* Appraisal = FAcUiModelTestAccess::MakeUiAppraisals(UiModel);
	UAcUiAppraisalTestListener* Listener = NewObject<UAcUiAppraisalTestListener>(GetTransientPackage());
	Listener->ObservedAppraisal = Appraisal;
	Appraisal->OnAppraisalFinished.AddUniqueDynamic(Listener, &UAcUiAppraisalTestListener::HandleAppraisalFinished);

	TArray<uint32> Sent;
	FAcUiModelTestAccess::SetUiAppraisalTestTransport(*Appraisal,
		[&Sent](uint32 ObjectId)
		{
			Sent.Add(ObjectId);
			return EAcNativeGameplayResult::Queued;
		},
		[](uint32) { return true; });

	// Out of world: Request and GetCached answer false.
	TestFalse(TEXT("refused out of world"), Appraisal->Request(100, Listener));
	FAcUiAppraisalResult Cached;
	TestFalse(TEXT("cache empty out of world"), Appraisal->GetCached(100, Cached));

	double Now = 10.0;
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now);
	TestFalse(TEXT("invalid iid 0 refused"), Appraisal->Request(0, Listener));
	TestFalse(TEXT("negative iid refused"), Appraisal->Request(-1, Listener));

	// Selection stays untouched across mod appraisals.
	FAcUiSelection Selection;
	Selection.bValid = true;
	Selection.bHasTarget = true;
	Selection.SelectedIid = 9999;
	Selection.Name = TEXT("Drudge Skulker");
	FAcUiModelTestAccess::SetSelection(*UiModel, Selection);

	TestTrue(TEXT("queue first"), Appraisal->Request(101, Listener));
	TestTrue(TEXT("queue second"), Appraisal->Request(102, Listener));
	TestEqual(TEXT("queue count is 2"), Appraisal->GetQueueCount(), 2);
	TestTrue(TEXT("101 pending"), Appraisal->IsPending(101));
	TestTrue(TEXT("102 pending"), Appraisal->IsPending(102));

	// First tick dispatches only the first request (FIFO, one in flight).
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now);
	TestEqual(TEXT("one sent"), Sent.Num(), 1);
	TestEqual(TEXT("first sent is 101"), Sent[0], 101u);

	// Answer 101 immediately: second waits for MinSpacingSeconds before going out.
	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, MakeItemAppraisal(101, TEXT("Sword One")));
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now + 0.05);
	TestEqual(TEXT("101 finished callback"), Listener->Results.Num(), 1);
	TestEqual(TEXT("101 succeeded"), Listener->Results[0].Status, EAcUiAppraisalStatus::Succeeded);
	TestEqual(TEXT("101 not pending during callback"), Listener->WasPendingAtCallback[0], false);
	TestEqual(TEXT("101 cached during callback"), Listener->WasCachedAtCallback[0], true);
	TestEqual(TEXT("102 waits for pacing"), Sent.Num(), 1);

	// Once spacing passes, 102 goes out.
	Now += UAcUiAppraisals::MinSpacingSeconds + 0.01;
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now);
	TestEqual(TEXT("102 sent after spacing"), Sent.Num(), 2);
	TestEqual(TEXT("second sent is 102"), Sent[1], 102u);

	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, MakeItemAppraisal(102, TEXT("Sword Two")));
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now + 0.05);
	TestEqual(TEXT("both finished"), Listener->Results.Num(), 2);
	TestEqual(TEXT("queue empty"), Appraisal->GetQueueCount(), 0);
	TestEqual(TEXT("selection unchanged"), UiModel->GetSelection().SelectedIid, int64(9999));
	TestEqual(TEXT("selection LastAppraisal untouched"), UiModel->GetLastAppraisal().Iid, int64(0));

	// Queue limit (MaxQueueSize = 64).
	for (int32 Index = 0; Index < UAcUiAppraisals::MaxQueueSize; ++Index)
	{
		TestTrue(TEXT("accepts up to MaxQueueSize"), Appraisal->Request(2000 + Index, Listener));
	}
	TestFalse(TEXT("refuses past MaxQueueSize"), Appraisal->Request(9000, Listener));
	// Duplicate of an already-queued item still joins even at the limit.
	TestTrue(TEXT("duplicate joins at cap"), Appraisal->Request(2000, Listener));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiAppraisalPlayerFirstTest,
	"Mattekar.UI.Appraisal.PlayerExamineFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiAppraisalPlayerFirstTest::RunTest(const FString&)
{
	UAcUiModel* UiModel = NewObject<UAcUiModel>(GetTransientPackage());
	UAcUiAppraisals* Appraisal = FAcUiModelTestAccess::MakeUiAppraisals(UiModel);
	UAcUiAppraisalTestListener* Listener = NewObject<UAcUiAppraisalTestListener>(GetTransientPackage());
	Appraisal->OnAppraisalFinished.AddUniqueDynamic(Listener, &UAcUiAppraisalTestListener::HandleAppraisalFinished);

	TArray<uint32> Sent;
	bool bSpaced = false;
	EAcNativeAppraisalDispatch DispatchState = EAcNativeAppraisalDispatch::Pending;
	FAcUiModelTestAccess::SetUiAppraisalTestTransport(*Appraisal,
		[&Sent](uint32 ObjectId)
		{
			Sent.Add(ObjectId);
			return EAcNativeGameplayResult::Queued;
		},
		[](uint32) { return true; },
		[&bSpaced]() { return bSpaced; },
		[&DispatchState](uint32, double, double& OutSentAt)
		{
			OutSentAt = 20.0;
			return DispatchState;
		});

	double Now = 20.0;
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now);
	TestTrue(TEXT("queue mod item"), Appraisal->Request(501, Listener));

	// Player triggers Examine(777) before mod item dispatches: mod queue yields.
	FAcUiModelTestAccess::NotifyUiAppraisalPlayerExamine(*Appraisal, 777u, Now);
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now + 0.5);
	TestEqual(TEXT("mod held while player examine pending"), Sent.Num(), 0);

	// Player's appraisal lands: mod queue resumes immediately and player's appraisal is also cached.
	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, MakeItemAppraisal(777, TEXT("Player Target")));
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now + 0.6);
	TestEqual(TEXT("mod dispatched after player examine answered"), Sent.Num(), 1);
	TestEqual(TEXT("mod item 501 sent"), Sent[0], 501u);
	// Player's unrequested examine does not fire OnAppraisalFinished, but populates GetCached.
	TestEqual(TEXT("no spurious finish event for player examine"), Listener->Results.Num(), 0);
	FAcUiAppraisalResult CachedPlayer;
	TestTrue(TEXT("player examine cached"), Appraisal->GetCached(777, CachedPlayer));
	TestEqual(TEXT("cached name"), CachedPlayer.Name, FString(TEXT("Player Target")));

	// Answer 501, then verify spaced-server AwaitingSend waits for pacer dispatch before timing out.
	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, MakeItemAppraisal(501, TEXT("Mod Item")));
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now + 0.7);
	TestEqual(TEXT("501 finished"), Listener->Results.Num(), 1);

	bSpaced = true;
	DispatchState = EAcNativeAppraisalDispatch::Pending;
	TestTrue(TEXT("queue 502 on spaced server"), Appraisal->Request(502, Listener));
	Now += 2.0;
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now);
	TestEqual(TEXT("502 handed to pacer"), Sent.Num(), 2);

	// 8 seconds while still queued in pacer does NOT trigger the 5 s answer timeout.
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now + 8.0);
	TestEqual(TEXT("502 still awaiting pacer send"), Listener->Results.Num(), 1);
	TestTrue(TEXT("502 still pending"), Appraisal->IsPending(502));

	// Pacer sends it at Now + 8.5 -> 5 s answer timeout starts from then.
	DispatchState = EAcNativeAppraisalDispatch::Sent;
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now + 8.5);
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now + 12.0);
	TestEqual(TEXT("502 still awaiting answer at +3.5 s"), Listener->Results.Num(), 1);
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now + 14.0);
	TestEqual(TEXT("502 timed out after answer deadline"), Listener->Results.Num(), 2);
	TestEqual(TEXT("502 status TimedOut"), Listener->Results[1].Status, EAcUiAppraisalStatus::TimedOut);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiAppraisalDedupCancelTest,
	"Mattekar.UI.Appraisal.DeduplicationAndCancellation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiAppraisalDedupCancelTest::RunTest(const FString&)
{
	UAcUiModel* UiModel = NewObject<UAcUiModel>(GetTransientPackage());
	UAcUiAppraisals* Appraisal = FAcUiModelTestAccess::MakeUiAppraisals(UiModel);
	UAcUiAppraisalTestListener* ModA = NewObject<UAcUiAppraisalTestListener>(GetTransientPackage());
	UAcUiAppraisalTestListener* ModB = NewObject<UAcUiAppraisalTestListener>(GetTransientPackage());
	Appraisal->OnAppraisalFinished.AddUniqueDynamic(ModA, &UAcUiAppraisalTestListener::HandleAppraisalFinished);
	Appraisal->OnAppraisalFinished.AddUniqueDynamic(ModB, &UAcUiAppraisalTestListener::HandleAppraisalFinished);

	TArray<uint32> Sent;
	FAcUiModelTestAccess::SetUiAppraisalTestTransport(*Appraisal,
		[&Sent](uint32 ObjectId)
		{
			Sent.Add(ObjectId);
			return EAcNativeGameplayResult::Queued;
		},
		[](uint32) { return true; });

	double Now = 5.0;
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now);

	// Both ModA and ModB ask for 301 -> joined into one queue entry.
	TestTrue(TEXT("ModA queues 301"), Appraisal->Request(301, ModA));
	TestTrue(TEXT("ModB joins 301"), Appraisal->Request(301, ModB));
	TestTrue(TEXT("ModA queues 302 alone"), Appraisal->Request(302, ModA));
	TestEqual(TEXT("two unique objects queued"), Appraisal->GetQueueCount(), 2);

	// ModA goes away (UnbindObject, as UAcHudPanel::NativeDestruct calls): 302 drops, 301 stays for ModB.
	Appraisal->UnbindObject(ModA);
	TestEqual(TEXT("only 301 remains"), Appraisal->GetQueueCount(), 1);
	TestTrue(TEXT("301 still pending for ModB"), Appraisal->IsPending(301));
	TestFalse(TEXT("302 cancelled before send"), Appraisal->IsPending(302));

	// Dispatch and answer 301: only one send, only ModB hears it.
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now);
	TestEqual(TEXT("one send total"), Sent.Num(), 1);
	TestEqual(TEXT("sent 301"), Sent[0], 301u);

	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, MakeItemAppraisal(301, TEXT("Shared Item")));
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now + 0.1);
	TestEqual(TEXT("ModA got no callback after unbind"), ModA->Results.Num(), 0);
	TestEqual(TEXT("ModB got callback"), ModB->Results.Num(), 1);
	TestEqual(TEXT("ModB got 301"), ModB->Results[0].Iid, int64(301));

	// Single owner cancels before dispatch: never sent.
	TestTrue(TEXT("ModB queues 303"), Appraisal->Request(303, ModB));
	Appraisal->Cancel(303, ModB);
	TestEqual(TEXT("queue empty after cancel"), Appraisal->GetQueueCount(), 0);
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now + 1.0);
	TestEqual(TEXT("303 never sent"), Sent.Num(), 1);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiAppraisalFailedTimeoutGoneTest,
	"Mattekar.UI.Appraisal.FailedTimeoutAndGone",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiAppraisalFailedTimeoutGoneTest::RunTest(const FString&)
{
	UAcUiModel* UiModel = NewObject<UAcUiModel>(GetTransientPackage());
	UAcUiInventoryModel* Inventory = NewObject<UAcUiInventoryModel>(GetTransientPackage());
	UAcUiAppraisals* Appraisal = FAcUiModelTestAccess::MakeUiAppraisals(UiModel, Inventory);
	UAcUiAppraisalTestListener* Listener = NewObject<UAcUiAppraisalTestListener>(GetTransientPackage());
	Appraisal->OnAppraisalFinished.AddUniqueDynamic(Listener, &UAcUiAppraisalTestListener::HandleAppraisalFinished);

	TSet<uint32> KnownObjects = {401u, 402u, 404u};
	TArray<uint32> Sent;
	FAcUiModelTestAccess::SetUiAppraisalTestTransport(*Appraisal,
		[&Sent](uint32 ObjectId)
		{
			Sent.Add(ObjectId);
			return EAcNativeGameplayResult::Queued;
		},
		[&KnownObjects](uint32 ObjectId) { return KnownObjects.Contains(ObjectId); });

	// Seed an older item detail for 401 so we verify a failed appraisal never merges stale spells.
	FAcUiInventoryDetail StaleDetail;
	StaleDetail.Iid = 401;
	StaleDetail.MagicState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
	StaleDetail.Spells.Add(1234);
	FAcUiModelTestAccess::SetInventoryItemDetailForTest(*Inventory, StaleDetail);

	double Now = 30.0;
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now);

	// 1. Failed appraisal: server says bSuccess = false (with creature level still known).
	TestTrue(TEXT("queue 401"), Appraisal->Request(401, Listener));
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now);
	FAcUiAppraisal FailedCreature;
	FailedCreature.Iid = 401;
	FailedCreature.bSuccess = false;
	FailedCreature.bHasName = true;
	FailedCreature.Name = TEXT("Olthoi Queen");
	FailedCreature.bHasLevel = true;
	FailedCreature.Level = 225;
	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, FailedCreature);
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now + 0.1);
	TestEqual(TEXT("failed callback received"), Listener->Results.Num(), 1);
	TestEqual(TEXT("status Failed"), Listener->Results[0].Status, EAcUiAppraisalStatus::Failed);
	TestTrue(TEXT("creature level still known on failure"), Listener->Results[0].Creature.bLevelKnown);
	TestEqual(TEXT("creature level 225"), Listener->Results[0].Creature.Level, 225);
	TestFalse(TEXT("spells stay unknown on failure"), Listener->Results[0].Magic.bSpellsKnown);

	// 2. Timed out appraisal: no answer within AnswerTimeoutSeconds, not cached.
	TestTrue(TEXT("queue 402"), Appraisal->Request(402, Listener));
	Now += 1.0;
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now);
	TestEqual(TEXT("402 sent"), Sent.Num(), 2);
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now + UAcUiAppraisals::AnswerTimeoutSeconds + 0.1);
	TestEqual(TEXT("402 timed out"), Listener->Results.Num(), 2);
	TestEqual(TEXT("status TimedOut"), Listener->Results[1].Status, EAcUiAppraisalStatus::TimedOut);
	FAcUiAppraisalResult ShouldNotExist;
	TestFalse(TEXT("timed out result not cached"), Appraisal->GetCached(402, ShouldNotExist));

	// 3. Object already gone before send: finishes immediately with Gone, zero wire sends.
	TestTrue(TEXT("queue unknown 403"), Appraisal->Request(403, Listener));
	Now += 1.0;
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now);
	TestEqual(TEXT("403 finished Gone"), Listener->Results.Num(), 3);
	TestEqual(TEXT("403 status Gone"), Listener->Results[2].Status, EAcUiAppraisalStatus::Gone);
	TestEqual(TEXT("403 never sent on wire"), Sent.Num(), 2);

	// 4. Object vanishes while in flight: finishes with Gone.
	TestTrue(TEXT("queue 404"), Appraisal->Request(404, Listener));
	Now += 1.0;
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now);
	TestEqual(TEXT("404 sent"), Sent.Num(), 3);
	KnownObjects.Remove(404u);
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now + 0.5);
	TestEqual(TEXT("404 vanished in flight -> Gone"), Listener->Results.Num(), 4);
	TestEqual(TEXT("404 status Gone"), Listener->Results[3].Status, EAcUiAppraisalStatus::Gone);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiAppraisalPortalLogoffCacheTest,
	"Mattekar.UI.Appraisal.PortalLogoffAndCache",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiAppraisalPortalLogoffCacheTest::RunTest(const FString&)
{
	UAcUiModel* UiModel = NewObject<UAcUiModel>(GetTransientPackage());
	UAcUiAppraisals* Appraisal = FAcUiModelTestAccess::MakeUiAppraisals(UiModel);
	UAcUiAppraisalTestListener* Listener = NewObject<UAcUiAppraisalTestListener>(GetTransientPackage());
	Appraisal->OnAppraisalFinished.AddUniqueDynamic(Listener, &UAcUiAppraisalTestListener::HandleAppraisalFinished);

	TArray<uint32> Sent;
	FAcUiModelTestAccess::SetUiAppraisalTestTransport(*Appraisal,
		[&Sent](uint32 ObjectId)
		{
			Sent.Add(ObjectId);
			return EAcNativeGameplayResult::Queued;
		},
		[](uint32) { return true; });

	double Now = 50.0;
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now, true, 1u, 1001, true, false, 1u, 1u);

	// Cache one item first.
	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, MakeItemAppraisal(600, TEXT("Pack Gem")));
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now, true, 1u, 1001, true, false, 1u, 1u);
	FAcUiAppraisalResult Cached;
	TestTrue(TEXT("600 cached"), Appraisal->GetCached(600, Cached));

	// Queue two requests (one in flight, one queued), then enter a portal.
	TestTrue(TEXT("queue 601"), Appraisal->Request(601, Listener));
	TestTrue(TEXT("queue 602"), Appraisal->Request(602, Listener));
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now, true, 1u, 1001, true, false, 1u, 1u);
	TestEqual(TEXT("601 in flight"), Sent.Num(), 1);

	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now + 0.1, true, 1u, 1001, true, true, 2u, 1u);
	TestEqual(TEXT("both pending requests ended on portal"), Listener->Results.Num(), 2);
	TestEqual(TEXT("601 Gone on portal"), Listener->Results[0].Status, EAcUiAppraisalStatus::Gone);
	TestEqual(TEXT("602 Gone on portal"), Listener->Results[1].Status, EAcUiAppraisalStatus::Gone);
	TestEqual(TEXT("queue empty after portal"), Appraisal->GetQueueCount(), 0);
	TestFalse(TEXT("refused while in portal space"), Appraisal->Request(603, Listener));
	TestTrue(TEXT("cached pack item survives portal"), Appraisal->GetCached(600, Cached));

	// Exit portal, queue another item, then log off -> Gone + cache cleared.
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now + 1.0, true, 1u, 1001, true, false, 2u, 1u);
	TestTrue(TEXT("queue 604 after portal"), Appraisal->Request(604, Listener));
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now + 1.1, false, 1u, 1001);
	TestEqual(TEXT("604 ended Gone on logoff"), Listener->Results.Num(), 3);
	TestEqual(TEXT("604 status Gone"), Listener->Results[2].Status, EAcUiAppraisalStatus::Gone);
	TestFalse(TEXT("cache dropped on logoff"), Appraisal->GetCached(600, Cached));

	// Bounded cache eviction (MaxCachedResults = 256).
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now + 2.0, true, 2u, 1001);
	for (int32 Index = 1; Index <= UAcUiAppraisals::MaxCachedResults + 5; ++Index)
	{
		FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, MakeItemAppraisal(10000 + Index, TEXT("Loot")));
	}
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, Now + 2.1, true, 2u, 1001);
	TestFalse(TEXT("oldest evicted past MaxCachedResults"), Appraisal->GetCached(10001, Cached));
	TestTrue(TEXT("newest retained"), Appraisal->GetCached(10000 + UAcUiAppraisals::MaxCachedResults + 5, Cached));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiAppraisalFullResultTest,
	"Mattekar.UI.Appraisal.FullItemAndCreatureResult",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiAppraisalFullResultTest::RunTest(const FString&)
{
	UAcUiModel* UiModel = NewObject<UAcUiModel>(GetTransientPackage());
	UAcUiInventoryModel* Inventory = NewObject<UAcUiInventoryModel>(GetTransientPackage());
	UAcMagicModel* Magic = NewObject<UAcMagicModel>(GetTransientPackage());
	UAcCharacterModel* Character = NewObject<UAcCharacterModel>(GetTransientPackage());

	// Seed one known spell and one known skill for name resolution.
	FAcMagicSpellValue SpellDef;
	SpellDef.SpellId = 2001;
	SpellDef.Name = TEXT("Blood Drinker VI");
	FAcMagicSpellValue EnchantDef;
	EnchantDef.SpellId = 2002;
	EnchantDef.Name = TEXT("Minor Blood Thirst");
	FAcUiModelTestAccess::SetMagic(*Magic, {SpellDef, EnchantDef});

	FAcCharacterSkillValue HeavyWeapons;
	HeavyWeapons.Id = 44;
	HeavyWeapons.Name = TEXT("Heavy Weapons");
	HeavyWeapons.BaseValue = 350;
	HeavyWeapons.EffectiveValue = 410;
	FAcUiModelTestAccess::SetCharacter(*Character, 150, 0, 0, 0, {}, {}, {HeavyWeapons}, {}, {});

	// Seed native appraisal for raw property lookups.
	TSharedPtr<FAcNativeAppraisal, ESPMode::ThreadSafe> NativeWeapon = MakeShared<FAcNativeAppraisal>();
	NativeWeapon->ObjectId = 701u;
	NativeWeapon->Profile.WireSuccess = 1;
	NativeWeapon->Profile.Integers.Entries[19] = 12345;
	NativeWeapon->Profile.Integers.Entries[999] = 0; // explicit zero must return true!
	NativeWeapon->Profile.LongIntegers.Entries[4] = 5000000000ll;
	NativeWeapon->Profile.Floats.Entries[152] = 1.15;
	NativeWeapon->Profile.WireBooleans.Entries[91] = 0; // explicit false must return true!
	NativeWeapon->Profile.Strings.Entries[16] = AcCore::FPackedName{"Custom Server Tag"};

	UAcUiAppraisals* Appraisal = FAcUiModelTestAccess::MakeUiAppraisals(UiModel, Inventory, Magic, Character);
	FAcUiModelTestAccess::SetUiAppraisalTestTransport(*Appraisal,
		[](uint32) { return EAcNativeGameplayResult::Queued; },
		[](uint32) { return true; },
		{},
		{},
		[NativeWeapon](uint32 ObjectId) -> TSharedPtr<const FAcNativeAppraisal, ESPMode::ThreadSafe>
		{
			return ObjectId == 701u ? NativeWeapon : nullptr;
		});

	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 100.0);

	// Item 701: full weapon with spells, enchantments, wield requirements, material, tinkers, set, ratings, imbues.
	FAcUiInventoryDetail Detail;
	Detail.Iid = 701;
	Detail.MagicState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
	Detail.RestrictionState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
	Detail.TextState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
	Detail.Text = TEXT("For the Queen");
	Detail.Spells.Add(2001);
	Detail.Spells.Add(static_cast<int64>(2002u | 0x80000000u));
	Detail.Values.SetNumZeroed(AC_ITEM_DETAIL_VALUE_COUNT);
	Detail.Values[AC_ITEM_DETAIL_VALUE_WIELD_REQUIREMENTS] = 2; // BaseSkill
	Detail.Values[AC_ITEM_DETAIL_VALUE_WIELD_SKILL_TYPE] = 44; // Heavy Weapons
	Detail.Values[AC_ITEM_DETAIL_VALUE_WIELD_DIFFICULTY] = 350;
	Detail.Values[AC_ITEM_DETAIL_VALUE_CURRENT_MANA] = 900;
	Detail.Values[AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA] = 1000;
	Detail.Values[AC_ITEM_DETAIL_VALUE_SPELLCRAFT] = 320;
	Detail.Values[AC_ITEM_DETAIL_VALUE_ARCANE_LORE] = 180;
	Detail.Values[AC_ITEM_DETAIL_VALUE_MATERIAL_TYPE] = 11; // Gold
	Detail.Values[AC_ITEM_DETAIL_VALUE_TINKER_COUNT] = 10;
	Detail.Values[AC_ITEM_DETAIL_VALUE_EQUIPMENT_SET] = 35; // Wise
	Detail.ValuePresentMask =
		(1 << AC_ITEM_DETAIL_VALUE_WIELD_REQUIREMENTS) |
		(1 << AC_ITEM_DETAIL_VALUE_WIELD_SKILL_TYPE) |
		(1 << AC_ITEM_DETAIL_VALUE_WIELD_DIFFICULTY) |
		(1 << AC_ITEM_DETAIL_VALUE_CURRENT_MANA) |
		(1 << AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA) |
		(1 << AC_ITEM_DETAIL_VALUE_SPELLCRAFT) |
		(1 << AC_ITEM_DETAIL_VALUE_ARCANE_LORE) |
		(1 << AC_ITEM_DETAIL_VALUE_MATERIAL_TYPE) |
		(1 << AC_ITEM_DETAIL_VALUE_TINKER_COUNT) |
		(1 << AC_ITEM_DETAIL_VALUE_EQUIPMENT_SET);
	Detail.Extras.PresentMask = AC_ITEM_DETAIL_EXTRA_READ | AC_ITEM_DETAIL_EXTRA_REQUIREMENT_2 |
		AC_ITEM_DETAIL_EXTRA_IMBUED_EFFECTS | AC_ITEM_DETAIL_EXTRA_ITEM_LEVEL | AC_ITEM_DETAIL_EXTRA_BONDED;
	Detail.Extras.ItemFlags = AC_ITEM_DETAIL_ITEM_RETAINED | AC_ITEM_DETAIL_ITEM_IVORYABLE;
	Detail.Extras.Bonded = 1;
	Detail.Extras.ImbuedEffects = 1u; // Critical Strike
	Detail.Extras.ItemLevel = 3;
	Detail.Extras.ItemMaxLevel = 5;
	Detail.Extras.Requirements[0] = {7, 0, 150}; // Level 150
	Detail.Extras.RatingMask = (1u << AC_ITEM_DETAIL_RATING_DAMAGE) | (1u << AC_ITEM_DETAIL_RATING_CRIT_DAMAGE);
	Detail.Extras.Ratings[AC_ITEM_DETAIL_RATING_DAMAGE] = 3;
	Detail.Extras.Ratings[AC_ITEM_DETAIL_RATING_CRIT_DAMAGE] = 2;
	Detail.Extras.Use.Present = AC_ITEM_USE_READ | AC_ITEM_USE_STRUCTURE;
	Detail.Extras.Use.Structure = 45;
	Detail.Extras.Lines.Present = AC_ITEM_LINES_EQUIP;
	Detail.Extras.Lines.ValidLocations = 0x100000u;
	Detail.Extras.Lines.AmmoType = 0;
	Detail.Extras.Lines.WeaponType = 2; // Sword
	Detail.Extras.Inscription.ScribeName = TEXT("Asheron");
	FAcUiModelTestAccess::SetInventoryItemDetailForTest(*Inventory, Detail);

	FAcUiAppraisal WeaponAppraisal = MakeItemAppraisal(701, TEXT("Fine Sword"), true);
	WeaponAppraisal.bHasWeapon = true;
	WeaponAppraisal.DamageType = 1;
	WeaponAppraisal.WeaponSkill = 44;
	WeaponAppraisal.WeaponDamage = 52;
	WeaponAppraisal.WeaponTime = 35;
	WeaponAppraisal.DamageVariance = 0.5f;
	WeaponAppraisal.DamageMod = 1.1f;
	WeaponAppraisal.WeaponOffense = 1.12f;
	WeaponAppraisal.bHasWeaponDefense = true;
	WeaponAppraisal.WeaponDefense = 1.09f;
	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, WeaponAppraisal);

	// Item 702: known empty spell list (bSpellsKnown == true, Spells empty) vs Item 703: spells unknown (MagicState 0).
	FAcUiInventoryDetail NoSpellsDetail;
	NoSpellsDetail.Iid = 702;
	NoSpellsDetail.MagicState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
	FAcUiModelTestAccess::SetInventoryItemDetailForTest(*Inventory, NoSpellsDetail);
	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, MakeItemAppraisal(702, TEXT("Plain Dagger"), true));
	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, MakeItemAppraisal(703, TEXT("Unread Blade"), true));

	// Creature 704: full creature vitals, level, and attributes.
	FAcUiAppraisal CreatureAppraisal;
	CreatureAppraisal.Iid = 704;
	CreatureAppraisal.bSuccess = true;
	CreatureAppraisal.bHasName = true;
	CreatureAppraisal.Name = TEXT("Tusker Guard");
	CreatureAppraisal.bHasLevel = true;
	CreatureAppraisal.Level = 80;
	CreatureAppraisal.bHasCreature = true;
	CreatureAppraisal.CreatureHealth = 450;
	CreatureAppraisal.CreatureHealthMax = 500;
	CreatureAppraisal.bHasCreatureAttributes = true;
	CreatureAppraisal.CreatureStrength = 210;
	CreatureAppraisal.CreatureEndurance = 190;
	CreatureAppraisal.CreatureCoordination = 160;
	CreatureAppraisal.CreatureQuickness = 140;
	CreatureAppraisal.CreatureFocus = 80;
	CreatureAppraisal.CreatureSelf = 75;
	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, CreatureAppraisal);

	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 100.1);

	// Verify 701.
	FAcUiAppraisalResult R701;
	TestTrue(TEXT("701 cached"), Appraisal->GetCached(701, R701));
	TestEqual(TEXT("701 Succeeded"), R701.Status, EAcUiAppraisalStatus::Succeeded);
	TestTrue(TEXT("701 spells known"), R701.Magic.bSpellsKnown);
	TestEqual(TEXT("701 2 spells"), R701.Magic.Spells.Num(), 2);
	TestEqual(TEXT("spell 0 id"), R701.Magic.Spells[0].SpellId, int64(2001));
	TestEqual(TEXT("spell 0 name"), R701.Magic.Spells[0].Name, FString(TEXT("Blood Drinker VI")));
	TestFalse(TEXT("spell 0 built-in"), R701.Magic.Spells[0].bEnchantment);
	TestEqual(TEXT("spell 1 clean id"), R701.Magic.Spells[1].SpellId, int64(2002));
	TestTrue(TEXT("spell 1 active enchantment"), R701.Magic.Spells[1].bEnchantment);
	TestTrue(TEXT("requirements known"), R701.Requirements.bKnown);
	TestEqual(TEXT("2 wield requirements"), R701.Requirements.Wield.Num(), 2);
	TestEqual(TEXT("wield 0 kind BaseSkill"), R701.Requirements.Wield[0].Kind, EAcUiWieldRequirementKind::BaseSkill);
	TestEqual(TEXT("wield 0 skill name"), R701.Requirements.Wield[0].Name, FString(TEXT("Heavy Weapons")));
	TestEqual(TEXT("wield 0 diff"), R701.Requirements.Wield[0].Difficulty, 350);
	TestEqual(TEXT("wield 1 kind Level"), R701.Requirements.Wield[1].Kind, EAcUiWieldRequirementKind::Level);
	TestEqual(TEXT("wield 1 diff"), R701.Requirements.Wield[1].Difficulty, 150);
	TestTrue(TEXT("material known"), R701.Item.bMaterialKnown);
	TestEqual(TEXT("material id"), R701.Item.MaterialId, 11);
	TestTrue(TEXT("tinkers known"), R701.Item.bTinkersKnown);
	TestEqual(TEXT("tinkers 10"), R701.Item.TinkerCount, 10);
	TestTrue(TEXT("uses known"), R701.Item.bUsesKnown);
	TestEqual(TEXT("uses 45"), R701.Item.UsesRemaining, 45);
	TestTrue(TEXT("set known"), R701.Item.bEquipmentSetKnown);
	TestEqual(TEXT("set id"), R701.Item.EquipmentSetId, 35);
	TestTrue(TEXT("ratings known"), R701.Item.bRatingsKnown);
	TestEqual(TEXT("2 ratings"), R701.Item.Ratings.Num(), 2);
	TestEqual(TEXT("rating 0 Damage=3"), R701.Item.Ratings[0].Kind, EAcUiAppraisalRatingKind::Damage);
	TestEqual(TEXT("rating 0 val"), R701.Item.Ratings[0].Value, 3);
	TestTrue(TEXT("properties known"), R701.Item.bPropertiesKnown);
	TestTrue(TEXT("retained"), R701.Item.bRetained);
	TestFalse(TEXT("not dyeable"), R701.Item.bDyeable);
	TestTrue(TEXT("weapon known"), R701.Weapon.bKnown);
	TestEqual(TEXT("weapon damage"), R701.Weapon.Damage, 52);
	TestTrue(TEXT("weapon type known"), R701.Weapon.bWeaponTypeKnown);
	TestEqual(TEXT("weapon type sword"), R701.Weapon.WeaponType, 2);
	TestTrue(TEXT("ammo type known (known zero for non-missile)"), R701.Weapon.bAmmoTypeKnown);
	TestEqual(TEXT("ammo type 0"), R701.Weapon.AmmoType, 0);
	TestTrue(TEXT("weapon defense known"), R701.Weapon.bDefenseKnown);
	TestFalse(TEXT("armor level unknown on sword"), R701.Armor.bArmorLevelKnown);

	// Verify raw property lookups on 701: present (including zero/false) returns true, absent returns false.
	TestTrue(TEXT("raw properties known on native"), R701.bRawPropertiesKnown);
	int32 RawInt = -1;
	TestTrue(TEXT("raw int 19 found"), UAcUiAppraisals::FindIntProperty(R701, 19, RawInt));
	TestEqual(TEXT("raw int 19 value"), RawInt, 12345);
	TestTrue(TEXT("raw int 999 explicit zero returns true"), UAcUiAppraisals::FindIntProperty(R701, 999, RawInt));
	TestEqual(TEXT("raw int 999 value is 0"), RawInt, 0);
	TestFalse(TEXT("absent int returns false"), UAcUiAppraisals::FindIntProperty(R701, 888, RawInt));
	int64 RawInt64 = 0;
	TestTrue(TEXT("raw int64 4 found"), UAcUiAppraisals::FindInt64Property(R701, 4, RawInt64));
	TestEqual(TEXT("raw int64 4 value"), RawInt64, 5000000000ll);
	float RawFloat = 0.0f;
	TestTrue(TEXT("raw float 152 found"), UAcUiAppraisals::FindFloatProperty(R701, 152, RawFloat));
	TestTrue(TEXT("raw float 152 value"), FMath::IsNearlyEqual(RawFloat, 1.15f, 0.001f));
	bool RawBool = true;
	TestTrue(TEXT("raw bool 91 explicit false returns true"), UAcUiAppraisals::FindBoolProperty(R701, 91, RawBool));
	TestFalse(TEXT("raw bool 91 value is false"), RawBool);
	FString RawStr;
	TestTrue(TEXT("raw string 16 found"), UAcUiAppraisals::FindStringProperty(R701, 16, RawStr));
	TestEqual(TEXT("raw string 16 value"), RawStr, FString(TEXT("Custom Server Tag")));

	// Reflected struct copy (as Blueprint copies struct variables/values) must preserve raw property maps.
	FAcUiAppraisalResult ReflectedCopy;
	const UScriptStruct* ResultStruct = FAcUiAppraisalResult::StaticStruct();
	for (TFieldIterator<FProperty> It(ResultStruct); It; ++It)
	{
		It->CopyCompleteValue_InContainer(&ReflectedCopy, &R701);
	}
	int32 CopiedInt = 0;
	int64 CopiedInt64 = 0;
	float CopiedFloat = 0.0f;
	bool CopiedBool = true;
	FString CopiedStr;
	TestTrue(TEXT("reflected copy preserves raw int"), UAcUiAppraisals::FindIntProperty(ReflectedCopy, 19, CopiedInt));
	TestEqual(TEXT("reflected copy raw int value"), CopiedInt, 12345);
	TestTrue(TEXT("reflected copy preserves raw int64"), UAcUiAppraisals::FindInt64Property(ReflectedCopy, 4, CopiedInt64));
	TestEqual(TEXT("reflected copy raw int64 value"), CopiedInt64, 5000000000ll);
	TestTrue(TEXT("reflected copy preserves raw float"), UAcUiAppraisals::FindFloatProperty(ReflectedCopy, 152, CopiedFloat));
	TestTrue(TEXT("reflected copy raw float value"), FMath::IsNearlyEqual(CopiedFloat, 1.15f, 0.001f));
	TestTrue(TEXT("reflected copy preserves raw bool"), UAcUiAppraisals::FindBoolProperty(ReflectedCopy, 91, CopiedBool));
	TestFalse(TEXT("reflected copy raw bool value"), CopiedBool);
	TestTrue(TEXT("reflected copy preserves raw string"), UAcUiAppraisals::FindStringProperty(ReflectedCopy, 16, CopiedStr));
	TestEqual(TEXT("reflected copy raw string value"), CopiedStr, FString(TEXT("Custom Server Tag")));

	// Verify 702 (known empty spells) vs 703 (unknown spells / unknown weapon & ammo type).
	FAcUiAppraisalResult R702;
	TestTrue(TEXT("702 cached"), Appraisal->GetCached(702, R702));
	TestTrue(TEXT("702 spells known"), R702.Magic.bSpellsKnown);
	TestEqual(TEXT("702 zero spells"), R702.Magic.Spells.Num(), 0);
	TestFalse(TEXT("702 raw properties unknown without native appraisal"), R702.bRawPropertiesKnown);

	FAcUiAppraisalResult R703;
	TestTrue(TEXT("703 cached"), Appraisal->GetCached(703, R703));
	TestFalse(TEXT("703 spells unknown"), R703.Magic.bSpellsKnown);
	TestFalse(TEXT("703 weapon type unknown"), R703.Weapon.bWeaponTypeKnown);
	TestFalse(TEXT("703 ammo type unknown"), R703.Weapon.bAmmoTypeKnown);

	// Verify creature 704.
	FAcUiAppraisalResult R704;
	TestTrue(TEXT("704 cached"), Appraisal->GetCached(704, R704));
	TestTrue(TEXT("creature known"), R704.Creature.bKnown);
	TestTrue(TEXT("creature level known"), R704.Creature.bLevelKnown);
	TestEqual(TEXT("creature level 80"), R704.Creature.Level, 80);
	TestEqual(TEXT("creature health"), R704.Creature.Health, 450);
	TestTrue(TEXT("creature attrs known"), R704.Creature.bAttributesKnown);
	TestEqual(TEXT("creature strength"), R704.Creature.Strength, int64(210));
	TestEqual(TEXT("creature self"), R704.Creature.SelfAttribute, int64(75));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiAppraisalDoesNotDisturbTargetHudTest,
	"Mattekar.UI.Appraisal.DoesNotDisturbTargetHud",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiAppraisalDoesNotDisturbTargetHudTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr int64 TargetIid = 801;
	constexpr int64 BackgroundItemIid = 802;

	FHudLayoutTestViewport Viewport;
	UAcUiModel* UiModel = NewObject<UAcUiModel>();
	UAcUiInventoryModel* Inventory = NewObject<UAcUiInventoryModel>();
	UAcMagicDomain* MagicDomain = FAcUiModelTestAccess::MakeMagicDomain();
	UAcUiAppraisals* Appraisal = FAcUiModelTestAccess::MakeUiAppraisals(UiModel, Inventory, MagicDomain->GetModel());
	UAcTargetHudWidget* Hud = CreateWidget<UAcTargetHudWidget>(Viewport.World, UAcTargetHudWidget::StaticClass());
	if (!TestNotNull(TEXT("target hud created"), Hud))
	{
		return false;
	}
	ON_SCOPE_EXIT { Hud->RemoveFromParent(); };
	NewObject<UAcUiWindowManager>()->Present(Hud);
	FAcTargetHudWidgetTestAccess::BindModels(*Hud, *UiModel, *Inventory, *MagicDomain->GetModel());

	UWidget* Details = Hud->WidgetTree->FindWidget(TEXT("TargetDetailsPlate"));
	if (!TestNotNull(TEXT("details plate exists"), Details))
	{
		return false;
	}
	auto DetailsShown = [Details]() { return Details->GetVisibility() != ESlateVisibility::Collapsed; };

	TArray<uint32> Sent;
	bool bTargetKnown = true;
	bool bHasSpacing = false;
	EAcNativeAppraisalDispatch DispatchState = EAcNativeAppraisalDispatch::Pending;
	FAcUiModelTestAccess::SetUiAppraisalTestTransport(*Appraisal,
		[&Sent](uint32 Iid) { Sent.Add(Iid); return EAcNativeGameplayResult::Queued; },
		[&bTargetKnown](uint32 Iid) { return Iid != static_cast<uint32>(TargetIid) || bTargetKnown; },
		[&bHasSpacing]() { return bHasSpacing; },
		[&DispatchState](uint32, double, double&) { return DispatchState; });

	// Player targets a creature (Details folded).
	FAcUiSelection Sel;
	Sel.bValid = true;
	Sel.bHasTarget = true;
	Sel.SelectedIid = TargetIid;
	Sel.Name = TEXT("Drudge Skulker");
	FAcUiModelTestAccess::ChangeSelection(*UiModel, Sel);

	UAcUiAppraisalTestListener* Mod = NewObject<UAcUiAppraisalTestListener>();
	Appraisal->OnAppraisalFinished.AddDynamic(Mod, &UAcUiAppraisalTestListener::HandleAppraisalFinished);

	// Enter world before requesting.
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 99.0);

	// Mod appraises a different item in the background.
	TestTrue(TEXT("mod requests background item"), Appraisal->Request(BackgroundItemIid, Mod));
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 100.0);
	TestEqual(TEXT("background item sent"), Sent.Num(), 1);
	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, MakeItemAppraisal(BackgroundItemIid, TEXT("Silver Ring"), true));
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 100.1);

	TestEqual(TEXT("mod got Silver Ring"), Mod->Results.Num(), 1);
	TestEqual(TEXT("selection unchanged"), UiModel->GetSelection().SelectedIid, TargetIid);
	TestFalse(TEXT("Target Details remain collapsed"), DetailsShown());
	TestEqual(TEXT("LastAppraisal did not switch to background item"), UiModel->GetLastAppraisal().Iid, int64(0));

	// Now player opens Target Details for Drudge Skulker, and mod appraises another item.
	FAcUiAppraisal TargetAppraisal;
	TargetAppraisal.Iid = TargetIid;
	TargetAppraisal.bSuccess = true;
	TargetAppraisal.bHasName = true;
	TargetAppraisal.Name = TEXT("Drudge Skulker");
	TargetAppraisal.bHasCreature = true;
	TargetAppraisal.CreatureHealth = 60;
	TargetAppraisal.CreatureHealthMax = 75;
	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, TargetAppraisal);
	FAcTargetHudWidgetTestAccess::ClickExamine(*Hud);
	TestTrue(TEXT("Target Details now open"), DetailsShown());
	const FString DetailsBefore = Hud->GetDetailsContent().ToText().ToString();
	TestTrue(TEXT("Details show target health"), DetailsBefore.Contains(TEXT("60 / 75")));

	TestTrue(TEXT("mod requests second background item"), Appraisal->Request(803, Mod));
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 101.0);
	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, MakeItemAppraisal(803, TEXT("Copper Amulet"), true));
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 101.1);

	TestEqual(TEXT("mod got Copper Amulet"), Mod->Results.Num(), 2);
	TestEqual(TEXT("selection still Drudge Skulker"), UiModel->GetSelection().SelectedIid, TargetIid);
	TestTrue(TEXT("Target Details remain open"), DetailsShown());
	TestEqual(TEXT("Target Details text undisturbed"), Hud->GetDetailsContent().ToText().ToString(), DetailsBefore);
	TestEqual(TEXT("LastAppraisal still target"), UiModel->GetLastAppraisal().Iid, TargetIid);

	// Mod appraises the CURRENTLY SELECTED target itself: must NOT overwrite LastAppraisal or Target Details.
	TestTrue(TEXT("mod requests currently selected target"), Appraisal->Request(TargetIid, Mod));
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 102.0);
	FAcUiAppraisal ModTargetReply = TargetAppraisal;
	ModTargetReply.CreatureHealth = 42;
	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, ModTargetReply);
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 102.1);

	TestEqual(TEXT("mod received selected target appraisal"), Mod->Results.Num(), 3);
	TestEqual(TEXT("mod sees fresh health 42"), Mod->Results[2].Creature.Health, 42);
	TestEqual(TEXT("LastAppraisal still holds player's 60"), UiModel->GetLastAppraisal().CreatureHealth, 60);
	TestEqual(TEXT("Target Details still undisturbed at 60 / 75"), Hud->GetDetailsContent().ToText().ToString(), DetailsBefore);

	// Player's own Examine on the same target still updates Target Details normally.
	FAcUiModelTestAccess::NotifyUiAppraisalPlayerExamine(*Appraisal, static_cast<uint32>(TargetIid), 103.0);
	FAcUiAppraisal PlayerTargetReply = TargetAppraisal;
	PlayerTargetReply.CreatureHealth = 30;
	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, PlayerTargetReply);
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 103.1);
	TestEqual(TEXT("player examine updates LastAppraisal to 30"), UiModel->GetLastAppraisal().CreatureHealth, 30);
	TestTrue(TEXT("player examine updates Target Details to 30 / 75"),
		Hud->GetDetailsContent().ToText().ToString().Contains(TEXT("30 / 75")));

	// Overlapping same-IID lifecycle: mod dispatches Request(TargetIid), then player also clicks Examine(TargetIid).
	// Reply #1 goes to both Target Details (25 / 75) and mod; Reply #2 (the mod's trailing wire reply, 19 / 75) must
	// be suppressed so Target Details stays at 25 / 75 and does not broadcast a duplicate to the mod.
	TestTrue(TEXT("mod requests TargetIid again"), Appraisal->Request(TargetIid, Mod));
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 104.0);
	FAcUiModelTestAccess::NotifyUiAppraisalPlayerExamine(*Appraisal, static_cast<uint32>(TargetIid), 104.05);
	FAcUiAppraisal OverlapPlayerReply = TargetAppraisal;
	OverlapPlayerReply.CreatureHealth = 25;
	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, OverlapPlayerReply);
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 104.1);
	TestEqual(TEXT("overlap reply #1 updates LastAppraisal to 25"), UiModel->GetLastAppraisal().CreatureHealth, 25);
	TestEqual(TEXT("overlap reply #1 satisfies mod"), Mod->Results.Num(), 4);
	const FString DetailsAfterPlayer = Hud->GetDetailsContent().ToText().ToString();
	TestTrue(TEXT("Target Details show 25 / 75"), DetailsAfterPlayer.Contains(TEXT("25 / 75")));

	FAcUiAppraisal TrailingModReply = TargetAppraisal;
	TrailingModReply.CreatureHealth = 19;
	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, TrailingModReply);
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 104.2);
	TestEqual(TEXT("trailing mod reply #2 suppressed from LastAppraisal"), UiModel->GetLastAppraisal().CreatureHealth, 25);
	TestEqual(TEXT("trailing mod reply #2 leaves Target Details undisturbed"),
		Hud->GetDetailsContent().ToText().ToString(), DetailsAfterPlayer);
	TestEqual(TEXT("trailing mod reply #2 does not duplicate mod callback"), Mod->Results.Num(), 4);

	// Already-dispatched request that ends as Gone must keep suppressing its late wire reply.
	TestTrue(TEXT("mod requests TargetIid before it vanishes"), Appraisal->Request(TargetIid, Mod));
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 105.0);
	bTargetKnown = false;
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 105.1);
	TestEqual(TEXT("vanished dispatched request notifies Gone"), Mod->Results.Num(), 5);
	TestEqual(TEXT("status is Gone"), Mod->Results[4].Status, EAcUiAppraisalStatus::Gone);
	bTargetKnown = true;
	FAcUiAppraisal LateAfterGoneReply = TargetAppraisal;
	LateAfterGoneReply.CreatureHealth = 14;
	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, LateAfterGoneReply);
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 105.2);
	TestEqual(TEXT("late reply after Gone suppressed from LastAppraisal"), UiModel->GetLastAppraisal().CreatureHealth, 25);
	TestEqual(TEXT("late reply after Gone leaves Target Details undisturbed"),
		Hud->GetDetailsContent().ToText().ToString(), DetailsAfterPlayer);
	TestEqual(TEXT("late reply after Gone does not duplicate mod callback"), Mod->Results.Num(), 5);

	// AwaitingSend request that ends as Gone retains tracking until pacer confirms Sent, then suppresses its reply.
	bHasSpacing = true;
	DispatchState = EAcNativeAppraisalDispatch::Pending;
	TestTrue(TEXT("mod requests TargetIid via spaced pacer"), Appraisal->Request(TargetIid, Mod));
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 106.0);
	bTargetKnown = false;
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 106.1);
	TestEqual(TEXT("vanished AwaitingSend notifies Gone"), Mod->Results.Num(), 6);
	TestEqual(TEXT("AwaitingSend status is Gone"), Mod->Results[5].Status, EAcUiAppraisalStatus::Gone);
	TestFalse(TEXT("cancelled AwaitingSend is not pending"), Appraisal->IsPending(TargetIid));
	TestEqual(TEXT("cancelled AwaitingSend queue count 0"), Appraisal->GetQueueCount(), 0);
	bTargetKnown = true;
	DispatchState = EAcNativeAppraisalDispatch::Sent;
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 106.2);
	FAcUiAppraisal LatePacedReply = TargetAppraisal;
	LatePacedReply.CreatureHealth = 11;
	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, LatePacedReply);
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 106.3);
	TestEqual(TEXT("late reply after AwaitingSend->Gone->Sent suppressed"), UiModel->GetLastAppraisal().CreatureHealth, 25);
	TestEqual(TEXT("Target Details still undisturbed after AwaitingSend->Gone->Sent"),
		Hud->GetDetailsContent().ToText().ToString(), DetailsAfterPlayer);
	TestEqual(TEXT("no duplicate callback after AwaitingSend->Gone->Sent"), Mod->Results.Num(), 6);

	// AwaitingSend request that ends as Gone and is then refused/dropped (None) must NOT add a stale suppression.
	DispatchState = EAcNativeAppraisalDispatch::Pending;
	TestTrue(TEXT("mod requests TargetIid before pacer drop"), Appraisal->Request(TargetIid, Mod));
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 107.0);
	bTargetKnown = false;
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 107.1);
	TestEqual(TEXT("vanished dropped AwaitingSend notifies Gone"), Mod->Results.Num(), 7);
	bTargetKnown = true;
	DispatchState = EAcNativeAppraisalDispatch::None;
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 107.2);
	FAcUiAppraisal NormalAfterDropReply = TargetAppraisal;
	NormalAfterDropReply.CreatureHealth = 22;
	FAcUiModelTestAccess::ReceiveAppraisal(*UiModel, NormalAfterDropReply);
	FAcUiModelTestAccess::StepUiAppraisal(*Appraisal, 107.3);
	TestEqual(TEXT("normal reply after dropped AwaitingSend reaches LastAppraisal"),
		UiModel->GetLastAppraisal().CreatureHealth, 22);
	TestTrue(TEXT("normal reply after dropped AwaitingSend updates Target Details"),
		Hud->GetDetailsContent().ToText().ToString().Contains(TEXT("22 / 75")));
	TestEqual(TEXT("normal reply after dropped AwaitingSend does not trigger mod"), Mod->Results.Num(), 7);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiAppraisalRetailKnownObjectTest,
	"Mattekar.UI.Appraisal.RetailKnownObjectState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiAppraisalRetailKnownObjectTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiModel* UiModel = NewObject<UAcUiModel>(GetTransientPackage());
	UAcUiInventoryModel* Inventory = NewObject<UAcUiInventoryModel>(GetTransientPackage());
	UAcUiAppraisals* Appraisal = FAcUiModelTestAccess::MakeUiAppraisals(UiModel, Inventory);

	// Mark inventory snapshot valid and complete with one owned item (2001).
	TArray<FAcUiInventoryItem> Items;
	FAcUiInventoryItem Owned;
	Owned.Iid = 2001;
	Items.Add(Owned);
	Inventory->ReplaceSnapshot(true, true, 0u, 1u, 1u, 1001u, 1u, 0, 100, 0, 10, 0, 10, 0, 1, 0, 1, MoveTemp(Items));

	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	FMemory::Memzero(*Frame);
	Frame->header.player_object_id = 1001u;
	Frame->header.object_count = 1u;
	Frame->objects[0].object_id = 3001u;

	FAcUiSelection Sel;
	Sel.bValid = true;
	Sel.bHasTarget = true;
	Sel.SelectedIid = 4001;
	FAcUiModelTestAccess::SetSelection(*UiModel, Sel);

	TestTrue(TEXT("player id known"), FAcUiModelTestAccess::IsUiAppraisalKnownInRetailState(*Appraisal, 1001u, Frame.Get()));
	TestTrue(TEXT("owned item known"), FAcUiModelTestAccess::IsUiAppraisalKnownInRetailState(*Appraisal, 2001u, Frame.Get()));
	TestTrue(TEXT("world object known"), FAcUiModelTestAccess::IsUiAppraisalKnownInRetailState(*Appraisal, 3001u, Frame.Get()));
	TestTrue(TEXT("selected object known"), FAcUiModelTestAccess::IsUiAppraisalKnownInRetailState(*Appraisal, 4001u, Frame.Get()));
	TestFalse(TEXT("absent object reported unknown (Gone)"), FAcUiModelTestAccess::IsUiAppraisalKnownInRetailState(*Appraisal, 9999u, Frame.Get()));

	// Incomplete active external container, incomplete active vendor, and overflowed trade avoid false Gone.
	FAcUiExternalContainer IncompleteExt;
	IncompleteExt.bActive = true;
	IncompleteExt.bValid = true;
	IncompleteExt.bComplete = false;
	Inventory->ReplaceExternalSnapshot(IncompleteExt, {});
	TestTrue(TEXT("incomplete external container avoids false Gone"),
		FAcUiModelTestAccess::IsUiAppraisalKnownInRetailState(*Appraisal, 9999u, Frame.Get()));
	Inventory->ResetExternalSnapshot();
	TestFalse(TEXT("reset external container restores Gone"),
		FAcUiModelTestAccess::IsUiAppraisalKnownInRetailState(*Appraisal, 9999u, Frame.Get()));

	FAcUiVendor IncompleteVendor;
	IncompleteVendor.bActive = true;
	IncompleteVendor.bValid = true;
	IncompleteVendor.bComplete = false;
	Inventory->ReplaceVendorSnapshot(IncompleteVendor, {});
	TestTrue(TEXT("incomplete vendor avoids false Gone"),
		FAcUiModelTestAccess::IsUiAppraisalKnownInRetailState(*Appraisal, 9999u, Frame.Get()));
	Inventory->ResetVendorSnapshot();

	FAcUiTrade OverflowTrade;
	OverflowTrade.bOpen = true;
	OverflowTrade.bOverflow = true;
	Inventory->ReplaceTrade(MoveTemp(OverflowTrade));
	TestTrue(TEXT("overflowed trade avoids false Gone"),
		FAcUiModelTestAccess::IsUiAppraisalKnownInRetailState(*Appraisal, 9999u, Frame.Get()));
	Inventory->ReplaceTrade(FAcUiTrade{});

	// Truncated world snapshot avoids false Gone.
	Frame->header.object_count = AC_BRIDGE_MAX_OBJECTS;
	TestTrue(TEXT("truncated frame avoids false Gone"), FAcUiModelTestAccess::IsUiAppraisalKnownInRetailState(*Appraisal, 9999u, Frame.Get()));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
