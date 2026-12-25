// Fixtures follow re/wire/magic-combat-events.md and re/wire/player-description.md.
#include "AcCore/AcMagicCombatEvents.h"

#include <cassert>
#include <initializer_list>
#include <type_traits>

using AcCore::DecodeMagicCombatAction;
using AcCore::DecodeMagicCombatEvent;
using AcCore::EMagicCombatActionType;
using AcCore::EMagicCombatEventType;
using AcCore::EncodeCancelAttack;
using AcCore::EncodeCastTargetedSpell;
using AcCore::EncodeCastUntargetedSpell;
using AcCore::EncodeChangeCombatMode;
using AcCore::EncodeQueryHealth;
using AcCore::EncodeRemoveSpell;
using AcCore::EncodeTargetedMeleeAttack;
using AcCore::EncodeTargetedMissileAttack;
using AcCore::FAttackDone;
using AcCore::FCombatHit;
using AcCore::FCombatModeChange;
using AcCore::FEnchantmentRemoval;
using AcCore::FGameEventEnvelope;
using AcCore::FMagicCombatAction;
using AcCore::FMagicCombatEvent;
using AcCore::FPlayerDescriptionEnchantment;
using AcCore::FQueryHealth;
using AcCore::FQueryHealthResponse;
using AcCore::FSpellbookChange;
using AcCore::FTargetedAttack;
using AcCore::FTargetedSpell;

using FBytes = std::vector<uint8_t>;

template <typename ValueType>
static void Put(FBytes& Bytes, ValueType Value)
{
	static_assert(std::is_arithmetic_v<ValueType>);
	const uint8_t* First = reinterpret_cast<const uint8_t*>(&Value);
	Bytes.insert(Bytes.end(), First, First + sizeof(ValueType));
}

static void PutEnchantment(FBytes& Bytes, uint16_t Version, uint32_t Id)
{
	Put(Bytes, Id);
	Put(Bytes, uint16_t{0x1234});
	Put(Bytes, Version);
	Put(Bytes, int32_t{-26});
	Put(Bytes, -10.5);
	Put(Bytes, 90.25);
	Put(Bytes, 0x50000009u);
	Put(Bytes, -0.25f);
	Put(Bytes, 0.5f);
	Put(Bytes, 4.625);
	Put(Bytes, 0x01002000u);
	Put(Bytes, 32u);
	Put(Bytes, -1.5f);
	if (Version != 0)
	{
		Put(Bytes, 0x87654321u);
	}
}

static void CheckEnchantment(const FPlayerDescriptionEnchantment& Enchantment, uint16_t Version, uint32_t Id)
{
	assert(Enchantment.EnchantmentId == Id && Enchantment.SpellCategory == 0x1234u);
	assert(Enchantment.WireVersion == Version && Enchantment.PowerLevel == -26);
	assert(Enchantment.WireStartTimeOffset == -10.5 && Enchantment.Duration == 90.25);
	assert(Enchantment.CasterId == 0x50000009u);
	assert(Enchantment.DegradationModifier == -0.25f && Enchantment.DegradationLimit == 0.5f);
	assert(Enchantment.WireLastDegradedOffset == 4.625);
	assert(Enchantment.StatModifierType == 0x01002000u && Enchantment.StatModifierKey == 32u);
	assert(Enchantment.StatModifierValue == -1.5f);
	if (Version != 0)
	{
		assert(Enchantment.SpellSetId == 0x87654321u);
	}
	else
	{
		assert(!Enchantment.SpellSetId.has_value());
	}
}

template <typename CheckPayloadType>
static void CheckEvent(uint32_t Type, const FBytes& Body, CheckPayloadType CheckPayload)
{
	for (const bool bWrapped : {false, true})
	{
		FBytes Message;
		if (bWrapped)
		{
			Put(Message, 0xf7b0u);
			Put(Message, 0x50112233u);
			Put(Message, 0x11223344u);
		}
		Put(Message, Type);
		Message.insert(Message.end(), Body.begin(), Body.end());

		FMagicCombatEvent Event{};
		const size_t ExactSize = Message.size();
		Message.push_back(0x7eu);
		for (const size_t AcceptedSize : {ExactSize, Message.size()})
		{
			assert(DecodeMagicCombatEvent(Message.data(), AcceptedSize, Event));
			assert(static_cast<uint32_t>(Event.Type) == Type && Event.Envelope.has_value() == bWrapped);
			if (bWrapped)
			{
				assert(Event.Envelope->ObjectId == 0x50112233u);
				assert(Event.Envelope->Sequence == 0x11223344u && Event.Envelope->EventType == Type);
			}
			CheckPayload(Event);
		}

		const FMagicCombatEvent Seed = Event;
		for (size_t Prefix = 0; Prefix < ExactSize; ++Prefix)
		{
			Event = Seed;
			assert(!DecodeMagicCombatEvent(Message.data(), Prefix, Event));
			assert(Event.Type == EMagicCombatEventType::Invalid && !Event.Envelope.has_value());
			assert(std::holds_alternative<std::monostate>(Event.Payload));
		}
	}
}

template <typename PayloadType>
static void CheckEmpty(const FMagicCombatEvent& Event)
{
	assert(std::get<PayloadType>(Event.Payload).empty());
}

static void CheckPayloadFree(const FMagicCombatEvent& Event)
{
	assert(std::holds_alternative<std::monostate>(Event.Payload));
}

static void TestMagicEvents()
{
	FBytes Body;
	Put(Body, 0x89abcdefu);
	for (const uint32_t Type : {0x01a8u, 0x02c1u})
	{
		CheckEvent(Type, Body, [](const FMagicCombatEvent& Event) {
			assert(std::get<FSpellbookChange>(Event.Payload).SpellId == 0x89abcdefu);
		});
	}
	for (const uint32_t Type : {0x02c3u, 0x02c7u})
	{
		CheckEvent(Type, Body, [](const FMagicCombatEvent& Event) {
			assert(std::get<FEnchantmentRemoval>(Event.Payload).EnchantmentId == 0x89abcdefu);
		});
	}

	for (const uint16_t Version : {uint16_t{0}, uint16_t{2}})
	{
		Body.clear();
		PutEnchantment(Body, Version, 10u);
		CheckEvent(0x02c2u, Body, [Version](const FMagicCombatEvent& Event) {
			CheckEnchantment(std::get<FPlayerDescriptionEnchantment>(Event.Payload), Version, 10u);
		});
	}

	Body.clear();
	Put(Body, int32_t{2});
	PutEnchantment(Body, 1, 20u);
	PutEnchantment(Body, 0, 21u);
	CheckEvent(0x02c4u, Body, [](const FMagicCombatEvent& Event) {
		const std::vector<FPlayerDescriptionEnchantment>& Entries =
			std::get<std::vector<FPlayerDescriptionEnchantment>>(Event.Payload);
		assert(Entries.size() == 2);
		CheckEnchantment(Entries[0], 1, 20u);
		CheckEnchantment(Entries[1], 0, 21u);
	});

	Body.clear();
	Put(Body, int32_t{3});
	Put(Body, 31u);
	Put(Body, 30u);
	Put(Body, 31u);
	for (const uint32_t Type : {0x02c5u, 0x02c8u})
	{
		CheckEvent(Type, Body, [](const FMagicCombatEvent& Event) {
			assert((std::get<std::vector<uint32_t>>(Event.Payload) == std::vector<uint32_t>{31u, 30u, 31u}));
		});
	}

	for (const int32_t Count : {0, -1})
	{
		Body.clear();
		Put(Body, Count);
		CheckEvent(0x02c4u, Body, CheckEmpty<std::vector<FPlayerDescriptionEnchantment>>);
		CheckEvent(0x02c5u, Body, CheckEmpty<std::vector<uint32_t>>);
		CheckEvent(0x02c8u, Body, CheckEmpty<std::vector<uint32_t>>);
	}
	CheckEvent(0x02c6u, {}, CheckPayloadFree);
	CheckEvent(0x0312u, {}, CheckPayloadFree);
}

static void TestCombatEvents()
{
	// Counted terminal NUL followed by nonzero padding.
	const FBytes Name{4, 0, 'B', 'o', 'b', 0, 0x99, 0xfe};
	for (const bool bDefender : {false, true})
	{
		FBytes Body = Name;
		Put(Body, 0x80000010u);
		Put(Body, 1.375);
		Put(Body, int32_t{-17});
		if (bDefender)
		{
			Put(Body, int32_t{-2});
		}
		Put(Body, int32_t{-257});
		Put(Body, 0x80000042u);
		CheckEvent(bDefender ? 0x01b2u : 0x01b1u, Body, [bDefender](const FMagicCombatEvent& Event) {
			const FCombatHit& Hit = std::get<FCombatHit>(Event.Payload);
			assert(Hit.OtherName == "Bob" && Hit.DamageType == 0x80000010u);
			assert(Hit.DamageFraction == 1.375 && Hit.DamageAmount == -17);
			assert(Hit.HitPart == (bDefender ? std::optional<int32_t>{-2} : std::nullopt));
			assert(Hit.WireCritical == -257 && Hit.WireAttackConditions == 0x80000042u);
		});
	}

	for (const uint32_t Type : {0x01b3u, 0x01b4u})
	{
		CheckEvent(Type, Name, [](const FMagicCombatEvent& Event) {
			assert(std::get<std::string>(Event.Payload) == "Bob");
		});
	}

	// Extended count, embedded NUL and high byte, one counted terminal NUL.
	const FBytes Text{0xff, 0xff, 5, 0, 0, 0, 'A', 0, 0xe9, 'Z', 0, 0xa1};
	for (const uint32_t Type : {0x019eu, 0x01acu, 0x01adu})
	{
		CheckEvent(Type, Text, [](const FMagicCombatEvent& Event) {
			assert(std::get<std::string>(Event.Payload) == std::string("A\0\xe9Z", 4));
		});
	}
	CheckEvent(0x019eu, {0, 0, 0x11, 0x22}, CheckEmpty<std::string>);
	// The two in it follow the message.
	FBytes Death;
	for (const uint32_t Word : {0x019eu, 0x00410001u, 0x50000011u, 0x80000022u})
	{
		Put(Death, Word);
	}
	FMagicCombatEvent DeathEvent;
	assert(DecodeMagicCombatEvent(Death.data(), Death.size(), DeathEvent));
	assert(DeathEvent.VictimId == 0x50000011u && DeathEvent.KillerId == 0x80000022u);
	CheckEvent(0x01b8u, {}, CheckPayloadFree);

	FBytes Body;
	Put(Body, 0xf0012345u);
	CheckEvent(0x01a7u, Body, [](const FMagicCombatEvent& Event) {
		assert(std::get<FAttackDone>(Event.Payload).WireStatus == 0xf0012345u);
	});
	Put(Body, 0.375f);
	CheckEvent(0x01c0u, Body, [](const FMagicCombatEvent& Event) {
		const FQueryHealthResponse& Health = std::get<FQueryHealthResponse>(Event.Payload);
		assert(Health.TargetId == 0xf0012345u && Health.HealthFraction == 0.375f);
	});
}

template <typename CheckPayloadType>
static void CheckAction(uint32_t Type, std::initializer_list<uint32_t> Words,
	FBytes Encoded, CheckPayloadType CheckPayload)
{
	FBytes Expected;
	Put(Expected, 0xf7b1u);
	Put(Expected, 0x81234567u);
	Put(Expected, Type);
	for (const uint32_t Word : Words)
	{
		Put(Expected, Word);
	}
	assert(Encoded == Expected);

	const size_t ExactSize = Expected.size();
	Expected.push_back(0xa5u);
	FMagicCombatAction Action{};
	for (const size_t AcceptedSize : {ExactSize, Expected.size()})
	{
		assert(DecodeMagicCombatAction(Expected.data(), AcceptedSize, Action));
		assert(static_cast<uint32_t>(Action.Type) == Type && Action.Sequence == 0x81234567u);
		CheckPayload(Action);
	}
	const FMagicCombatAction Seed = Action;
	for (size_t Prefix = 0; Prefix < ExactSize; ++Prefix)
	{
		Action = Seed;
		assert(!DecodeMagicCombatAction(Expected.data(), Prefix, Action));
		assert(Action.Type == EMagicCombatActionType::Invalid && Action.Sequence == 0);
		assert(std::holds_alternative<std::monostate>(Action.Payload));
	}
}

static void TestActions()
{
	constexpr uint32_t Sequence = 0x81234567u;
	static constexpr uint32_t TargetId = 0x5000b00bu;
	static constexpr uint32_t SpellId = 0x54321012u;
	static constexpr uint32_t Height = 0x80000100u;
	static constexpr uint32_t Mode = 0x12345678u;
	const FTargetedAttack Attack{TargetId, Height, -0.625f};
	const auto CheckSpellId = [](const FMagicCombatAction& Action) {
		assert(std::get<FSpellbookChange>(Action.Payload).SpellId == SpellId);
	};
	CheckAction(0x0048u, {SpellId}, EncodeCastUntargetedSpell(Sequence, SpellId), CheckSpellId);
	CheckAction(0x01a8u, {SpellId}, EncodeRemoveSpell(Sequence, SpellId), CheckSpellId);
	CheckAction(0x004au, {TargetId, SpellId}, EncodeCastTargetedSpell(Sequence, TargetId, SpellId),
		[](const FMagicCombatAction& Action) {
			const FTargetedSpell& Spell = std::get<FTargetedSpell>(Action.Payload);
			assert(Spell.TargetId == TargetId && Spell.SpellId == SpellId);
		});

	const auto CheckAttack = [](const FMagicCombatAction& Action) {
		const FTargetedAttack& Decoded = std::get<FTargetedAttack>(Action.Payload);
		assert(Decoded.TargetId == TargetId && Decoded.AttackHeight == Height && Decoded.Power == -0.625f);
	};
	CheckAction(0x0008u, {TargetId, Height, 0xbf200000u}, EncodeTargetedMeleeAttack(Sequence, Attack), CheckAttack);
	CheckAction(0x000au, {TargetId, Height, 0xbf200000u}, EncodeTargetedMissileAttack(Sequence, Attack), CheckAttack);
	CheckAction(0x01b7u, {}, EncodeCancelAttack(Sequence), [](const FMagicCombatAction& Action) {
		assert(std::holds_alternative<std::monostate>(Action.Payload));
	});
	CheckAction(0x0053u, {Mode}, EncodeChangeCombatMode(Sequence, Mode), [](const FMagicCombatAction& Action) {
		assert(std::get<FCombatModeChange>(Action.Payload).Mode == Mode);
	});
	CheckAction(0x01bfu, {TargetId}, EncodeQueryHealth(Sequence, TargetId), [](const FMagicCombatAction& Action) {
		assert(std::get<FQueryHealth>(Action.Payload).TargetId == TargetId);
	});
}

static void TestWrongTypes()
{
	FBytes Message;
	Put(Message, 0xf7b0u);
	Put(Message, 2u);
	Put(Message, 3u);
	Put(Message, 0x0013u);
	FMagicCombatEvent Event{EMagicCombatEventType::AttackDone, FGameEventEnvelope{1, 2, 0x01a7u}, FAttackDone{4}};
	assert(!DecodeMagicCombatEvent(Message.data(), Message.size(), Event));
	assert(Event.Type == EMagicCombatEventType::Invalid && !Event.Envelope.has_value());
	assert(std::holds_alternative<std::monostate>(Event.Payload));

	FMagicCombatAction Action{EMagicCombatActionType::RemoveSpell, 3, FSpellbookChange{4}};
	assert(!DecodeMagicCombatAction(Message.data(), Message.size(), Action));
	assert(Action.Type == EMagicCombatActionType::Invalid && Action.Sequence == 0);
	assert(std::holds_alternative<std::monostate>(Action.Payload));
}

int main()
{
	TestMagicEvents();
	TestCombatEvents();
	TestActions();
	TestWrongTypes();
}
