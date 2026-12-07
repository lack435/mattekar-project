#include "AcInscriptionDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInventoryDomain.h"
#include "AcInventoryWidget.h"
#include "AcNotificationsDomain.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiTextArea.h"
#include "ac_bridge_protocol.h"

#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"

// #4010: inscribing an item from the Inventory. An item whose appraisal says it takes an inscription offers Inscribe
// in its menu (enabled when the player may change it, else saying why); Inscribe asks for the words, starting from the
// inscription it has, and sends a change once through the bridge's inscription request; a send the client made has the
// item appraised again, and a refusal says why centre-screen.

namespace AcInscriptionTests
{
	using namespace AcInventoryWidgetTests;

	constexpr int64 RingIid = 0x80000040;
	constexpr int64 StoneIid = 0x80000041;
	constexpr int64 BookIid = 0x80000042;

	struct FSent
	{
		uint32 BridgeEpoch = 0;
		uint32 Iid = 0;
		FString Text;
	};

	/** The Inventory window with the inscription domain attached; requests land in Requests. */
	struct FInscriptionWindow : FSinkWindow
	{
		UAcInscriptionDomain* Inscription = nullptr;
		TArray<FSent> Requests;
		uint32 NextSeq = 0;

		bool OpenWithInscription(FAutomationTestBase& Test)
		{
			if (!Open(Test))
			{
				return false;
			}
			Inscription = NewObject<UAcInscriptionDomain>();
			Inscription->ConnectForTesting(Domain, Notifications,
				[this](uint32 BridgeEpoch, uint32 Iid, const FString& Text, uint32& OutPublishSeq)
				{
					Requests.Add({BridgeEpoch, Iid, Text});
					OutPublishSeq = ++NextSeq;
					return true;
				});
			Domain->SetInscription(Inscription);
			// A ring nobody inscribed, a stone that takes none, a book inscribed by someone else.
			Publish(Model(), {MakeItem(RingIid, TEXT("Gold Ring"), PlayerIid, 0), MakeItem(StoneIid, TEXT("Stone"), PlayerIid, 1),
				MakeItem(BookIid, TEXT("Tome"), PlayerIid, 2)});
			Appraise(RingIid, AC_ITEM_INSCRIPTION_INSCRIBABLE | AC_ITEM_INSCRIPTION_EDITABLE);
			Appraise(StoneIid, 0u);
			Appraise(BookIid, AC_ITEM_INSCRIPTION_INSCRIBABLE, TEXT("For the library."), TEXT("Brannoc"));
			return true;
		}

		/** Iid's appraisal as the bridge publishes it: its inscription record's flags, words and scribe. */
		void Appraise(int64 Iid, uint32 Flags, const TCHAR* Text = TEXT(""), const TCHAR* Scribe = TEXT(""),
			int32 DetailFlags = 0) const
		{
			FAcUiInventoryDetail Detail;
			Detail.Iid = Iid;
			// Publish's player epoch: the model keeps a detail only for the player it holds.
			Detail.PlayerEpoch = 1;
			Detail.State = EAcUiInventoryDetailState::Known;
			Detail.Text = Text;
			Detail.TextState = Detail.Text.IsEmpty() ? 0 : static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
			Detail.Flags = DetailFlags;
			Detail.Extras.Inscription.Flags = AC_ITEM_INSCRIPTION_READ | Flags;
			Detail.Extras.Inscription.ScribeName = Scribe;
			Model().SetItemDetail(Detail);
		}

		/** Iid's menu entry labelled Label, if it has one. */
		TOptional<FAcUiMenuItem> Entry(int64 Iid, const TCHAR* Label) const
		{
			for (const FAcUiMenuItem& Item : Inventory->BuildItemMenuEntries(Iid))
			{
				if (Item.Label.ToString() == Label)
				{
					return Item;
				}
			}
			return {};
		}

		~FInscriptionWindow()
		{
			if (Domain != nullptr)
			{
				Domain->SetInscription(nullptr);
			}
		}
	};
}

// Inscribe is offered only for an item that takes an inscription, enabled when the player may change it and otherwise
// saying why; an inscription too long to read back whole is not offered for change.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInscriptionMenuTest, "Mattekar.UI.Inventory.Inscription.Menu",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInscriptionMenuTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInscriptionTests;
	FInscriptionWindow Window;
	if (!Window.OpenWithInscription(*this))
	{
		return false;
	}
	const TOptional<FAcUiMenuItem> Ring = Window.Entry(RingIid, TEXT("Inscribe..."));
	TestTrue(TEXT("an inscribable item the player may change offers Inscribe, enabled"), Ring.IsSet() && Ring->bEnabled);
	TestFalse(TEXT("an item that takes no inscription offers none"), Window.Entry(StoneIid, TEXT("Inscribe...")).IsSet());
	const TOptional<FAcUiMenuItem> Book = Window.Entry(BookIid, TEXT("Inscribe..."));
	TestTrue(TEXT("someone else's inscription is offered disabled, saying why"), Book.IsSet() && !Book->bEnabled &&
		Book->DisabledReason.ToString().Contains(TEXT("Someone else")));
	TestTrue(TEXT("whose availability says so"),
		Window.Inscription->GetAvailability(BookIid) == EAcInscriptionAvailability::OtherScribe);
	Window.Appraise(RingIid, AC_ITEM_INSCRIPTION_INSCRIBABLE | AC_ITEM_INSCRIPTION_EDITABLE, TEXT("Long words"), TEXT(""),
		AC_ITEM_DETAIL_FLAG_TEXT_TRUNCATED);
	TestTrue(TEXT("a cut inscription can't be changed (the change would cut it)"),
		Window.Inscription->GetAvailability(RingIid) == EAcInscriptionAvailability::TooLong);
	// Appraised before it was picked up (not editable then): carried now, an unsigned item or one the player signed is
	// theirs to change, and only someone else's name keeps it from them.
	Window.Appraise(RingIid, AC_ITEM_INSCRIPTION_INSCRIBABLE);
	TestTrue(TEXT("an unsigned item the player now carries is theirs to inscribe"),
		Window.Inscription->GetAvailability(RingIid) == EAcInscriptionAvailability::Available);
	Window.Appraise(RingIid, AC_ITEM_INSCRIPTION_INSCRIBABLE | AC_ITEM_INSCRIPTION_SCRIBE_IS_PLAYER, TEXT("Mine"),
		TEXT("Aerin"));
	TestTrue(TEXT("so is one the player signed"),
		Window.Inscription->GetAvailability(RingIid) == EAcInscriptionAvailability::Available);
	return true;
}

// Inscribe asks for the words from the inscription the item has; Inscribe sends them once, filtered, for this bridge;
// unchanged words send nothing; a send the client made has the item appraised again; a refusal says why.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInscriptionSendTest, "Mattekar.UI.Inventory.Inscription.Send",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInscriptionSendTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInscriptionTests;
	FInscriptionWindow Window;
	if (!Window.OpenWithInscription(*this))
	{
		return false;
	}
	UAcUiContextMenu* Menu = FAcInventoryWidgetTestAccess::ItemMenu(*Window.Inventory);
	UAcUiConfirmation* Prompt = FAcInventoryWidgetTestAccess::Prompt(*Window.Inventory);
	if (!TestNotNull(TEXT("the item menu"), Menu) || !TestNotNull(TEXT("the prompt"), Prompt))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Menu->Close();
		Prompt->Dismiss();
	};
	Window.Appraise(RingIid, AC_ITEM_INSCRIPTION_INSCRIBABLE | AC_ITEM_INSCRIPTION_EDITABLE |
		AC_ITEM_INSCRIPTION_SCRIBE_IS_PLAYER, TEXT("Old words"), TEXT("Aerin"));
	const auto ChooseInscribe = [&Window, Menu]()
	{
		const int32 Index = Window.Inventory->BuildItemMenuEntries(RingIid).IndexOfByPredicate(
			[](const FAcUiMenuItem& Item) { return Item.Label.ToString() == TEXT("Inscribe..."); });
		UAcUiButton* Button = Window.Inventory->OpenItemMenu(RingIid, FVector2D(300.0, 300.0)) ? Menu->GetItemButton(Index)
			: nullptr;
		if (Button != nullptr)
		{
			Button->OnClicked.Broadcast();
		}
		return Button != nullptr;
	};
	if (!TestTrue(TEXT("the ring's menu offers Inscribe"), ChooseInscribe()))
	{
		return false;
	}
	TestTrue(TEXT("Inscribe asks for words"), Prompt->IsPending() && Prompt->IsAskingText());
	TestEqual(TEXT("starting from the inscription it has"), Prompt->GetText(), FString(TEXT("Old words")));

	// Unchanged: nothing goes.
	Prompt->Confirm();
	TestEqual(TEXT("unchanged words send nothing"), Window.Requests.Num(), 0);

	// The words the player typed, as an inscription carries them (a CRLF is a new line, a tab is dropped).
	ChooseInscribe();
	Prompt->GetTextArea()->SetText(FText::FromString(TEXT("Mine,\r\nforever\t.")));
	Prompt->Confirm();
	TestTrue(TEXT("Inscribe sends once, for this bridge and item, filtered"), Window.Requests.Num() == 1 &&
		Window.Requests[0].BridgeEpoch == 1u && Window.Requests[0].Iid == static_cast<uint32>(RingIid) &&
		Window.Requests[0].Text == TEXT("Mine,\nforever."));
	TestTrue(TEXT("and waits for the bridge"),
		Window.Inscription->GetAvailability(RingIid) == EAcInscriptionAvailability::Busy);

	// Sent: the ring is appraised again (an Inspect of it).
	FAcInscriptionAnswer Sent;
	Sent.Seq = 1u;
	Sent.Result = AC_INSCRIPTION_RESULT_SENT;
	Sent.Iid = static_cast<uint32>(RingIid);
	Window.Inscription->ApplyAnswerForTesting(&Sent);
	TestFalse(TEXT("answered, it no longer waits"), Window.Inscription->IsBusy());
	TestEqual(TEXT("and the ring is appraised again"), Window.Domain->GetPendingDetailIid(), RingIid);

	// Erasing sends empty words; refused, the player hears why, centre-screen.
	TestTrue(TEXT("erasing an inscription sends empty words"), Window.Inscription->Inscribe(RingIid, FString()) &&
		Window.Requests.Num() == 2 && Window.Requests[1].Text.IsEmpty());
	FAcInscriptionAnswer Refused;
	Refused.Seq = 2u;
	Refused.Result = AC_INSCRIPTION_RESULT_REFUSED;
	Refused.Refusal = AC_INSCRIPTION_REFUSAL_OTHER_SCRIBE;
	Refused.Iid = static_cast<uint32>(RingIid);
	Window.Inscription->ApplyAnswerForTesting(&Refused);
	TestTrue(TEXT("a refusal says why"), Window.Line().Contains(TEXT("Someone else inscribed Gold Ring")));
	TestFalse(TEXT("someone else's book can't be inscribed"), Window.Inscription->Inscribe(BookIid, TEXT("Mine")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInscriptionStaleRefreshTest, "Mattekar.UI.Inventory.Inscription.StaleRefresh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInscriptionStaleRefreshTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInscriptionTests;
	FInscriptionWindow Window;
	if (!Window.OpenWithInscription(*this))
	{
		return false;
	}
	TestTrue(TEXT("A cached detail can start a write"), Window.Inscription->Inscribe(RingIid, TEXT("Changed words")));
	FAcInscriptionAnswer Refused;
	Refused.Seq = 1;
	Refused.Result = AC_INSCRIPTION_RESULT_REFUSED;
	Refused.Refusal = AC_INSCRIPTION_REFUSAL_STALE;
	Refused.Iid = static_cast<uint32>(RingIid);
	Window.Inscription->ApplyAnswerForTesting(&Refused);
	TestFalse(TEXT("Stale answer settles the request"), Window.Inscription->IsBusy());
	TestEqual(TEXT("Stale authority requests a fresh appraisal"), Window.Domain->GetPendingDetailIid(), RingIid);
	TestEqual(TEXT("The refused write is not retried automatically"), Window.Requests.Num(), 1);
	TestTrue(TEXT("The player hears that the write was refused"), Window.Line().Contains(TEXT("Couldn't inscribe")));
	Window.Appraise(RingIid, AC_ITEM_INSCRIPTION_INSCRIBABLE | AC_ITEM_INSCRIPTION_SCRIBE_IS_PLAYER,
		TEXT("Server words"), TEXT("Aerin"));
	TestEqual(TEXT("The refreshed server text replaces the stale value"), Window.Inscription->GetInscription(RingIid),
		FString(TEXT("Server words")));
	TestTrue(TEXT("The player can explicitly retry after refresh"), Window.Inscription->Inscribe(RingIid, TEXT("Changed words")));
	TestEqual(TEXT("Only the explicit retry sends again"), Window.Requests.Num(), 2);
	return true;
}

// The words an inscription carries: new lines kept (CRLF or a lone CR is one), other control characters and characters
// Windows-1252 cannot carry dropped, and no more than the item detail reads back whole (511 UTF-8 bytes).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInscriptionFilterTest, "Mattekar.UI.Inventory.Inscription.Filter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInscriptionFilterTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString EAcute = FString::Chr(static_cast<TCHAR>(0x00E9));
	const FString Han = FString::Chr(static_cast<TCHAR>(0x4E2D));
	TestEqual(TEXT("new lines kept, control characters dropped"), UAcInscriptionDomain::FilterText(TEXT("a\r\nb\rc\x01")),
		FString(TEXT("a\nb\nc")));
	TestEqual(TEXT("an accent the code page carries stays"), UAcInscriptionDomain::FilterText(TEXT("caf") + EAcute),
		TEXT("caf") + EAcute);
	TestEqual(TEXT("a character it cannot carry is dropped"), UAcInscriptionDomain::FilterText(TEXT("x") + Han + TEXT("y")),
		FString(TEXT("xy")));
	TestEqual(TEXT("plain words stop at 511"), UAcInscriptionDomain::FilterText(FString::ChrN(600, TEXT('a'))).Len(), 511);
	TestEqual(TEXT("two-byte characters stop where UTF-8 reaches 511"),
		UAcInscriptionDomain::FilterText(FString::ChrN(400, static_cast<TCHAR>(0x00E9))).Len(), 255);
	return true;
}

// The tooltip signs an inscription with its scribe, as retail's examine panel does.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInscriptionTooltipTest, "Mattekar.UI.Inventory.Inscription.Tooltip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInscriptionTooltipTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInscriptionTests;
	FInscriptionWindow Window;
	if (!Window.OpenWithInscription(*this))
	{
		return false;
	}
	const FString Text = Window.Inventory->BuildItemTooltip(BookIid, false).ToText().ToString();
	TestTrue(TEXT("the inscription, signed by its scribe"), Text.Contains(TEXT("For the library.")) &&
		Text.Contains(TEXT("--Brannoc")));
	TestFalse(TEXT("an unsigned item has no signature"),
		Window.Inventory->BuildItemTooltip(RingIid, false).ToText().ToString().Contains(TEXT("--")));
	return true;
}

#endif
