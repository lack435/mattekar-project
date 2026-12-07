// PlayerDescription fixtures built from re/wire/player-description.md.
#include "AcCore/AcPlayerDescription.h"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

using AcCore::DecodePlayerDescription;
using AcCore::FPlayerDescription;

template <typename ValueType>
static void Put(std::vector<uint8_t>& Bytes, ValueType Value)
{
	const uint8_t* First = reinterpret_cast<const uint8_t*>(&Value);
	Bytes.insert(Bytes.end(), First, First + sizeof(ValueType));
}

static void PutString(std::vector<uint8_t>& Bytes, const std::string& Value, bool bExtended = false)
{
	if (bExtended)
	{
		Put<uint16_t>(Bytes, 0xffffu);
		Put<uint32_t>(Bytes, static_cast<uint32_t>(Value.size()));
	}
	else
	{
		Put<uint16_t>(Bytes, static_cast<uint16_t>(Value.size()));
	}
	Bytes.insert(Bytes.end(), Value.begin(), Value.end());
	while (Bytes.size() % 4u != 0)
	{
		Bytes.push_back(0xa5u);
	}
}

static void PutTableHeader(std::vector<uint8_t>& Bytes, uint16_t Count = 1, uint16_t Buckets = 7)
{
	Put(Bytes, Count);
	Put(Bytes, Buckets);
}

template <typename ValueType>
static void PutProperty(std::vector<uint8_t>& Bytes, uint32_t Key, ValueType Value)
{
	PutTableHeader(Bytes);
	Put(Bytes, Key);
	Put(Bytes, Value);
}

static std::vector<uint8_t> MakeHeader(uint32_t PropertyMask)
{
	std::vector<uint8_t> Bytes;
	Put<uint32_t>(Bytes, 0xf7b0);
	Put<uint32_t>(Bytes, 0x50001234);
	Put<uint32_t>(Bytes, 87);
	Put<uint32_t>(Bytes, 0x0013);
	Put(Bytes, PropertyMask);
	Put<uint32_t>(Bytes, 1); // weenie type
	return Bytes;
}

static void PutQualitiesHeader(std::vector<uint8_t>& Bytes, uint32_t Mask)
{
	Put(Bytes, Mask);
	Put<uint32_t>(Bytes, 0x12345678); // database object id
}

static void PutOptionsHeader(std::vector<uint8_t>& Bytes, uint32_t Mask)
{
	Put(Bytes, Mask);
	Put<uint32_t>(Bytes, 0x87654321); // primary options
}

static void PutEmptyInventory(std::vector<uint8_t>& Bytes)
{
	Put<int32_t>(Bytes, 0);
	Put<int32_t>(Bytes, 0);
}

static std::vector<uint8_t> MakeMinimal()
{
	std::vector<uint8_t> Bytes = MakeHeader(0);
	PutQualitiesHeader(Bytes, 0);
	PutOptionsHeader(Bytes, 0);
	Put<int32_t>(Bytes, 0); // first favorite list
	PutEmptyInventory(Bytes);
	return Bytes;
}

static void PutAttributes(std::vector<uint8_t>& Bytes)
{
	Put<uint32_t>(Bytes, 0x1ff);
	for (uint32_t Index = 0; Index < 9; ++Index)
	{
		Put(Bytes, 100u + Index);
		Put(Bytes, 200u + Index);
		Put(Bytes, 300u + Index);
		if (Index >= 6)
		{
			Put(Bytes, 400u + Index);
		}
	}
}

static void PutSkill(std::vector<uint8_t>& Bytes, uint32_t Key, uint32_t PackedRanks)
{
	Put(Bytes, Key);
	Put(Bytes, PackedRanks);
	Put<uint32_t>(Bytes, 3);
	Put<uint32_t>(Bytes, 42'000);
	Put<uint32_t>(Bytes, 17);
	Put<int32_t>(Bytes, -8);
	Put(Bytes, 16.5);
}

static void PutEnchantment(std::vector<uint8_t>& Bytes, uint32_t Id, uint16_t Version)
{
	Put(Bytes, Id);
	Put<uint16_t>(Bytes, 42);
	Put(Bytes, Version);
	Put<int32_t>(Bytes, -3);
	Put(Bytes, -2.5);
	Put(Bytes, 60.25);
	Put<uint32_t>(Bytes, 0x50000555);
	Put(Bytes, 0.5f);
	Put(Bytes, 0.25f);
	Put(Bytes, -1.25);
	Put<uint32_t>(Bytes, 0x01000000);
	Put<uint32_t>(Bytes, 19);
	Put(Bytes, 20.5f);
	if (Version > 0)
	{
		Put<uint32_t>(Bytes, 7);
	}
}

static void PutFrame(std::vector<uint8_t>& Bytes)
{
	for (float Value : {1.25f, -2.5f, 3.75f, 0.5f, -0.5f, 0.5f, -0.5f})
	{
		Put(Bytes, Value);
	}
}

static void PutBody(std::vector<uint8_t>& Bytes)
{
	PutTableHeader(Bytes, 2);
	for (uint32_t Selection : {0u, 7u})
	{
		Put(Bytes, 13u + Selection); // body part key
		Put(Bytes, Selection);
		Put<int32_t>(Bytes, -2);
		Put<int32_t>(Bytes, 54);
		Put(Bytes, 0.125f);
		for (int32_t Armor = -4; Armor <= 4; ++Armor)
		{
			Put(Bytes, Armor);
		}
		Put<int32_t>(Bytes, 3);
		if (Selection != 0)
		{
			for (uint32_t Weight = 1; Weight <= 12; ++Weight)
			{
				Put(Bytes, static_cast<float>(Weight) * 0.125f);
			}
		}
	}
}

static void PutCreationProfile(std::vector<uint8_t>& Bytes)
{
	Put<uint32_t>(Bytes, 0x1234);
	Put<uint32_t>(Bytes, 0x23);
	Put(Bytes, 0.25f);
	Put<uint32_t>(Bytes, 0x400);
	Put<int32_t>(Bytes, -5);
	Put<int32_t>(Bytes, 7);
}

static void PutEmoteHeader(std::vector<uint8_t>& Bytes, uint32_t Type)
{
	Put(Bytes, Type);
	Put(Bytes, -0.5f); // The core preserves a delay retail's action validity check rejects.
	Put(Bytes, 1.75f);
}

static void PutEmoteTable(std::vector<uint8_t>& Bytes)
{
	PutTableHeader(Bytes, 2, 3);
	Put<uint32_t>(Bytes, 151); // The outer key is independent from the inner categories.
	Put<int32_t>(Bytes, 7);
	Put<uint32_t>(Bytes, 6);
	Put(Bytes, 0.25f);
	Put<uint32_t>(Bytes, 0x1234);
	Put<int32_t>(Bytes, -1);
	Put<uint32_t>(Bytes, 2);
	Put(Bytes, 0.5f);
	Put<uint32_t>(Bytes, 11);
	Put<int32_t>(Bytes, 0);
	Put<uint32_t>(Bytes, 39);
	Put(Bytes, 0.75f);
	Put<uint32_t>(Bytes, 12);
	Put<uint32_t>(Bytes, 13);
	Put<int32_t>(Bytes, 0);
	Put<uint32_t>(Bytes, 38);
	Put(Bytes, 1.0f);
	PutString(Bytes, "quest");
	Put<int32_t>(Bytes, 0);
	Put<uint32_t>(Bytes, 15);
	Put(Bytes, 1.25f);
	Put(Bytes, 0.25f);
	Put(Bytes, 0.75f);
	Put<int32_t>(Bytes, 0);
	Put<uint32_t>(Bytes, 999);
	Put(Bytes, 1.5f);
	Put<int32_t>(Bytes, 0);
	Put<uint32_t>(Bytes, 3);
	Put(Bytes, 1.0f);
	Put<int32_t>(Bytes, 7);
	PutEmoteHeader(Bytes, 12); // No action payload.
	PutEmoteHeader(Bytes, 127);
	PutString(Bytes, "hello");
	PutEmoteHeader(Bytes, 4);
	PutFrame(Bytes);
	PutEmoteHeader(Bytes, 63);
	Put<uint32_t>(Bytes, 0x12340001);
	PutFrame(Bytes);
	PutEmoteHeader(Bytes, 76);
	PutString(Bytes, "item");
	PutCreationProfile(Bytes);
	PutEmoteHeader(Bytes, 49);
	Put(Bytes, 0.75);
	Put<uint64_t>(Bytes, 0x1234567887654321);
	Put<uint64_t>(Bytes, 0x2345678998765432);
	Put<int32_t>(Bytes, -1);
	PutEmoteHeader(Bytes, 75);
	PutString(Bytes, "string 1");
	PutString(Bytes, "string 2");
	Put<uint32_t>(Bytes, 20);
	Put<uint32_t>(Bytes, 152);
	Put<int32_t>(Bytes, -2);
}

static void PutPages(std::vector<uint8_t>& Bytes)
{
	Put<int32_t>(Bytes, 10);
	Put<int32_t>(Bytes, 500);
	Put<int32_t>(Bytes, 3);
	for (uint32_t Format : {3u, 0xffff0002u, 0xffff0003u})
	{
		Put<uint32_t>(Bytes, 0x50001234);
		PutString(Bytes, "author");
		PutString(Bytes, "account");
		Put(Bytes, Format);
		if (Format == 0xffff0002u)
		{
			Put<uint32_t>(Bytes, 0);
			Put<uint32_t>(Bytes, 0x1234);
		}
		else
		{
			PutString(Bytes, "page");
		}
	}
}

static void PutGenerators(std::vector<uint8_t>& Bytes)
{
	Put<int32_t>(Bytes, 1);
	Put(Bytes, 0.25f);
	Put<uint32_t>(Bytes, 0x1245);
	Put(Bytes, -3.5);
	Put<int32_t>(Bytes, 2);
	Put<int32_t>(Bytes, 9);
	Put<uint32_t>(Bytes, 4);
	Put<uint32_t>(Bytes, 8);
	Put<int32_t>(Bytes, -5);
	Put<uint32_t>(Bytes, 12);
	Put(Bytes, 0.75f);
	Put<uint32_t>(Bytes, 0x10020001);
	PutFrame(Bytes);
	Put<uint32_t>(Bytes, 20);
	PutTableHeader(Bytes);
	Put<uint32_t>(Bytes, 0x80009999);
	Put<uint32_t>(Bytes, 0x1245);
	Put(Bytes, 125.5);
	Put<int32_t>(Bytes, -3);
	Put<uint32_t>(Bytes, 20);
	Put<int32_t>(Bytes, 4);
	Put<int32_t>(Bytes, 5);
	Put<int32_t>(Bytes, 6);
	Put<int32_t>(Bytes, 1);
	Put<uint32_t>(Bytes, 20);
	Put(Bytes, 127.5);
}

static void PutLoadedQualities(std::vector<uint8_t>& Bytes)
{
	PutProperty<int32_t>(Bytes, 1, -123);
	PutProperty<int64_t>(Bytes, 2, -0x123456789LL);
	PutProperty<int32_t>(Bytes, 3, -7);
	PutProperty(Bytes, 4, 0.5);
	PutTableHeader(Bytes, 2, 17);
	Put<uint32_t>(Bytes, 5);
	PutString(Bytes, std::string("A\0B\0", 4), true);
	Put<uint32_t>(Bytes, 9);
	PutString(Bytes, std::string(1, '\0'));
	PutProperty<uint32_t>(Bytes, 6, 0x05001234);
	PutProperty<uint32_t>(Bytes, 7, 0xf0001234);
	PutTableHeader(Bytes);
	Put<uint32_t>(Bytes, 8);
	Put<uint32_t>(Bytes, 0x12340001);
	PutFrame(Bytes);
	PutQualitiesHeader(Bytes, 0xfff);
	PutAttributes(Bytes);
	PutTableHeader(Bytes, 2);
	PutSkill(Bytes, 10, 0x00010015);
	PutSkill(Bytes, 11, 0x00000019);
	PutBody(Bytes);

	PutTableHeader(Bytes, 3);
	Put<uint32_t>(Bytes, 500);
	Put(Bytes, 2.75f);
	Put<uint32_t>(Bytes, 501);
	Put(Bytes, 1.0f); // discarded first word of the legacy page
	Put(Bytes, 0.25f);
	Put<uint32_t>(Bytes, 502);
	Put<uint32_t>(Bytes, 0x7fc00000u); // unordered comparison uses the legacy layout
	Put(Bytes, 0.5f);

	Put<uint32_t>(Bytes, 0x0f);
	Put<int32_t>(Bytes, 2); // multiplicative
	PutEnchantment(Bytes, 21, 1);
	PutEnchantment(Bytes, 22, 0);
	Put<int32_t>(Bytes, 1); // additive
	PutEnchantment(Bytes, 23, 1);
	Put<int32_t>(Bytes, 1); // cooldown
	PutEnchantment(Bytes, 24, 2);
	PutEnchantment(Bytes, 25, 0); // vitae has no count

	Put<uint32_t>(Bytes, 3);
	Put<uint32_t>(Bytes, 71);
	Put<uint32_t>(Bytes, 72);
	Put<uint32_t>(Bytes, 71);
	PutEmoteTable(Bytes);
	Put<int32_t>(Bytes, 1);
	PutCreationProfile(Bytes);
	PutPages(Bytes);
	PutGenerators(Bytes);
}

static void PutLoadedOptions(std::vector<uint8_t>& Bytes)
{
	PutOptionsHeader(Bytes, 0x5e9);
	Put<int32_t>(Bytes, 2);
	Put<int32_t>(Bytes, 3);
	Put<uint32_t>(Bytes, 0x50001200);
	Put<uint32_t>(Bytes, 52);
	Put<int32_t>(Bytes, 19); // retail does not install this slot
	Put<uint32_t>(Bytes, 0);
	Put<uint32_t>(Bytes, 53);
	for (uint32_t Index = 0; Index < 8; ++Index)
	{
		Put<int32_t>(Bytes, 1);
		Put(Bytes, 700u + Index);
	}
	PutProperty<int32_t>(Bytes, 0x03000229, 50);
	Put<uint32_t>(Bytes, 0x5432);
	Put<uint32_t>(Bytes, 0x1234);
	PutString(Bytes, "%H");
	Put<uint32_t>(Bytes, 0x0f);
	PutProperty<int32_t>(Bytes, 1, -4);
	PutProperty<int32_t>(Bytes, 2, 2);
	PutProperty(Bytes, 3, 0.75);
	PutTableHeader(Bytes);
	Put<uint32_t>(Bytes, 1);
	PutString(Bytes, "%H:%M");
}

static std::vector<uint8_t> MakeLoaded()
{
	std::vector<uint8_t> Bytes = MakeHeader(0xff);
	PutLoadedQualities(Bytes);
	PutLoadedOptions(Bytes);

	Put<int32_t>(Bytes, 2);
	Put<uint32_t>(Bytes, 0x8000abba);
	Put<uint32_t>(Bytes, 1);
	Put<uint32_t>(Bytes, 0x8000abbb);
	Put<uint32_t>(Bytes, 0);
	Put<int32_t>(Bytes, 1);
	Put<uint32_t>(Bytes, 0x8000abcd);
	Put<uint32_t>(Bytes, 0x80000000);
	Put<uint32_t>(Bytes, 0x0700);
	return Bytes;
}

static void CheckNonPlayerQualities(const AcCore::FPlayerDescriptionQualities& Qualities)
{
	const auto& BodyPart = Qualities.Body.Entries.at(20);
	assert(Qualities.Body.Entries.size() == 2 && !Qualities.Body.Entries.at(13).SelectionWeights);
	assert(BodyPart.WireHasSelection == 7 && BodyPart.DamageType == -2 && BodyPart.DamageValue == 54);
	assert(BodyPart.DamageVariance == 0.125f && BodyPart.BodyHeight == 3);
	assert(BodyPart.Armor.front() == -4 && BodyPart.Armor.back() == 4);
	assert(BodyPart.SelectionWeights && BodyPart.SelectionWeights->at(4) == 0.625f);
	assert((Qualities.EventFilter == std::vector<uint32_t>{71, 72, 71}));

	const auto& EmoteSets = Qualities.EmoteTable.Entries.at(151);
	assert(EmoteSets.size() == 7 && Qualities.EmoteTable.Entries.at(152).empty());
	assert(EmoteSets[0].Category == 6 && EmoteSets[0].WeenieClassId == 0x1234 && EmoteSets[0].Emotes.empty());
	assert(EmoteSets[1].VendorType == 11);
	assert(EmoteSets[2].Style == 12 && EmoteSets[2].Substyle == 13);
	assert(EmoteSets[3].Quest.Text == "quest");
	assert(EmoteSets[4].MinimumHealth == 0.25f && EmoteSets[4].MaximumHealth == 0.75f);
	assert(EmoteSets[5].Category == 999 && EmoteSets[5].Emotes.empty());
	const auto& Emotes = EmoteSets[6].Emotes;
	assert(Emotes.size() == 7);
	assert(Emotes[0].Type == 12 && Emotes[0].Delay == -0.5f && Emotes[0].Extent == 1.75f);
	assert(Emotes[1].Type == 127 && Emotes[1].Message.Text == "hello");
	assert(Emotes[2].Position && Emotes[2].Position->CellId == 0 && Emotes[2].Position->Origin.Y == -2.5f);
	assert(Emotes[3].Position && Emotes[3].Position->CellId == 0x12340001 && Emotes[3].Position->Rotation.Z == -0.5f);
	assert(Emotes[4].Message.Text == "item" && Emotes[4].CreationProfile->StackSize == -5);
	assert(Emotes[5].Percent == 0.75 && Emotes[5].WireDisplay == -1);
	assert(Emotes[5].LongMinimum == 0x1234567887654321 && Emotes[5].LongMaximum == 0x2345678998765432);
	assert(Emotes[6].Message.Text == "string 1" && Emotes[6].TestString.Text == "string 2" && Emotes[6].Stat == 20);
	const auto& Creation = Qualities.CreationProfiles.at(0);
	assert(Creation.WeenieClassId == 0x1234 && Creation.Palette == 0x23 && Creation.Shade == 0.25f);
	assert(Creation.Destination == 0x400 && Creation.StackSize == -5 && Creation.WireTryToBond == 7);

	assert(Qualities.Pages && Qualities.Pages->MaximumPages == 10 && Qualities.Pages->MaximumCharacters == 500);
	const auto& Pages = Qualities.Pages->Entries;
	assert(Pages.size() == 3 && Pages[0].AuthorId == 0x50001234);
	assert(Pages[0].AuthorName.Text == "author" && Pages[0].AuthorAccount.Text == "account");
	assert(Pages[0].WireFormat == 3 && Pages[0].WireTextIncluded == 3 && Pages[0].Text->Text == "page");
	assert(Pages[1].WireFormat == 0xffff0002 && Pages[1].WireIgnoreAuthor == 0x1234 && !Pages[1].Text);
	assert(Pages[2].WireFormat == 0xffff0003 && Pages[2].WireTextIncluded == 1 && Pages[2].WireIgnoreAuthor == 0);
	assert(Pages[2].Text->Text == "page");

	const auto& Profile = Qualities.GeneratorTable.at(0);
	assert(Profile.Probability == 0.25f && Profile.Type == 0x1245 && Profile.Delay == -3.5);
	assert(Profile.InitialCreateCount == 2 && Profile.MaximumCount == 9 && Profile.WhenCreate == 4 && Profile.WhereCreate == 8);
	assert(Profile.StackSize == -5 && Profile.PaletteTemplate == 12 && Profile.Shade == 0.75f);
	assert(Profile.Position.CellId == 0x10020001 && Profile.Position.Rotation.W == 0.5f && Profile.Slot == 20);
	const auto& Registry = Qualities.GeneratorRegistry.Entries.at(0x80009999);
	assert(Registry.WeenieOrTreasureTypeId == 0x1245 && Registry.Timestamp == 125.5 && Registry.WireTreasureType == -3);
	assert(Registry.Slot == 20 && Registry.WireCheckpointed == 4 && Registry.WireShop == 5 && Registry.Amount == 6);
	assert(Qualities.GeneratorQueue.at(0).Slot == 20 && Qualities.GeneratorQueue.at(0).ScheduledTime == 127.5);
}

static void CheckLoaded(const FPlayerDescription& Message)
{
	const AcCore::FPlayerDescriptionQualities& Qualities = Message.Qualities;
	const AcCore::FPlayerDescriptionProperties& Properties = Qualities.Properties;
	assert(Message.ObjectId == 0x50001234 && Message.Sequence == 87);
	assert(Properties.WireMask == 0xff && Properties.WeenieType == 1);
	assert(Properties.Integers.Entries.at(1) == -123 && Properties.Integers.WireBucketCount == 7);
	assert(Properties.LongIntegers.Entries.at(2) == -0x123456789LL);
	assert(Properties.WireBooleans.Entries.at(3) == -7);
	assert(Properties.Floats.Entries.at(4) == 0.5);
	assert(Properties.Strings.Entries.at(5).Text == std::string("A\0B", 3));
	assert(Properties.Strings.Entries.at(5).bWireHadTrailingNull && Properties.Strings.WireBucketCount == 17);
	assert(Properties.Strings.Entries.at(9).Text.empty() && Properties.Strings.Entries.at(9).bWireHadTrailingNull);
	assert(Properties.DataIds.Entries.at(6) == 0x05001234);
	assert(Properties.InstanceIds.Entries.at(7) == 0xf0001234);
	const AcCore::FObjectPosition& Position = Properties.Positions.Entries.at(8);
	assert(Position.CellId == 0x12340001);
	assert(Position.Origin.X == 1.25f && Position.Origin.Y == -2.5f && Position.Origin.Z == 3.75f);
	assert(Position.Rotation.W == 0.5f && Position.Rotation.X == -0.5f);
	assert(Position.Rotation.Y == 0.5f && Position.Rotation.Z == -0.5f);

	assert(Qualities.WireMask == 0xfff && Qualities.DatabaseObjectId == 0x12345678);
	assert(Qualities.Attributes.WireMask == 0x1ff);
	for (size_t Index = 0; Index < Qualities.Attributes.Attributes.size(); ++Index)
	{
		const AcCore::FPlayerDescriptionAttribute& Attribute = Qualities.Attributes.Attributes[Index];
		assert(Attribute.Ranks == 100 + Index && Attribute.InitialLevel == 200 + Index);
		assert(Attribute.PointsSpent == 300 + Index);
	}
	for (size_t Index = 0; Index < Qualities.Attributes.Vitals.size(); ++Index)
	{
		const AcCore::FPlayerDescriptionVital& Vital = Qualities.Attributes.Vitals[Index];
		assert(Vital.Attribute.Ranks == 106 + Index && Vital.Attribute.InitialLevel == 206 + Index);
		assert(Vital.Attribute.PointsSpent == 306 + Index && Vital.CurrentValue == 406 + Index);
	}
	const AcCore::FPlayerDescriptionSkill& Skill = Qualities.Skills.Entries.at(10);
	assert(Skill.WireRanks == 21 && Skill.WireVersion == 1 && Skill.AdvancementClass == 3);
	assert(Skill.WireExperienceSpent == 42'000 && Skill.WireInitialLevel == 17);
	assert(Skill.LastCheckResistance == -8 && Skill.WireTimeSinceLastUse == 16.5);
	assert(Qualities.Skills.Entries.at(11).WireVersion == 0 && Qualities.Skills.Entries.at(11).WireInitialLevel == 17);
	assert(Qualities.Spellbook.Entries.at(500).CastingLikelihood == 0.75f);
	assert(Qualities.Spellbook.Entries.at(501).CastingLikelihood == 0.25f);
	assert(Qualities.Spellbook.Entries.at(501).WireFirstWord == 0x3f800000);
	assert(Qualities.Spellbook.Entries.at(502).CastingLikelihood == 0.5f);
	assert(Qualities.Spellbook.Entries.at(502).WireFirstWord == 0x7fc00000);

	const AcCore::FPlayerDescriptionEnchantments& Enchantments = Qualities.Enchantments;
	assert(Enchantments.WireMask == 0x0f && Enchantments.Multiplicative.size() == 2);
	const AcCore::FPlayerDescriptionEnchantment& First = Enchantments.Multiplicative.at(0);
	assert(First.EnchantmentId == 21 && First.SpellCategory == 42 && First.WireVersion == 1);
	assert(First.PowerLevel == -3 && First.WireStartTimeOffset == -2.5 && First.Duration == 60.25);
	assert(First.CasterId == 0x50000555 && First.DegradationModifier == 0.5f && First.DegradationLimit == 0.25f);
	assert(First.WireLastDegradedOffset == -1.25);
	assert(First.StatModifierType == 0x01000000 && First.StatModifierKey == 19 && First.StatModifierValue == 20.5f);
	assert(First.SpellSetId == 7u && !Enchantments.Multiplicative.at(1).SpellSetId);
	assert(Enchantments.Additive.at(0).EnchantmentId == 23);
	assert(Enchantments.Cooldowns.at(0).EnchantmentId == 24 && Enchantments.Cooldowns.at(0).SpellSetId == 7u);
	assert(Enchantments.Vitae && Enchantments.Vitae->EnchantmentId == 25 && !Enchantments.Vitae->SpellSetId);
	CheckNonPlayerQualities(Qualities);

	const AcCore::FPlayerDescriptionOptions& Options = Message.Options;
	assert(Options.WireMask == 0x5e9 && Options.PrimaryOptions == 0x87654321);
	assert(Options.WireShortcuts.size() == 2 && Options.WireShortcuts.at(1).Slot == 19);
	assert(Options.WireShortcuts.at(0).ObjectId == 0x50001200 && Options.WireShortcuts.at(0).SpellId == 52);
	for (size_t Index = 0; Index < Options.SpellFavorites.size(); ++Index)
	{
		assert(Options.SpellFavorites[Index] == std::vector<uint32_t>{700u + static_cast<uint32_t>(Index)});
	}
	assert(Options.DesiredComponents.Entries.at(0x03000229) == 50);
	assert(Options.SpellbookFilters == 0x5432 && Options.SecondaryOptions == 0x1234);
	assert(Options.LegacyTimestampFormat && Options.LegacyTimestampFormat->Text == "%H");
	assert(Options.GenericOptions.Integers.Entries.at(1) == -4);
	assert(Options.GenericOptions.WireBooleans.Entries.at(2) == 2);
	assert(Options.GenericOptions.Floats.Entries.at(3) == 0.75);
	assert(Options.GenericOptions.Strings.Entries.at(1).Text == "%H:%M");
	assert(Message.Inventory.size() == 2 && Message.Inventory.at(0).ObjectId == 0x8000abba);
	assert(Message.Inventory.at(0).ContainerProperties == 1 && Message.Inventory.at(1).ObjectId == 0x8000abbb);
	assert(Message.Equipment.size() == 1 && Message.Equipment.at(0).ObjectId == 0x8000abcd);
	assert(Message.Equipment.at(0).LocationMask == 0x80000000 && Message.Equipment.at(0).Priority == 0x0700);
}

static void CheckReset(const FPlayerDescription& Message)
{
	assert(Message.ObjectId == 0 && Message.Sequence == 0 && Message.Qualities.WireMask == 0);
	assert(Message.Qualities.Properties.Strings.Entries.empty());
	assert(Message.Qualities.Enchantments.Multiplicative.empty());
	assert(Message.Qualities.Body.Entries.empty() && !Message.Qualities.Pages && Message.Qualities.GeneratorQueue.empty());
	assert(!Message.Options.LegacyTimestampFormat && Message.Options.WireShortcuts.empty());
	assert(!Message.Options.GameplayOptions);
	assert(Message.Options.SpellbookFilters == 0x3fff && Message.Options.SecondaryOptions == 0x02948700);
	assert(Message.Inventory.empty() && Message.Equipment.empty());
}

static void CheckEveryTruncation(const std::vector<uint8_t>& Bytes)
{
	FPlayerDescription Message;
	for (size_t Size = 0; Size < Bytes.size(); ++Size)
	{
		assert(DecodePlayerDescription(Bytes.data(), Bytes.size(), Message));
		assert(!DecodePlayerDescription(Bytes.data(), Size, Message));
		CheckReset(Message);
	}
}

static void TestFavoritePrecedence()
{
	for (uint32_t Mask : {0x414u, 0x410u})
	{
		std::vector<uint8_t> Bytes = MakeHeader(0);
		PutQualitiesHeader(Bytes, 0);
		PutOptionsHeader(Bytes, Mask);
		const uint32_t ListCount = (Mask & 4u) != 0 ? 5u : 7u;
		for (uint32_t Index = 0; Index < ListCount - 1; ++Index)
		{
			Put<int32_t>(Bytes, -1); // signed empty list, followed by the next list
		}
		Put<int32_t>(Bytes, 1);
		Put<uint32_t>(Bytes, 54);
		Put<int32_t>(Bytes, -1); // inventory
		Put<int32_t>(Bytes, -2); // equipment

		FPlayerDescription Message;
		assert(DecodePlayerDescription(Bytes.data(), Bytes.size(), Message));
		assert(Message.Options.SpellFavorites.at(ListCount - 1) == std::vector<uint32_t>{54u});
		assert(Message.Options.SpellFavorites.at(ListCount).empty());
		assert(Message.Inventory.empty() && Message.Equipment.empty());
	}
}

static std::vector<uint8_t> MakeArchivePrefix()
{
	std::vector<uint8_t> Bytes = MakeHeader(0);
	PutQualitiesHeader(Bytes, 0);
	PutOptionsHeader(Bytes, 0x200);
	Put<int32_t>(Bytes, 0);
	return Bytes;
}

static void PutArchiveEnd(std::vector<uint8_t>& Bytes)
{
	while (Bytes.size() % 4u != 0)
	{
		Put<uint8_t>(Bytes, 0xa5);
	}
	Put<int32_t>(Bytes, 1);
	Put<uint32_t>(Bytes, 0x80001111);
	Put<uint32_t>(Bytes, 1);
	Put<int32_t>(Bytes, 1);
	Put<uint32_t>(Bytes, 0x80002222);
	Put<uint32_t>(Bytes, 0x100);
	Put<uint32_t>(Bytes, 5);
}

static void PutArchivePropertyName(std::vector<uint8_t>& Bytes, uint32_t Key, uint32_t Name)
{
	Put(Bytes, Key);
	Put(Bytes, Name);
}

static void PutArchiveProperties(std::vector<uint8_t>& Bytes)
{
	Put<uint8_t>(Bytes, 22); // Highest bucket-prime index.
	Bytes.insert(Bytes.end(), {0xc0, 0x00, 0x03, 0x00}); // Noncanonical four-byte encoding of count 3.
	PutArchivePropertyName(Bytes, 0x10000080, 0x10000080);
	Put(Bytes, 0.5f);
	PutArchivePropertyName(Bytes, 9, 0); // Null property.
	PutArchivePropertyName(Bytes, 17, 0x1000008c); // Key and name differ.
	Put<uint32_t>(Bytes, 1);
	Put<uint32_t>(Bytes, 0x1000008b);
	Put<uint8_t>(Bytes, 2);
	Bytes.insert(Bytes.end(), {0x80, 0x04}); // Noncanonical two-byte encoding of count 4.
	PutArchivePropertyName(Bytes, 1, 0x10000086);
	Put<int32_t>(Bytes, -27);
	PutArchivePropertyName(Bytes, 2, 0x1000008a);
	Put<uint8_t>(Bytes, 2);
	PutArchivePropertyName(Bytes, 3, 0x1000007f);
	Put<uint64_t>(Bytes, 0x0102030405060708);
	PutArchivePropertyName(Bytes, 4, 0x1000008d);
	Put<uint8_t>(Bytes, 1); // Literal.
	Put<uint8_t>(Bytes, 3);
	Put<uint16_t>(Bytes, 0x03b1);
	Put<uint16_t>(Bytes, 0);
	Put<uint16_t>(Bytes, 0x03b2);
	Put<uint8_t>(Bytes, 1); // Token, English, comment.
	Bytes.insert(Bytes.end(), {2, 'i', 'd', 1, 'e', 0});
	Put<uint8_t>(Bytes, 4);
	Put<uint8_t>(Bytes, 4);
	Put<uint32_t>(Bytes, 11);
	Put<uint16_t>(Bytes, 3);
	Put<uint16_t>(Bytes, 2); // Stored type does not drive allocation.
	Put<uint32_t>(Bytes, 12);
	Put(Bytes, 7.625);
	Put<uint16_t>(Bytes, 2);
	Put<uint8_t>(Bytes, 1);
	Put<uint16_t>(Bytes, 10);
	Put<uint32_t>(Bytes, 13);
	Put<uint16_t>(Bytes, 1);
	Put<uint16_t>(Bytes, 1);
	Put<uint32_t>(Bytes, 14);
	Put<uint8_t>(Bytes, 2); // Use string/table IDs.
	Put<uint32_t>(Bytes, 0x01234567);
	Put<uint32_t>(Bytes, 0x23000001);
	Bytes.insert(Bytes.end(), {0, 3, 0}); // No token and empty variable table.
	Put<uint32_t>(Bytes, 15);
	Put<uint16_t>(Bytes, 5);
	Put<uint16_t>(Bytes, 5);
	Put<uint32_t>(Bytes, 16);
	Put<int64_t>(Bytes, -5678912345LL); // Retail uses the unformatted integer layout for tag 5.
	Put<uint32_t>(Bytes, 17);
	Put<uint16_t>(Bytes, 7);
	Put<uint16_t>(Bytes, 7);
	Put<uint32_t>(Bytes, 18);
	Put<uint64_t>(Bytes, 0xf123456789abcdef);
}

static void CheckArchiveProperties(const AcCore::FPlayerDescriptionGameplayProperties& Properties)
{
	assert(Properties.WireBucketIndex == 22 && Properties.Entries.size() == 3);
	assert(std::get<float>(Properties.Entries[0].Value) == 0.5f);
	assert(Properties.Entries[1].Name == 0 && std::holds_alternative<std::monostate>(Properties.Entries[1].Value));
	const auto& Array = Properties.Entries[2];
	assert(Array.Key == 17u && Array.Name == 0x1000008c);
	const auto& Items = std::get<std::vector<AcCore::FPlayerDescriptionGameplayProperty>>(Array.Value);
	assert(Items.size() == 1 && !Items[0].Key && Items[0].Name == 0x1000008b);
	const auto& Struct = std::get<AcCore::FPlayerDescriptionGameplayProperties>(Items[0].Value);
	assert(Struct.WireBucketIndex == 2 && Struct.Entries.size() == 4);
	assert(std::get<int32_t>(Struct.Entries[0].Value) == -27);
	assert(std::get<uint8_t>(Struct.Entries[1].Value) == 2);
	assert(std::get<uint64_t>(Struct.Entries[2].Value) == 0x0102030405060708);
	const auto& Title = std::get<AcCore::FPlayerDescriptionStringInfo>(Struct.Entries[3].Value);
	assert(Title.WireOverride == 1 && Title.Literal == std::u16string(u"\u03b1\0\u03b2", 3));
	assert(Title.TokenTexts && Title.TokenTexts->at(0) == "id" && Title.TokenTexts->at(1) == "e");
	assert(Title.TokenTexts->at(2).empty());
	assert(Title.WireVariableBucketIndex == 4 && Title.Variables.size() == 4);
	const auto& Formatted = Title.Variables[0];
	assert(Formatted.Key == 11 && Formatted.AllocationType == 3 && Formatted.WireType == 2 && Formatted.VariableId == 12);
	assert(std::get<double>(Formatted.Value) == 7.625 && Formatted.Precision == 2 && Formatted.WireGrouping == 1 && Formatted.Base == 10);
	const auto& NestedTitle = std::get<AcCore::FPlayerDescriptionStringInfo>(Title.Variables[1].Value);
	assert(NestedTitle.WireOverride == 2 && NestedTitle.StringId == 0x01234567 && NestedTitle.TableId == 0x23000001);
	assert(!NestedTitle.TokenTexts && NestedTitle.Variables.empty());
	assert(std::get<int64_t>(Title.Variables[2].Value) == -5678912345LL);
	assert(std::get<uint64_t>(Title.Variables[3].Value) == 0xf123456789abcdef);
}

static void CheckArchiveRead(const std::vector<uint8_t>& Bytes, FPlayerDescription& OutMessage)
{
	assert(DecodePlayerDescription(Bytes.data(), Bytes.size(), OutMessage));
	assert(OutMessage.Options.GameplayOptions);
	assert(OutMessage.Inventory.size() == 1 && OutMessage.Inventory[0].ObjectId == 0x80001111);
	assert(OutMessage.Equipment.size() == 1 && OutMessage.Equipment[0].ObjectId == 0x80002222);
}

static void TestGameplayOptions()
{
	constexpr uint32_t CoreToken = 0x436f7265;
	for (uint32_t Version : {0u, 1u, 2u, 0x7fffffffu})
	{
		std::vector<uint8_t> Bytes = MakeArchivePrefix();
		Put(Bytes, Version);
		PutArchiveProperties(Bytes);
		PutArchiveEnd(Bytes);
		FPlayerDescription Message;
		CheckArchiveRead(Bytes, Message);
		const auto& Archive = *Message.Options.GameplayOptions;
		assert(Archive.WireVersionHeader == Version && Archive.Versions.size() == 1);
		assert(Archive.Versions[0].Token == CoreToken && Archive.Versions[0].Version == (Version & 0x3fffffffu));
		CheckArchiveProperties(Archive.Properties);
		CheckEveryTruncation(Bytes);
	}
	for (uint32_t VersionCount : {0u, 1u, 3u})
	{
		std::vector<uint8_t> Bytes = MakeArchivePrefix();
		const size_t ArchiveStart = Bytes.size();
		std::vector<uint8_t> Properties;
		PutArchiveProperties(Properties);
		const uint32_t Header = 0xc0000000u | static_cast<uint32_t>(Properties.size() + 4u);
		Put(Bytes, Header);
		Bytes.insert(Bytes.end(), Properties.begin(), Properties.end());
		Put(Bytes, VersionCount);
		if (VersionCount >= 1)
		{
			Put<uint32_t>(Bytes, 0x0badcafe);
			Put<uint32_t>(Bytes, 0xfeedbeef);
		}
		if (VersionCount == 3)
		{
			Put(Bytes, CoreToken);
			Put<uint32_t>(Bytes, 71);
			Put(Bytes, CoreToken);
			Put<uint32_t>(Bytes, 72);
		}
		PutArchiveEnd(Bytes);
		FPlayerDescription Message;
		CheckArchiveRead(Bytes, Message);
		const auto& Archive = *Message.Options.GameplayOptions;
		assert(Archive.WireVersionHeader == Header && Archive.Versions.size() == VersionCount);
		if (VersionCount >= 1)
		{
			assert(Archive.Versions[0].Token == 0x0badcafe && Archive.Versions[0].Version == 0xfeedbeef);
		}
		if (VersionCount == 3)
		{
			assert(Archive.Versions[1].Token == CoreToken && Archive.Versions[1].Version == 71);
			assert(Archive.Versions[2].Token == CoreToken && Archive.Versions[2].Version == 72);
		}
		CheckArchiveProperties(Archive.Properties);
		CheckEveryTruncation(Bytes);

		Bytes[ArchiveStart] ^= 1; // The footer must agree with the end of the collection.
		assert(!DecodePlayerDescription(Bytes.data(), Bytes.size(), Message));
		CheckReset(Message);
	}
}

static void TestMalformedAddedBlocks()
{
	FPlayerDescription Message;
	for (uint32_t Header : {0x80000003u, 0xbfffffffu})
	{
		std::vector<uint8_t> Bytes = MakeArchivePrefix();
		Put(Bytes, Header);
		Bytes.insert(Bytes.end(), {0, 0});
		PutArchiveEnd(Bytes);
		assert(!DecodePlayerDescription(Bytes.data(), Bytes.size(), Message));
	}
	for (const std::vector<uint8_t>& PropertyHeader : {std::vector<uint8_t>{23, 0}, {0, 1}, {0, 2}})
	{
		std::vector<uint8_t> Bytes = MakeArchivePrefix();
		Put<uint32_t>(Bytes, 1);
		Bytes.insert(Bytes.end(), PropertyHeader.begin(), PropertyHeader.end());
		if (PropertyHeader[1] == 1)
		{
			PutArchivePropertyName(Bytes, 1, 0x12345678); // Unknown property type.
		}
		if (PropertyHeader[1] == 2)
		{
			PutArchivePropertyName(Bytes, 1, 0);
			PutArchivePropertyName(Bytes, 1, 0); // Duplicate key.
		}
		PutArchiveEnd(Bytes);
		assert(!DecodePlayerDescription(Bytes.data(), Bytes.size(), Message));
	}
	for (uint32_t Type : {91u, 98u, 128u})
	{
		std::vector<uint8_t> Bytes = MakeHeader(0);
		PutQualitiesHeader(Bytes, 0x10);
		PutTableHeader(Bytes);
		Put<uint32_t>(Bytes, 3);
		Put<int32_t>(Bytes, 1);
		Put<uint32_t>(Bytes, 3);
		Put(Bytes, 0.5f);
		Put<int32_t>(Bytes, 1);
		PutEmoteHeader(Bytes, Type);
		PutOptionsHeader(Bytes, 0);
		Put<int32_t>(Bytes, 0);
		PutEmptyInventory(Bytes);
		assert(!DecodePlayerDescription(Bytes.data(), Bytes.size(), Message));
	}
	CheckReset(Message);
}

static void TestRejectedMessages()
{
	FPlayerDescription Message;
	std::vector<uint8_t> Bytes = MakeMinimal();
	Bytes[0] = 0x45;
	assert(!DecodePlayerDescription(Bytes.data(), Bytes.size(), Message));
	Bytes[0] = 0xb0;
	Bytes[12] = 0x14;
	assert(!DecodePlayerDescription(Bytes.data(), Bytes.size(), Message));
	assert(!DecodePlayerDescription(nullptr, Bytes.size(), Message));

	for (uint16_t Buckets : {uint16_t{0}, uint16_t{1}})
	{
		Bytes = MakeHeader(1);
		PutTableHeader(Bytes, 2, Buckets);
		for (int32_t Value : {10, 20})
		{
			Put<uint32_t>(Bytes, 6);
			Put(Bytes, Value);
		}
		const std::vector<uint8_t> Minimal = MakeMinimal();
		Bytes.insert(Bytes.end(), Minimal.begin() + 24, Minimal.end());
		assert(!DecodePlayerDescription(Bytes.data(), Bytes.size(), Message));
	}

	CheckReset(Message);
}

int main()
{
	FPlayerDescription Message;
	const std::vector<uint8_t> Minimal = MakeMinimal();
	assert(DecodePlayerDescription(Minimal.data(), Minimal.size(), Message));
	assert(Message.ObjectId == 0x50001234 && Message.Sequence == 87);
	assert(Message.Qualities.WireMask == 0 && Message.Options.WireMask == 0);
	assert(Message.Options.SpellbookFilters == 0x3fff && Message.Options.SecondaryOptions == 0x02948700);
	assert(Message.Options.SpellFavorites.front().empty() && Message.Inventory.empty() && Message.Equipment.empty());
	CheckEveryTruncation(Minimal);

	std::vector<uint8_t> Loaded = MakeLoaded();
	assert(DecodePlayerDescription(Loaded.data(), Loaded.size(), Message));
	CheckLoaded(Message);
	CheckEveryTruncation(Loaded);
	Loaded.insert(Loaded.begin(), 0x5a); // retail buffers are aligned, but the core reads by offset
	Loaded.push_back(0xff); // trailing bytes are tolerated
	assert(DecodePlayerDescription(Loaded.data() + 1, Loaded.size() - 1, Message));
	CheckLoaded(Message);

	TestFavoritePrecedence();
	TestGameplayOptions();
	TestMalformedAddedBlocks();
	TestRejectedMessages();
	std::puts("PlayerDescription layouts and truncations passed");
}
