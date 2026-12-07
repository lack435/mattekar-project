#include "AcMessageShadowDomain.h"
#include "AcRecordedCharacter5261.h"
#include "AcRecordedInventory5290.h"
#include "AcUiModelTestAccess.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderTestAccess.h"
#include "AcInventoryTestAccess.h"
#include "AcPresentationFrame.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

THIRD_PARTY_INCLUDES_START
#include "ac_message_ring.h"
THIRD_PARTY_INCLUDES_END

// ADR 0059 stage 0 (#5023): the shadow domain drains the raw message ring and counts what it read
// by direction and type, the game event and action types included.

/** Points the domain at a test section and drains it (declared a friend in the domain header). */
struct FAcMessageShadowTestAccess
{
	static void Attach(UAcMessageShadowDomain& Domain, const uint8* Section)
	{
		Domain.Payload.SetNumUninitialized(AC_MESSAGE_RING_MAX_PAYLOAD);
		Domain.Section = Section;
		Domain.bOwnsView = false;
		Domain.ReaderAttached = 0;
	}

	static void Drain(UAcMessageShadowDomain& Domain)
	{
		Domain.Drain();
	}

	static void PublishInventory(UAcMessageShadowDomain& Domain, const FAcFrameContextV2& Context)
	{
		Domain.ObserveInventoryWorldPresence(Context.bInWorld);
		if (Domain.DrainForFrame(Context))
		{
			Domain.PublishInventory(Context);
		}
	}

	static FAcCoreCharacterTables& SetUpCharacter(UAcMessageShadowDomain& Domain, FAcBridgeReader& Reader)
	{
		Domain.BridgeReader = &Reader;
		Domain.bTriedCharacterTables = true;
		Domain.CharacterTables.Emplace();
		return Domain.CharacterTables.GetValue();
	}

	static void PublishCharacter(UAcMessageShadowDomain& Domain, const FAcFrameContextV2& Context)
	{
		Domain.ObserveInventoryWorldPresence(Context.bInWorld);
		if (Domain.Drain())
		{
			Domain.PublishCharacter(Context);
		}
	}

	static void Detach(UAcMessageShadowDomain& Domain)
	{
		Domain.Section = nullptr;
	}

	static bool IsHeldBy(const UAcMessageShadowDomain& Domain, uint32 WriterPid, uint64 WriterStartToken)
	{
		return Domain.IsHeldBy(WriterPid, WriterStartToken);
	}

	static const AcCore::FShadowState& State(const UAcMessageShadowDomain& Domain)
	{
		return Domain.Shadow;
	}

	static const TMap<FAcShadowGroup, uint64>& CompareInventory(UAcMessageShadowDomain& Domain,
		const FAcInventorySnapshotState& Inventory, double Time)
	{
		Domain.Comparison.StartSample(Time);
		Domain.Comparison.CompareInventory(Domain.Shadow, Inventory);
		Domain.Comparison.FinishSample();
		return Domain.Comparison.Divergences;
	}

	static uint64 CompareVendor(UAcMessageShadowDomain& Domain, const AcCore::FVendorInfo& Wire,
		const FAcVendorSnapshotState& Vendor, double Time)
	{
		Domain.Comparison.StartSample(Time);
		Domain.Comparison.CompareVendor(Wire, Vendor);
		Domain.Comparison.FinishSample();
		return Domain.Comparison.ChannelStats[static_cast<uint8>(EAcShadowChannel::Vendor)].Divergences;
	}

	static FAcMessageShadowComparison& GetComparison(UAcMessageShadowDomain& Domain)
	{
		return Domain.Comparison;
	}

	static void CompareStoredState(FAcMessageShadowComparison& Comparison, const AcCore::FShadowState& State,
		double Time, const FAcBookSessionState& Book, const FAcJournalSnapshotState& Journal,
		const FAcSocialSnapshotState& Fellowship, const FAcAllegianceSnapshotState& Allegiance)
	{
		Comparison.PlayerId = State.GetPlayerId();
		Comparison.BridgeEpoch = 1u;
		Comparison.Housing = FAcHousingSnapshotState{};
		Comparison.Housing.bValid = true;
		Comparison.Housing.bComplete = true;
		Comparison.Housing.bHasHouse = true;
		Comparison.Housing.PlayerIid = State.GetPlayerId();
		Comparison.Housing.BridgeEpoch = 1u;
		Comparison.Housing.HouseType = 1u;
		Comparison.Housing.PurchaseTime = 12u;
		Comparison.Housing.MaintenanceTime = 34u;
		Comparison.Housing.CellId = 0xDA550001u;
		Comparison.HousingAccess.bValid = true;
		Comparison.HousingAccess.bComplete = true;
		Comparison.HousingAccess.PlayerIid = State.GetPlayerId();
		Comparison.HousingAccess.BridgeEpoch = 1u;
		Comparison.HousingAccess.HarVersion = 0x10000002u;
		Comparison.HousingAccess.bOpenHouse = true;
		Comparison.StartSample(Time);
		Comparison.CompareHousing(State.GetHousing());
		Comparison.CompareBook(State, Book);
		Comparison.CompareContracts(State, Journal);
		Comparison.CompareFellowship(State.GetFellowship(), Fellowship);
		Comparison.CompareAllegiance(*State.GetAllegiance(), Allegiance);
		Comparison.FinishSample();
	}

	static FAcShadowChannelStats Stats(const FAcMessageShadowComparison& Comparison, EAcShadowChannel Channel)
	{
		return Comparison.ChannelStats[static_cast<uint8>(Channel)];
	}

	static void ComparePageAndProperty(FAcMessageShadowComparison& Comparison, const AcCore::FShadowState& State,
		const FAcBookSessionState& Book, const FAcHousingProfileState& Profile, const FAcHousingSnapshotState& House,
		double Time)
	{
		Comparison.PlayerId = State.GetPlayerId();
		Comparison.BridgeEpoch = Profile.BridgeEpoch;
		Comparison.HousingProfile = Profile;
		Comparison.Housing = House;
		Comparison.StartSample(Time);
		Comparison.CompareBook(State, Book);
		Comparison.CompareHousing(State.GetHousing());
		Comparison.FinishSample();
	}
};

static void WriteMessage(TArray<uint8>& Section, uint8 Direction, std::initializer_list<uint32> Words)
{
	TArray<uint32> Message(Words);
	AcMessageRingHeader* Header = reinterpret_cast<AcMessageRingHeader*>(Section.GetData());
	AcMessageRing_Write(Header, Section.GetData() + sizeof(AcMessageRingHeader), Direction, 4, 1.0,
		Message.GetData(), static_cast<uint32>(Message.Num() * sizeof(uint32)));
}

static void SetUpInventoryExtension(AcInventoryExtension& Extension, uint32 BridgeEpoch)
{
	AcInventoryExtensionHeader& Directory = Extension.header;
	Directory.magic = AC_INVENTORY_EXTENSION_MAGIC;
	Directory.schema = AC_INVENTORY_EXTENSION_SCHEMA;
	Directory.byte_size = sizeof(Extension);
	Directory.bridge_epoch = BridgeEpoch;
	Directory.inventory_offset = offsetof(AcInventoryExtension, inventory);
	Directory.inventory_size = sizeof(Extension.inventory);
	Directory.external_offset = offsetof(AcInventoryExtension, external);
	Directory.external_size = sizeof(Extension.external);
	Directory.vendor_offset = offsetof(AcInventoryExtension, vendor);
	Directory.vendor_size = sizeof(Extension.vendor);
	Directory.detail_offset = offsetof(AcInventoryExtension, details);
	Directory.detail_size = sizeof(Extension.details);
	Directory.mailbox_offset = offsetof(AcInventoryExtension, mailbox);
	Directory.mailbox_size = sizeof(Extension.mailbox);
	Directory.results_offset = offsetof(AcInventoryExtension, results);
	Directory.results_size = sizeof(Extension.results);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMessageShadowRowIdentityTest,
	"Mattekar.NativeCore.MessageShadow.RowIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMessageShadowRowIdentityTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Player = 0x50000001u;
	constexpr uint32 BookId = 0x80000003u;
	constexpr uint32 TextX = 0x00580001u;
	AcCore::FShadowState State;
	const auto Consume = [&State](std::initializer_list<uint32> Words)
	{
		const TArray<uint32> Message(Words);
		AcCore::FInboundMessage Decoded{};
		return State.Consume(reinterpret_cast<const uint8*>(Message.GetData()), Message.Num() * sizeof(uint32), Decoded)
			== AcCore::EInboundDecode::Decoded;
	};
	if (!TestTrue(TEXT("create player"), Consume({0xF746u, Player})) ||
		!TestTrue(TEXT("read two loaded pages"), Consume({0xF7B0u, Player, 1u, 0x00B4u, BookId, 2u, 2u, 100u, 2u,
			0u, 0u, 0u, 1u, TextX, 0u, 0u, 0u, 1u, TextX, 0u, 0u, 0u})))
	{
		return false;
	}

	FAcBookSessionState Book;
	Book.BookIid = BookId;
	Book.MaxPages = 2u;
	Book.MaxCharsPerPage = 100u;
	Book.SourcePageCount = 2u;
	Book.CurrentPage = 0;
	Book.Pages.SetNum(2);
	for (FAcBookPageState& Page : Book.Pages)
	{
		Page.bTextIncluded = true;
		Page.Text = TEXT("stale");
	}
	FAcHousingProfileState Profile;
	Profile.bValid = true;
	Profile.bComplete = true;
	Profile.bActive = true;
	Profile.PlayerIid = Player;
	Profile.BridgeEpoch = 1u;
	Profile.HouseType = 1u;
	FAcHousingPaymentState& Payment = Profile.Purchase.AddDefaulted_GetRef();
	Payment.Wcid = 273u;
	Payment.Required = 41u;
	const auto SelectProperty = [&](uint32 Marker, uint32 Property)
	{
		Profile.MarkerIid = Marker;
		Profile.HouseId = Property;
		return Consume({0xF7B0u, Player, 2u, 0x021Du, Marker, Property, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 1u, 0u,
			1u, 42u, 0u, 273u, 0u, 0u, 0u});
	};

	FAcHousingSnapshotState House;
	House.bValid = true;
	House.bComplete = true;
	House.bHasHouse = true;
	House.PlayerIid = Player;
	House.BridgeEpoch = 1u;
	House.HouseType = 2u; // Both wire snapshots give type 1.
	const auto SelectOwnedHouse = [&](uint32 Cell)
	{
		House.CellId = Cell;
		return Consume({0xF7B0u, Player, 3u, 0x0225u, 0u, 0u, 1u, 0u, 0u, 0u, Cell, 0u, 0u, 0u,
			0x3F800000u, 0u, 0u, 0u});
	};

	FAcMessageShadowComparison Comparison;
	const auto Compare = [&](double Time)
	{
		FAcMessageShadowTestAccess::ComparePageAndProperty(Comparison, State, Book, Profile, House, Time);
	};
	if (!TestTrue(TEXT("read first marker profile"), SelectProperty(0x70000001u, 1u)) ||
		!TestTrue(TEXT("read first owned house"), SelectOwnedHouse(0xDA550101u)))
	{
		return false;
	}
	Compare(1.0);
	Book.CurrentPage = 1;
	if (!TestTrue(TEXT("read second marker profile"), SelectProperty(0x70000002u, 2u)) ||
		!TestTrue(TEXT("read second owned house"), SelectOwnedHouse(0xDA550102u)))
	{
		return false;
	}
	Compare(1.6);
	Compare(2.1);
	TestEqual(TEXT("page change restarts grace period"),
		FAcMessageShadowTestAccess::Stats(Comparison, EAcShadowChannel::Books).Divergences, uint64{0});
	TestEqual(TEXT("marker and owned house changes restart their grace periods"),
		FAcMessageShadowTestAccess::Stats(Comparison, EAcShadowChannel::Housing).Divergences, uint64{0});
	Compare(2.7);
	TestEqual(TEXT("the second page mismatch survives its own grace period"),
		FAcMessageShadowTestAccess::Stats(Comparison, EAcShadowChannel::Books).Divergences, uint64{1});
	TestEqual(TEXT("the second payment and house type mismatches survive their own grace periods"),
		FAcMessageShadowTestAccess::Stats(Comparison, EAcShadowChannel::Housing).Divergences, uint64{2});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMessageShadowStoredStateTest,
	"Mattekar.NativeCore.MessageShadow.StoredState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMessageShadowStoredStateTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Player = 0x50000001u;
	constexpr uint32 Peer = 0x50000002u;
	constexpr uint32 BookId = 0x80000003u;
	constexpr uint32 NameA = 0x00410001u; // packed one-character strings
	constexpr uint32 NameB = 0x00420001u;
	constexpr uint32 TextX = 0x00580001u;
	TArray<uint8> Section;
	Section.SetNumZeroed(AC_MESSAGE_RING_SECTION_BYTES);
	AcMessageRing_WriterInit(reinterpret_cast<AcMessageRingHeader*>(Section.GetData()), 1u, 11u);
	UAcMessageShadowDomain* Domain = NewObject<UAcMessageShadowDomain>();
	FAcMessageShadowTestAccess::Attach(*Domain, Section.GetData());
	ON_SCOPE_EXIT { FAcMessageShadowTestAccess::Detach(*Domain); };
	const auto Inbound = [&Section](std::initializer_list<uint32> Words)
	{
		WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, Words);
	};
	Inbound({0xF746u, Player});
	Inbound({0xF7B0u, Player, 1u, 0x0225u, 12u, 34u, 1u, 0u, 0u, 0u, 0xDA550001u, 0u, 0u, 0u,
		0x3F800000u, 0u, 0u, 0u});
	Inbound({0xF7B0u, Player, 2u, 0x0257u, 0x10000002u, 1u, 0u, 0u, 0u});
	Inbound({0xF7B0u, Player, 3u, 0x00B4u, BookId, 2u, 2u, 100u, 1u, Peer, NameB, 0u, 0u, 0u, 0u, 0u});
	Inbound({0xF7B0u, Player, 4u, 0x00B8u, BookId, 0u, Peer, NameB, 0u, 1u, TextX});
	Inbound({0xF7B0u, Player, 5u, 0x0315u, 1u, 17u, 2u, 0u, 0u, 0u, 0u, 0u, 0u});
	Inbound({0xF7B0u, Player, 6u, 0x02BEu, 0x00010002u,
		Player, 0u, 0u, 5u, 100u, 90u, 80u, 100u, 90u, 80u, 0u, NameA,
		Peer, 0u, 0u, 6u, 100u, 90u, 80u, 100u, 90u, 80u, 0u, NameB,
		NameA, Player, 1u, 0u, 0u, 0u, 0u});
	Inbound({0xF7B0u, Player, 7u, 0x02C0u, Peer, 0u, 0u, 6u, 100u, 90u, 80u, 50u, 90u, 80u, 0u, NameB, 3u});
	Inbound({0xF7B0u, Player, 8u, 0x01C9u});
	Inbound({0xF7B0u, Player, 9u, 0x0020u, 0u, 2u, 1u, 0x00000002u,
		Player, 0u, 0u, 0xCu, 0x00010000u, 5u, 0u, 0u, 0u, NameA,
		Player, Peer, 0u, 0u, 0xCu, 0x00010000u, 6u, 0u, 0u, 0u, NameB});
	FAcMessageShadowTestAccess::Drain(*Domain);

	for (const uint32 Event : {0x0020u, 0x01C9u, 0x02BEu, 0x02C0u})
	{
		const FAcShadowMessageCounts Counts = Domain->GetStats().CountsByType.FindRef({AC_MESSAGE_DIR_INBOUND, 0xF7B0u, Event});
		TestEqual(FString::Printf(TEXT("event %04x decoded"), Event), Counts.Decoded, uint64{1});
	}
	const AcCore::FShadowState& State = FAcMessageShadowTestAccess::State(*Domain);
	if (!TestTrue(TEXT("shadow has comparable book and allegiance"), State.GetBook().has_value() && State.GetAllegiance().has_value()))
	{
		return false;
	}
	TestEqual(TEXT("all ten inbound records decoded"), Domain->GetStats().Decoded, uint64{10});
	TestEqual(TEXT("player identity from CreatePlayer"), State.GetPlayerId(), Player);

	FAcBookSessionState Book;
	Book.BookIid = BookId;
	Book.MaxPages = 2u;
	Book.MaxCharsPerPage = 100u;
	Book.SourcePageCount = 1u;
	Book.CurrentPage = 0;
	FAcBookPageState& Page = Book.Pages.AddDefaulted_GetRef();
	Page.AuthorId = Peer;
	Page.Author = TEXT("B");
	Page.Text = TEXT("X");
	Page.bTextIncluded = true;
	FAcJournalSnapshotState Journal;
	Journal.PlayerIid = Player;
	Journal.SourceCount = 2u;
	FAcJournalContractState& Contract = Journal.Contracts.AddDefaulted_GetRef();
	Contract.ContractId = 17u;
	Contract.Stage = 2u;
	Journal.Contracts.AddDefaulted_GetRef().ContractId = 25u; // unknown without a full table
	FAcSocialSnapshotState Fellowship;
	Fellowship.PlayerIid = Player;
	Fellowship.bFellowshipPresent = true;
	Fellowship.LeaderIid = Player;
	// The kind 3 update recomputes the split for the level 5 and 6 roster.
	Fellowship.FellowshipFlags = AC_FELLOWSHIP_SHARE_XP | AC_FELLOWSHIP_EVEN_XP_SPLIT;
	Fellowship.FellowshipName = TEXT("A");
	FAcFellowshipMemberState& PeerRow = Fellowship.Members.AddDefaulted_GetRef();
	PeerRow.ObjectId = Peer;
	PeerRow.Name = TEXT("B");
	PeerRow.Level = 6u;
	PeerRow.MaxHealth = 100u;
	PeerRow.MaxStamina = 90u;
	PeerRow.MaxMana = 80u;
	PeerRow.CurrentHealth = 50u;
	PeerRow.CurrentStamina = 90u;
	PeerRow.CurrentMana = 80u;
	FAcFellowshipMemberState SelfRow = PeerRow;
	SelfRow.ObjectId = Player;
	SelfRow.Name = TEXT("A");
	SelfRow.Level = 5u;
	SelfRow.CurrentHealth = 100u;
	Fellowship.Members.Add(SelfRow); // opposite wire order
	FAcAllegianceSnapshotState Allegiance;
	Allegiance.PlayerIid = Player;
	Allegiance.bPresent = true;
	Allegiance.TotalMembers = 2u;
	Allegiance.TotalFollowers = 1u;
	Allegiance.MonarchIid = Player;
	Allegiance.Rank = 1u;
	Allegiance.Vassals.AddDefaulted_GetRef().ObjectId = Peer;

	FAcMessageShadowComparison& Comparison = FAcMessageShadowTestAccess::GetComparison(*Domain);
	const auto Compare = [&](double Time)
	{
		FAcMessageShadowTestAccess::CompareStoredState(Comparison, State, Time, Book, Journal, Fellowship, Allegiance);
	};
	Compare(1.0);
	Compare(2.1);
	for (const EAcShadowChannel Channel : {EAcShadowChannel::Housing, EAcShadowChannel::Books,
		EAcShadowChannel::Contracts, EAcShadowChannel::Fellowship, EAcShadowChannel::Allegiance})
	{
		const FAcShadowChannelStats Stats = FAcMessageShadowTestAccess::Stats(Comparison, Channel);
		TestEqual(TEXT("domain samples"), Stats.Samples, uint64{2});
		TestTrue(TEXT("domain compared fields"), Stats.Checks > 0);
		TestEqual(TEXT("domain matches"), Stats.Divergences, uint64{0});
	}
	Book.Pages[0].Text = TEXT("stale");
	Journal.Contracts[0].Stage = 3u;
	Fellowship.Members[0].CurrentHealth = 100u;
	Allegiance.TotalMembers = 3u;
	Compare(3.0);
	TestEqual(TEXT("book transient difference"), FAcMessageShadowTestAccess::Stats(Comparison, EAcShadowChannel::Books).Divergences, uint64{0});
	Compare(4.1);
	Compare(5.2);
	for (const EAcShadowChannel Channel : {EAcShadowChannel::Books, EAcShadowChannel::Contracts,
		EAcShadowChannel::Fellowship, EAcShadowChannel::Allegiance})
	{
		TestEqual(TEXT("one sustained episode"), FAcMessageShadowTestAccess::Stats(Comparison, Channel).Divergences, uint64{1});
	}

	Inbound({0xF7B0u, Player, 10u, 0x00A4u, Peer});
	Inbound({0xF7B0u, Player, 11u, 0x0226u, 0u});
	FAcMessageShadowTestAccess::Drain(*Domain);
	TestTrue(TEXT("dismiss removes only the named fellow"), State.GetFellowship().Profile &&
		State.GetFellowship().Profile->Members.size() == 1 && State.GetFellowship().Profile->Members.front().CharacterId == Player);
	TestFalse(TEXT("explicit no-house reply clears ownership"), State.GetHousing().Data.has_value());
	TestFalse(TEXT("no house clears prior access"), State.GetHousing().Access.has_value());
	Inbound({0xF7B0u, Player, 12u, 0x02BFu});
	FAcMessageShadowTestAccess::Drain(*Domain);
	TestFalse(TEXT("disband clears fellowship"), State.GetFellowship().Profile.has_value());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMessageShadowCountsTest,
	"Mattekar.NativeCore.MessageShadow.Counts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMessageShadowCountsTest::RunTest(const FString& Parameters)
{
	TArray<uint8> Section;
	Section.SetNumZeroed(AC_MESSAGE_RING_SECTION_BYTES);
	AcMessageRing_WriterInit(reinterpret_cast<AcMessageRingHeader*>(Section.GetData()), 1u, 11u);

	UAcMessageShadowDomain* Domain = NewObject<UAcMessageShadowDomain>();
	FAcMessageShadowTestAccess::Attach(*Domain, Section.GetData());

	// The section names its writer by pid and process creation time: a reused pid is not the writer.
	TestTrue(TEXT("held by its writer"), FAcMessageShadowTestAccess::IsHeldBy(*Domain, 1u, 11u));
	TestFalse(TEXT("not by a reused pid"), FAcMessageShadowTestAccess::IsHeldBy(*Domain, 1u, 12u));
	TestFalse(TEXT("not by another pid"), FAcMessageShadowTestAccess::IsHeldBy(*Domain, 2u, 11u));

	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF745u, 0x80000001u, 0u});          // create object
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF745u, 0x80000002u, 0u});
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0u, 0x50000001u, 7u, 0x0013u}); // a game event
	WriteMessage(Section, AC_MESSAGE_DIR_OUTBOUND, {0xF7B1u, 3u, 0x00A1u});             // a game action
	FAcMessageShadowTestAccess::Drain(*Domain);

	const FAcMessageShadowStats& Stats = Domain->GetStats();
	TestEqual(TEXT("inbound records"), Stats.InboundRecords, static_cast<uint64>(3));
	TestEqual(TEXT("outbound records"), Stats.OutboundRecords, static_cast<uint64>(1));
	TestEqual(TEXT("inbound bytes"), Stats.InboundBytes, static_cast<uint64>(12 + 12 + 16));
	const FAcShadowMessageCounts Creates = Stats.CountsByType.FindRef({AC_MESSAGE_DIR_INBOUND, 0xF745u, 0u});
	TestEqual(TEXT("object creates counted"), Creates.Records, uint64{2});
	TestEqual(TEXT("truncated object creates counted as malformed"), Creates.Malformed, uint64{2});
	TestTrue(TEXT("the game event counted by its event type"),
		Stats.CountsByType.Contains({AC_MESSAGE_DIR_INBOUND, 0xF7B0u, 0x0013u}));
	TestTrue(TEXT("the game action counted by its action type"),
		Stats.CountsByType.Contains({AC_MESSAGE_DIR_OUTBOUND, 0xF7B1u, 0x00A1u}));

	// Records written after a drain are read by the next one, once.
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF747u, 0x80000001u, 1u});
	FAcMessageShadowTestAccess::Drain(*Domain);
	FAcMessageShadowTestAccess::Drain(*Domain);
	TestEqual(TEXT("one more inbound record"), Stats.InboundRecords, static_cast<uint64>(4));
	const FAcShadowMessageCounts Deletes = Stats.CountsByType.FindRef({AC_MESSAGE_DIR_INBOUND, 0xF747u, 0u});
	TestEqual(TEXT("object delete decoded once"), Deletes.Decoded, uint64{1});
	TestEqual(TEXT("no laps"), Stats.Laps, 0u);

	// An out-of-world transition (OnBridgeLost while the same client writes on) neither replays nor
	// skips: the reader keeps its place.
	Domain->OnBridgeLost();
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF747u, 0x80000002u, 1u});
	FAcMessageShadowTestAccess::Drain(*Domain);
	TestEqual(TEXT("exactly the new record after OnBridgeLost"), Stats.InboundRecords, static_cast<uint64>(5));

	// A restarted writer (a new client or a reloaded bridge) is read from its first record.
	AcMessageRing_WriterInit(reinterpret_cast<AcMessageRingHeader*>(Section.GetData()), 2u, 22u);
	WriteMessage(Section, AC_MESSAGE_DIR_OUTBOUND, {0xF7B1u, 1u, 0x00A1u});
	FAcMessageShadowTestAccess::Drain(*Domain);
	TestEqual(TEXT("the new epoch's record read"), Stats.OutboundRecords, static_cast<uint64>(2));
	TestEqual(TEXT("the inbound count unchanged by the restart"), Stats.InboundRecords, static_cast<uint64>(5));
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0u, 0x50000001u, 8u, 0x10013u});
	FAcMessageShadowTestAccess::Drain(*Domain);
	const FAcShadowMessageCounts UnknownEvent = Stats.CountsByType.FindRef({AC_MESSAGE_DIR_INBOUND, 0xF7B0u, 0x10013u});
	TestEqual(TEXT("unknown event counted by its full event type"), UnknownEvent.Unknown, uint64{1});

	FAcMessageShadowTestAccess::Detach(*Domain);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMessageShadowStateTest,
	"Mattekar.NativeCore.MessageShadow.State",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMessageShadowStateTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Player = 0x50001234u;
	constexpr uint32 Pack = 0x80000011u;
	constexpr uint32 Item = 0x80000022u;
	TArray<uint8> Section;
	Section.SetNumZeroed(AC_MESSAGE_RING_SECTION_BYTES);
	AcMessageRingHeader* Header = reinterpret_cast<AcMessageRingHeader*>(Section.GetData());
	AcMessageRing_WriterInit(Header, 1u, 11u);

	UAcMessageShadowDomain* Domain = NewObject<UAcMessageShadowDomain>();
	FAcMessageShadowTestAccess::Attach(*Domain, Section.GetData());
	// Minimal PlayerDescription with one regular item and one pack, then move the item into the pack.
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND,
		{0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 2, Item, 0, Pack, 1, 0});
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 2, 0x22, Item, Pack, 0, 0});
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 3, 0x2C1, 7});
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 4, 0x22, Item}); // truncated put
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 5, 0xFFFF0001}); // unknown
	WriteMessage(Section, AC_MESSAGE_DIR_OUTBOUND, {0xF7B1, 7, 0x1B, Item}); // request only
	FAcMessageShadowTestAccess::Drain(*Domain);

	const AcCore::FShadowState& State = FAcMessageShadowTestAccess::State(*Domain);
	TestEqual(TEXT("player seeded by PlayerDescription"), State.GetPlayerId(), Player);
	TestEqual(TEXT("decoded"), Domain->GetStats().Decoded, uint64(3));
	TestEqual(TEXT("malformed known type"), Domain->GetStats().Malformed, uint64(1));
	TestEqual(TEXT("unknown type"), Domain->GetStats().Unknown, uint64(1));
	TestEqual(TEXT("outbound requests counted but do not mutate state"), Domain->GetStats().OutboundRecords, uint64(1));
	if (!TestTrue(TEXT("inventory move and spell applied"), State.GetItems().count(Item) == 1 &&
		State.GetQualities() && State.GetQualities()->Spellbook.Entries.count(7) == 1))
	{
		FAcMessageShadowTestAccess::Detach(*Domain);
		return false;
	}
	TestEqual(TEXT("truncated move and outbound drop left the parent alone"), State.GetItems().at(Item).ParentId, Pack);
	TestTrue(TEXT("unknown event preserves its full opcode and recipient"),
		Domain->GetStats().DecodeGaps.Contains({0xF7B0, 0xFFFF0001, Player, FName(TEXT("unknown"))}));

	FAcInventorySnapshotState Retail{};
	Retail.PlayerIid = Player;
	FAcInventoryNodeState& RetailPack = Retail.Nodes.AddDefaulted_GetRef();
	RetailPack.Iid = Pack;
	RetailPack.ParentIid = Player;
	FAcInventoryNodeState& RetailItem = Retail.Nodes.AddDefaulted_GetRef();
	RetailItem.Iid = Item;
	RetailItem.ParentIid = Pack;
	TestTrue(TEXT("matching snapshot"), FAcMessageShadowTestAccess::CompareInventory(*Domain, Retail, 1.0).IsEmpty());
	RetailItem.ParentIid = Player;
	TestTrue(TEXT("one lagging frame is not a divergence"),
		FAcMessageShadowTestAccess::CompareInventory(*Domain, Retail, 2.0).IsEmpty());
	RetailItem.ParentIid = Pack;
	TestTrue(TEXT("snapshot caught up"), FAcMessageShadowTestAccess::CompareInventory(*Domain, Retail, 2.5).IsEmpty());
	RetailItem.ParentIid = Player;
	FAcMessageShadowTestAccess::CompareInventory(*Domain, Retail, 3.0);
	const auto& Differences = FAcMessageShadowTestAccess::CompareInventory(*Domain, Retail, 4.1);
	TestTrue(TEXT("settled mismatch grouped by move event, item and field"),
		Differences.Contains({0xF7B0, 0x22, Item, FName(TEXT("parent"))}));

	AcCore::FVendorInfo WireVendor{};
	WireVendor.VendorId = 0x70000001;
	FAcVendorSnapshotState RetailVendor{};
	RetailVendor.VendorIid = WireVendor.VendorId;
	RetailVendor.CurrencyWcid = 0x111;
	FAcMessageShadowTestAccess::CompareVendor(*Domain, WireVendor, RetailVendor, 5.0);
	TestEqual(TEXT("ordinary currency matches the bridge's default Pyreal"),
		FAcMessageShadowTestAccess::CompareVendor(*Domain, WireVendor, RetailVendor, 6.1), uint64(0));
	RetailVendor.bAlternateCurrency = true;
	FAcMessageShadowTestAccess::CompareVendor(*Domain, WireVendor, RetailVendor, 7.0);
	TestEqual(TEXT("disagreement about alternate currency is still reported"),
		FAcMessageShadowTestAccess::CompareVendor(*Domain, WireVendor, RetailVendor, 8.1), uint64(1));

	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 8, 0x29, 1, 10, 1, 10});
	FAcMessageShadowTestAccess::Drain(*Domain);
	TestTrue(TEXT("title table decoded into shadow state"), State.GetTitles() &&
		State.GetTitles()->DisplayTitleId == 10 && State.GetTitles()->TitleIds.size() == 1);

	AcMessageRing_WriterInit(Header, 2u, 22u);
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF746, Player});
	FAcMessageShadowTestAccess::Drain(*Domain);
	TestEqual(TEXT("same character can enter with a fresh model"), State.GetPlayerId(), Player);
	TestTrue(TEXT("writer epoch discarded old inventory and qualities"),
		State.GetItems().empty() && !State.GetQualities() && !State.GetTitles());
	FAcMessageShadowTestAccess::Detach(*Domain);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDomainInventorySourceTest,
	"Mattekar.NativeCore.DomainSources.Inventory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDomainInventorySourceTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* Source = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.DomainSource.Inventory"));
	if (!TestNotNull(TEXT("inventory source console variable"), Source))
	{
		return false;
	}
	if ((Source->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
	{
		TestEqual(TEXT("Retail inventory defaults to core"), Source->GetString(), FString(TEXT("core")));
	}
	const FString Previous = Source->GetString();
	const bool bWasConsoleOverride = (Source->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
	ON_SCOPE_EXIT
	{
		if (bWasConsoleOverride)
		{
			Source->Set(*Previous, ECVF_SetByConsole);
		}
		else
		{
			Source->Unset(ECVF_SetByConsole);
		}
	};
	Source->Set(TEXT("bridge"), ECVF_SetByConsole);

	constexpr uint32 Player = 0x50001234u;
	constexpr uint32 Pack = 0x80000011u;
	constexpr uint32 Item = 0x80000022u;
	constexpr uint32 Sibling = 0x80000023u;
	constexpr uint32 MainItem = 0x80000024u;
	constexpr uint32 BridgeEpoch = 7;
	TArray<uint8> Section;
	Section.SetNumZeroed(AC_MESSAGE_RING_SECTION_BYTES);
	AcMessageRingHeader* Header = reinterpret_cast<AcMessageRingHeader*>(Section.GetData());
	AcMessageRing_WriterInit(Header, 1u, 11u);
	UAcMessageShadowDomain* Shadow = NewObject<UAcMessageShadowDomain>();
	FAcMessageShadowTestAccess::Attach(*Shadow, Section.GetData());
	ON_SCOPE_EXIT { FAcMessageShadowTestAccess::Detach(*Shadow); };
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND,
		{0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 4, Item, 0, Sibling, 0, Pack, 1, MainItem, 0, 0});
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 2, 0x22, Item, Pack, 0, 0});
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 3, 0x22, Sibling, Pack, 1, 0});

	const TUniquePtr<AcBridgeShared> Shared = MakeUnique<AcBridgeShared>();
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 4, 0x197, 1, Item, 4, 0});
	AcInventoryExtension& Extension = Shared->inventory_extension;
	SetUpInventoryExtension(Extension, BridgeEpoch);
	AcInventorySnapshot& Retail = Extension.inventory;
	Retail.header.seq = 2;
	Retail.header.schema = AC_INVENTORY_SNAPSHOT_SCHEMA;
	Retail.header.byte_size = sizeof(Retail);
	Retail.header.flags = AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_COMPLETE;
	Retail.header.generation_lo = 2;
	Retail.header.player_epoch = 5;
	Retail.header.player_iid = Player;
	Retail.header.item_capacity = 24;
	Retail.header.container_capacity = 7;
	Retail.header.node_count = 4;
	Retail.header.declared_node_count = 4;
	Retail.header.direct_count = 2;
	Retail.header.recursive_count = 4;
	Retail.nodes[0].iid = Pack;
	Retail.nodes[0].parent_iid = Player;
	Retail.nodes[0].parent_kind = AC_INVENTORY_PARENT_PLAYER;
	Retail.nodes[0].slot_kind = AC_INVENTORY_SLOT_CONTAINER;
	Retail.nodes[1].iid = Item;
	Retail.nodes[1].parent_iid = Pack;
	Retail.nodes[1].parent_kind = AC_INVENTORY_PARENT_CONTAINER;
	Retail.nodes[1].slot_kind = AC_INVENTORY_SLOT_ITEM;
	Retail.nodes[1].depth = 1;
	Retail.nodes[1].stack_size = 4;
	Retail.nodes[1].metadata_flags = AC_INVENTORY_META_STACK;
	Retail.nodes[2] = Retail.nodes[1];
	Retail.nodes[2].iid = Sibling;
	Retail.nodes[2].ordinal = 1;
	Retail.nodes[2].stack_size = 0;
	Retail.nodes[2].metadata_flags = 0;
	Retail.nodes[3].iid = MainItem;
	Retail.nodes[3].parent_iid = Player;
	Retail.nodes[3].parent_kind = AC_INVENTORY_PARENT_PLAYER;
	Retail.nodes[3].slot_kind = AC_INVENTORY_SLOT_ITEM;

	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared.Get());
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	FAcFrameContextV2 Context{};
	Context.Reader = &Reader;
	Context.BridgeEpoch = BridgeEpoch;
	Context.PlayerGuid = Player;
	Context.bInWorld = true;
	UAcInventoryDomain* Inventory = NewObject<UAcInventoryDomain>();
	UAcUiInventoryModel& Model = FAcInventoryDomainTestAccess::EnsureModel(*Inventory);
	FAcMessageShadowTestAccess::PublishInventory(*Shadow, Context);
	FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
	FAcUiInventoryItem RetailPack{};
	FAcUiInventoryItem RetailItem{};
	TestTrue(TEXT("bridge model is valid and complete"), Model.IsValid() && Model.IsComplete());
	TestTrue(TEXT("bridge exposes the pack"), Model.FindItem(Pack, RetailPack));
	TestTrue(TEXT("bridge exposes the nested item"), Model.FindItem(Item, RetailItem));
	TestEqual(TEXT("bridge carries its transaction epoch"), Model.GetPlayerEpoch(), 5u);
	const int32 RetailCount = Model.GetItemCount();
	const int32 RetailDirectCount = Model.GetDirectCount();
	const uint64 BeforeFlip = Model.GetSnapshotApplyCount();

	Source->Set(TEXT("core"), ECVF_SetByConsole);
	FAcMessageShadowTestAccess::PublishInventory(*Shadow, Context);
	FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
	FAcUiInventoryItem CorePack{};
	FAcUiInventoryItem CoreItem{};
	TestEqual(TEXT("flip consumes a publish even when both source sequences are 2"),
		Model.GetSnapshotApplyCount(), BeforeFlip + 1);
	TestTrue(TEXT("core model is valid and complete"), Model.IsValid() && Model.IsComplete());
	TestEqual(TEXT("same item count"), Model.GetItemCount(), RetailCount);
	TestEqual(TEXT("same direct count"), Model.GetDirectCount(), RetailDirectCount);
	TestTrue(TEXT("core exposes the pack"), Model.FindItem(Pack, CorePack));
	TestTrue(TEXT("core exposes the nested item"), Model.FindItem(Item, CoreItem));
	TestTrue(TEXT("same pack UI row"), FAcUiInventoryItem::StaticStruct()->CompareScriptStruct(
		&CorePack, &RetailPack, 0));
	TestTrue(TEXT("same nested item UI row"), FAcUiInventoryItem::StaticStruct()->CompareScriptStruct(
		&CoreItem, &RetailItem, 0));
	TestEqual(TEXT("core graph carries the retail transaction epoch"), Model.GetPlayerEpoch(), 5u);
	TestEqual(TEXT("core graph carries the retail transaction generation"), Model.GetGeneration(), int64{2});

	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 5, 0x22, Item, Pack, 1, 0});
	FAcMessageShadowTestAccess::PublishInventory(*Shadow, Context);
	FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
	TestTrue(TEXT("wire move within the same pack retains the item"), Model.FindItem(Item, CoreItem));
	TestEqual(TEXT("wire move within the same pack takes its new slot"), CoreItem.Ordinal, 1);
	FAcUiInventoryItem CoreSibling{};
	TestTrue(TEXT("wire reorder retains the displaced row"), Model.FindItem(Sibling, CoreSibling));
	TestEqual(TEXT("wire reorder shifts the displaced row"), CoreSibling.Ordinal, 0);

	// Retail publishes the first reorder just before the ring delivers a second.
	Retail.header.seq = 4;
	Retail.header.generation_lo = 3;
	Retail.nodes[1].ordinal = 1;
	Retail.nodes[2].ordinal = 0;
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 6, 0x22, Item, Pack, 0, 0});
	FAcMessageShadowTestAccess::PublishInventory(*Shadow, Context);
	FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
	TestTrue(TEXT("the current drain retains the moved item"), Model.FindItem(Item, CoreItem));
	TestTrue(TEXT("the current drain retains the displaced item"), Model.FindItem(Sibling, CoreSibling));
	TestEqual(TEXT("a new wire placement survives an earlier retail sample"), CoreItem.Ordinal, 0);
	TestEqual(TEXT("the surviving placement shifts the displaced item"), CoreSibling.Ordinal, 1);
	TestEqual(TEXT("the projection keeps the sampled mailbox generation"), Model.GetGeneration(), int64{3});

	Retail.header.seq = 5;
	FAcMessageShadowTestAccess::PublishInventory(*Shadow, Context);
	TestTrue(TEXT("an in-flight publication keeps the last complete envelope"), Reader.HasCoreInventory());
	Retail.header.seq = 6;
	Retail.header.schema = 0;
	FAcMessageShadowTestAccess::PublishInventory(*Shadow, Context);
	FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
	TestFalse(TEXT("a stable malformed envelope invalidates the core projection"), Reader.HasCoreInventory());
	TestFalse(TEXT("a malformed envelope cannot provide an actionable model"), Model.IsValid());

	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 7, 0x22, Sibling, Pack, 0, 0});
	Retail.header.seq = 8;
	Retail.header.schema = AC_INVENTORY_SNAPSHOT_SCHEMA;
	Retail.header.generation_lo = 5;
	FAcMessageShadowTestAccess::PublishInventory(*Shadow, Context);
	FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
	TestTrue(TEXT("valid envelope restores core availability"), Reader.HasCoreInventory());
	TestEqual(TEXT("recovery uses the current mailbox generation"), Model.GetGeneration(), int64{5});
	TestTrue(TEXT("fresh envelope retains the reordered item"), Model.FindItem(Item, CoreItem));
	TestEqual(TEXT("fresh retail order includes shifts made after the wire insertion"), CoreItem.Ordinal, 1);

	Context.bInWorld = false;
	FAcMessageShadowTestAccess::PublishInventory(*Shadow, Context);
	Shadow->OnBridgeLost();
	FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
	TestFalse(TEXT("core withholds the graph while out of world"), Reader.HasCoreInventory());
	Context.bInWorld = true;
	FAcMessageShadowTestAccess::PublishInventory(*Shadow, Context);
	FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
	TestTrue(TEXT("core recovers after one missing world frame"), Reader.HasCoreInventory());

	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 8, 0x22, Sibling, Player, 0, 0});
	FAcMessageShadowTestAccess::PublishInventory(*Shadow, Context);
	FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
	FAcUiInventoryItem CoreMainItem{};
	TestTrue(TEXT("cross-pack insertion retains the destination sibling"), Model.FindItem(MainItem, CoreMainItem));
	TestEqual(TEXT("cross-pack insertion shifts the destination sibling"), CoreMainItem.Ordinal, 1);
	TestTrue(TEXT("cross-pack removal retains the source sibling"), Model.FindItem(Item, CoreItem));
	TestEqual(TEXT("cross-pack removal shifts the source sibling"), CoreItem.Ordinal, 0);

	// Move the same item back and insert a different item before the new sample.
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 9, 0x22, Sibling, Pack, 1, 0});
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 10, 0x22, Item, Player, 0, 0});
	FAcMessageShadowTestAccess::PublishInventory(*Shadow, Context);
	FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
	TestTrue(TEXT("core update reaches the model"), Model.FindItem(Item, CoreItem));
	TestEqual(TEXT("core uses its own parent update"), CoreItem.ParentIid, static_cast<int64>(Player));
	TestEqual(TEXT("the new item takes the destination slot"), CoreItem.Ordinal, 0);
	TestTrue(TEXT("the item that moved back stays in the pack"), Model.FindItem(Sibling, CoreSibling));
	TestEqual(TEXT("the item that moved back shifts after the next removal"), CoreSibling.Ordinal, 0);
	TestTrue(TEXT("the original main-pack item is retained"), Model.FindItem(MainItem, CoreMainItem));
	TestEqual(TEXT("the original main-pack item shifts once"), CoreMainItem.Ordinal, 1);

	const auto CheckVacatedMainSlot = [&](const TCHAR* Label)
	{
		FAcMessageShadowTestAccess::PublishInventory(*Shadow, Context);
		FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
		TestTrue(Label, Model.FindItem(MainItem, CoreMainItem));
		TestEqual(Label, CoreMainItem.Ordinal, 0);
	};
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 11, 0x23, Item, 0x180});
	CheckVacatedMainSlot(TEXT("wielding the inserted item closes its main-pack slot"));
	TestTrue(TEXT("the item reaches the paper doll"), Model.FindItem(Item, CoreItem) && CoreItem.bWielded);

	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 12, 0x22, Item, Player, 0, 0});
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0x24, Item});
	CheckVacatedMainSlot(TEXT("removing the inserted item closes its main-pack slot"));
	TestFalse(TEXT("the removed item leaves the inventory"), Model.FindItem(Item, CoreItem));

	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 13, 0x22, Item, Player, 0, 0});
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 14, 0x019A, Item});
	CheckVacatedMainSlot(TEXT("dropping the inserted item closes its main-pack slot"));
	TestFalse(TEXT("the dropped item leaves the inventory"), Model.FindItem(Item, CoreItem));

	constexpr uint32 Recipient = 0x80000025u;
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 15, 0x22, Item, Player, 0, 0});
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0x24, Item});
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 16, 0x22, Item, Recipient, 0, 0});
	CheckVacatedMainSlot(TEXT("giving the inserted item closes its main-pack slot"));
	TestFalse(TEXT("the recipient's item leaves the owned inventory"), Model.FindItem(Item, CoreItem));

	// The sample still orders Sibling before Item. ViewContents reverses them
	// without changing their parent or slot kind.
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 17, 0x22, Item, Pack, 1, 0});
	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 18, 0x0196, Pack, 2, Item, 0, Sibling, 0});
	FAcMessageShadowTestAccess::PublishInventory(*Shadow, Context);
	FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
	TestTrue(TEXT("the contents update keeps the item in the pack"), Model.FindItem(Item, CoreItem));
	TestEqual(TEXT("the contents update orders the item first"), CoreItem.Ordinal, 0);
	TestTrue(TEXT("the contents update keeps the sibling in the pack"), Model.FindItem(Sibling, CoreSibling));
	TestEqual(TEXT("the contents update orders the sibling second"), CoreSibling.Ordinal, 1);

	WriteMessage(Section, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 19, 0x0196, Pack, 2, MainItem, 0, Item, 0});
	FAcMessageShadowTestAccess::PublishInventory(*Shadow, Context);
	FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
	TestFalse(TEXT("the replacement contents drops the omitted sibling"), Model.FindItem(Sibling, CoreSibling));
	TestTrue(TEXT("the replacement contents includes the new item"), Model.FindItem(MainItem, CoreMainItem));
	TestEqual(TEXT("the new contents item comes from the main pack"), CoreMainItem.ParentIid, static_cast<int64>(Pack));
	TestEqual(TEXT("the replacement contents orders the new item first"), CoreMainItem.Ordinal, 0);
	TestTrue(TEXT("the replacement contents retains the old item"), Model.FindItem(Item, CoreItem));
	TestEqual(TEXT("the replacement contents orders the old item second"), CoreItem.Ordinal, 1);
	TestEqual(TEXT("the contents update still uses the sampled generation"), Model.GetGeneration(), int64{5});

	++Header->records_dropped;
	FAcMessageShadowTestAccess::PublishInventory(*Shadow, Context);
	FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
	TestFalse(TEXT("lost core messages invalidate the core projection"), Reader.HasCoreInventory());
	TestTrue(TEXT("lost core messages restore the bridge graph"), Model.FindItem(Item, CoreItem));
	TestEqual(TEXT("fallback reads the bridge parent"), CoreItem.ParentIid, static_cast<int64>(Pack));

	Source->Set(TEXT("bridge"), ECVF_SetByConsole);
	FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
	TestTrue(TEXT("the bridge override retains the item after fallback"), Model.FindItem(Item, CoreItem));
	TestEqual(TEXT("bridge parent restored"), CoreItem.ParentIid, static_cast<int64>(Pack));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventorySourceRecordingTest,
	"Mattekar.NativeCore.DomainSource.RecordedInventory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventorySourceRecordingTest::RunTest(const FString& Parameters)
{
	using namespace AcRecordedInventory;
	IConsoleVariable* Source = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.DomainSource.Inventory"));
	if (!TestNotNull(TEXT("Inventory source"), Source))
	{
		return false;
	}
	const FString Previous = Source->GetString();
	const bool bHadOverride = (Source->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
	ON_SCOPE_EXIT
	{
		if (bHadOverride)
		{
			Source->Set(*Previous, ECVF_SetByConsole);
		}
		else
		{
			Source->Unset(ECVF_SetByConsole);
		}
	};
	constexpr uint32 BridgeEpoch = 7;
	constexpr uint32 PlayerEpoch = 2;
	const TUniquePtr<AcBridgeShared> Shared = MakeUnique<AcBridgeShared>();
	SetUpInventoryExtension(Shared->inventory_extension, BridgeEpoch);
	AcInventorySnapshot& Retail = Shared->inventory_extension.inventory;
	Retail.header.schema = AC_INVENTORY_SNAPSHOT_SCHEMA;
	Retail.header.byte_size = sizeof(Retail);
	Retail.header.flags = AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_COMPLETE;
	Retail.header.player_iid = Retail.header.root_iid = Player;
	Retail.header.player_epoch = PlayerEpoch;
	Retail.header.item_capacity = 100;
	Retail.header.container_capacity = 7;
	Retail.header.maximum_burden = 15000;

	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared.Get());
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	FAcFrameContextV2 Context{};
	Context.Reader = &Reader;
	Context.BridgeEpoch = BridgeEpoch;
	Context.PlayerGuid = Player;
	Context.bInWorld = true;
	TArray<uint8> Ring;
	Ring.SetNumZeroed(AC_MESSAGE_RING_SECTION_BYTES);
	AcMessageRingHeader* RingHeader = reinterpret_cast<AcMessageRingHeader*>(Ring.GetData());
	AcMessageRing_WriterInit(RingHeader, 1, 11);
	UAcMessageShadowDomain* Shadow = NewObject<UAcMessageShadowDomain>();
	FAcMessageShadowTestAccess::Attach(*Shadow, Ring.GetData());
	ON_SCOPE_EXIT { FAcMessageShadowTestAccess::Detach(*Shadow); };
	UAcInventoryDomain* Inventory = NewObject<UAcInventoryDomain>();
	UAcUiInventoryModel& Model = FAcInventoryDomainTestAccess::EnsureModel(*Inventory);
	const auto Replay = [&](const TArray<uint8>& Message)
	{
		AcMessageRing_Write(RingHeader, Ring.GetData() + sizeof(AcMessageRingHeader), AC_MESSAGE_DIR_INBOUND,
			9, 1.0, Message.GetData(), static_cast<uint32>(Message.Num()));
	};
	const auto MakeNode = [](uint32 Id, uint32 Wcid, uint32 Ordinal, const ANSICHAR* Name)
	{
		AcInventoryNode Node{};
		Node.iid = Id;
		Node.wcid = Wcid;
		Node.parent_iid = Player;
		Node.parent_kind = AC_INVENTORY_PARENT_PLAYER;
		Node.slot_kind = AC_INVENTORY_SLOT_ITEM;
		Node.ordinal = Ordinal;
		Node.metadata_flags = AC_INVENTORY_META_NAME | AC_INVENTORY_META_ACTIONS | AC_INVENTORY_META_STACK;
		FCStringAnsi::Strncpy(Node.name, Name, UE_ARRAY_COUNT(Node.name));
		return Node;
	};
	AcInventoryNode Sack = MakeNode(Pack, 166, 0, "Sack");
	Sack.slot_kind = AC_INVENTORY_SLOT_CONTAINER;
	Sack.item_capacity = 24;
	AcInventoryNode Footwear = MakeNode(Boots, 115, 65536, "Leather Boots");
	Footwear.slot_kind = AC_INVENTORY_SLOT_WIELDED;
	Footwear.parent_kind = AC_INVENTORY_PARENT_WIELDER;
	Footwear.wielded = 1;
	Footwear.current_wield_location = 0x180;
	Footwear.valid_wield_locations = 0x180;
	AcInventoryNode Metal = MakeNode(Bar, 6329, 0, "Pyreal Bar");
	const AcInventoryNode Gift = MakeNode(Token, 33613, 0, "Pathwarden Token");
	const AcInventoryNode Reward = MakeNode(Key, 33608, 0, "Pathwarden Supply Key");
	const AcInventoryNode Knife = MakeNode(Purchase, 329, 0, "Knife");
	AcInventoryNode ThrowingDart = MakeNode(Dart, 316, 0, "Throwing Dart");
	ThrowingDart.max_stack_size = 100;
	ThrowingDart.stack_size = 1;
	AcInventoryNode Potion = MakeNode(Elixir, 2470, 0, "Stamina Elixir");
	Potion.max_stack_size = 100;
	Potion.stack_size = 10;
	Potion.useability = 8;
	Potion.action_eligibility = 1;
	AcInventoryNode Split = Potion;
	Split.iid = SplitElixir;
	Split.ordinal = 15;
	Split.stack_size = 5;

	const auto Checkpoint = [&](const TCHAR* Label, std::initializer_list<AcInventoryNode> Nodes, uint32 Weight)
	{
		AcInventorySnapshotHeader& Header = Retail.header;
		Header.seq += 2;
		++Header.generation_lo;
		Header.current_burden = Weight;
		Header.equipped_count = Header.recursive_count = Header.direct_count = Header.node_count = 0;
		Header.main_pack_free_slots = Header.item_capacity;
		Header.container_free_slots = Header.container_capacity;
		for (const AcInventoryNode& Node : Nodes)
		{
			Retail.nodes[Header.node_count++] = Node;
			Header.equipped_count += Node.wielded;
			Header.recursive_count += Node.wielded == 0;
			if (Node.parent_kind == AC_INVENTORY_PARENT_PLAYER)
			{
				++Header.direct_count;
				Header.main_pack_free_slots -= Node.slot_kind == AC_INVENTORY_SLOT_ITEM;
				Header.container_free_slots -= Node.slot_kind == AC_INVENTORY_SLOT_CONTAINER;
			}
		}
		Header.declared_node_count = Header.node_count;

		Source->Set(TEXT("bridge"), ECVF_SetByConsole);
		FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
		TArray<FAcUiInventoryItem> BridgeRows;
		for (const AcInventoryNode& Node : Nodes)
		{
			TestTrue(Label, Model.FindItem(Node.iid, BridgeRows.AddDefaulted_GetRef()));
		}
		Source->Set(TEXT("core"), ECVF_SetByConsole);
		FAcMessageShadowTestAccess::PublishInventory(*Shadow, Context);
		TestTrue(Label, Reader.HasCoreInventory());
		FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
		TestTrue(Label, Model.IsValid() && Model.IsComplete());
		TestEqual(Label, Model.GetItemCount(), static_cast<int32>(Nodes.size()));
		TestEqual(Label, Model.GetPlayerEpoch(), PlayerEpoch);
		TestEqual(Label, Model.GetGeneration(), static_cast<int64>(Header.generation_lo));
		TestEqual(Label, Model.GetCurrentBurden(), static_cast<int32>(Weight));
		TestEqual(Label, Model.GetMaximumBurden(), 15000);
		TestEqual(Label, Model.GetMainPackFreeSlots(), static_cast<int32>(Header.main_pack_free_slots));
		TestEqual(Label, Model.GetContainerFreeSlots(), static_cast<int32>(Header.container_free_slots));
		for (const FAcUiInventoryItem& BridgeRow : BridgeRows)
		{
			FAcUiInventoryItem CoreRow{};
			TestTrue(Label, Model.FindItem(BridgeRow.Iid, CoreRow));
			TestTrue(FString::Printf(TEXT("%s, row %s"), Label, *BridgeRow.Name),
				FAcUiInventoryItem::StaticStruct()->CompareScriptStruct(&BridgeRow, &CoreRow, 0));
		}
	};

	Replay(Login());
	Checkpoint(TEXT("Login pack and paper doll"), {Sack, Footwear, Potion, Metal, Gift}, 2266);

	WriteMessage(Ring, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 82, 0x22, Elixir, Pack, 0, 0});
	Potion.parent_iid = Pack;
	Potion.parent_kind = AC_INVENTORY_PARENT_CONTAINER;
	Potion.depth = 1;
	Checkpoint(TEXT("Move into side pack"), {Sack, Footwear, Potion, Metal, Gift}, 2266);

	WriteMessage(Ring, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 83, 0x22, Elixir, Player, 14, 0});
	Potion.parent_iid = Player;
	Potion.parent_kind = AC_INVENTORY_PARENT_PLAYER;
	Potion.depth = 0;
	Potion.ordinal = 14;
	WriteMessage(Ring, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 85, 0x22, SplitElixir, Player, 15, 0});
	Replay(Stack(0, Elixir, 5, 750));
	Potion.stack_size = 5;
	Checkpoint(TEXT("Split stack"), {Sack, Footwear, Potion, Split, Metal, Gift}, 2266);
	WriteMessage(Ring, AC_MESSAGE_DIR_INBOUND, {0x24, SplitElixir});
	Replay(Stack(1, Elixir, 10, 1500));
	Potion.stack_size = 10;
	Checkpoint(TEXT("Merge stack"), {Sack, Footwear, Potion, Metal, Gift}, 2266);

	AcInventoryNode StowedBoots = Footwear;
	StowedBoots.parent_kind = AC_INVENTORY_PARENT_PLAYER;
	StowedBoots.slot_kind = AC_INVENTORY_SLOT_ITEM;
	StowedBoots.wielded = 0;
	StowedBoots.current_wield_location = 0;
	StowedBoots.ordinal = 0;
	WriteMessage(Ring, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 90, 0x22, Boots, Player, 0, 0});
	Checkpoint(TEXT("Stow boots from the paper doll"), {Sack, StowedBoots, Potion, Metal, Gift}, 2266);
	WriteMessage(Ring, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 94, 0x23, Boots, 0x180});
	Checkpoint(TEXT("Equip boots on the paper doll"), {Sack, Footwear, Potion, Metal, Gift}, 2266);

	Replay(Stack(2, Elixir, 9, 1350));
	Replay(Burden(3, 2191));
	Potion.stack_size = 9;
	Checkpoint(TEXT("Consume elixir"), {Sack, Footwear, Potion, Metal, Gift}, 2191);
	WriteMessage(Ring, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 97, 0x019A, Bar});
	Replay(Burden(4, 2091));
	Checkpoint(TEXT("Drop from pack"), {Sack, Footwear, Potion, Gift}, 2091);
	WriteMessage(Ring, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 98, 0x22, Bar, Player, 14, 0});
	Metal.ordinal = 14;
	Replay(Burden(5, 2191));
	Checkpoint(TEXT("Pick up to pack"), {Sack, Footwear, Potion, Metal, Gift}, 2191);

	WriteMessage(Ring, AC_MESSAGE_DIR_INBOUND, {0x24, Token});
	Replay(Burden(6, 2181));
	WriteMessage(Ring, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 102, 0x22, Token, Recipient, 0, 0});
	Checkpoint(TEXT("Give token to NPC"), {Sack, Footwear, Potion, Metal}, 2181);
	WriteMessage(Ring, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 104, 0x22, Key, Player, 0, 0});
	Replay(Burden(7, 2191));
	Checkpoint(TEXT("Give token and receive key"), {Sack, Footwear, Potion, Metal, Reward}, 2191);
	WriteMessage(Ring, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 115, 0x22, Purchase, Player, 0, 0});
	Replay(Burden(9, 2229));
	Checkpoint(TEXT("Vendor purchase arrives in pack"), {Sack, Footwear, Potion, Metal, Reward, Knife}, 2229);
	WriteMessage(Ring, AC_MESSAGE_DIR_INBOUND, {0xF7B0, Player, 119, 0x22, Dart, Player, 0, 0});
	Replay(Burden(11, 2234));
	Checkpoint(TEXT("Second purchase"), {Sack, Footwear, Potion, Metal, Reward, Knife, ThrowingDart}, 2234);
	TestEqual(TEXT("Recorded inventory messages decoded"), Shadow->GetStats().Malformed, uint64{0});

	const uint64 InventoryApplies = Model.GetSnapshotApplyCount();
	Replay(AcRecordedCharacter::Enchantment(120, 69861, 1, 400, 5400, 0x02009001, 1, 45));
	FAcMessageShadowTestAccess::PublishInventory(*Shadow, Context);
	FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
	TestEqual(TEXT("Strength alone updates burden capacity"), Model.GetMaximumBurden(), 21750);
	TestEqual(TEXT("Strength alone preserves carried weight"), Model.GetCurrentBurden(), 2234);
	TestEqual(TEXT("Burden refresh leaves the inventory graph alone"), Model.GetSnapshotApplyCount(), InventoryApplies);
	Source->Set(TEXT("bridge"), ECVF_SetByConsole);
	FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
	TestEqual(TEXT("Bridge selection reads retail burden capacity"), Model.GetMaximumBurden(), 15000);
	Source->Set(TEXT("core"), ECVF_SetByConsole);

	Retail.nodes[2].stack_size = 99;
	Retail.header.seq += 2;
	++Retail.header.generation_lo;
	FAcMessageShadowTestAccess::PublishInventory(*Shadow, Context);
	FAcInventoryDomainTestAccess::ReadInventory(*Inventory, Reader);
	FAcUiInventoryItem WirePotion{};
	TestTrue(TEXT("Potion is still owned"), Model.FindItem(Elixir, WirePotion));
	TestEqual(TEXT("Stack size comes from the wire, not the bridge copy"), WirePotion.StackSize, 9);
	TArray<FAcInventoryOperationRequest> Requests;
	FAcInventoryDomainTestAccess::ConnectSink(*Inventory, Requests);
	if (TestTrue(TEXT("Core projection permits a retail Use request"), Inventory->UseItem(Elixir)) &&
		TestEqual(TEXT("Use request count"), Requests.Num(), 1))
	{
		TestEqual(TEXT("Retail request player epoch"), Requests[0].PlayerEpoch, PlayerEpoch);
		TestEqual(TEXT("Retail request inventory generation"), Requests[0].InventoryGeneration,
			static_cast<uint64>(Retail.header.generation_lo));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSourceRecordingTest,
	"Mattekar.NativeCore.Character.SourceRecording",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSourceRecordingTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* Source = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.DomainSource.Character"));
	if (!TestNotNull(TEXT("Character source"), Source))
	{
		return false;
	}
	if ((Source->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
	{
		TestEqual(TEXT("Retail character defaults to core"), Source->GetString(), FString(TEXT("core")));
	}
	const FString Previous = Source->GetString();
	const bool bHadOverride = (Source->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
	ON_SCOPE_EXIT
	{
		if (bHadOverride)
		{
			Source->Set(*Previous, ECVF_SetByConsole);
		}
		else
		{
			Source->Unset(ECVF_SetByConsole);
		}
	};

	constexpr uint32 Player = 0x50001234u;
	constexpr uint32 Epoch = 7u;
	const TUniquePtr<AcBridgeShared> Shared = MakeUnique<AcBridgeShared>();
	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared.Get());
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	TArray<uint8> Ring;
	Ring.SetNumZeroed(AC_MESSAGE_RING_SECTION_BYTES);
	AcMessageRingHeader* Header = reinterpret_cast<AcMessageRingHeader*>(Ring.GetData());
	AcMessageRing_WriterInit(Header, 1, 11);
	UAcMessageShadowDomain* Shadow = NewObject<UAcMessageShadowDomain>();
	FAcMessageShadowTestAccess::Attach(*Shadow, Ring.GetData());
	ON_SCOPE_EXIT { FAcMessageShadowTestAccess::Detach(*Shadow); };
	FAcCoreCharacterTables& Tables = FAcMessageShadowTestAccess::SetUpCharacter(*Shadow, Reader);
	Tables.Qualities.VitalFormulas = {{{0, 1, 0, 2, 2, 0}, {0, 1, 0, 1, 2, 0}, {0, 1, 0, 1, 6, 0}}};
	Tables.Qualities.Skills.emplace(6, AcCore::FSkillFormula{0, {0, 1, 1, 3, 3, 4}});
	for (uint32 Spell : {4325u, 4560u, 4299u, 4297u, 4319u, 4305u, 4329u})
	{
		Tables.Spells[Spell].Flags = 4;
	}
	Tables.Spells[1343] = {};

	FAcFrameContextV2 Context{};
	Context.Reader = &Reader;
	Context.PlayerGuid = Player;
	Context.BridgeEpoch = Epoch;
	Context.bInWorld = true;
	double Now = 0.0;
	const auto Replay = [&](const TArray<uint8>& Message)
	{
		const int Result = AcMessageRing_Write(Header, Ring.GetData() + sizeof(AcMessageRingHeader),
			AC_MESSAGE_DIR_INBOUND, 1, Now, Message.GetData(), static_cast<uint32>(Message.Num()));
		TestEqual(TEXT("Record written"), Result, 1);
		Now += 1.0;
	};

	AcCharacterSnapshot& Retail = Shared->character_extension.snapshot;
	Retail.header.schema = AC_CHARACTER_SNAPSHOT_SCHEMA;
	Retail.header.flags = AC_CHARACTER_SNAPSHOT_VALID | AC_CHARACTER_SNAPSHOT_COMPLETE;
	Retail.header.player_iid = Player;
	Retail.header.player_epoch = 1;
	Retail.header.bridge_epoch = Epoch;
	Retail.header.primary_count = AC_CHARACTER_PRIMARY_COUNT;
	Retail.header.vital_count = AC_CHARACTER_VITAL_COUNT;
	Retail.header.skill_count = 54;
	const uint32 InitialPrimaries[] = {100u, 40u, 50u, 100u, 20u, 20u};
	for (uint32 Index = 0; Index < AC_CHARACTER_PRIMARY_COUNT; ++Index)
	{
		AcCharacterStatRecord& Stat = Retail.primaries[Index];
		Stat.id = Index + 1;
		Stat.kind = AC_CHARACTER_STAT_PRIMARY;
		Stat.flags = AC_CHARACTER_RECORD_VALID | AC_CHARACTER_RECORD_CAN_RAISE_1;
		Stat.base_value = Stat.effective_value = Stat.current_value = InitialPrimaries[Index];
		Stat.cost_to_raise_1_lo = 110;
	}
	for (uint32 Index = 0; Index < AC_CHARACTER_VITAL_COUNT; ++Index)
	{
		AcCharacterStatRecord& Stat = Retail.vitals[Index];
		Stat.id = 1 + Index * 2;
		Stat.kind = AC_CHARACTER_STAT_VITAL;
		Stat.flags = AC_CHARACTER_RECORD_VALID;
		Stat.base_value = Stat.effective_value = Stat.current_value = Index == 1 ? 40 : 20;
	}
	for (uint32 Index = 0; Index < Retail.header.skill_count; ++Index)
	{
		Retail.skills[Index].id = Index + 1;
		Retail.skills[Index].flags = AC_CHARACTER_RECORD_VALID | AC_CHARACTER_RECORD_UNAVAILABLE;
	}
	AcCharacterSkillRecord& Defense = Retail.skills[5];
	Defense.flags = AC_CHARACTER_RECORD_VALID;
	Defense.advancement_class = AC_CHARACTER_CLASS_SPECIALIZED;
	Defense.base_value = Defense.effective_value = 65;
	Defense.cost_to_raise_1_lo = 23;
	AcCharacterBuffSplit& RetailSplit = Shared->character_buff_split;
	RetailSplit.schema = AC_CHARACTER_BUFF_SPLIT_SCHEMA;
	RetailSplit.flags = AC_CHARACTER_BUFF_SPLIT_VALID;
	RetailSplit.player_iid = Player;
	RetailSplit.primary_count = 1;
	RetailSplit.primaries[0].id = 1;
	RetailSplit.primaries[0].flags = AC_CHARACTER_BUFF_SPLIT_RECORD_VALID | AC_CHARACTER_BUFF_SPLIT_RECORD_EXACT;
	RetailSplit.primaries[0].neutral_value = 100;
	AcVitals& RetailVitals = Shared->vitals;
	RetailVitals.flags = AC_VITALS_VALID;
	RetailVitals.player_iid = Player;
	UAcCharacterDomain* BridgeDomain = FAcUiModelTestAccess::MakeCharacterDomain();
	UAcCharacterDomain* CoreDomain = FAcUiModelTestAccess::MakeCharacterDomain();
	uint32 CharacterCursor = 0;
	uint32 SplitCursor = 0;
	uint32 VitalCursor = 0;
	const auto Checkpoint = [&](const TCHAR* Label)
	{
		Retail.header.seq += 2;
		++Retail.header.generation_lo;
		RetailSplit.seq = RetailVitals.seq = Retail.header.seq;
		RetailSplit.generation_lo = Retail.header.generation_lo;
		RetailVitals.health.current = Retail.vitals[0].current_value;
		RetailVitals.health.max = Retail.vitals[0].effective_value;
		RetailVitals.stamina.current = Retail.vitals[1].current_value;
		RetailVitals.stamina.max = Retail.vitals[1].effective_value;
		RetailVitals.mana.current = Retail.vitals[2].current_value;
		RetailVitals.mana.max = Retail.vitals[2].effective_value;
		const auto ReadModel = [&](const TCHAR* Selection, UAcCharacterDomain& Domain)
		{
			Source->Set(Selection, ECVF_SetByConsole);
			FAcMessageShadowTestAccess::PublishCharacter(*Shadow, Context);
			FAcCharacterSnapshotState Snapshot;
			FAcCharacterBuffSplitState Split;
			FAcVitalsState Vitals;
			TestTrue(Label, Reader.ReadCharacter(CharacterCursor, Snapshot));
			TestTrue(Label, Reader.ReadCharacterBuffSplit(SplitCursor, Split));
			TestTrue(Label, Reader.ReadVitals(VitalCursor, Vitals));
			TestEqual(Label, Snapshot.bFromCore, FCString::Strcmp(Selection, TEXT("core")) == 0);
			FAcUiModelTestAccess::ApplyCharacterSnapshot(Domain, Snapshot, Split);
			return Vitals;
		};
		const FAcVitalsState BridgeHud = ReadModel(TEXT("bridge"), *BridgeDomain);
		const FAcVitalsState CoreHud = ReadModel(TEXT("core"), *CoreDomain);
		const UAcCharacterModel& BridgeModel = *BridgeDomain->GetModel();
		const UAcCharacterModel& CoreModel = *CoreDomain->GetModel();
		TestTrue(Label, CoreModel.IsValid());
		TestEqual(Label, CoreModel.GetGeneration(), BridgeModel.GetGeneration());
		TestEqual(Label, CoreModel.GetLevel(), BridgeModel.GetLevel());
		TestEqual(Label, CoreModel.GetTotalXp(), BridgeModel.GetTotalXp());
		TestEqual(Label, CoreModel.GetAvailableXp(), BridgeModel.GetAvailableXp());
		TestEqual(Label, CoreModel.GetAvailableSkillCredits(), BridgeModel.GetAvailableSkillCredits());
		TestTrue(Label, CoreModel.GetVitae() == BridgeModel.GetVitae());
		for (const FAcCharacterStatValue& Bridge : BridgeModel.GetPrimaries())
		{
			FAcCharacterStatValue Core;
			TestTrue(Label, CoreModel.FindPrimary(Bridge.Id, Core));
			TestEqual(Label, Core.BaseValue, Bridge.BaseValue);
			TestEqual(Label, Core.EffectiveValue, Bridge.EffectiveValue);
			TestEqual(Label, Core.CostToRaise1, Bridge.CostToRaise1);
			if (Bridge.Id == 1)
			{
				TestTrue(Label, Core.bBuffSplitKnown);
				TestEqual(Label, Core.UnbuffedValue, Bridge.UnbuffedValue);
				TestEqual(Label, Core.HelpfulBuff, Bridge.HelpfulBuff);
				TestEqual(Label, Core.HarmfulBuff, Bridge.HarmfulBuff);
			}
		}
		FAcCharacterSkillValue CoreDefense;
		FAcCharacterSkillValue BridgeDefense;
		TestTrue(Label, CoreModel.FindSkill(6, CoreDefense) && BridgeModel.FindSkill(6, BridgeDefense));
		TestEqual(Label, CoreDefense.BaseValue, BridgeDefense.BaseValue);
		TestEqual(Label, CoreDefense.EffectiveValue, BridgeDefense.EffectiveValue);
		TestEqual(Label, CoreDefense.AdvancementClass, BridgeDefense.AdvancementClass);
		TestEqual(Label, CoreDefense.CostToRaise1, BridgeDefense.CostToRaise1);
		TestEqual(Label, CoreHud.HealthCurrent, BridgeHud.HealthCurrent);
		TestEqual(Label, CoreHud.HealthMax, BridgeHud.HealthMax);
		TestEqual(Label, CoreHud.StaminaCurrent, BridgeHud.StaminaCurrent);
		TestEqual(Label, CoreHud.StaminaMax, BridgeHud.StaminaMax);
		TestEqual(Label, CoreHud.ManaCurrent, BridgeHud.ManaCurrent);
		TestEqual(Label, CoreHud.ManaMax, BridgeHud.ManaMax);
	};

	Replay(AcRecordedCharacter::Login());
	Retail.header.level = 5;
	Retail.header.total_xp_lo = Retail.header.available_xp_lo = 11181;
	Retail.header.available_skill_credits = 4;
	Checkpoint(TEXT("Login"));

	Replay(AcRecordedCharacter::PrivateQuality(0x02CF, 0, 1, uint64{161181}));
	Replay(AcRecordedCharacter::PrivateQuality(0x02CF, 0, 2, uint64{161181}));
	Replay(AcRecordedCharacter::PrivateQuality(0x02CD, 0, 25, uint32{12}));
	Replay(AcRecordedCharacter::PrivateQuality(0x02CD, 0, 24, uint32{10}));
	Retail.header.level = 12;
	Retail.header.total_xp_lo = Retail.header.available_xp_lo = 161181;
	Retail.header.available_skill_credits = 10;
	Checkpoint(TEXT("Level up"));

	constexpr uint32 HelpfulAttribute = 0x02009001;
	constexpr uint32 HelpfulSkill = 0x02009010;
	Replay(AcRecordedCharacter::Enchantment(2, 69861, 1, 400, 5400, HelpfulAttribute, 1, 45));
	Replay(AcRecordedCharacter::Enchantment(3, 70096, 37, 400, 5400, HelpfulSkill, 6, 45));
	Replay(AcRecordedCharacter::Enchantment(4, 69835, 3, 400, 5400, HelpfulAttribute, 2, 45));
	Replay(AcRecordedCharacter::Enchantment(5, 69833, 7, 400, 5400, HelpfulAttribute, 4, 45));
	Replay(AcRecordedCharacter::Enchantment(6, 69855, 5, 400, 5400, HelpfulAttribute, 3, 45));
	Replay(AcRecordedCharacter::Enchantment(7, 69841, 9, 400, 5400, HelpfulAttribute, 5, 45));
	Replay(AcRecordedCharacter::Enchantment(8, 69865, 11, 400, 5400, HelpfulAttribute, 6, 45));
	Replay(AcRecordedCharacter::PrivateQuality(0x02E9, 1, 4, uint32{47}));
	Replay(AcRecordedCharacter::PrivateQuality(0x02E9, 1, 6, uint32{22}));
	for (AcCharacterStatRecord& Stat : Retail.primaries)
	{
		Stat.current_value = Stat.effective_value = Stat.base_value + 45;
	}
	RetailSplit.primaries[0].helpful_delta = 45;
	Retail.vitals[0].effective_value = 43;
	Retail.vitals[1].effective_value = 85;
	Retail.vitals[1].current_value = 47;
	Retail.vitals[2].effective_value = 65;
	Retail.vitals[2].current_value = 22;
	Defense.base_value = 95;
	Defense.effective_value = 140;
	Checkpoint(TEXT("Buffs"));

	Replay(AcRecordedCharacter::Enchantment(9, 666, 204, 30, -1, 0x00A06012, 0, 0.95f));
	Replay(AcRecordedCharacter::GameEvent(10, 0x02C6));
	Replay(AcRecordedCharacter::PrivateQuality(0x02E9, 28, 2, uint32{14}));
	Replay(AcRecordedCharacter::PrivateQuality(0x02E9, 10, 4, uint32{28}));
	Replay(AcRecordedCharacter::PrivateQuality(0x02E9, 22, 6, uint32{14}));
	Replay(AcRecordedCharacter::Enchantment(11, 66879, 2, 275, 210, 0x9001, 1, -35));
	for (AcCharacterStatRecord& Stat : Retail.primaries)
	{
		Stat.current_value = Stat.effective_value = Stat.base_value;
	}
	Retail.primaries[0].current_value = Retail.primaries[0].effective_value = 65;
	RetailSplit.primaries[0].helpful_delta = 0;
	RetailSplit.primaries[0].harmful_delta = -35;
	Retail.vitals[0].effective_value = Retail.vitals[2].effective_value = 19;
	Retail.vitals[1].effective_value = 38;
	Retail.vitals[0].current_value = Retail.vitals[2].current_value = 14;
	Retail.vitals[1].current_value = 28;
	Defense.base_value = 65;
	Defense.effective_value = 62;
	Retail.header.flags |= AC_CHARACTER_SNAPSHOT_VITAE;
	Retail.header.vitae = 0.95f;
	Retail.header.vitae_cp_threshold = 980;
	Checkpoint(TEXT("Weakness and vitae"));
	TestEqual(TEXT("Valid decoded replay"), Shadow->GetStats().Malformed, uint64{0});

	// Change only the bridge copy to prove that a live core reader takes the replay's value.
	Retail.header.available_xp_lo = 17;
	Retail.header.seq += 2;
	FAcMessageShadowTestAccess::PublishCharacter(*Shadow, Context);
	FAcCharacterSnapshotState FromWire;
	TestTrue(TEXT("Core re-reads the new bridge envelope"), Reader.ReadCharacter(CharacterCursor, FromWire));
	TestTrue(TEXT("Core source remains selected"), FromWire.bFromCore);
	TestEqual(TEXT("XP remains the wire value"), FromWire.AvailableXp, uint64{161181});

	++Header->records_dropped;
	FAcMessageShadowTestAccess::PublishCharacter(*Shadow, Context);
	FAcCharacterSnapshotState Fallback;
	TestTrue(TEXT("Ring loss re-reads the bridge"), Reader.ReadCharacter(CharacterCursor, Fallback));
	TestTrue(TEXT("Fallback keeps character available"), Fallback.bValid);
	TestFalse(TEXT("Fallback marks the source"), Fallback.bFromCore);
	TestEqual(TEXT("Fallback consumes the latest bridge copy"), Fallback.AvailableXp, uint64{17});
	return true;
}

#endif
