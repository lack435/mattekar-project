#include "AcCore/AcPlayerStateActions.h"
#include "AcCore/AcUiLayoutState.h"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

using AcCore::ApplyObservedPlayerOption;
using AcCore::ConfirmSpellbookRemoval;
using AcCore::DecodeGameplayOptionsArchive;
using AcCore::DecodePlayerStateAction;
using AcCore::EShortcutDropSource;
using AcCore::EShortcutRefusal;
using AcCore::EncodeGameplayOptionsArchive;
using AcCore::EncodePlayerStateAction;
using AcCore::FAddSpellFavorite;
using AcCore::FGameActionEnvelope;
using AcCore::FPackedName;
using AcCore::FPlayerDescriptionGameplayOptions;
using AcCore::FPlayerDescriptionOptions;
using AcCore::FPlayerDescriptionShortcut;
using AcCore::FPlayerDescriptionStringInfo;
using AcCore::FPlayerOptionChange;
using AcCore::FPlayerStateAction;
using AcCore::FPlayerStateActions;
using AcCore::FRemoveItemShortcut;
using AcCore::FRemoveSpellFavorite;
using AcCore::FSetDesiredComponent;
using AcCore::FShortcutItem;
using AcCore::FSpellbookChange;
using AcCore::FSpellbookFilterChange;

template <typename... WordTypes>
static std::vector<uint8_t> Bytes(WordTypes... Words)
{
	std::vector<uint8_t> Result;
	const auto Append = [&Result](auto Word)
	{
		const uint8_t* Data = reinterpret_cast<const uint8_t*>(&Word);
		Result.insert(Result.end(), Data, Data + sizeof(Word));
	};
	(Append(Words), ...);
	return Result;
}

static void CheckAction(const FPlayerStateAction& Action, uint32_t Opcode, std::vector<uint8_t> Expected)
{
	constexpr uint32_t Sequence = 0x01234567u;
	std::vector<uint8_t> Message = Bytes(0xf7b1u, Sequence, Opcode);
	Message.insert(Message.end(), Expected.begin(), Expected.end());
	assert(EncodePlayerStateAction(Sequence, Action) == Message);

	FGameActionEnvelope Envelope{};
	FPlayerStateAction Decoded;
	for (size_t Size = 0; Size < Message.size(); ++Size)
	{
		Decoded = Action;
		Envelope.ActionType = Opcode;
		assert(!DecodePlayerStateAction(Message.data(), Size, Envelope, Decoded));
		assert(std::holds_alternative<std::monostate>(Decoded) && Envelope.ActionType == 0);
	}
	Message.push_back(0x7f);
	assert(DecodePlayerStateAction(Message.data(), Message.size(), Envelope, Decoded));
	assert(Envelope.Sequence == Sequence && Envelope.ActionType == Opcode);
	Message.pop_back();
	assert(EncodePlayerStateAction(Sequence, Decoded) == Message);
}

static void TestActionWire()
{
	CheckAction(FPlayerOptionChange{36, 1}, 0x0005u, Bytes(36u, 1));
	CheckAction(FPlayerDescriptionShortcut{17, 0x80000042u, 0}, 0x019cu, Bytes(17, 0x80000042u, 0u));
	CheckAction(FRemoveItemShortcut{17}, 0x019du, Bytes(17));
	CheckAction(FSpellbookChange{31}, 0x01a8u, Bytes(31u));
	CheckAction(FAddSpellFavorite{31, 4, 7}, 0x01e3u, Bytes(31u, 4u, 7));
	CheckAction(FRemoveSpellFavorite{31, 7}, 0x01e4u, Bytes(31u, 7));
	CheckAction(FSetDesiredComponent{0x12345678u, -1}, 0x0224u, Bytes(0x12345678u, -1));
	CheckAction(FSpellbookFilterChange{0x2fffu}, 0x0286u, Bytes(0x2fffu));

	FPlayerDescriptionOptions Options{};
	Options.PrimaryOptions = 0x80000004u;
	Options.SecondaryOptions = 0x41200800u;
	Options.WireShortcuts = {{17, 7, 0}, {20, 6, 0}, {1, 8, 0}, {1, 9, 0}};
	Options.SpellFavorites[1] = {4, 8};
	Options.SpellFavorites[7] = {29};
	Options.DesiredComponents.WireBucketCount = 256;
	Options.DesiredComponents.Entries = {{0x12345678u, 400}, {0x12345600u, 0}};
	Options.SpellbookFilters = 0x1fff;
	Options.GenericOptions.Strings.WireBucketCount = 4;
	Options.GenericOptions.Strings.Entries = {{1, {"a", false}}};
	Options.LegacyTimestampFormat = FPackedName{"ignored legacy format", false};
	auto& Archive = Options.GameplayOptions.emplace();
	Archive.Properties.Entries = {{0xd7u, 0xd7u, 0.5f}};
	CheckAction(Options, 0x01a1u, Bytes(
		0x769u, 0x80000004u,
		2, 1, 9u, 0u, 17, 7u, 0u,
		0, 2, 4u, 8u, 0, 0, 0, 0, 0, 1, 29u,
		uint16_t{2}, uint16_t{256}, 0x12345600u, 0, 0x12345678u, 400,
		0x1fffu, 0x41200800u,
		8u, uint16_t{1}, uint16_t{4}, 1u, uint16_t{1}, uint8_t{'a'}, uint8_t{0},
		2u, uint8_t{0}, uint8_t{1}, 0xd7u, 0xd7u, 0.5f, uint16_t{0}));

	const auto Wrong = Bytes(0xf7b1u, 4u, 0x29u);
	FGameActionEnvelope Envelope{};
	FPlayerStateAction Decoded = FRemoveItemShortcut{1};
	assert(!DecodePlayerStateAction(Wrong.data(), Wrong.size(), Envelope, Decoded));
	assert(std::holds_alternative<std::monostate>(Decoded));
}

static void TestGameplayArchive()
{
	auto Message = Bytes(
		0xc0000039u, uint8_t{2}, uint8_t{0xc0}, uint8_t{0}, uint16_t{1},
		0x321u, 0xd4u, uint8_t{1}, uint8_t{0x80}, uint8_t{1}, uint16_t{0x263a},
		uint8_t{1}, uint8_t{1}, uint8_t{'a'}, uint8_t{0x80}, uint8_t{1}, uint8_t{'b'}, uint8_t{0},
		uint8_t{1}, uint8_t{0x80}, uint8_t{1},
		7u, uint16_t{3}, uint16_t{2}, 9u, -3.25, uint16_t{5}, uint8_t{1}, uint16_t{10},
		2u, 0x12345678u, 4u, 0x436f7265u, 10u);
	FPlayerDescriptionGameplayOptions Archive{};
	size_t Consumed = 0;
	for (size_t Size = 0; Size < Message.size(); ++Size)
	{
		Archive.WireVersionHeader = 4;
		Consumed = 1;
		assert(!DecodeGameplayOptionsArchive(Message.data(), Size, Archive, Consumed));
		assert(Archive.WireVersionHeader == 0 && Consumed == 0);
	}
	const size_t ArchiveSize = Message.size();
	Message.push_back(0x11);
	assert(DecodeGameplayOptionsArchive(Message.data(), Message.size(), Archive, Consumed) && Consumed == ArchiveSize);
	Message.pop_back();
	assert(EncodeGameplayOptionsArchive(Archive) == Message);
	auto& Text = std::get<FPlayerDescriptionStringInfo>(Archive.Properties.Entries.front().Value);
	assert(Text.Literal == u"\u263a" && Text.Variables.front().WireType == 2);
	Text.Literal.push_back(u'!');
	const auto Edited = EncodeGameplayOptionsArchive(Archive);
	assert(Edited.at(0) == 0x3b && Edited.size() == ArchiveSize + 2);
	assert(DecodeGameplayOptionsArchive(Edited.data(), Edited.size(), Archive, Consumed) && Consumed == Edited.size());
	assert(std::get<FPlayerDescriptionStringInfo>(Archive.Properties.Entries.front().Value).Literal == u"\u263a!");

	Archive.Properties.Entries.front().Value = 12.0f;
	assert(EncodeGameplayOptionsArchive(Archive).empty());
}

// One string variable of each allocation type. The formatted ones (3, 5 and 7) end with a grouping and a base.
static void TestGameplayArchiveVariables()
{
	const auto Message = Bytes(
		2u, uint8_t{2}, uint8_t{1}, 0x321u, 0xd4u, uint8_t{0}, 0x1234u, 0x23000001u, uint8_t{0}, uint8_t{2}, uint8_t{7},
		1u, uint16_t{1}, uint16_t{1}, 11u, uint8_t{0}, 0x5678u, 0x23000002u, uint8_t{0}, uint8_t{0}, uint8_t{0},
		2u, uint16_t{2}, uint16_t{2}, 12u, 1.5, uint16_t{3},
		3u, uint16_t{3}, uint16_t{3}, 13u, -2.5, uint16_t{4}, uint8_t{1}, uint16_t{10},
		4u, uint16_t{4}, uint16_t{4}, 14u, int64_t{-4},
		5u, uint16_t{5}, uint16_t{5}, 15u, int64_t{-5}, uint8_t{1}, uint16_t{10},
		6u, uint16_t{6}, uint16_t{6}, 16u, uint64_t{6},
		7u, uint16_t{7}, uint16_t{7}, 17u, uint64_t{0xf000000000000007u}, uint8_t{1}, uint16_t{16});
	FPlayerDescriptionGameplayOptions Archive{};
	size_t Consumed = 0;
	for (size_t Size = 0; Size < Message.size(); ++Size)
	{
		assert(!DecodeGameplayOptionsArchive(Message.data(), Size, Archive, Consumed));
	}
	assert(DecodeGameplayOptionsArchive(Message.data(), Message.size(), Archive, Consumed) && Consumed == Message.size());
	const auto& Variables = std::get<FPlayerDescriptionStringInfo>(Archive.Properties.Entries.front().Value).Variables;
	assert(Variables.size() == 7);
	assert(std::get<FPlayerDescriptionStringInfo>(Variables[0].Value).StringId == 0x5678u);
	assert(std::get<double>(Variables[1].Value) == 1.5 && Variables[1].Precision == 3);
	assert(std::get<double>(Variables[2].Value) == -2.5 && Variables[2].WireGrouping == 1 && Variables[2].Base == 10);
	assert(std::get<int64_t>(Variables[3].Value) == -4);
	assert(std::get<int64_t>(Variables[4].Value) == -5 && Variables[4].WireGrouping == 1 && Variables[4].Base == 10);
	assert(std::get<uint64_t>(Variables[5].Value) == 6);
	assert(std::get<uint64_t>(Variables[6].Value) == 0xf000000000000007u);
	assert(Variables[6].WireGrouping == 1 && Variables[6].Base == 16);
	assert(EncodeGameplayOptionsArchive(Archive) == Message);
}

static void TestOptionRules()
{
	FPlayerDescriptionOptions Initial{};
	Initial.PrimaryOptions = 1u << 29u;
	FPlayerStateActions State(Initial);
	assert(!State.FlushOptions());
	assert(State.SetPlayerOption(18, true, 10.0).empty());
	assert(State.SetPlayerOption(53, true, 10.0).empty());

	const auto FellowshipChanges = State.SetPlayerOption(2, true, 10.0);
	assert(FellowshipChanges.size() == 2 && State.GetOptions().PrimaryOptions == (1u << 3u));
	for (size_t Index = 0; Index < FellowshipChanges.size(); ++Index)
	{
		const auto& Change = std::get<FPlayerOptionChange>(FellowshipChanges[Index]);
		assert(Change.OptionId == (Index == 0 ? 18u : 2u));
		assert(Change.WireEnabled == (Index == 0 ? 0 : 1));
	}
	assert(!State.FlushOptions());
	assert(State.SetPlayerOption(3, true, 20.0).empty());
	FPlayerDescriptionGameplayOptions Gameplay{};
	Gameplay.Properties.Entries = {{0xd7u, 0xd7u, 0.5f}};
	assert(State.SetGameplayOptions(Gameplay, 25.0));
	assert(!State.TickOptions(499.999));
	const auto Save = State.TickOptions(500.0);
	assert(Save && !State.FlushOptions() && State.FlushOptions(true));
	const auto& Saved = std::get<FPlayerDescriptionOptions>(*Save);
	assert(Saved.PrimaryOptions == ((1u << 17u) | (1u << 3u)) && Saved.GameplayOptions);

	const uint64_t InitialBits = GetPlayerOptionBits(Initial);
	assert(InitialBits & (uint64_t{1} << 18));
	uint64_t Observed = ApplyObservedPlayerOption(InitialBits, {2, 1});
	// The retail callbacks have already run. Observation changes only the value in the action.
	assert(Observed == (InitialBits | (uint64_t{1} << 2)));
	Observed = ApplyObservedPlayerOption(Observed, {18, 0});
	assert(Observed == ((InitialBits | (uint64_t{1} << 2)) & ~(uint64_t{1} << 18)));
	assert(ApplyObservedPlayerOption(Observed, {53, 1}) == Observed);
	assert(ApplyObservedPlayerOption(Observed, {2, -1}) == Observed);
	constexpr uint64_t VividTargeting = uint64_t{1} << 14;
	constexpr uint64_t AppearOffline = uint64_t{1} << 39;
	assert(AcCore::OverlayLocalPlayerOptionBits(AppearOffline, VividTargeting) ==
		(AppearOffline | VividTargeting));
	assert(AcCore::OverlayLocalPlayerOptionBits(VividTargeting, AppearOffline) == 0);

	FPlayerDescriptionOptions DaylightOptions;
	DaylightOptions.SecondaryOptions = 0x2u;
	FPlayerStateActions Daylight(DaylightOptions);
	assert(Daylight.SetPlayerOption(AcCore::PersistentAtDayOptionId, true, 100.0).empty());
	assert((GetPlayerOptionBits(Daylight.GetOptions()) & (uint64_t{1} << AcCore::PersistentAtDayOptionId)) != 0);
	assert(!Daylight.TickOptions(579.0));
	const auto DaylightSave = Daylight.TickOptions(580.0);
	assert(DaylightSave && std::get<FPlayerDescriptionOptions>(*DaylightSave).SecondaryOptions == 0x3u);
	assert(Daylight.SetPlayerOption(AcCore::PersistentAtDayOptionId, false, 600.0).empty());
	const auto RestoredOptions = Daylight.FlushOptions();
	assert(RestoredOptions && std::get<FPlayerDescriptionOptions>(*RestoredOptions).SecondaryOptions == 0x2u);
}

static void TestFellowshipAutoAccept()
{
	FPlayerDescriptionOptions Initial{};
	Initial.PrimaryOptions = 1u << 3u; // Ignore fellowship requests.
	FPlayerStateActions State(Initial);
	const uint64_t InitialBits = GetPlayerOptionBits(Initial);
	const uint64_t AutoAcceptBits = (InitialBits & ~(uint64_t{1} << 2u)) | (uint64_t{1} << 18u);
	const auto Changes = State.PreviewPlayerOption(18, true, 10.0);
	assert(Changes.size() == 2);
	const auto& Ignore = std::get<FPlayerOptionChange>(Changes[0]);
	const auto& AutoAccept = std::get<FPlayerOptionChange>(Changes[1]);
	assert(Ignore.OptionId == 2 && Ignore.WireEnabled == 0);
	assert(AutoAccept.OptionId == 18 && AutoAccept.WireEnabled == 1);
	assert(GetPlayerOptionBits(State.GetOptions()) == AutoAcceptBits);
	assert(State.PreviewPlayerOption(18, true, 11.0).empty());
	const auto Restored = State.ResetPlayerOptionPreview(12.0);
	assert(Restored.size() == 2 && GetPlayerOptionBits(State.GetOptions()) == InitialBits);
	assert(!State.FlushOptions());

	// Clearing one flag must not recursively clear a peer observed from the server.
	State.ObservePlayerOption(18, true);
	const auto ClearIgnore = State.SetPlayerOption(2, false, 13.0);
	assert(ClearIgnore.size() == 1);
	assert(GetPlayerOptionBits(State.GetOptions()) == AutoAcceptBits);
}

static void TestOptionPreview()
{
	FPlayerDescriptionOptions Initial{};
	Initial.PrimaryOptions = 1u << 29u; // Automatically accept fellowship requests.
	FPlayerStateActions State(Initial);
	const uint64_t InitialBits = GetPlayerOptionBits(Initial);
	constexpr uint64_t KeepTarget = uint64_t{1} << 7u;
	constexpr uint64_t VividTarget = uint64_t{1} << 14u;
	const uint64_t WithIgnore = (InitialBits & ~(uint64_t{1} << 18u)) | (uint64_t{1} << 2u);

	assert(State.PreviewPlayerOption(2, true, 10.0).size() == 2);
	assert(GetPlayerOptionBits(State.GetOptions()) == WithIgnore);
	assert(State.PreviewPlayerOption(7, true, 11.0).empty());
	assert(GetPlayerOptionBits(State.GetOptions()) == (WithIgnore | KeepTarget));
	assert(State.SetPlayerOption(14, true, 12.0).empty());

	const auto Periodic = State.TickOptions(491.0);
	assert(Periodic && GetPlayerOptionBits(std::get<FPlayerDescriptionOptions>(*Periodic)) == (InitialBits | VividTarget));
	assert(GetPlayerOptionBits(State.GetOptions()) == (WithIgnore | KeepTarget | VividTarget));
	const auto Restore = State.ResetPlayerOptionPreview(492.0);
	assert(Restore.size() == 2);
	const auto& RestoredIgnore = std::get<FPlayerOptionChange>(Restore[0]);
	assert(RestoredIgnore.OptionId == 2 && RestoredIgnore.WireEnabled == 0);
	const auto& RestoredFellowship = std::get<FPlayerOptionChange>(Restore[1]);
	assert(RestoredFellowship.OptionId == 18 && RestoredFellowship.WireEnabled == 1);
	const auto AfterReset = State.FlushOptions();
	assert(AfterReset && GetPlayerOptionBits(std::get<FPlayerDescriptionOptions>(*AfterReset)) == (InitialBits | VividTarget));

	State.PreviewPlayerOption(7, true, 500.0);
	assert(State.FlushOptions());
	State.CommitPlayerOptionPreview(501.0);
	assert(State.ResetPlayerOptionPreview(502.0).empty());
	const auto Applied = State.FlushOptions();
	assert(Applied && GetPlayerOptionBits(std::get<FPlayerDescriptionOptions>(*Applied)) == (InitialBits | KeepTarget | VividTarget));

	State.PreviewPlayerOption(7, false, 503.0);
	assert(State.FlushOptions());
	State.SetPlayerOption(7, false, 504.0);
	assert(State.ResetPlayerOptionPreview(505.0).empty());
	const auto Ordinary = State.FlushOptions();
	assert(Ordinary && GetPlayerOptionBits(std::get<FPlayerDescriptionOptions>(*Ordinary)) == (InitialBits | VividTarget));
}

static void TestShortcutRules()
{
	FPlayerStateActions State({});
	FShortcutItem Item{42, false, true};
	assert(State.CreateItemShortcut(Item).Refusal == EShortcutRefusal::MissingObject);
	Item.bResolved = true;
	Item.PublicFlags = 4;
	assert(State.CreateItemShortcut(Item).Refusal == EShortcutRefusal::IneligibleObject);
	Item.PublicFlags = 0;
	Item.ItemType = 0x10;
	assert(State.CreateItemShortcut(Item).Refusal == EShortcutRefusal::IneligibleObject);
	Item.bOwnedForEligibility = true;
	Item.ContainerId = Item.ActiveVendorId = 83;
	assert(State.CreateItemShortcut(Item).Refusal == EShortcutRefusal::IneligibleObject);
	Item.ContainerId = 0;
	Item.bOwned = false;
	assert(State.CreateItemShortcut(Item).Refusal == EShortcutRefusal::NotCarrying);
	assert(State.CheckItemShortcutPickup(Item) == EShortcutRefusal::None);
	assert(State.GetOptions().WireShortcuts.empty());
	Item.bPickupRequested = true;
	assert(std::get<FPlayerDescriptionShortcut>(State.CreateItemShortcut(Item).Actions.at(0)).Slot == 0);
	assert(State.CreateItemShortcut(Item).Refusal == EShortcutRefusal::AlreadyShortcut);
	const auto Moved = State.CreateItemShortcut(Item, 17);
	assert(Moved.Actions.size() == 2 && std::get<FRemoveItemShortcut>(Moved.Actions[0]).Slot == 0);
	assert(std::get<FPlayerDescriptionShortcut>(Moved.Actions[1]).Slot == 17);
	assert(!State.RemoveItemShortcut(-1) && !State.RemoveItemShortcut(0) && !State.RemoveItemShortcut(18));

	Item.ObjectId = 43;
	assert(State.DropItemShortcut(Item, 17, EShortcutDropSource::OtherAlias).Actions.empty());
	const auto Drop = State.DropItemShortcut(Item, 17, EShortcutDropSource::Inventory);
	assert(Drop.Actions.size() == 3 && std::get<FPlayerDescriptionShortcut>(Drop.Actions[2]).Slot == 0);
	assert(State.RemoveItemShortcut(0));
	const auto AliasDrop = State.DropItemShortcut(FShortcutItem{42}, 17, EShortcutDropSource::ToolbarAlias, 0);
	assert(AliasDrop.Actions.size() == 3 && std::get<FPlayerDescriptionShortcut>(AliasDrop.Actions[2]).ObjectId == 43);

	for (int32_t Slot = 1; Slot < 17; ++Slot)
	{
		Item.ObjectId = 100u + static_cast<uint32_t>(Slot);
		assert(State.CreateItemShortcut(Item, Slot).Actions.size() == 1);
	}
	Item.ObjectId = 71;
	assert(State.CreateItemShortcut(Item).Refusal == EShortcutRefusal::NoFreeSlot);
	assert(State.CheckItemShortcutPickup(Item) == EShortcutRefusal::NoFreeSlot);
	assert(State.RemoveItemShortcut(11));
	assert(std::get<FPlayerDescriptionShortcut>(State.CreateItemShortcut(Item, 18).Actions.at(0)).Slot == 11);

	FPlayerDescriptionOptions WithSpellShortcut;
	WithSpellShortcut.WireShortcuts.push_back({0, 0, 5});
	FPlayerStateActions Loaded(WithSpellShortcut);
	assert(std::get<FPlayerDescriptionShortcut>(Loaded.CreateItemShortcut(Item).Actions.at(0)).Slot == 1);
	assert(Loaded.GetOptions().WireShortcuts.at(0).SpellId == 5);
}


static void TestLoadedOptionTables()
{
	const auto Empty = Bytes(0xf7b1u, 1u, 0x01a1u, 0x468u, 0u,
		0, 0, 0, 0, 0, 0, 0, 0, uint16_t{0}, uint16_t{0}, 0x3fffu, 0x02948700u);
	FGameActionEnvelope Envelope{};
	FPlayerStateAction Action;
	assert(DecodePlayerStateAction(Empty.data(), Empty.size(), Envelope, Action));

	FPlayerStateActions State(std::get<FPlayerDescriptionOptions>(Action));
	assert(State.SetDesiredComponent(0x30000105u, 42));
	assert(State.SetDesiredComponent(0x30000005u, 13));
	assert(State.SetDesiredComponent(0x30000105u, 44));
	const auto Saved = State.FlushOptions(true);
	assert(Saved);
	const auto Actual = EncodePlayerStateAction(1, *Saved);
	const auto Expected = Bytes(0xf7b1u, 1u, 0x01a1u, 0x468u, 0u,
		0, 0, 0, 0, 0, 0, 0, 0, uint16_t{2}, uint16_t{256},
		0x30000005u, 13, 0x30000105u, 44, 0x3fffu, 0x02948700u);
	assert(Actual == Expected);
	assert(DecodePlayerStateAction(Actual.data(), Actual.size(), Envelope, Action));

	// Loading the stored rows prepends each entry to its hash bucket.
	const auto Repacked = EncodePlayerStateAction(1, Action);
	assert(Repacked == Bytes(0xf7b1u, 1u, 0x01a1u, 0x468u, 0u,
		0, 0, 0, 0, 0, 0, 0, 0, uint16_t{2}, uint16_t{256},
		0x30000105u, 44, 0x30000005u, 13, 0x3fffu, 0x02948700u));
}

// ACE's Character.AddSpellToBar and DeleteSpellFromBar in effect: a spell the bar holds is not added again, a place past
// the end is the end, and a removal closes the gap.
static void ApplyToServerBar(std::vector<uint32_t>& Bar, const FPlayerStateAction& Action)
{
	if (const auto* Added = std::get_if<FAddSpellFavorite>(&Action))
	{
		if (std::find(Bar.begin(), Bar.end(), Added->SpellId) == Bar.end())
		{
			Bar.insert(Bar.begin() + std::min<size_t>(Added->Position, Bar.size()), Added->SpellId);
		}
	}
	else
	{
		Bar.erase(std::find(Bar.begin(), Bar.end(), std::get<FRemoveSpellFavorite>(Action).SpellId));
	}
}

static void TestReplacedFavorites()
{
	const std::vector<uint32_t> Start{10, 20, 30, 40, 50};
	const auto Replace = [&Start](uint32_t SpellId, uint32_t ReplacedId, const std::vector<uint32_t>& Expected)
	{
		FPlayerDescriptionOptions Initial{};
		Initial.SpellFavorites[2] = Start;
		Initial.SpellFavorites[3] = {99};
		FPlayerStateActions State(Initial);
		std::vector<uint32_t> Server = Start;
		const std::vector<FPlayerStateAction> Actions = State.ReplaceSpellFavorite(2, SpellId, ReplacedId);
		for (const FPlayerStateAction& Action : Actions)
		{
			ApplyToServerBar(Server, Action);
		}
		assert(State.GetOptions().SpellFavorites[2] == Expected && Server == Expected);
		assert(State.GetOptions().SpellFavorites[3] == std::vector<uint32_t>{99});
		return Actions;
	};
	const std::vector<FPlayerStateAction> Actions = Replace(99, 30, {10, 20, 99, 40, 50});
	assert(Actions.size() == 2);
	std::vector<uint32_t> CutShort = Start;
	ApplyToServerBar(CutShort, Actions[0]);
	assert((CutShort == std::vector<uint32_t>{10, 20, 99, 30, 40, 50}));
	Replace(99, 10, {99, 20, 30, 40, 50});
	Replace(99, 50, {10, 20, 30, 40, 99});
	Replace(10, 40, {40, 20, 30, 10, 50});
	Replace(50, 20, {10, 50, 30, 40, 20});
	Replace(20, 30, {10, 30, 20, 40, 50});
	Replace(30, 20, {10, 30, 20, 40, 50});
	Replace(10, 50, {50, 20, 30, 40, 10});
	assert(Replace(99, 77, Start).empty() && Replace(20, 20, Start).empty() && Replace(0, 20, Start).empty());
}

static void TestSpellAndComponentRules()
{
	FPlayerDescriptionOptions Initial{};
	Initial.SpellbookFilters = 0x80001000u;
	Initial.SpellFavorites[7] = {10, 20, 40};
	Initial.WireMask = 8;
	Initial.DesiredComponents.WireBucketCount = 256;
	Initial.DesiredComponents.Entries = {{99, -7}};
	FPlayerStateActions State(Initial);
	assert(State.AddSpellFavorite(-1, 1).empty() && State.AddSpellFavorite(8, 1).empty());
	assert(State.AddSpellFavorite(7, 0).empty() && State.AddSpellFavorite(7, 20).empty());
	assert(std::get<FAddSpellFavorite>(State.AddSpellFavorite(0, 20).at(0)).Position == 1);
	const auto Insert = State.AddSpellFavorite(7, 30, 99);
	assert(std::get<FAddSpellFavorite>(Insert.at(0)).Position == 99);
	const auto Reorder = State.AddSpellFavorite(7, 10, 3, true);
	assert(Reorder.size() == 2 && std::get<FRemoveSpellFavorite>(Reorder[0]).SpellId == 10);
	assert(std::get<FAddSpellFavorite>(Reorder[1]).Position == 2);
	assert((State.GetOptions().SpellFavorites[7] == std::vector<uint32_t>{20, 40, 10, 30}));
	assert(!State.RemoveSpellFavorite(7, 99) && !State.RemoveSpellFavorite(8, 20));
	assert(State.RemoveSpellFavorite(7, 20) && State.GetOptions().SpellFavorites[0].front() == 20);
	assert(!ConfirmSpellbookRemoval(0, true) && !ConfirmSpellbookRemoval(20, false));
	assert(std::get<FSpellbookChange>(*ConfirmSpellbookRemoval(20, true)).SpellId == 20);
	assert(State.GetOptions().SpellFavorites[0].front() == 20);
	assert(!State.SetSpellbookFilter(0, true) && !State.SetSpellbookFilter(3, true));
	assert(!State.SetSpellbookFilter(0x1000, false) && !State.SetSpellbookFilter(0x2000, false));
	assert(std::get<FSpellbookFilterChange>(*State.SetSpellbookFilter(0x2000, true)).Filters == 0x80003000u);
	assert(!State.SetDesiredComponent(99, -1) && !State.SetDesiredComponent(99, 5001));
	assert(std::get<FSetDesiredComponent>(*State.RefreshDesiredComponent(99)).Level == 0);
	assert(!State.RefreshDesiredComponent(99));
	assert(State.SetDesiredComponent(99, 5000) && State.SetDesiredComponent(99, 5000));
	assert(!State.RefreshDesiredComponent(99) && State.GetOptions().DesiredComponents.Entries.at(99) == 5000);
	const auto Clear = std::get<FSetDesiredComponent>(State.ClearDesiredComponents());
	assert(Clear.ComponentId == 0 && Clear.Level == -1);
	assert(State.GetOptions().DesiredComponents.Entries.empty() && !State.FlushOptions());
}

static void TestChatOptionPreview()
{
	// #5954: the Chat page's edits are live, but a save sends the values from before the first edit until Apply.
	FPlayerDescriptionOptions Initial{};
	Initial.GameplayOptions = FPlayerDescriptionGameplayOptions{};
	assert(AcCore::SetUiWindowChatTextFilter(*Initial.GameplayOptions, 0x03, 0x40C00u));
	FPlayerStateActions State(Initial);
	const auto ChatFilter = [](const FPlayerDescriptionOptions& Options, uint32_t WindowId)
	{
		return AcCore::FindUiWindowOptions(*Options.GameplayOptions, WindowId).ChatTextFilter;
	};
	const auto Saved = [](const std::optional<AcCore::FPlayerStateAction>& Action) -> const FPlayerDescriptionOptions&
	{
		assert(Action);
		return std::get<FPlayerDescriptionOptions>(*Action);
	};

	FPlayerDescriptionGameplayOptions Edited = *State.GetOptions().GameplayOptions;
	assert(AcCore::SetUiWindowChatTextFilter(Edited, 0x03, 0x40C18u));
	assert(AcCore::SetUiChatOpacity(Edited, 0.3f, 0.9f));
	assert(State.PreviewChatOptions(Edited, 10.0));
	// A window moved meanwhile is an ordinary edit: the save keeps it.
	FPlayerDescriptionGameplayOptions Moved = *State.GetOptions().GameplayOptions;
	assert(AcCore::SetUiWindowPosition(Moved, 0x0E, 904, 12));
	assert(State.SetGameplayOptions(Moved, 11.0));
	assert(ChatFilter(State.GetOptions(), 0x03) == 0x40C18u);

	const FPlayerDescriptionOptions Periodic = Saved(State.TickOptions(491.0));
	assert(ChatFilter(Periodic, 0x03) == 0x40C00u);
	assert(!AcCore::FindUiChatOpacity(*Periodic.GameplayOptions).Resting);
	assert(AcCore::FindUiWindowOptions(*Periodic.GameplayOptions, 0x0E).X == 904);

	// Reset restores the values, opacities absent again, and leaves the move.
	assert(State.ResetChatOptionPreview());
	assert(ChatFilter(State.GetOptions(), 0x03) == 0x40C00u);
	assert(!AcCore::FindUiChatOpacity(*State.GetOptions().GameplayOptions).Active);
	assert(AcCore::FindUiWindowOptions(*State.GetOptions().GameplayOptions, 0x0E).X == 904);
	assert(!State.ResetChatOptionPreview() && !State.FlushOptions());

	// Apply makes the edit the saved value.
	Edited = *State.GetOptions().GameplayOptions;
	assert(AcCore::SetUiWindowChatTextFilter(Edited, 0x08, 0xFBFFFFFFu));
	assert(State.PreviewChatOptions(Edited, 500.0));
	assert(ChatFilter(Saved(State.FlushOptions()), 0x08) == std::nullopt);
	State.CommitChatOptionPreview(501.0);
	assert(ChatFilter(Saved(State.FlushOptions()), 0x08) == 0xFBFFFFFFu);
	assert(!State.ResetChatOptionPreview());
}

int main()
{
	TestActionWire();
	TestGameplayArchive();
	TestGameplayArchiveVariables();
	TestOptionRules();
	TestFellowshipAutoAccept();
	TestOptionPreview();
	TestChatOptionPreview();
	TestShortcutRules();
	TestLoadedOptionTables();
	TestReplacedFavorites();
	TestSpellAndComponentRules();
	std::puts("player_state_actions_test ok");
}
