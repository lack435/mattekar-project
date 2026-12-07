#include "AcCore/AcCastingGameplay.h"
#include "AcCore/AcInventoryGameplay.h"
#include "AcCore/AcShadowState.h"

#include <cassert>
#include <initializer_list>

int main()
{
	constexpr uint32_t Player = 0x50001234;
	constexpr uint32_t OtherPlayer = 0x50001235;
	constexpr uint32_t SelectableCreature = 0x80004322;
	constexpr uint32_t UnattackableCreature = 0x80004326;
	constexpr uint32_t SpellId = 33;
	AcCore::FShadowState World;
	const auto Apply = [&World](std::initializer_list<uint32_t> Words)
	{
		std::vector<uint8_t> Bytes;
		for (const uint32_t Word : Words)
		{
			for (uint32_t Shift = 0; Shift < 32; Shift += 8)
			{
				Bytes.push_back(static_cast<uint8_t>(Word >> Shift));
			}
		}
		AcCore::FInboundMessage Message;
		assert(World.Consume(Bytes.data(), Bytes.size(), Message) == AcCore::EInboundDecode::Decoded);
	};
	AcCore::FSpellDat Dat;
	Dat.Spells[SpellId].Flags = 0x08;
	Dat.Spells[SpellId].Formula.front() = 1;
	Dat.ComponentClasses[1] = 123;
	using AcCore::ESpellCastOutcome;

	Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x10, 8, 4});
	Apply({0xF7B0, Player, 1, 0x13, 0, 1, 0x100, Player, 0x00010001, SpellId,
		0x40000000, 0, 0, 0, 0, 0});
	assert(AcCore::PlanKnownSpellCast(Dat, World, SpellId + 1, 0, "test").Outcome ==
		ESpellCastOutcome::UnknownSpell);
	assert(AcCore::PlanKnownSpellCast(Dat, World, SpellId, 0, "test").Outcome ==
		ESpellCastOutcome::MissingComponents);
	Apply({0xF7B0, Player, 2, 0x13, 2, 1, 0x00010001, 0x44, 0, 0x100, Player,
		0x00010001, SpellId, 0x40000000, 0, 0, 0, 0, 0});
	const auto Decision = AcCore::PlanKnownSpellCast(Dat, World, SpellId, 0, "test");
	assert(Decision.Outcome == ESpellCastOutcome::SendTargeted && Decision.TargetId == Player);

	Dat.Spells[SpellId].Flags = 0;
	Dat.Spells[SpellId].Formula = {1, 2, 3, 4, 0x31};
	Apply({0xF745, OtherPlayer, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x08});
	Apply({0xF745, SelectableCreature, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x14});
	Apply({0xF745, UnattackableCreature, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x04});
	assert(AcCore::PlanKnownSpellCast(Dat, World, SpellId, OtherPlayer, "test").Outcome ==
		ESpellCastOutcome::SendTargeted);
	assert(AcCore::PlanKnownSpellCast(Dat, World, SpellId, UnattackableCreature, "test").Outcome ==
		ESpellCastOutcome::IncompatibleTarget);
	const auto Targeted = AcCore::PlanKnownSpellCast(Dat, World, SpellId, SelectableCreature, "test");
	assert(Targeted.Outcome == ESpellCastOutcome::SendTargeted && Targeted.TargetId == SelectableCreature);
	Apply({0xF7B0, Player, 3, 0x197, 1, SelectableCreature, 2, 0});
	assert(AcCore::PlanKnownSpellCast(Dat, World, SpellId, SelectableCreature, "test").Outcome ==
		ESpellCastOutcome::CannotTargetStack);
	Apply({0xF7B0, Player, 4, 0x197, 2, SelectableCreature, 1, 0});
	assert(AcCore::PlanKnownSpellCast(Dat, World, SpellId, SelectableCreature, "test").Outcome ==
		ESpellCastOutcome::SendTargeted);

	using AcCore::EInventoryActionType;
	using AcCore::EInventoryIntent;
	using AcCore::EInventoryRefusal;
	constexpr uint32_t Wand = 0x80004323;
	constexpr uint32_t SelfUseWand = 0x80004324;
	constexpr uint32_t PlainWand = 0x80004325;
	constexpr uint32_t Held = 1u << 24;
	constexpr uint32_t Caster = 1u << 15;
	constexpr uint32_t TargetedEndowment = (1u << 22) | (1u << 19) | (1u << 4);
	constexpr uint32_t DirectEndowment = (1u << 22) | (1u << 4);
	Apply({0xF745, Wand, 0x11, 0, 0, 0, 0, 0, 0, 0, TargetedEndowment, 0, 0, Caster, 0, 0x00200004, 0x10, SpellId});
	Apply({0xF745, SelfUseWand, 0x11, 0, 0, 0, 0, 0, 0, 0, DirectEndowment, 0, 0, Caster, 0, 0x04, SpellId});
	Apply({0xF745, PlainWand, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, Caster, 0});
	Apply({0xF7B0, Player, 5, 0x23, Wand, Held});
	assert(AcCore::FindWieldedSpellEndowment(World).SpellId == SpellId);
	AcCore::FInventoryIntent Cast{EInventoryIntent::UseEndowment, Wand, SelectableCreature};
	Cast.EndowmentSpellId = SpellId;
	assert(AcCore::PlanInventoryAction(World, Cast, 0).Refusal == EInventoryRefusal::InvalidItem);
	// A private integer delta has a one-byte sequence stamp followed by the key and value.
	const uint8_t MagicMode[] = {0xCD, 0x02, 0, 0, 1, 0x28, 0, 0, 0, 8, 0, 0, 0};
	AcCore::FInboundMessage Update;
	assert(World.Consume(MagicMode, sizeof(MagicMode), Update) == AcCore::EInboundDecode::Decoded);
	const AcCore::FInventoryDecision UseWithTarget = AcCore::PlanInventoryAction(World, Cast, 0);
	assert(UseWithTarget.Type == EInventoryActionType::UseWithTarget);
	assert(std::get<AcCore::FUseWithTarget>(UseWithTarget.Payload).ToolId == Wand);
	assert(std::get<AcCore::FUseWithTarget>(UseWithTarget.Payload).TargetId == SelectableCreature);
	assert(AcCore::PlanInventoryAction(World, {EInventoryIntent::Use, Wand}, 0).Type == EInventoryActionType::PutInContainer);
	Cast.TargetId = 0;
	assert(AcCore::PlanInventoryAction(World, Cast, 0).Refusal == EInventoryRefusal::RequiresTarget);
	Apply({0xF7B0, Player, 6, 0x22, Wand, Player, 0, 0});
	assert(AcCore::PlanInventoryAction(World, Cast, 0).Refusal == EInventoryRefusal::InvalidItem);
	Apply({0xF7B0, Player, 7, 0x23, SelfUseWand, Held});
	Cast.ItemId = SelfUseWand;
	const AcCore::FInventoryDecision Use = AcCore::PlanInventoryAction(World, Cast, 0);
	assert(Use.Type == EInventoryActionType::Use && std::get<uint32_t>(Use.Payload) == SelfUseWand);
	Cast.EndowmentSpellId = SpellId + 1;
	assert(AcCore::PlanInventoryAction(World, Cast, 0).Refusal == EInventoryRefusal::InvalidItem);
	Apply({0xF7B0, Player, 8, 0x22, SelfUseWand, Player, 1, 0});
	Apply({0xF7B0, Player, 9, 0x23, PlainWand, Held});
	assert(AcCore::FindWieldedSpellEndowment(World).SpellId == 0);
}
