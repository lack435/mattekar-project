#include "AcCore/AcCreateObject.h"
#include "AcCore/AcRoutineCallbacks.h"
#include "AcCore/AcShadowState.h"

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <variant>
#include <vector>

using AcCore::DecodeAppraisalResponse;
using AcCore::DecodeGameEvent01C8;
using AcCore::DecodeItemManaResponse;
using AcCore::DecodeObjectDescriptionUpdate;
using AcCore::DecodeReturnPing;
using AcCore::EInboundDecode;
using AcCore::FAppraisalProfile;
using AcCore::FAppraisalResponse;
using AcCore::FGameEvent01C8;
using AcCore::FInboundMessage;
using AcCore::FItemManaResponse;
using AcCore::FObjectDescriptionUpdate;
using AcCore::FPackedName;
using AcCore::FShadowState;

template<typename ValueType>
static void Append(std::vector<uint8_t>& OutBytes, ValueType Value)
{
	const uint8_t* Start = reinterpret_cast<const uint8_t*>(&Value);
	OutBytes.insert(OutBytes.end(), Start, Start + sizeof(Value));
}

static std::vector<uint8_t> GameEvent(uint32_t Type)
{
	std::vector<uint8_t> Bytes;
	for (const uint32_t Word : {0xF7B0u, 0x50000001u, 42u, Type})
	{
		Append(Bytes, Word);
	}
	return Bytes;
}

static void TestNotifications()
{
	std::vector<uint8_t> Ping = GameEvent(0x01EAu);
	for (size_t Size = 0; Size < Ping.size(); ++Size)
	{
		assert(!DecodeReturnPing(Ping.data(), Size));
	}
	Ping.push_back(0xE5);
	assert(DecodeReturnPing(Ping.data(), Ping.size()));
	assert(DecodeReturnPing(Ping.data() + 12u, 4u));
	Ping[12] ^= 1u;
	assert(!DecodeReturnPing(Ping.data(), Ping.size()));

	std::vector<uint8_t> Ignored = GameEvent(0x01C8u);
	Append(Ignored, uint32_t{0x7F7F7F7Fu});
	FGameEvent01C8 Message{};
	assert(DecodeGameEvent01C8(Ignored.data(), Ignored.size(), Message));
	assert(Message.Envelope && Message.Envelope->Sequence == 42u && Message.WireWord == 0x7F7F7F7Fu);
	for (size_t Size = 0; Size < Ignored.size(); ++Size)
	{
		assert(!DecodeGameEvent01C8(Ignored.data(), Size, Message));
		assert(!Message.Envelope && Message.WireWord == 0);
	}
	Ignored.push_back(0xE5);
	assert(DecodeGameEvent01C8(Ignored.data() + 12u, Ignored.size() - 12u, Message));
	assert(!Message.Envelope && Message.WireWord == 0x7F7F7F7Fu);
	Ignored[12] ^= 1u;
	assert(!DecodeGameEvent01C8(Ignored.data(), Ignored.size(), Message));
}

static void TestItemMana()
{
	std::vector<uint8_t> Bytes = GameEvent(0x0264u);
	Append(Bytes, uint32_t{0x80001234u});
	Append(Bytes, 0.625f);
	Append(Bytes, int32_t{-5});
	FItemManaResponse Response{};
	assert(DecodeItemManaResponse(Bytes.data(), Bytes.size(), Response));
	assert(Response.Envelope && Response.Envelope->ObjectId == 0x50000001u
		&& Response.Envelope->Sequence == 42u);
	assert(Response.ItemId == 0x80001234u && Response.ManaFraction == 0.625f && Response.WireSuccess == -5);
	for (size_t Size = 0; Size < Bytes.size(); ++Size)
	{
		assert(!DecodeItemManaResponse(Bytes.data(), Size, Response));
		assert(!Response.Envelope && Response.ItemId == 0 && Response.WireSuccess == 0);
	}
	Bytes.push_back(0xA3);
	assert(DecodeItemManaResponse(Bytes.data() + 12u, Bytes.size() - 12u, Response));
	assert(!Response.Envelope && Response.ItemId == 0x80001234u);
	Bytes[12] = 0x65;
	assert(!DecodeItemManaResponse(Bytes.data(), Bytes.size(), Response));
	assert(Response.ItemId == 0);
}

template<typename ValueType>
static void AppendProperty(std::vector<uint8_t>& OutBytes, uint32_t Key, ValueType Value)
{
	Append(OutBytes, uint16_t{1});
	Append(OutBytes, uint16_t{8});
	Append(OutBytes, Key);
	Append(OutBytes, Value);
}

static std::vector<uint8_t> Appraisal()
{
	std::vector<uint8_t> Bytes = GameEvent(0x00C9u);
	Append(Bytes, uint32_t{0x80000177u});
	Append(Bytes, uint32_t{0x80007FFFu});
	Append(Bytes, int32_t{0});
	AppendProperty(Bytes, 2u, int32_t{-15});
	AppendProperty(Bytes, 3u, int64_t{-0x123456789LL});
	AppendProperty(Bytes, 4u, int32_t{-7});
	AppendProperty(Bytes, 5u, 1.375);
	Append(Bytes, uint16_t{1});
	Append(Bytes, uint16_t{16});
	Append(Bytes, uint32_t{6});
	Append(Bytes, uint16_t{3});
	Bytes.insert(Bytes.end(), {'A', 0, 0, 0xAA, 0xBB, 0xCC});
	AppendProperty(Bytes, 7u, uint32_t{0x06001345u});

	for (const uint32_t Word : {2u, 11u, 22u})
	{
		Append(Bytes, Word);
	}
	for (float Modifier = 1.0f; Modifier <= 8.0f; Modifier += 1.0f)
	{
		Append(Bytes, Modifier);
	}
	Append(Bytes, uint32_t{0x19});
	for (uint32_t Stat = 50; Stat < 63; ++Stat)
	{
		Append(Bytes, Stat);
	}

	Append(Bytes, uint32_t{8});
	Append(Bytes, int32_t{-30});
	Append(Bytes, uint32_t{33});
	Append(Bytes, int32_t{40});
	for (double Value = 0.5; Value <= 4.5; Value += 1.0)
	{
		Append(Bytes, Value);
	}
	Append(Bytes, int32_t{-42});
	for (const uint32_t Word : {1u, 2u, 3u, 0x400u, 0x200u, 0x100u})
	{
		Append(Bytes, Word);
	}
	for (int32_t Armor = -4; Armor <= 4; ++Armor)
	{
		Append(Bytes, Armor);
	}
	return Bytes;
}

static void TestAppraisal()
{
	std::vector<uint8_t> Bytes = Appraisal();
	FAppraisalResponse Response{};
	assert(DecodeAppraisalResponse(Bytes.data(), Bytes.size(), Response));
	assert(Response.Envelope && Response.Envelope->ObjectId == 0x50000001u
		&& Response.ObjectId == 0x80000177u);
	const FAppraisalProfile& Profile = Response.Profile;
	assert(Profile.WireMask == 0x80007FFFu && Profile.WireSuccess == 0);
	assert(Profile.Integers.Entries.at(2) == -15 && Profile.LongIntegers.Entries.at(3) == -0x123456789LL);
	assert(Profile.WireBooleans.Entries.at(4) == -7 && Profile.Floats.Entries.at(5) == 1.375);
	assert(Profile.Strings.WireBucketCount == 16);
	const FPackedName& Name = Profile.Strings.Entries.at(6);
	assert(Name.Text.size() == 2 && Name.Text[0] == 'A' && Name.Text[1] == 0 && Name.bWireHadTrailingNull);
	assert(Profile.DataIds.Entries.at(7) == 0x06001345u);
	assert((Profile.Spells == std::vector<uint32_t>{11u, 22u}));
	assert(Profile.Armor && Profile.Armor->Slash == 1.0f
		&& Profile.Armor->Nether == 7.0f && Profile.Armor->Electric == 8.0f);
	assert(Profile.Creature && Profile.Creature->WireFlags == 0x19u && Profile.Creature->Health == 50u
		&& Profile.Creature->MaxHealth == 51u && Profile.Creature->Strength == 52u
		&& Profile.Creature->MaxMana == 61u && Profile.Creature->EnchantmentBits == 62u);
	assert(Profile.Weapon && Profile.Weapon->DamageType == 8u && Profile.Weapon->WeaponTime == -30
		&& Profile.Weapon->Skill == 33u && Profile.Weapon->Damage == 40
		&& Profile.Weapon->DamageVariance == 0.5 && Profile.Weapon->Offense == 4.5
		&& Profile.Weapon->MaxVelocityEstimated == -42);
	assert(Profile.Hook && Profile.Hook->Flags == 1u && Profile.Hook->ValidLocations == 2u && Profile.Hook->AmmoType == 3u);
	assert(Profile.ArmorEnchantmentBits == 0x400u && Profile.WeaponEnchantmentBits == 0x200u
		&& Profile.ResistanceEnchantmentBits == 0x100u);
	assert((Profile.BaseArmor == std::array<int32_t, 9>{-4, -3, -2, -1, 0, 1, 2, 3, 4}));

	for (size_t Size = 0; Size < Bytes.size(); ++Size)
	{
		assert(!DecodeAppraisalResponse(Bytes.data(), Size, Response));
		assert(!Response.Envelope && Response.ObjectId == 0 && Response.Profile.WireMask == 0);
	}
	Bytes.push_back(0xAF);
	assert(DecodeAppraisalResponse(Bytes.data() + 12u, Bytes.size() - 12u, Response));
	assert(!Response.Envelope && Response.Profile.Weapon);
	Bytes[12] = 0xC8;
	assert(!DecodeAppraisalResponse(Bytes.data(), Bytes.size(), Response));
	assert(!Response.Profile.Weapon);
}

static void TestCreatureHealthOnly()
{
	std::vector<uint8_t> Bytes = GameEvent(0x00C9u);
	for (const uint32_t Word : {0x80000177u, 0x0100u, 1u, 0u, 15u, 30u})
	{
		Append(Bytes, Word);
	}
	FAppraisalResponse Response{};
	assert(DecodeAppraisalResponse(Bytes.data(), Bytes.size(), Response));
	assert(Response.Profile.Creature && Response.Profile.Creature->Health == 15u
		&& Response.Profile.Creature->MaxHealth == 30u && Response.Profile.Creature->Strength == 0
		&& Response.Profile.Creature->EnchantmentBits == 0 && !Response.Profile.Armor);
}

static void TestDescriptionUpdate()
{
	// One compressed animation-part change followed by nonzero ObjDesc padding.
	std::vector<uint8_t> Bytes{
		0x25, 0xF6, 0, 0, 0x12, 0x34, 0, 0x80,
		0x11, 0, 0, 1, 5, 0xAA, 0, 0xFE,
		0x34, 0x12, 0x78, 0x56
	};
	FObjectDescriptionUpdate Update{};
	assert(DecodeObjectDescriptionUpdate(Bytes.data(), Bytes.size(), Update));
	assert(Update.ObjectId == 0x80003412u && Update.InstanceTimestamp == 0x1234u
		&& Update.DescriptionTimestamp == 0x5678u);
	assert(Update.Appearance.AnimationPartChanges.size() == 1);
	assert(Update.Appearance.AnimationPartChanges[0].PartIndex == 5
		&& Update.Appearance.AnimationPartChanges[0].PartId == 0x010000AAu);
	for (size_t Size = 0; Size < Bytes.size(); ++Size)
	{
		assert(!DecodeObjectDescriptionUpdate(Bytes.data(), Size, Update));
		assert(Update.ObjectId == 0 && Update.Appearance.AnimationPartChanges.empty());
	}
	Bytes.push_back(0xB9);
	assert(DecodeObjectDescriptionUpdate(Bytes.data(), Bytes.size(), Update));
	Bytes[8] = 0;
	assert(!DecodeObjectDescriptionUpdate(Bytes.data(), Bytes.size(), Update));
	Bytes[8] = 0x11;
	Bytes[0] = 0x24;
	assert(!DecodeObjectDescriptionUpdate(Bytes.data(), Bytes.size(), Update));
}

static void TestShadowDispatch()
{
	const std::vector<uint8_t> Ping = GameEvent(0x01EAu);
	std::vector<uint8_t> Ignored = GameEvent(0x01C8u);
	Append(Ignored, uint32_t{0});
	std::vector<uint8_t> Done = GameEvent(0x01CBu);
	Append(Done, uint32_t{0x80000177u});
	const std::vector<uint8_t> Examined = Appraisal();
	std::vector<uint8_t> Mana = GameEvent(0x0264u);
	Append(Mana, uint32_t{0x80001234u});
	Append(Mana, 0.5f);
	Append(Mana, int32_t{1});
	FShadowState Shadow{};
	FInboundMessage Message{};
	const std::array<const std::vector<uint8_t>*, 3> Events{&Ping, &Ignored, &Done};
	for (const std::vector<uint8_t>* Bytes : Events)
	{
		assert(Shadow.Consume(Bytes->data(), Bytes->size(), Message) == EInboundDecode::Decoded);
		assert(std::holds_alternative<std::monostate>(Message.Payload));
		assert(Shadow.Consume(Bytes->data(), Bytes->size() - 1, Message) == EInboundDecode::Malformed);
	}
	assert(Shadow.Consume(Mana.data(), Mana.size(), Message) == EInboundDecode::Decoded);
	const FItemManaResponse* ManaReply = std::get_if<FItemManaResponse>(&Message.Payload);
	assert(ManaReply && ManaReply->ItemId == 0x80001234u && ManaReply->ManaFraction == 0.5f && ManaReply->WireSuccess == 1);
	assert(Shadow.Consume(Mana.data(), Mana.size() - 1, Message) == EInboundDecode::Malformed);
	assert(Shadow.Consume(Examined.data(), Examined.size(), Message) == EInboundDecode::Decoded);
	const FAppraisalResponse* AppraisalReply = std::get_if<FAppraisalResponse>(&Message.Payload);
	assert(AppraisalReply && AppraisalReply->ObjectId == 0x80000177u);
	assert(Shadow.Consume(Examined.data(), Examined.size() - 1, Message) == EInboundDecode::Malformed);
	assert(Shadow.GetObjects().empty() && Shadow.GetItems().empty() && !Shadow.GetQualities());
}

static void TestShadowAppearance()
{
	constexpr uint32_t Object = 0x80003412u;
	FShadowState Shadow{};
	FInboundMessage Message{};
	std::vector<uint8_t> Create;
	for (const uint32_t Word : {0xF745u, Object, 0x11u, 0u, 0u})
	{
		Append(Create, Word);
	}
	for (size_t Index = 0; Index < 7; ++Index)
	{
		Append(Create, uint16_t{0});
	}
	Append(Create, uint16_t{0xFFFE});
	Append(Create, uint16_t{3});
	Append(Create, uint16_t{0}); // PhysicsDesc padding.
	for (size_t Index = 0; Index < 5; ++Index)
	{
		Append(Create, uint32_t{0}); // Empty PublicWeenieDesc.
	}
	assert(Shadow.Consume(Create.data(), Create.size(), Message) == EInboundDecode::Decoded);

	const auto Update = [&](uint16_t Instance, uint16_t Stamp, uint8_t Part)
	{
		std::vector<uint8_t> Bytes;
		Append(Bytes, 0xF625u);
		Append(Bytes, Object);
		Bytes.insert(Bytes.end(), {0x11, 0, 0, 1, 5, Part, 0, 0});
		Append(Bytes, Instance);
		Append(Bytes, Stamp);
		assert(Shadow.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		assert(Message.ObjectId == Object);
	};
	const auto& Appearance = Shadow.GetObjects().at(Object).Description.Appearance;
	Update(2, 0xFFFF, 0xA1); // Old instance.
	Update(4, 0xFFFF, 0xA2); // Future instance outside the established-object projection.
	Update(3, 0xFFFE, 0xA3); // Equal description stamp.
	assert(Appearance.AnimationPartChanges.empty());
	Update(3, 1, 0xB1); // Wrap around.
	assert(Appearance.AnimationPartChanges.at(0).PartId == 0x010000B1u);
	Update(3, 0x8001, 0xB2); // The numerically larger half-range stamp loses.
	assert(Appearance.AnimationPartChanges.at(0).PartId == 0x010000B1u);
	Update(3, 0x8000, 0xB3);
	assert(Appearance.AnimationPartChanges.at(0).PartId == 0x010000B3u);
	Update(3, 0, 0xB4); // The numerically smaller half-range stamp wins.
	assert(Appearance.AnimationPartChanges.at(0).PartId == 0x010000B4u);
}

int main()
{
	const std::array<uint8_t, 16> Appraise{
		0xB1, 0xF7, 0, 0, 0x78, 0x56, 0x34, 0x12,
		0xC8, 0, 0, 0, 0x12, 0x34, 0, 0x80
	};
	assert(AcCore::EncodeAppraise(0x12345678u, 0x80003412u) == Appraise);
	std::array<uint8_t, 16> QueryMana = Appraise;
	QueryMana[8] = 0x63;
	QueryMana[9] = 0x02;
	assert(AcCore::EncodeQueryItemMana(0x12345678u, 0x80003412u) == QueryMana);
	TestNotifications();
	TestItemMana();
	TestAppraisal();
	TestCreatureHealthOnly();
	TestDescriptionUpdate();
	TestShadowDispatch();
	TestShadowAppearance();
}
