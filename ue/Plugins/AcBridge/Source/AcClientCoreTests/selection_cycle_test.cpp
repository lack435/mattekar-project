#include "AcCore/AcLoginMessages.h"
#include "AcCore/AcSelectionCycle.h"
#include "AcCore/AcShadowState.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <functional>
#include <optional>
#include <vector>

// Retail's keyboard selection keys (#5765) over a placed scene: which objects each key's kind takes, the
// distance order, Next and Previous wrapping, the radar radius, and the last attacker.

using AcCore::ESelectionKey;
using AcCore::FindSelectionKeyTarget;
using AcCore::FSelectionKeyContext;

static constexpr uint32_t Player = 0x50000001u;
static constexpr uint32_t Cell = 0xA9B40001u;
static constexpr uint32_t CreatureType = 0x10u;
static constexpr uint32_t Attackable = 0x10u;
static constexpr uint32_t PlayerFlag = 0x8u;

static void PutU8(std::vector<uint8_t>& Bytes, uint8_t Value)
{
	Bytes.push_back(Value);
}

static void PutU16(std::vector<uint8_t>& Bytes, uint16_t Value)
{
	Bytes.push_back(static_cast<uint8_t>(Value));
	Bytes.push_back(static_cast<uint8_t>(Value >> 8));
}

static void PutU32(std::vector<uint8_t>& Bytes, uint32_t Value)
{
	for (uint32_t Shift = 0; Shift < 32; Shift += 8)
	{
		Bytes.push_back(static_cast<uint8_t>(Value >> Shift));
	}
}

static void PutF32(std::vector<uint8_t>& Bytes, float Value)
{
	uint32_t Word = 0;
	std::memcpy(&Word, &Value, sizeof(Word));
	PutU32(Bytes, Word);
}

static void Pad(std::vector<uint8_t>& Bytes)
{
	while (Bytes.size() % 4u)
	{
		Bytes.push_back(0);
	}
}

struct FScene
{
	AcCore::FShadowState World;

	void Consume(const std::vector<uint8_t>& Bytes)
	{
		AcCore::FInboundMessage Message;
		assert(World.Consume(Bytes.data(), Bytes.size(), Message) == AcCore::EInboundDecode::Decoded);
	}

	/** A placed object X metres east of the player's spot (10, 10, 0) in the player's landblock. */
	void Place(uint32_t Id, float East, uint32_t ItemType, uint32_t Flags, uint8_t Radar, uint32_t Wielder = 0)
	{
		std::vector<uint8_t> Bytes;
		PutU32(Bytes, 0xF745u);
		PutU32(Bytes, Id);
		Bytes.insert(Bytes.end(), {0x11, 0, 0, 0});
		PutU32(Bytes, 1u << 15); // HasPosition
		PutU32(Bytes, 0);
		PutU32(Bytes, Cell);
		for (const float Value : {10.0f + East, 10.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f})
		{
			PutF32(Bytes, Value);
		}
		for (int32_t Index = 0; Index < 9; ++Index)
		{
			PutU16(Bytes, 0);
		}
		Pad(Bytes);
		const uint32_t Mask = (Wielder ? 1u << 15 : 0u) | (Radar ? 1u << 23 : 0u);
		PutU32(Bytes, Mask);
		PutU16(Bytes, 0); // empty name
		Pad(Bytes);
		PutU16(Bytes, 0x321);
		PutU16(Bytes, 0x345);
		PutU32(Bytes, ItemType);
		PutU32(Bytes, Flags);
		if (Wielder)
		{
			PutU32(Bytes, Wielder);
		}
		if (Radar)
		{
			PutU8(Bytes, Radar);
		}
		Pad(Bytes);
		Consume(Bytes);
	}

	/** A fellowship full update naming these members, in this order. */
	void Fellowship(std::initializer_list<uint32_t> Members)
	{
		std::vector<uint8_t> Bytes;
		for (const uint32_t Word : {0xF7B0u, Player, 2u, 0x2BEu})
		{
			PutU32(Bytes, Word);
		}
		PutU32(Bytes, 0x00200000u | static_cast<uint32_t>(Members.size()));
		for (const uint32_t Member : Members)
		{
			PutU32(Bytes, Member);
			for (int32_t Field = 0; Field < 10; ++Field)
			{
				PutU32(Bytes, 0);
			}
			PutU16(Bytes, 0); // empty name
			Pad(Bytes);
		}
		PutU16(Bytes, 0); // empty fellowship name
		Pad(Bytes);
		for (const uint32_t Word : {Player, 1u, 0u, 0u, 0u, 0x00100000u})
		{
			PutU32(Bytes, Word);
		}
		Consume(Bytes);
	}

	void SetAttacker(uint32_t Id)
	{
		std::vector<uint8_t> Bytes;
		PutU32(Bytes, 0x02D9u);
		PutU8(Bytes, 1);
		PutU32(Bytes, 0xBu);
		PutU32(Bytes, Id);
		Consume(Bytes);
	}

	/** Someone picks the object up: a PickupEvent at the object's instance (0) with a newer position stamp. */
	void Pickup(uint32_t Id)
	{
		std::vector<uint8_t> Bytes;
		PutU32(Bytes, AcCore::PickupEventMessageType);
		PutU32(Bytes, Id);
		PutU16(Bytes, 0);
		PutU16(Bytes, 1);
		Consume(Bytes);
	}

	/** The parent wields the child in its right hand. */
	void Wield(uint32_t ParentId, uint32_t ChildId)
	{
		std::vector<uint8_t> Bytes;
		for (const uint32_t Word : {AcCore::ParentEventMessageType, ParentId, ChildId, 1u, 1u})
		{
			PutU32(Bytes, Word);
		}
		PutU16(Bytes, 0);
		PutU16(Bytes, 1);
		Consume(Bytes);
	}
};

static void VerifySelectionRange()
{
	AcCore::FObjectPosition Outdoors{};
	Outdoors.CellId = Cell;
	Outdoors.Origin.X = 160.0f;
	AcCore::FObjectPosition Target{};
	Target.CellId = Cell + 0x01000000u;
	Target.Origin.X = 43.0f; // 192 + 43 - 160 = 75 metres across the east block edge.
	Target.Origin.Z = 90.0f;

	AcCore::FSelectionRangeCheck Range;
	Range.Register(Outdoors, 10.0);
	assert(!Range.ShouldClear(Outdoors, Target, 11.0, false));
	Target.Origin.X += 0.125f;
	assert(!Range.ShouldClear(Outdoors, Target, 11.9, false));
	assert(!Range.ShouldClear(Outdoors, Target, 12.0, true));
	assert(Range.ShouldClear(Outdoors, Target, 13.0, false));
	assert(!Range.ShouldClear(Outdoors, Target, 14.0, false));

	AcCore::FObjectPosition Indoors = Outdoors;
	Indoors.CellId = (Cell & 0xFFFF0000u) | 0x0100u;
	Target.CellId = Indoors.CellId;
	Target.Origin.X = 185.0f;
	Range.Register(Indoors, 20.0);
	assert(!Range.ShouldClear(Indoors, Target, 21.0, false));
	Target.Origin.X += 0.125f;
	// The out-of-range visible check re-registers against the player's new outdoor cell.
	assert(!Range.ShouldClear(Outdoors, Target, 22.0, true));
	assert(!Range.ShouldClear(Outdoors, Target, 23.0, false));
	Range.Register(Indoors, 24.0);
	assert(Range.ShouldClear(Indoors, Target, 25.0, false));
}

/** #10019: what the player sees comes before what is behind a wall or out of the view, in every stance. */
static void VerifyTargetsInSight()
{
	using AcCore::ETargetStep;
	constexpr uint32_t Smith = 0x80000011u;
	constexpr uint32_t NearMonster = 0x80000012u;
	constexpr uint32_t FarMonster = 0x80000013u;
	constexpr uint32_t Guard = 0x80000014u;
	constexpr uint32_t Corpse = 0x80000015u;
	constexpr uint32_t OtherPlayer = 0x50000002u;
	FScene Scene;
	std::vector<uint8_t> Login;
	PutU32(Login, AcCore::CreatePlayerMessageType);
	PutU32(Login, Player);
	Scene.Consume(Login);
	std::vector<uint8_t> Description;
	for (const uint32_t Word : {0xF7B0u, Player, 1u, 0x13u, 0u, 1u, 0u, Player, 0u, 0u, 0u, 0u, 0u})
	{
		PutU32(Description, Word);
	}
	Scene.Consume(Description);
	Scene.Place(Player, 0.0f, CreatureType, PlayerFlag, 4);
	Scene.Place(Smith, 5.0f, CreatureType, 0, 4);
	Scene.Place(NearMonster, 9.0f, CreatureType, Attackable, 4);
	Scene.Place(Guard, 11.0f, CreatureType, 0, 4);
	Scene.Place(FarMonster, 16.0f, CreatureType, Attackable, 4);

	std::vector<uint32_t> Seen;
	FSelectionKeyContext Context;
	Context.Player.CellId = Cell;
	Context.Player.Origin = {10.0f, 10.0f, 0.0f};
	Context.IsInSight = [&Seen](uint32_t Id) { return std::find(Seen.begin(), Seen.end(), Id) != Seen.end(); };
	const auto Step = [&](ETargetStep Target, uint32_t Selection)
	{
		Context.Selection = Selection;
		return AcCore::FindStanceTarget(Scene.World, Target, Context);
	};
	const auto SetCombatMode = [&Scene](uint8_t Mode, uint8_t Stamp)
	{
		Scene.Consume({0xCD, 0x02, 0, 0, Stamp, 0x28, 0, 0, 0, Mode, 0, 0, 0});
	};

	// Peace. The smith is behind a wall.
	Seen = {NearMonster, FarMonster};
	assert(Step(ETargetStep::Nearest, 0) == NearMonster);
	assert(Step(ETargetStep::Next, NearMonster) == FarMonster);
	assert(Step(ETargetStep::Next, FarMonster) == Smith); // those out of sight follow, near to far
	Context.bStepsOn = true;
	assert(Step(ETargetStep::Next, Smith) == Guard);
	assert(Step(ETargetStep::Next, Guard) == NearMonster);
	assert(Step(ETargetStep::Previous, NearMonster) == Guard);
	Context.bStepsOn = false;
	assert(Step(ETargetStep::Next, Smith) == NearMonster); // later on, back to what is in sight
	Seen = {FarMonster};
	assert(Step(ETargetStep::Next, FarMonster) == Smith); // a monster out of sight is no target in peace
	assert(Step(ETargetStep::Next, NearMonster) == FarMonster);

	// Someone to talk to about as near comes before a monster, but not one well behind it.
	Seen = {NearMonster, Guard};
	assert(Step(ETargetStep::Nearest, 0) == Guard);
	assert(Step(ETargetStep::Next, Guard) == NearMonster);
	Scene.Place(Guard, 15.0f, CreatureType, 0, 4);
	assert(Step(ETargetStep::Nearest, 0) == NearMonster);

	// Another player in sight comes after the monsters, and before who is out of sight.
	Scene.Place(OtherPlayer, 1.0f, CreatureType, PlayerFlag, 4);
	Seen = {OtherPlayer, FarMonster};
	assert(Step(ETargetStep::Nearest, 0) == FarMonster);
	Seen = {OtherPlayer};
	assert(Step(ETargetStep::Nearest, 0) == OtherPlayer);

	// Nothing in sight: as without the question.
	Seen.clear();
	assert(Step(ETargetStep::Nearest, 0) == Smith);
	assert(Step(ETargetStep::Next, Smith) == Guard);

	// A looted corpse leads on to who is in sight, not to a new one behind the wall.
	Scene.Place(Corpse, 3.0f, 0x200, 0x2001u, 0);
	Scene.Place(Corpse + 1, 4.0f, 0x200, 0x2001u, 0);
	Context.IsCorpseOpened = [=](uint32_t Id) { return Id == Corpse; };
	Seen = {Corpse, NearMonster};
	assert(Step(ETargetStep::Next, Corpse) == NearMonster);
	Seen = {Corpse, Corpse + 1, NearMonster};
	assert(Step(ETargetStep::Next, Corpse) == Corpse + 1);

	// The monster that attacks the player comes before the corpse at their feet, also from behind; a step passes on.
	Context.Attacker = NearMonster;
	assert(Step(ETargetStep::Nearest, 0) == NearMonster);
	assert(Step(ETargetStep::Nearest, Corpse + 1) == NearMonster);
	Seen = {Corpse + 1};
	assert(Step(ETargetStep::Nearest, 0) == NearMonster);
	assert(Step(ETargetStep::Next, 0) == Corpse + 1);
	Context.Attacker = OtherPlayer;
	assert(Step(ETargetStep::Nearest, 0) == Corpse + 1);
	Context.Attacker = 0;

	// Fighting: monsters alone, those in sight first; one behind the player's back can still be reached.
	SetCombatMode(2, 2);
	Seen = {Smith, FarMonster};
	assert(Step(ETargetStep::Nearest, 0) == FarMonster);
	assert(Step(ETargetStep::Next, FarMonster) == NearMonster);
	assert(Step(ETargetStep::Next, NearMonster) == FarMonster);
	Seen = {Smith};
	assert(Step(ETargetStep::Nearest, 0) == NearMonster);
	// A lock keeps to distance alone, and so does a spell that helps others.
	Seen = {FarMonster};
	Context.Reach = 40.0f;
	assert(Step(ETargetStep::Next, 0) == NearMonster);
	Context.Reach.reset();
	SetCombatMode(8, 3);
	Context.Selection = 0;
	assert(AcCore::FindStanceTarget(Scene.World, ETargetStep::Nearest, Context, /*bHelpsOthers=*/true) == OtherPlayer);
	Context.Selection = OtherPlayer;
	assert(AcCore::FindStanceTarget(Scene.World, ETargetStep::Next, Context, /*bHelpsOthers=*/true) == NearMonster);
}

/** #10029: fellows first for a helpful spell and a healing kit, and the way back to a friend or an enemy. */
static void VerifyFellowsFirst()
{
	using AcCore::ETargetSide;
	using AcCore::ETargetStep;
	constexpr uint32_t Stranger = 0x50000002u;
	constexpr uint32_t FarStranger = 0x50000003u;
	constexpr uint32_t NearFellow = 0x50000004u;
	constexpr uint32_t FarFellow = 0x50000005u;
	constexpr uint32_t GoneFellow = 0x50000006u;
	constexpr uint32_t Monster = 0x80000021u;
	constexpr uint32_t Smith = 0x80000022u;
	FScene Scene;
	std::vector<uint8_t> Login;
	PutU32(Login, AcCore::CreatePlayerMessageType);
	PutU32(Login, Player);
	Scene.Consume(Login);
	std::vector<uint8_t> Description;
	for (const uint32_t Word : {0xF7B0u, Player, 1u, 0x13u, 0u, 1u, 0u, Player, 0u, 0u, 0u, 0u, 0u})
	{
		PutU32(Description, Word);
	}
	Scene.Consume(Description);
	Scene.Place(Player, 0.0f, CreatureType, PlayerFlag, 4);
	Scene.Place(Monster, 1.0f, CreatureType, Attackable, 4);
	Scene.Place(Smith, 1.5f, CreatureType, 0, 4);
	Scene.Place(Stranger, 2.0f, CreatureType, PlayerFlag, 4);
	Scene.Place(FarStranger, 8.0f, CreatureType, PlayerFlag, 4);
	Scene.Place(NearFellow, 12.0f, CreatureType, PlayerFlag, 4);
	Scene.Place(FarFellow, 20.0f, CreatureType, PlayerFlag, 4);
	Scene.Place(GoneFellow, 90.0f, CreatureType, PlayerFlag, 4);
	Scene.Consume({0xCD, 0x02, 0, 0, 1, 0x28, 0, 0, 0, 8, 0, 0, 0}); // the magic stance

	FSelectionKeyContext Context;
	Context.Player.CellId = Cell;
	Context.Player.Origin = {10.0f, 10.0f, 0.0f};
	bool bTakesCaster = false;
	const auto Help = [&](ETargetStep Step, uint32_t Selection)
	{
		Context.Selection = Selection;
		return AcCore::FindStanceTarget(Scene.World, Step, Context, /*bHelpsOthers=*/true, bTakesCaster);
	};
	const auto Heal = [&](ETargetStep Step, uint32_t Selection)
	{
		Context.Selection = Selection;
		return AcCore::FindAimTarget(Scene.World, Step, Context,
			[](uint32_t Id) { return Id >= 0x50000000u && Id < 0x60000000u; }, /*bFellowsFirst=*/true);
	};
	const auto WalksThrough = [](const auto& Press, std::initializer_list<uint32_t> Order)
	{
		const std::vector<uint32_t> Ids(Order);
		for (size_t Index = 0; Index < Ids.size(); ++Index)
		{
			const uint32_t Following = Ids[(Index + 1) % Ids.size()];
			assert(Press(ETargetStep::Next, Ids[Index]) == Following);
			assert(Press(ETargetStep::Previous, Following) == Ids[Index]);
		}
	};
	// No fellowship: near to far.
	assert(Help(ETargetStep::Next, 0) == Stranger);
	WalksThrough(Help, {Stranger, FarStranger, NearFellow, FarFellow, Monster});
	WalksThrough(Heal, {Stranger, FarStranger, NearFellow, FarFellow});
	assert(AcCore::GetTargetSide(Scene.World, NearFellow) == ETargetSide::Friend);

	// The roster's order, whoever is nearer, without the one out of range and the player.
	Scene.Fellowship({GoneFellow, FarFellow, Player, NearFellow});
	assert(Help(ETargetStep::Next, 0) == FarFellow);
	assert(Help(ETargetStep::Previous, Smith) == FarFellow); // from what is no target, always the first
	assert(Help(ETargetStep::Nearest, Monster) == NearFellow);
	WalksThrough(Help, {FarFellow, NearFellow, Stranger, FarStranger, Monster});
	assert(Heal(ETargetStep::Next, Monster) == FarFellow);
	assert(Heal(ETargetStep::Nearest, Stranger) == NearFellow);
	WalksThrough(Heal, {FarFellow, NearFellow, Stranger, FarStranger});
	bTakesCaster = true;
	assert(Help(ETargetStep::Next, Smith) == Player);
	WalksThrough(Help, {Player, FarFellow, NearFellow, Stranger, FarStranger, Monster});

	assert(AcCore::GetTargetSide(Scene.World, Monster) == ETargetSide::Enemy);
	assert(AcCore::GetTargetSide(Scene.World, Stranger) == ETargetSide::Friend);
	assert(AcCore::GetTargetSide(Scene.World, Smith) == ETargetSide::Neither);
	assert(AcCore::GetTargetSide(Scene.World, Player) == ETargetSide::Neither);
	assert(AcCore::GetTargetSide(Scene.World, 0) == ETargetSide::Neither);
	assert(AcCore::CanReturnTo(Scene.World, Context, FarFellow, false));
	assert(!AcCore::CanReturnTo(Scene.World, Context, GoneFellow, false));
	assert(!AcCore::CanReturnTo(Scene.World, Context, 0x50000099u, false));
	Scene.Place(FarFellow, 40.0f, CreatureType, PlayerFlag, 4);
	assert(AcCore::CanReturnTo(Scene.World, Context, FarFellow, false));
	assert(!AcCore::CanReturnTo(Scene.World, Context, FarFellow, true)); // too far to walk to with a kit
}

/** #9506: what a gamepad's target and use buttons pick. */
static void VerifyGamepadTargets()
{
	constexpr uint32_t Townsfolk = 0x80000001u;
	constexpr uint32_t Vendor = 0x80000002u;
	constexpr uint32_t Lifestone = 0x80000003u;
	constexpr uint32_t NearMonster = 0x80000004u;
	constexpr uint32_t FarMonster = 0x80000005u;
	constexpr uint32_t Corpse = 0x80000006u;
	constexpr uint32_t Item = 0x80000007u;
	constexpr uint32_t OtherPlayer = 0x50000002u;
	FScene Scene;
	std::vector<uint8_t> Login;
	PutU32(Login, AcCore::CreatePlayerMessageType);
	PutU32(Login, Player);
	Scene.Consume(Login);
	std::vector<uint8_t> Description;
	for (const uint32_t Word : {0xF7B0u, Player, 1u, 0x13u, 0u, 1u, 0u, Player, 0u, 0u, 0u, 0u, 0u})
	{
		PutU32(Description, Word);
	}
	Scene.Consume(Description);
	Scene.Place(Player, 0.0f, CreatureType, PlayerFlag, 4);
	Scene.Place(OtherPlayer, 1.0f, CreatureType, PlayerFlag, 4);
	Scene.Place(NearMonster, 2.0f, CreatureType, Attackable, 4);
	Scene.Place(Corpse, 3.0f, 0x200, 0x2001u, 0);
	Scene.Place(Item, 3.5f, 1, 0, 0);
	Scene.Place(Townsfolk, 5.0f, CreatureType, 0, 4);
	Scene.Place(FarMonster, 9.0f, CreatureType, Attackable, 4);
	Scene.Place(Vendor, 12.0f, CreatureType, Attackable | 0x200u, 4);
	Scene.Place(Lifestone, 20.0f, 0x10000, 0x4000, 0);

	FSelectionKeyContext Context;
	Context.Player.CellId = Cell;
	Context.Player.Origin = {10.0f, 10.0f, 0.0f};
	const auto Step = [&](AcCore::ETargetStep Target, uint32_t Selection)
	{
		Context.Selection = Selection;
		return AcCore::FindStanceTarget(Scene.World, Target, Context);
	};
	using AcCore::ETargetStep;
	assert(Step(ETargetStep::Nearest, 0) == Corpse);
	assert(Step(ETargetStep::Nearest, OtherPlayer) == Corpse);
	assert(Step(ETargetStep::Next, 0) == OtherPlayer); // unlike retail's keys, a first press takes the nearest
	assert(Step(ETargetStep::Next, FarMonster) == OtherPlayer);
	assert(Step(ETargetStep::Next, OtherPlayer) == Corpse);
	assert(Step(ETargetStep::Next, Corpse) == Townsfolk);
	assert(Step(ETargetStep::Next, Townsfolk) == Vendor);
	assert(Step(ETargetStep::Next, Vendor) == Lifestone);
	assert(Step(ETargetStep::Next, Lifestone) == OtherPlayer);
	assert(Step(ETargetStep::Previous, OtherPlayer) == Lifestone);
	// Opened, the corpse comes after everything else, and can still be reached.
	Context.IsCorpseOpened = [=](uint32_t Id) { return Id == Corpse; };
	assert(Step(ETargetStep::Nearest, 0) == Townsfolk);
	assert(Step(ETargetStep::Next, OtherPlayer) == Townsfolk);
	assert(Step(ETargetStep::Next, Lifestone) == Corpse);
	assert(Step(ETargetStep::Next, Corpse) == OtherPlayer);
	assert(Step(ETargetStep::Previous, OtherPlayer) == Corpse);
	Context.IsCorpseOpened = {};

	// An item waiting for its target: only what it takes, whatever its kind.
	std::vector<uint32_t> Fits{Corpse, Item, Townsfolk};
	const auto Aim = [&](ETargetStep Target, uint32_t Selection)
	{
		Context.Selection = Selection;
		return AcCore::FindAimTarget(Scene.World, Target, Context, [&Fits](uint32_t Id)
		{
			return std::find(Fits.begin(), Fits.end(), Id) != Fits.end();
		});
	};
	assert(Aim(ETargetStep::Next, 0) == Corpse);
	assert(Aim(ETargetStep::Next, FarMonster) == Corpse); // from what does not fit, the nearest
	assert(Aim(ETargetStep::Next, Corpse) == Item);
	assert(Aim(ETargetStep::Next, Item) == Townsfolk);
	assert(Aim(ETargetStep::Next, Townsfolk) == Corpse);
	assert(Aim(ETargetStep::Previous, Corpse) == Townsfolk);
	Fits.clear();
	assert(!Aim(ETargetStep::Next, Corpse));

	const auto SetCombatMode = [&Scene](uint8_t Mode, uint8_t Stamp)
	{
		Scene.Consume({0xCD, 0x02, 0, 0, Stamp, 0x28, 0, 0, 0, Mode, 0, 0, 0});
	};
	for (const uint8_t Mode : {uint8_t{2}, uint8_t{4}, uint8_t{8}})
	{
		SetCombatMode(Mode, Mode);
		assert(Step(ETargetStep::Nearest, Townsfolk) == NearMonster);
		assert(Step(ETargetStep::Next, NearMonster) == FarMonster);
		assert(Step(ETargetStep::Next, FarMonster) == NearMonster);
	}
	// A helpful spell in the magic stance, which the loop ended in: the players near to far, then the monsters.
	const auto Help = [&](ETargetStep Target, uint32_t Selection)
	{
		Context.Selection = Selection;
		return AcCore::FindStanceTarget(Scene.World, Target, Context, /*bHelpsOthers=*/true);
	};
	assert(Help(ETargetStep::Nearest, NearMonster) == OtherPlayer);
	assert(Help(ETargetStep::Next, 0) == OtherPlayer);
	assert(Help(ETargetStep::Next, Player) == OtherPlayer);
	assert(Help(ETargetStep::Next, OtherPlayer) == NearMonster);
	assert(Help(ETargetStep::Next, NearMonster) == FarMonster);
	assert(Help(ETargetStep::Next, FarMonster) == OtherPlayer);
	assert(Help(ETargetStep::Previous, OtherPlayer) == FarMonster);
	assert(Help(ETargetStep::Previous, NearMonster) == OtherPlayer);
	// One that goes on the caster as well: the caster first, then all the others.
	const auto HelpAll = [&](ETargetStep Target, uint32_t Selection)
	{
		Context.Selection = Selection;
		return AcCore::FindStanceTarget(Scene.World, Target, Context, /*bHelpsOthers=*/true, /*bTakesCaster=*/true);
	};
	assert(HelpAll(ETargetStep::Next, 0) == Player);
	assert(HelpAll(ETargetStep::Previous, 0) == Player);
	assert(HelpAll(ETargetStep::Nearest, NearMonster) == Player);
	assert(HelpAll(ETargetStep::Next, Player) == OtherPlayer);
	assert(HelpAll(ETargetStep::Next, OtherPlayer) == NearMonster);
	assert(HelpAll(ETargetStep::Next, FarMonster) == Player);
	assert(HelpAll(ETargetStep::Previous, Player) == FarMonster);
	assert(HelpAll(ETargetStep::Previous, NearMonster) == OtherPlayer);
	assert(HelpAll(ETargetStep::Previous, OtherPlayer) == Player);
	assert(Step(ETargetStep::Next, OtherPlayer) == NearMonster); // a harmful one leaves the player at once
	SetCombatMode(2, 9);
	assert(Help(ETargetStep::Next, 0) == NearMonster); // no spell is cast in another stance
	SetCombatMode(8, 10);
	Context.Reach = 5.0f; // locked on: the far monster is out of reach
	assert(Step(ETargetStep::Next, NearMonster) != FarMonster);
	assert(Step(ETargetStep::Previous, FarMonster) == NearMonster);
	Context.Reach.reset();

	std::function<bool(uint32_t)> CanUse = [](uint32_t) { return true; };
	const auto Use = [&](uint32_t Selection)
	{
		Context.Selection = Selection;
		return AcCore::FindUseTarget(Scene.World, Context, CanUse);
	};
	// Everything lies east. Facing east, the corpse is in front; the player and the living monster nearer are not used.
	const float Half = std::sqrt(0.5f);
	Context.Player.Rotation = {Half, 0.0f, 0.0f, -Half};
	assert(Use(0) == Corpse);
	assert(Use(Corpse) == Corpse);
	Context.IsBehindWall = [=](uint32_t Id) { return Id == Corpse; };
	assert(Use(0) == Item);
	Context.IsBehindWall = {};
	assert(!Use(NearMonster)); // still in the magic stance: a fight is not broken off
	SetCombatMode(1, 11);
	assert(Use(NearMonster) == Corpse);
	assert(Use(OtherPlayer) == Corpse);
	assert(Use(Townsfolk) == Townsfolk); // a usable selection near by is what the player means
	assert(Use(Vendor) == Corpse);       // one far off yields to what is in front
	Context.IsCorpseOpened = [=](uint32_t Id) { return Id == Corpse; };
	assert(Use(0) == Item);
	assert(Use(Corpse) == Corpse); // chosen, an opened corpse opens again
	Context.bSelectionFromUse = true; // left selected by the use button, it does not hold the next press
	assert(Use(Corpse) == Item);
	assert(Use(Townsfolk) == Item);
	// A walk to it broken off with a nudge of the stick goes on; one the player walked away from does not.
	Context.BrokenOffAt = Context.Player;
	Context.BrokenOffAt->Origin.X += 1.5f;
	assert(Use(Corpse) == Corpse);
	Context.BrokenOffAt->Origin.X += 3.0f;
	assert(Use(Corpse) == Item);
	Context.BrokenOffAt.reset();
	Context.bSelectionFromUse = false;
	// Facing away: a corpse to open behind the player, else the far selection, else the nearest usable thing.
	Context.Player.Rotation = {Half, 0.0f, 0.0f, Half};
	Context.IsCorpseOpened = {};
	assert(Use(Vendor) == Corpse);
	Context.IsCorpseOpened = [=](uint32_t Id) { return Id == Corpse; };
	assert(Use(Vendor) == Vendor);
	assert(Use(0) == Item);
	CanUse = [=](uint32_t Id) { return Id == Vendor; };
	assert(Use(Vendor) == Vendor);
	assert(!Use(Townsfolk));
	assert(!Use(0));
	// Stood in and a step past its middle, a house's marker is still what is used, not what lies on ahead.
	constexpr uint32_t Marker = 0x8000000Du;
	Scene.Place(Marker, -0.15f, 0, 0, 0);
	CanUse = [=](uint32_t Id) { return Id == Item || Id == Marker; };
	Context.Player.Rotation = {Half, 0.0f, 0.0f, -Half};
	assert(Use(0) == Marker);
	Scene.Place(Marker, -0.6f, 0, 0, 0);
	assert(Use(0) == Item); // just behind the player
	Scene.Place(Marker, -0.15f, 0, 0x1000, 0);
	assert(Use(0) == Item); // an open door, stood in on the way through
	Scene.Pickup(Marker);
	Context.Player.Rotation = {Half, 0.0f, 0.0f, Half};

	// A pile: from a corpse done with, a step goes to the nearest still to be opened, and one behind the player comes
	// before one done with in front.
	constexpr uint32_t SecondCorpse = 0x80000008u;
	constexpr uint32_t ThirdCorpse = 0x80000009u;
	constexpr uint32_t DistantCorpse = 0x8000000Au;
	Scene.Place(SecondCorpse, 4.0f, 0x200, 0x2001u, 0);
	Scene.Place(ThirdCorpse, 4.5f, 0x200, 0x2001u, 0);
	Scene.Place(DistantCorpse, 30.0f, 0x200, 0x2001u, 0);
	CanUse = [&](uint32_t Id) { return Id == Corpse || Id == SecondCorpse || Id == ThirdCorpse; };
	std::vector<uint32_t> Opened{Corpse};
	Context.IsCorpseOpened = [&Opened](uint32_t Id) { return std::find(Opened.begin(), Opened.end(), Id) != Opened.end(); };
	Context.bSelectionFromUse = true;
	assert(Step(ETargetStep::Next, Corpse) == SecondCorpse);
	assert(Use(Corpse) == SecondCorpse);
	Opened.push_back(SecondCorpse);
	assert(Use(SecondCorpse) == ThirdCorpse);
	Opened.push_back(ThirdCorpse);
	constexpr uint32_t OuterCorpse = 0x8000000Bu;
	Scene.Place(OuterCorpse, 7.5f, 0x200, 0x2001u, 0);
	CanUse = [&](uint32_t Id) { return Id == Corpse || Id == SecondCorpse || Id == ThirdCorpse || Id == OuterCorpse; };
	assert(Use(ThirdCorpse) == OuterCorpse);
	Opened.push_back(OuterCorpse);
	constexpr uint32_t FarCorpse = 0x8000000Cu;
	Scene.Place(FarCorpse, 14.0f, 0x200, 0x2001u, 0);
	CanUse = [&](uint32_t Id) { return Id == Corpse || Id == FarCorpse; };
	assert(Use(ThirdCorpse) == FarCorpse); // rather than open one again, it goes there
	Context.IsBehindWall = [=](uint32_t Id) { return Id == FarCorpse; };
	assert(Use(ThirdCorpse) == Corpse);
	Context.IsBehindWall = {};
	CanUse = [=](uint32_t Id) { return Id == FarCorpse; };
	assert(!Use(ThirdCorpse));
	// Chosen, one done with opens again from as far as LB and RB reach. LB goes to the one just closed first.
	CanUse = [](uint32_t) { return true; };
	Context.bSelectionFromUse = false;
	assert(Use(FarCorpse) == FarCorpse);
	Opened.push_back(FarCorpse);
	assert(Use(FarCorpse) == FarCorpse);
	Context.JustClosedCorpse = FarCorpse;
	assert(Step(ETargetStep::Previous, Corpse) == FarCorpse);
	assert(Step(ETargetStep::Next, Corpse) != FarCorpse);
	Context.JustClosedCorpse = DistantCorpse;
	assert(Step(ETargetStep::Previous, Corpse) != DistantCorpse); // out of reach
	Context.JustClosedCorpse = 0;
	Context.bSelectionFromUse = true;
	CanUse = [&](uint32_t Id) { return Id == Corpse || Id == SecondCorpse; };
	Scene.Place(FarCorpse, 300.0f, 0x200, 0x2001u, 0);
	// All done with: the nearest opens again.
	Context.Player.Rotation = {Half, 0.0f, 0.0f, -Half};
	assert(Use(ThirdCorpse) == Corpse);
	assert(Step(ETargetStep::Next, Corpse) == SecondCorpse);
	// #10023: what is shown is kept until something is clearly nearer, and a press takes it. A corpse opened since then is
	// not what the player means.
	Opened.clear();
	Scene.Place(SecondCorpse, 2.0f, 0x200, 0x2001u, 0);
	Scene.Place(Corpse, 2.3f, 0x200, 0x2001u, 0);
	assert(Use(0) == SecondCorpse);
	Context.ShownUse = Corpse;
	assert(Use(0) == Corpse);
	Scene.Place(Corpse, 2.6f, 0x200, 0x2001u, 0);
	assert(Use(0) == SecondCorpse);
	Context.bTakesShownUse = true;
	assert(Use(0) == Corpse);
	Opened.push_back(Corpse);
	assert(Use(0) == SecondCorpse);
	Opened.push_back(SecondCorpse);
	assert(Use(0) == Corpse); // both done with
	Context.ShownUse = 0;
	Context.bTakesShownUse = false;
	assert((AcCore::FindUseCorpses(Scene.World, Context.Player) == std::vector<uint32_t>{SecondCorpse, Corpse, ThirdCorpse, OuterCorpse}));
	Scene.Place(Corpse, 3.0f, 0x200, 0x2001u, 0);
	Scene.Place(SecondCorpse, 4.0f, 0x200, 0x2001u, 0);
	// In a fight the corpses wait for the last monster, and a lock never goes to them.
	Opened.clear();
	SetCombatMode(2, 12);
	assert(Step(ETargetStep::Next, FarMonster) == NearMonster);
	Context.JustClosedCorpse = SecondCorpse;
	assert(Step(ETargetStep::Previous, NearMonster) == FarMonster); // nor does LB, back into the one just closed
	Scene.Pickup(NearMonster);
	Scene.Pickup(FarMonster);
	assert(Step(ETargetStep::Previous, 0) == SecondCorpse);
	SetCombatMode(8, 13);
	assert(Help(ETargetStep::Previous, 0) == OtherPlayer); // a helpful spell's targets come before that corpse too
	SetCombatMode(2, 14);
	Context.JustClosedCorpse = 0;
	assert(Step(ETargetStep::Next, 0) == Corpse);
	assert(Step(ETargetStep::Next, OuterCorpse) == Corpse); // the one 30 m off is left out
	Context.Reach = 5.0f;
	assert(!Step(ETargetStep::Next, 0));
}

int main()
{
	VerifySelectionRange();
	VerifyTargetsInSight();
	VerifyFellowsFirst();
	VerifyGamepadTargets();
	constexpr uint32_t Near = 0x80000001u;
	constexpr uint32_t Middle = 0x80000002u;
	constexpr uint32_t Far = 0x80000003u;
	constexpr uint32_t Edge = 0x80000004u;
	constexpr uint32_t OutOfRange = 0x80000005u;
	constexpr uint32_t Hidden = 0x80000006u;
	constexpr uint32_t Townsfolk = 0x80000007u;
	constexpr uint32_t Vendor = 0x80000008u;
	constexpr uint32_t OtherPlayer = 0x50000002u;
	constexpr uint32_t Item = 0x80000009u;
	constexpr uint32_t Wielded = 0x8000000Au;
	constexpr uint32_t Portal = 0x8000000Bu;
	constexpr uint32_t Rival = 0x50000003u;
	constexpr uint32_t NearCorpse = 0x8000000Cu;
	constexpr uint32_t MidCorpse = 0x8000000Du;
	constexpr uint32_t FarCorpse = 0x8000000Eu;
	constexpr uint32_t CorpseFlags = 0x2001u; // Openable + Corpse

	FScene Scene;
	{
		std::vector<uint8_t> Bytes;
		PutU32(Bytes, AcCore::CreatePlayerMessageType);
		PutU32(Bytes, Player);
		Scene.Consume(Bytes);
	}
	Scene.Consume([] {
		std::vector<uint8_t> Bytes;
		for (const uint32_t Word : {0xF7B0u, Player, 1u, 0x13u, 0u, 1u, 0u, Player, 0u, 0u, 0u, 0u, 0u})
		{
			PutU32(Bytes, Word);
		}
		return Bytes;
	}());
	Scene.Place(Player, 0.0f, CreatureType, PlayerFlag, 4);
	Scene.Place(Near, 5.0f, CreatureType, Attackable, 4);
	Scene.Place(Middle, 10.0f, CreatureType, Attackable, 4);
	Scene.Place(Far, 20.0f, CreatureType, Attackable, 4);
	Scene.Place(Edge, 30.0f, CreatureType, Attackable, 4);
	Scene.Place(OutOfRange, 80.0f, CreatureType, Attackable, 4);
	Scene.Place(Hidden, 3.0f, CreatureType, Attackable | 0x80u, 4);
	Scene.Place(Townsfolk, 2.0f, CreatureType, 0, 4);
	Scene.Place(Vendor, 4.0f, CreatureType, Attackable | 0x200u, 4);
	Scene.Place(OtherPlayer, 7.0f, CreatureType, PlayerFlag, 4);
	// A free player-killer: attackable, so a monster too, until the fellowship takes it.
	Scene.Place(Rival, 12.0f, CreatureType, PlayerFlag | 0x200000u, 4);
	Scene.Place(Item, 6.0f, 1, 0, 0);
	Scene.Place(Wielded, 3.0f, 1, 0, 0, OtherPlayer);
	Scene.Place(Portal, 35.0f, 0x10000, 0x40000, 0);
	Scene.Place(NearCorpse, 8.0f, 0x200, CorpseFlags, 0);
	Scene.Place(MidCorpse, 15.0f, 0x200, CorpseFlags, 0);
	Scene.Place(FarCorpse, 28.0f, 0x200, CorpseFlags, 0);

	FSelectionKeyContext Context;
	Context.Player.CellId = Cell;
	Context.Player.Origin = {10.0f, 10.0f, 0.0f};
	const auto Key = [&](ESelectionKey Pressed, uint32_t Selection) -> std::optional<uint32_t>
	{
		Context.Selection = Selection;
		return FindSelectionKeyTarget(Scene.World, Pressed, Context);
	};

	// Monsters: attackable creatures on the radar, no vendor, the hidden one left out, ordered by distance.
	assert(Key(ESelectionKey::ClosestMonster, 0) == Near);
	assert(Key(ESelectionKey::ClosestMonster, Far) == Near);
	assert(Key(ESelectionKey::NextMonster, Near) == Middle);
	assert(Key(ESelectionKey::NextMonster, Far) == Edge);
	assert(Key(ESelectionKey::NextMonster, Edge) == Near); // wraps to the closest
	assert(Key(ESelectionKey::PreviousMonster, Middle) == Near);
	assert(Key(ESelectionKey::PreviousMonster, Near) == Edge); // wraps to the farthest
	// From an object of another kind, by its distance.
	assert(Key(ESelectionKey::NextMonster, OtherPlayer) == Middle);
	// With nothing selected, Next starts from the far end and Previous from the near one.
	assert(Key(ESelectionKey::NextMonster, 0) == Edge);
	assert(Key(ESelectionKey::PreviousMonster, 0) == Near);
	// Nothing selected: the previous selection is where the cycle stands.
	Context.PreviousSelection = Near;
	assert(Key(ESelectionKey::NextMonster, 0) == Middle);
	Context.PreviousSelection = 0;

	assert(Key(ESelectionKey::NextMonster, Middle) == Rival);

	// Players, whether attackable or not; Next wraps.
	assert(Key(ESelectionKey::ClosestPlayer, 0) == OtherPlayer);
	assert(Key(ESelectionKey::NextPlayer, OtherPlayer) == Rival);
	assert(Key(ESelectionKey::NextPlayer, Rival) == OtherPlayer);

	// Items: radar-less objects nobody wields, and the portal (corpses are also radar-less containers).
	assert(Key(ESelectionKey::ClosestItem, 0) == Item);
	assert(Key(ESelectionKey::NextItem, Item) == NearCorpse);
	assert(Key(ESelectionKey::NextItem, FarCorpse) == Portal);

	// An item another player picks up or wields has left the world, though the cell it lay in stays recorded: no
	// item key reaches it, from either end of the cycle (#8813).
	constexpr uint32_t PickedUp = 0x8000000Fu;
	constexpr uint32_t Taken = 0x80000010u;
	Scene.Place(PickedUp, 1.0f, 1, 0, 0);
	Scene.Place(Taken, 1.5f, 1, 0, 0);
	assert(Key(ESelectionKey::ClosestItem, 0) == PickedUp);
	Scene.Pickup(PickedUp);
	assert(Scene.World.GetObjects().at(PickedUp).Description.Physics.Position.CellId == Cell);
	assert(Key(ESelectionKey::ClosestItem, 0) == Taken);
	Scene.Wield(OtherPlayer, Taken);
	assert(Key(ESelectionKey::ClosestItem, 0) == Item);
	assert(Key(ESelectionKey::PreviousItem, Item) == Portal);
	assert(Key(ESelectionKey::NextItem, Portal) == Item);
	assert(!Key(ESelectionKey::LastAttacker, 0));
	Scene.SetAttacker(PickedUp);
	assert(!Key(ESelectionKey::LastAttacker, 0));
	Scene.SetAttacker(0);

	// Unopened corpses: only objects with the corpse bit, skipping those already opened this session.
	assert(Key(ESelectionKey::ClosestUnopenedCorpse, 0) == NearCorpse);
	assert(Key(ESelectionKey::UseClosestUnopenedCorpse, FarCorpse) == NearCorpse);
	assert(Key(ESelectionKey::NextUnopenedCorpse, NearCorpse) == MidCorpse);
	assert(Key(ESelectionKey::UseNextUnopenedCorpse, MidCorpse) == FarCorpse);
	assert(Key(ESelectionKey::NextUnopenedCorpse, FarCorpse) == NearCorpse); // wraps to closest
	assert(Key(ESelectionKey::NextUnopenedCorpse, 0) == FarCorpse); // nothing selected starts at far end
	Context.IsCorpseOpened = [=](uint32_t Id) { return Id == NearCorpse; };
	assert(Key(ESelectionKey::ClosestUnopenedCorpse, 0) == MidCorpse);
	assert(Key(ESelectionKey::NextUnopenedCorpse, MidCorpse) == FarCorpse);
	assert(Key(ESelectionKey::NextUnopenedCorpse, FarCorpse) == MidCorpse);
	Context.IsCorpseOpened = [=](uint32_t Id) { return Id == NearCorpse || Id == MidCorpse || Id == FarCorpse; };
	assert(!Key(ESelectionKey::ClosestUnopenedCorpse, 0));
	assert(!Key(ESelectionKey::NextUnopenedCorpse, NearCorpse));
	assert(!Key(ESelectionKey::UseClosestUnopenedCorpse, 0));
	assert(!Key(ESelectionKey::UseNextUnopenedCorpse, 0));
	Context.IsCorpseOpened = {};

	// The compass outside combat takes anything the radar shows: the townsfolk is nearest.
	assert(Key(ESelectionKey::ClosestCompassItem, 0) == Townsfolk);

	// Inside, the radar reaches 25 metres: the edge monster drops out.
	Context.Player.CellId = (Cell & 0xFFFF0000u) | 0x0100u;
	assert(Key(ESelectionKey::NextMonster, Far) == Near);
	Context.Player.CellId = Cell;

	// The last attacker, while within the radar radius.
	assert(!Key(ESelectionKey::LastAttacker, 0));
	Scene.SetAttacker(Middle);
	assert(Key(ESelectionKey::LastAttacker, 0) == Middle);
	Scene.SetAttacker(OutOfRange);
	assert(!Key(ESelectionKey::LastAttacker, 0));
	assert(AcCore::FindCombatAutoTarget(Scene.World, Context, true) == OutOfRange);
	assert(AcCore::FindCombatAutoTarget(Scene.World, Context, false) == Near);
	Scene.SetAttacker(0x8000FFFFu);
	assert(AcCore::FindCombatAutoTarget(Scene.World, Context, true) == Near);

	// The previous selection, while the world holds it; fellows need a fellowship.
	Context.PreviousSelection = Far;
	assert(Key(ESelectionKey::PreviousSelection, Near) == Far);
	Context.PreviousSelection = 0x8000FFFFu;
	assert(!Key(ESelectionKey::PreviousSelection, Near));
	assert(!Key(ESelectionKey::NextFellow, Near));

	// A full fellowship update: its members cycle in roster order, wrapping, from anything else from the first (or
	// last); a fellow is no longer a monster.
	Scene.Fellowship({Rival, Player});
	assert(Key(ESelectionKey::NextFellow, Near) == Rival);
	assert(Key(ESelectionKey::NextFellow, Rival) == Player);
	assert(Key(ESelectionKey::NextFellow, Player) == Rival);
	assert(Key(ESelectionKey::PreviousFellow, Near) == Player);
	assert(Key(ESelectionKey::PreviousFellow, Rival) == Player);
	Context.PreviousSelection = 0;
	assert(Key(ESelectionKey::NextMonster, Middle) == Far);

	Scene.SetAttacker(Middle);
	Scene.World.UpdateObjectVisibility(0xDA55001Du, 0, 1.0);
	assert(Scene.World.GetObjects().count(Middle) == 1);
	assert(!AcCore::FindCombatAutoTarget(Scene.World, Context, true));
	assert(!Key(ESelectionKey::ClosestMonster, 0));
	Context.PreviousSelection = Middle;
	assert(!Key(ESelectionKey::PreviousSelection, 0));
	Scene.World.UpdateObjectVisibility(Cell, 0, 2.0);
	assert(AcCore::FindCombatAutoTarget(Scene.World, Context, true) == Middle);
	assert(AcCore::IsSelectionKey(0x10000035u) && AcCore::IsSelectionKey(0x1000003Eu) &&
		AcCore::IsSelectionKey(0x1000003Fu) && AcCore::IsSelectionKey(0x10000121u) &&
		AcCore::IsSelectionKey(0x10000122u) && !AcCore::IsSelectionKey(0x10000040u));
	assert(AcCore::IsCorpseUseSelectionKey(ESelectionKey::UseClosestUnopenedCorpse) &&
		AcCore::IsCorpseUseSelectionKey(ESelectionKey::UseNextUnopenedCorpse) &&
		!AcCore::IsCorpseUseSelectionKey(ESelectionKey::ClosestUnopenedCorpse) &&
		!AcCore::IsCorpseUseSelectionKey(ESelectionKey::NextUnopenedCorpse));
	return 0;
}
