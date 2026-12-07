#include "AcNativeBook.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcShadowState.h"
#include "Misc/AutomationTest.h"
#include "ac_bridge_protocol.h"

#include <bit>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeBookActionsTest,
	"Mattekar.NativeCore.Gameplay.Books.Actions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeBookActionsTest::RunTest(const FString&)
{
	constexpr uint32 Player = 0x50000020;
	constexpr uint32 BookId = 0x80000044;
	constexpr uint32 OtherBook = 0x80000045;
	constexpr uint32 MismatchBook = 0x80000046;
	constexpr uint32 Event = 0xF7B0;
	AcCore::FShadowState World;
	FAcNativeBook Book;
	AcCore::FInboundMessage Message;
	double Now = 1.0;
	TArray<AcCore::EBookActionType> Sent;
	bool bSendSucceeds = true;
	const auto Send = [&](AcCore::EBookActionType Type, uint32, int32, std::string_view)
	{
		Sent.Add(Type);
		return bSendSucceeds;
	};
	const auto Apply = [&](const TArray<uint32>& Words)
	{
		TestTrue(TEXT("fixture decodes"), World.Consume(reinterpret_cast<const uint8*>(Words.GetData()),
			Words.Num() * sizeof(uint32), Message, Now, [&](const AcCore::FInboundMessage& Accepted)
			{
				Book.Observe(World, Accepted, Now);
			}) == AcCore::EInboundDecode::Decoded);
	};
	uint32 Request = 0;
	const auto Command = [&](bool bClose, int32 To, bool bSave = false, std::string Text = {})
	{
		const FAcNativeBookSnapshot& Current = Book.GetSnapshot();
		Book.Apply({Current.BookId, Current.OpenGeneration, ++Request, Current.CurrentPage, To,
			bClose, bSave, MoveTemp(Text)}, Send);
	};
	const auto Empty = [&](uint32 Id)
	{
		Apply({Event, Player, 1, 0xB4, Id, 3, 3, 1000, 0, 0, 0, 0});
	};
	const FAcNativeBookSnapshot& Snapshot = Book.GetSnapshot();
	Apply({AcCore::CreatePlayerMessageType, Player});
	Book.ExpectUse(BookId, 3.0);
	Apply({Event, Player, 1, 0xB4, BookId, 2, 2, 1000, 1, 0xFFFFFFFF, 0, 0, 0, 0, 0, 0});
	Book.Tick(Now, Send);
	TestTrue(TEXT("opening requests omitted text"), Snapshot.bRequestPending &&
		Sent.Num() == 1 && Sent[0] == AcCore::EBookActionType::PageData);
	Command(true, 0);
	TestFalse(TEXT("close works while waiting"), Snapshot.bOpen);
	Book.ExpectUse(BookId, 3.0);
	Apply({Event, Player, 2, 0xB4, BookId, 2, 2, 1000, 1, 0xFFFFFFFF, 0, 0, 1, 0, 0, 0, 0});
	const uint32 NewOpening = Snapshot.OpenGeneration;
	Apply({Event, Player, 3, 0xB8, BookId, 0, 0xFFFFFFFF, 0, 0, 1, 0x00410001});
	TestTrue(TEXT("included-empty text is loaded and a late fetch cannot replace it"),
		Snapshot.bOpen && Snapshot.OpenGeneration == NewOpening && !Snapshot.bRequestPending &&
		Snapshot.Contents.Pages.size() == 1 && Snapshot.Contents.Pages[0].Text.empty());

	Book.ExpectUse(BookId, 3.0);
	Apply({Event, Player, 4, 0xB4, BookId, 2, 2, 1000, 1, 0xFFFFFFFF, 0, 0, 0, 0, 0, 0});
	Book.Tick(Now, Send);
	Apply({Event, Player, 5, 0xB8, BookId, 1, 0xFFFFFFFF, 0, 0, 1, 0x00410001});
	TestTrue(TEXT("a different page reply does not complete the fetch"), Snapshot.bRequestPending);
	Empty(OtherBook);
	Apply({Event, Player, 6, 0xB8, BookId, 0, 0xFFFFFFFF, 0, 0, 1, 0x00410001});
	TestTrue(TEXT("the matching page supplies its text even after unrelated contents"),
		!Snapshot.bRequestPending && Snapshot.Contents.Pages.size() == 1 &&
		Snapshot.Contents.Pages[0].Text == "A");

	const auto OpenOmitted = [&]()
	{
		Book.ExpectUse(BookId, Now + 2.0);
		Apply({Event, Player, 7, 0xB4, BookId, 2, 2, 1000, 1, 0xFFFFFFFF, 0, 0, 0, 0, 0, 0});
		Book.Tick(Now, Send);
	};
	OpenOmitted();
	Command(true, 0);
	const int32 BeforeReplacement = Sent.Num();
	OpenOmitted();
	Now += 7.0;
	Book.Tick(Now, Send);
	TestTrue(TEXT("a replacement fetch waits through the first request's expiry"),
		Sent.Num() == BeforeReplacement && Snapshot.bRequestPending);
	Apply({Event, Player, 8, 0xB8, BookId, 0, 0xFFFFFFFF, 0, 0, 1, 0x00410001});
	TestTrue(TEXT("the expired reply leaves the replacement page pending"),
		Snapshot.bRequestPending && !Snapshot.Contents.Pages[0].TextIncluded);
	Book.Tick(Now, Send);
	TestTrue(TEXT("draining the expired reply releases the replacement fetch"),
		Sent.Num() == BeforeReplacement + 1 && Sent.Last() == AcCore::EBookActionType::PageData);
	Apply({Event, Player, 9, 0xB8, BookId, 0, 0xFFFFFFFF, 0, 0, 1, 0x00420001});
	TestTrue(TEXT("the replacement receives its own page text"),
		!Snapshot.bRequestPending && Snapshot.Contents.Pages[0].Text == "B");

	Book.ExpectUse(OtherBook, Now + 2.0);
	Empty(OtherBook);
	Book.Tick(Now, Send);
	TestTrue(TEXT("opening an empty book sends first add"), !Sent.IsEmpty() &&
		Sent.Last() == AcCore::EBookActionType::AddPage);
	Apply({Event, Player, 4, 0xB6, OtherBook, 0, 1});
	TestTrue(TEXT("add creates one editable author row"), Snapshot.Contents.Pages.size() == 1 &&
		Snapshot.CurrentPage == 0 && Snapshot.Contents.Pages[0].AuthorId == Player);
	Command(false, 1, true, " ");
	TestTrue(TEXT("an own blank page cannot be followed by a new page"), !Snapshot.bRequestPending &&
		Snapshot.LastRefusal == AC_BOOK_REFUSAL_NO_PAGE && Snapshot.Contents.Pages.size() == 1);
	Command(false, 1, true, "A test page.");
	Book.Tick(Now, Send);
	TestTrue(TEXT("turn beyond the end saves the draft before sending add"), Sent.Num() >= 2 &&
		Sent[Sent.Num() - 2] == AcCore::EBookActionType::ModifyPage &&
		Sent.Last() == AcCore::EBookActionType::AddPage);
	Apply({Event, Player, 5, 0xB6, OtherBook, 1, 1});
	TestEqual(TEXT("the accepted new page is selected"), Snapshot.CurrentPage, 1);
	bSendSucceeds = false;
	Command(true, 0, true, "  \n");
	TestTrue(TEXT("a failed deletion keeps the book and row"), Snapshot.bOpen &&
		Snapshot.LastRefusal == AC_BOOK_REFUSAL_UNAVAILABLE && Snapshot.Contents.Pages.size() == 2);
	bSendSucceeds = true;
	Command(false, 0, true, "A second page.");
	Command(false, 1, true, "  \n");
	TestTrue(TEXT("a blank own page sends delete and holds its indices and selection"),
		Snapshot.bRequestPending && Snapshot.CurrentPage == 0 && Snapshot.Contents.Pages.size() == 2 &&
		!Sent.IsEmpty() && Sent.Last() == AcCore::EBookActionType::DeletePage);
	Now += 7.0;
	Book.Tick(Now, Send);
	TestTrue(TEXT("the read deadline cannot unlock an unconfirmed delete"), Snapshot.bRequestPending);
	Apply({Event, Player, 10, 0xB7, OtherBook, 1, 1});
	TestTrue(TEXT("a delete response for a different index keeps the request pending"),
		Snapshot.bRequestPending && Snapshot.Contents.Pages.size() == 2);
	Apply({Event, Player, 11, 0xB7, OtherBook, 0, 0});
	Book.Tick(Now, Send);
	TestTrue(TEXT("a refused delete refreshes before further edits without shifting indices"),
		Snapshot.bRequestPending && Book.IsWaitingForContents(OtherBook) &&
		Sent.Last() == AcCore::EBookActionType::Contents && Snapshot.CurrentPage == 0 &&
		Snapshot.Contents.Pages.size() == 2);
	Command(false, 1);
	TestEqual(TEXT("a turn is refused during the refresh"), Snapshot.LastRefusal, uint32(AC_BOOK_REFUSAL_PENDING));
	Apply({Event, Player, 12, 0xB4, OtherBook, 3, 3, 1000, 2,
		Player, 0, 0, 1, 0x00410001, Player, 0, 0, 1, 0x00420001, 0, 0, 0});
	TestTrue(TEXT("refreshed contents restore the original selection and indices"),
		!Snapshot.bRequestPending && Snapshot.CurrentPage == 0 && Snapshot.Contents.Pages.size() == 2 &&
		Snapshot.Contents.Pages[0].Text == "A" && Snapshot.Contents.Pages[1].Text == "B");
	Command(false, 1, true, "");
	Apply({Event, Player, 13, 0xB7, OtherBook, 0, 1});
	TestTrue(TEXT("a confirmed delete turns to the shifted next page"),
		!Snapshot.bRequestPending && Snapshot.CurrentPage == 0 &&
		Snapshot.Contents.Pages.size() == 1 && Snapshot.Contents.Pages[0].Text == "B");
	Command(true, 0, true, "");
	TestTrue(TEXT("a close can leave a delete awaiting its reply"),
		!Snapshot.bOpen && Sent.Last() == AcCore::EBookActionType::DeletePage);
	Book.ExpectUse(OtherBook, Now + 2.0);
	Apply({Event, Player, 14, 0xB4, OtherBook, 3, 3, 1000, 1, Player, 0, 0, 1, 0x00430001, 0, 0, 0});
	Apply({Event, Player, 15, 0xB7, OtherBook, 0, 1});
	TestTrue(TEXT("a deleted page from an earlier opening cannot change the replacement"),
		Snapshot.bOpen && Snapshot.Contents.Pages.size() == 1 && Snapshot.Contents.Pages[0].Text == "C");

	Book.ExpectUse(MismatchBook, Now + 2.0);
	Empty(MismatchBook);
	Book.Tick(Now, Send);
	Apply({Event, Player, 6, 0xB6, MismatchBook, 1, 1});
	Book.Tick(Now, Send);
	TestTrue(TEXT("mismatch requests contents for this opening"), Book.IsWaitingForContents(MismatchBook) &&
		!Sent.IsEmpty() && Sent.Last() == AcCore::EBookActionType::Contents);
	Now += 7.0;
	Book.Tick(Now, Send);
	TestTrue(TEXT("timeout releases the UI but reserves the untagged reply"), !Snapshot.bRequestPending &&
		Book.IsWaitingForContents(MismatchBook));
	Command(true, 0);
	Empty(MismatchBook);
	TestFalse(TEXT("late contents drains without reopening"), Snapshot.bOpen || Book.IsWaitingForContents(MismatchBook));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeBookApproachRangeTest,
	"Mattekar.NativeCore.Gameplay.Books.ApproachRange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeBookApproachRangeTest::RunTest(const FString&)
{
	constexpr uint32 Player = 0x50000020u;
	constexpr uint32 PlacedBook = 0x80000044u;
	constexpr uint32 OwnedPack = 0x80000045u;
	constexpr uint32 OwnedBook = 0x80000046u;
	constexpr uint32 LooseBook = 0x80000047u;
	constexpr uint32 Cell = 0xBB9F0040u;
	constexpr uint32 Event = 0xF7B0u;
	constexpr uint32 CannotPickUp = 0x04u;
	AcCore::FShadowState World;
	FAcNativeBook Book;
	AcCore::FInboundMessage Message;
	AcCore::FPlayerMovement PlayerMovement;
	AcCore::FPlayerMovementSnapshot Movement{};
	Movement.ObjectId = Player;
	Movement.Position.CellId = Cell;
	double Now = 10.0;
	int32 Sends = 0;
	AcCore::EBookActionType LastAction = AcCore::EBookActionType::Contents;
	std::string LastText;
	bool bSendSucceeds = true;
	const auto Send = [&](AcCore::EBookActionType Type, uint32, int32, std::string_view Text)
	{
		++Sends;
		LastAction = Type;
		LastText = Text;
		return bSendSucceeds;
	};
	const auto Apply = [&](const TArray<uint32>& Words)
	{
		TestTrue(TEXT("fixture decodes"), World.Consume(reinterpret_cast<const uint8*>(Words.GetData()),
			Words.Num() * sizeof(uint32), Message, Now, [&](const AcCore::FInboundMessage& Accepted)
			{
				Book.Observe(World, Accepted, Now);
			}) == AcCore::EInboundDecode::Decoded);
	};
	const auto Place = [&](uint32 Id, uint32 Parent, float East, uint32 DescriptionFlags = 0)
	{
		constexpr uint32 UseRadiusAndContainer = (1u << 5) | (1u << 14);
		Apply({AcCore::CreateObjectMessageType, Id, 0x11,
			AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup, 0,
			Cell, std::bit_cast<uint32>(East), 0, 0, 0x3F800000u, 0, 0, 0, 0x02000001,
			0, 0, 0, 0, 1, UseRadiusAndContainer, 0, 1, 0x2000, DescriptionFlags,
			std::bit_cast<uint32>(3.0f), Parent});
	};
	const auto Open = [&](uint32 Id, bool bTextIncluded, uint32 Author = 0xFFFFFFFFu)
	{
		Book.ExpectUse(Id, Now + 2.0);
		TArray<uint32> Words{Event, Player, 1, 0xB4, Id, 2, 2, 1000, 1, Author, 0, 0,
			static_cast<uint32>(bTextIncluded)};
		if (bTextIncluded)
		{
			Words.Add(0u); // An included, empty page.
		}
		Words.Append({0u, 0u, 0u}); // Inscription, scribe id, and scribe name.
		Apply(Words);
	};
	const auto CheckAt = [&](double Seconds, float East)
	{
		Now = Seconds;
		Movement.Position.Origin.X = East;
		Book.CheckRange(World, PlayerMovement, Movement, Now);
		Book.Tick(Now, Send);
	};
	Apply({AcCore::CreatePlayerMessageType, Player});
	Place(Player, 0, 100.0f);
	Place(PlacedBook, 0, 102.0f, CannotPickUp);
	Place(OwnedPack, Player, 100.0f);
	Place(OwnedBook, OwnedPack, 100.0f, CannotPickUp);
	Place(LooseBook, 0, 102.0f);
	TestTrue(TEXT("the pack makes the book player-owned"), World.IsItemOwned(OwnedBook));
	TestEqual(TEXT("the placed book supplies its range"), AcNativeUseRadius(World, PlacedBook), 3.0);

	const FAcNativeBookSnapshot& Snapshot = Book.GetSnapshot();
	Open(PlacedBook, false);
	CheckAt(10.0, 100.0f);
	TestTrue(TEXT("the open book is awaiting its first page"), Snapshot.bOpen && Snapshot.bRequestPending && Sends == 1);
	CheckAt(11.0, 104.5f);
	TestTrue(TEXT("at the first check the player is within the book's use radius"), Snapshot.bOpen);
	CheckAt(11.5, 110.0f);
	TestTrue(TEXT("leaving before the next check leaves the book open"), Snapshot.bOpen);
	const uint32 BeforeClose = Book.GetRevision();
	CheckAt(12.0, 110.0f);
	TestTrue(TEXT("the range check asks the viewer to close the current opening"), Snapshot.bOpen && Snapshot.bCloseForRange);
	CheckAt(13.0, 110.0f);
	TestEqual(TEXT("the close request publishes exactly once"), Book.GetRevision(), BeforeClose + 1);
	TestEqual(TEXT("leaving the range sends no book action"), Sends, 1);
	Book.Apply({PlacedBook, Snapshot.OpenGeneration, 1, Snapshot.CurrentPage, 0, true, false, {}}, Send);
	TestFalse(TEXT("the viewer's close clears the pending book state"),
		Snapshot.bOpen || Snapshot.bRequestPending || Snapshot.bCloseForRange);
	Apply({Event, Player, 2, 0xB8, PlacedBook, 0, 0xFFFFFFFF, 0, 0, 1, 0x00410001});
	TestFalse(TEXT("the late page reply does not reopen the book"), Snapshot.bOpen);

	Open(PlacedBook, true, Player);
	CheckAt(13.0, 100.0f);
	CheckAt(14.0, 100.0f);
	TestTrue(TEXT("reopening the same book starts a fresh check"), Snapshot.bOpen);
	CheckAt(15.0, 110.0f);
	TestTrue(TEXT("the new opening asks to close independently"), Snapshot.bCloseForRange);
	bSendSucceeds = false;
	Book.Apply({PlacedBook, Snapshot.OpenGeneration, 2, Snapshot.CurrentPage, 0, true, true, "A draft."}, Send);
	TestTrue(TEXT("a save refusal leaves this opening available to retry"),
		Snapshot.bOpen && !Snapshot.bCloseForRange && Snapshot.LastRefusal == AC_BOOK_REFUSAL_UNAVAILABLE);
	bSendSucceeds = true;
	Book.Apply({PlacedBook, Snapshot.OpenGeneration, 3, Snapshot.CurrentPage, 0, true, true, "A draft."}, Send);
	TestTrue(TEXT("the ordinary close sends the draft and closes the book"),
		LastAction == AcCore::EBookActionType::ModifyPage && LastText == "A draft." && !Snapshot.bOpen);

	Open(OwnedBook, true);
	CheckAt(15.0, 100.0f);
	CheckAt(16.0, 150.0f);
	TestTrue(TEXT("a book in the player's own pack stays open while walking away"),
		Snapshot.bOpen && !Snapshot.bCloseForRange);

	Open(LooseBook, true);
	CheckAt(16.0, 100.0f);
	CheckAt(17.0, 150.0f);
	TestTrue(TEXT("a loose pickupable book stays open while walking away"), Snapshot.bOpen && !Snapshot.bCloseForRange);
	return true;
}

#endif
