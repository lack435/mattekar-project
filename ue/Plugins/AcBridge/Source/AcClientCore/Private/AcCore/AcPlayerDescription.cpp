// Engine-free (ADR 0059 section 2). Implements re/wire/player-description.md.
#include "AcCore/AcPlayerDescription.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcGameEnvelopes.h"
#include "AcCore/AcMotionMessages.h"
#include "AcEnchantmentReader.h"
#include "AcPlayerOptionsCodec.h"
#include "AcPlayerAttributeReader.h"
#include "AcPackableList.h"
#include "AcPackableTableReader.h"

#include <cstring>
#include <utility>

namespace AcCore
{
	static bool ReadProperties(FByteReader& Reader, FPlayerDescriptionProperties& OutProperties)
	{
		uint32_t& Mask = OutProperties.WireMask;
		return Reader.ReadU32(Mask)
			&& Reader.ReadU32(OutProperties.WeenieType)
			&& ReadOptionalPackableTable(Reader, Mask, 0x01u, OutProperties.Integers)
			&& ReadOptionalPackableTable(Reader, Mask, 0x80u, OutProperties.LongIntegers)
			&& ReadOptionalPackableTable(Reader, Mask, 0x02u, OutProperties.WireBooleans)
			&& ReadOptionalPackableTable(Reader, Mask, 0x04u, OutProperties.Floats)
			&& ReadOptionalPackableTable(Reader, Mask, 0x10u, OutProperties.Strings, ReadPackableName, 4u)
			&& ReadOptionalPackableTable(Reader, Mask, 0x08u, OutProperties.DataIds)
			&& ReadOptionalPackableTable(Reader, Mask, 0x40u, OutProperties.InstanceIds)
			&& ReadOptionalPackableTable(Reader, Mask, 0x20u, OutProperties.Positions, ReadObjectPosition, 32u);
	}

	bool ReadPlayerAttribute(FByteReader& Reader, FPlayerDescriptionAttribute& OutAttribute)
	{
		return Reader.ReadU32(OutAttribute.Ranks)
			&& Reader.ReadU32(OutAttribute.InitialLevel)
			&& Reader.ReadU32(OutAttribute.PointsSpent);
	}

	bool ReadPlayerVital(FByteReader& Reader, FPlayerDescriptionVital& OutVital)
	{
		return ReadPlayerAttribute(Reader, OutVital.Attribute) && Reader.ReadU32(OutVital.CurrentValue);
	}

	static bool ReadAttributes(FByteReader& Reader, FPlayerDescriptionAttributes& OutAttributes)
	{
		if (!Reader.ReadU32(OutAttributes.WireMask))
		{
			return false;
		}

		uint32_t Bit = 1u;
		for (FPlayerDescriptionAttribute& Attribute : OutAttributes.Attributes)
		{
			if ((OutAttributes.WireMask & Bit) != 0 && !ReadPlayerAttribute(Reader, Attribute))
			{
				return false;
			}
			Bit <<= 1u;
		}
		for (FPlayerDescriptionVital& Vital : OutAttributes.Vitals)
		{
			if ((OutAttributes.WireMask & Bit) != 0
				&& !ReadPlayerVital(Reader, Vital))
			{
				return false;
			}
			Bit <<= 1u;
		}
		return true;
	}

	bool ReadPlayerSkill(FByteReader& Reader, FPlayerDescriptionSkill& OutSkill)
	{
		return Reader.ReadU16(OutSkill.WireRanks)
			&& Reader.ReadU16(OutSkill.WireVersion)
			&& Reader.ReadU32(OutSkill.AdvancementClass)
			&& Reader.ReadU32(OutSkill.WireExperienceSpent)
			&& Reader.ReadU32(OutSkill.WireInitialLevel)
			&& ReadPackableScalar(Reader, OutSkill.LastCheckResistance)
			&& Reader.ReadF64(OutSkill.WireTimeSinceLastUse);
	}

	static bool ReadSpell(FByteReader& Reader, FPlayerDescriptionSpell& OutSpell)
	{
		if (!Reader.ReadU32(OutSpell.WireFirstWord))
		{
			return false;
		}

		float FirstValue = 0.0f;
		std::memcpy(&FirstValue, &OutSpell.WireFirstWord, sizeof(FirstValue));
		if (FirstValue >= 2.0f)
		{
			OutSpell.CastingLikelihood = FirstValue - 2.0f;
			return true;
		}
		return Reader.ReadF32(OutSpell.CastingLikelihood);
	}

	bool ReadEnchantment(FByteReader& Reader, FPlayerDescriptionEnchantment& OutEnchantment)
	{
		if (!Reader.ReadU32(OutEnchantment.EnchantmentId)
			|| !Reader.ReadU16(OutEnchantment.SpellCategory)
			|| !Reader.ReadU16(OutEnchantment.WireVersion)
			|| !ReadPackableScalar(Reader, OutEnchantment.PowerLevel)
			|| !Reader.ReadF64(OutEnchantment.WireStartTimeOffset)
			|| !Reader.ReadF64(OutEnchantment.Duration)
			|| !Reader.ReadU32(OutEnchantment.CasterId)
			|| !Reader.ReadF32(OutEnchantment.DegradationModifier)
			|| !Reader.ReadF32(OutEnchantment.DegradationLimit)
			|| !Reader.ReadF64(OutEnchantment.WireLastDegradedOffset)
			|| !Reader.ReadU32(OutEnchantment.StatModifierType)
			|| !Reader.ReadU32(OutEnchantment.StatModifierKey)
			|| !Reader.ReadF32(OutEnchantment.StatModifierValue))
		{
			return false;
		}

		if (OutEnchantment.WireVersion == 0)
		{
			OutEnchantment.SpellSetId.reset();
			return true;
		}
		return Reader.ReadU32(OutEnchantment.SpellSetId.emplace());
	}

	bool ReadEnchantmentList(FByteReader& Reader, std::vector<FPlayerDescriptionEnchantment>& OutEnchantments)
	{
		constexpr size_t MinimumEnchantmentSize = 60;
		return ReadPackableList(Reader, MinimumEnchantmentSize, ReadEnchantment, OutEnchantments);
	}

	static bool ReadEnchantments(FByteReader& Reader, FPlayerDescriptionEnchantments& OutEnchantments)
	{
		uint32_t& Mask = OutEnchantments.WireMask;
		return Reader.ReadU32(Mask)
			&& ((Mask & 0x1u) == 0 || ReadEnchantmentList(Reader, OutEnchantments.Multiplicative))
			&& ((Mask & 0x2u) == 0 || ReadEnchantmentList(Reader, OutEnchantments.Additive))
			&& ((Mask & 0x8u) == 0 || ReadEnchantmentList(Reader, OutEnchantments.Cooldowns))
			&& ((Mask & 0x4u) == 0 || ReadEnchantment(Reader, OutEnchantments.Vitae.emplace()));
	}

	static bool ReadBodyPart(FByteReader& Reader, FPlayerDescriptionBodyPart& OutPart)
	{
		if (!Reader.ReadU32(OutPart.WireHasSelection)
			|| !Reader.ReadI32(OutPart.DamageType)
			|| !Reader.ReadI32(OutPart.DamageValue)
			|| !Reader.ReadF32(OutPart.DamageVariance))
		{
			return false;
		}
		for (int32_t& Armor : OutPart.Armor)
		{
			Reader.ReadI32(Armor);
		}
		if (!Reader.ReadI32(OutPart.BodyHeight))
		{
			return false;
		}
		if (OutPart.WireHasSelection != 0)
		{
			for (float& Weight : OutPart.SelectionWeights.emplace())
			{
				Reader.ReadF32(Weight);
			}
		}
		return !Reader.HasFailed();
	}

	static bool ReadEventFilter(FByteReader& Reader, std::vector<uint32_t>& OutEvents)
	{
		uint32_t Count = 0;
		if (!Reader.ReadU32(Count) || Count > Reader.GetRemaining() / sizeof(uint32_t))
		{
			return false;
		}
		OutEvents.resize(Count);
		for (uint32_t& Event : OutEvents)
		{
			Reader.ReadU32(Event);
		}
		return !Reader.HasFailed();
	}

	static bool ReadCreationProfile(FByteReader& Reader, FPlayerDescriptionCreationProfile& OutProfile)
	{
		return Reader.ReadU32(OutProfile.WeenieClassId)
			&& Reader.ReadU32(OutProfile.Palette)
			&& Reader.ReadF32(OutProfile.Shade)
			&& Reader.ReadU32(OutProfile.Destination)
			&& Reader.ReadI32(OutProfile.StackSize)
			&& Reader.ReadI32(OutProfile.WireTryToBond);
	}

	static bool ReadEmote(FByteReader& Reader, FPlayerDescriptionEmote& OutEmote)
	{
		if (!Reader.ReadU32(OutEmote.Type) || !Reader.ReadF32(OutEmote.Delay) || !Reader.ReadF32(OutEmote.Extent))
		{
			return false;
		}
		switch (OutEmote.Type)
		{
		case 0: case 12: case 15: case 57: case 66: case 72: case 77: case 78:
		case 101: case 116: case 117: case 124: case 125:
			return true;
		case 1: case 8: case 10: case 13: case 16: case 17: case 18:
		case 20: case 21: case 22: case 23: case 24: case 25: case 26: case 31:
		case 51: case 58: case 60: case 61: case 64: case 65: case 67: case 68:
		case 79: case 80: case 81: case 83: case 88: case 121: case 122: case 126: case 127:
			return ReadPackableName(Reader, OutEmote.Message);
		case 2: case 62:
			return ReadPackableScalar(Reader, OutEmote.LongAmount) && ReadPackableScalar(Reader, OutEmote.HeroExperience);
		case 3: case 74:
			return ReadCreationProfile(Reader, OutEmote.CreationProfile.emplace());
		case 4: case 6: case 11: case 87:
		{
			FObjectPosition& Frame = OutEmote.Position.emplace();
			return Reader.ReadF32(Frame.Origin.X) && Reader.ReadF32(Frame.Origin.Y) && Reader.ReadF32(Frame.Origin.Z)
				&& Reader.ReadF32(Frame.Rotation.W) && Reader.ReadF32(Frame.Rotation.X)
				&& Reader.ReadF32(Frame.Rotation.Y) && Reader.ReadF32(Frame.Rotation.Z);
		}
		case 5: case 52:
			return Reader.ReadU32(OutEmote.Motion);
		case 7:
			return Reader.ReadU32(OutEmote.PhysicsScript);
		case 9:
			return Reader.ReadU32(OutEmote.Sound);
		case 14: case 19: case 27: case 73:
			return Reader.ReadU32(OutEmote.SpellId);
		case 28: case 29:
			return Reader.ReadU32(OutEmote.Amount) && Reader.ReadU32(OutEmote.Stat);
		case 30: case 59: case 71: case 82: case 123:
			return ReadPackableName(Reader, OutEmote.Message)
				&& Reader.ReadU32(OutEmote.Minimum) && Reader.ReadU32(OutEmote.Maximum);
		case 32: case 33: case 70: case 84: case 85: case 86: case 89:
		case 102: case 103: case 104: case 105: case 106: case 107: case 108: case 109:
			return ReadPackableName(Reader, OutEmote.Message) && Reader.ReadU32(OutEmote.Amount);
		case 34: case 47: case 48: case 90: case 111: case 119: case 120:
			return Reader.ReadU32(OutEmote.Amount);
		case 35: case 45: case 46:
			return ReadPackableName(Reader, OutEmote.Message) && Reader.ReadU32(OutEmote.Stat);
		case 36: case 39: case 40: case 41: case 42: case 43: case 44:
			return ReadPackableName(Reader, OutEmote.Message)
				&& Reader.ReadU32(OutEmote.Minimum) && Reader.ReadU32(OutEmote.Maximum)
				&& Reader.ReadU32(OutEmote.Stat);
		case 37:
			return ReadPackableName(Reader, OutEmote.Message)
				&& Reader.ReadF64(OutEmote.FloatMinimum) && Reader.ReadF64(OutEmote.FloatMaximum)
				&& Reader.ReadU32(OutEmote.Stat);
		case 38: case 75:
			return ReadPackableName(Reader, OutEmote.Message) && ReadPackableName(Reader, OutEmote.TestString)
				&& Reader.ReadU32(OutEmote.Stat);
		case 49:
			return Reader.ReadF64(OutEmote.Percent)
				&& ReadPackableScalar(Reader, OutEmote.LongMinimum) && ReadPackableScalar(Reader, OutEmote.LongMaximum)
				&& Reader.ReadI32(OutEmote.WireDisplay);
		case 50:
			return Reader.ReadU32(OutEmote.Stat) && Reader.ReadF64(OutEmote.Percent)
				&& Reader.ReadU32(OutEmote.Minimum) && Reader.ReadU32(OutEmote.Maximum)
				&& Reader.ReadI32(OutEmote.WireDisplay);
		case 53: case 54: case 55: case 69:
			return Reader.ReadU32(OutEmote.Stat) && Reader.ReadU32(OutEmote.Amount);
		case 56:
			return Reader.ReadU32(OutEmote.WealthRating) && Reader.ReadU32(OutEmote.TreasureClass)
				&& Reader.ReadI32(OutEmote.TreasureType);
		case 63: case 99: case 100:
			return ReadObjectPosition(Reader, OutEmote.Position.emplace());
		case 76:
			return ReadPackableName(Reader, OutEmote.Message) && ReadCreationProfile(Reader, OutEmote.CreationProfile.emplace());
		case 110:
			return Reader.ReadU32(OutEmote.Stat);
		case 112: case 113:
			return ReadPackableScalar(Reader, OutEmote.LongAmount);
		case 114:
			return ReadPackableName(Reader, OutEmote.Message)
				&& ReadPackableScalar(Reader, OutEmote.LongMinimum) && ReadPackableScalar(Reader, OutEmote.LongMaximum)
				&& Reader.ReadU32(OutEmote.Stat);
		case 115:
			return Reader.ReadU32(OutEmote.Stat) && ReadPackableScalar(Reader, OutEmote.LongAmount);
		case 118:
			return Reader.ReadU32(OutEmote.Stat) && Reader.ReadF64(OutEmote.Percent);
		default:
			return false;
		}
	}

	static bool ReadEmoteSet(FByteReader& Reader, FPlayerDescriptionEmoteSet& OutSet)
	{
		if (!Reader.ReadU32(OutSet.Category) || !Reader.ReadF32(OutSet.Probability))
		{
			return false;
		}
		switch (OutSet.Category)
		{
		case 1: case 6:
			Reader.ReadU32(OutSet.WeenieClassId);
			break;
		case 2:
			Reader.ReadU32(OutSet.VendorType);
			break;
		case 5: case 39:
			Reader.ReadU32(OutSet.Style);
			Reader.ReadU32(OutSet.Substyle);
			break;
		case 12: case 13: case 22: case 23:
		case 27: case 28: case 29: case 30: case 31: case 32:
		case 33: case 34: case 35: case 36: case 37: case 38:
			ReadPackableName(Reader, OutSet.Quest);
			break;
		case 15:
			Reader.ReadF32(OutSet.MinimumHealth);
			Reader.ReadF32(OutSet.MaximumHealth);
			break;
		default:
			break;
		}
		return ReadPackableList(Reader, 12u, ReadEmote, OutSet.Emotes);
	}

	static bool ReadEmoteSets(FByteReader& Reader, std::vector<FPlayerDescriptionEmoteSet>& OutSets)
	{
		return ReadPackableList(Reader, 12u, ReadEmoteSet, OutSets);
	}

	static bool ReadPage(FByteReader& Reader, FPlayerDescriptionPage& OutPage)
	{
		if (!Reader.ReadU32(OutPage.AuthorId)
			|| !ReadPackableName(Reader, OutPage.AuthorName) || !ReadPackableName(Reader, OutPage.AuthorAccount)
			|| !Reader.ReadU32(OutPage.WireFormat))
		{
			return false;
		}
		if (OutPage.WireFormat == 0xffff0002u)
		{
			if (!Reader.ReadU32(OutPage.WireTextIncluded) || !Reader.ReadU32(OutPage.WireIgnoreAuthor))
			{
				return false;
			}
		}
		else if (OutPage.WireFormat >> 16u != 0xffffu)
		{
			OutPage.WireTextIncluded = OutPage.WireFormat;
		}
		return OutPage.WireTextIncluded == 0 || ReadPackableName(Reader, OutPage.Text.emplace());
	}

	static bool ReadPages(FByteReader& Reader, FPlayerDescriptionPages& OutPages)
	{
		return Reader.ReadI32(OutPages.MaximumPages)
			&& Reader.ReadI32(OutPages.MaximumCharacters)
			&& ReadPackableList(Reader, 16u, ReadPage, OutPages.Entries);
	}

	static bool ReadGeneratorProfile(FByteReader& Reader, FPlayerDescriptionGeneratorProfile& OutProfile)
	{
		return Reader.ReadF32(OutProfile.Probability)
			&& Reader.ReadU32(OutProfile.Type)
			&& Reader.ReadF64(OutProfile.Delay)
			&& Reader.ReadI32(OutProfile.InitialCreateCount)
			&& Reader.ReadI32(OutProfile.MaximumCount)
			&& Reader.ReadU32(OutProfile.WhenCreate)
			&& Reader.ReadU32(OutProfile.WhereCreate)
			&& Reader.ReadI32(OutProfile.StackSize)
			&& Reader.ReadU32(OutProfile.PaletteTemplate)
			&& Reader.ReadF32(OutProfile.Shade)
			&& ReadObjectPosition(Reader, OutProfile.Position)
			&& Reader.ReadU32(OutProfile.Slot);
	}

	static bool ReadGeneratorRegistryNode(FByteReader& Reader, FPlayerDescriptionGeneratorRegistryNode& OutNode)
	{
		return Reader.ReadU32(OutNode.WeenieOrTreasureTypeId)
			&& Reader.ReadF64(OutNode.Timestamp)
			&& Reader.ReadI32(OutNode.WireTreasureType)
			&& Reader.ReadU32(OutNode.Slot)
			&& Reader.ReadI32(OutNode.WireCheckpointed)
			&& Reader.ReadI32(OutNode.WireShop)
			&& Reader.ReadI32(OutNode.Amount);
	}

	static bool ReadGeneratorQueueNode(FByteReader& Reader, FPlayerDescriptionGeneratorQueueNode& OutNode)
	{
		return Reader.ReadU32(OutNode.Slot) && Reader.ReadF64(OutNode.ScheduledTime);
	}

	static bool ReadQualities(FByteReader& Reader, FPlayerDescriptionQualities& OutQualities)
	{
		uint32_t& Mask = OutQualities.WireMask;
		return ReadProperties(Reader, OutQualities.Properties)
			&& Reader.ReadU32(Mask)
			&& Reader.ReadU32(OutQualities.DatabaseObjectId)
			&& ((Mask & 0x001u) == 0 || ReadAttributes(Reader, OutQualities.Attributes))
			&& ReadOptionalPackableTable(Reader, Mask, 0x002u, OutQualities.Skills, ReadPlayerSkill, 28u)
			&& ReadOptionalPackableTable(Reader, Mask, 0x004u, OutQualities.Body, ReadBodyPart, 56u)
			&& ReadOptionalPackableTable(Reader, Mask, 0x100u, OutQualities.Spellbook, ReadSpell, 4u)
			&& ((Mask & 0x200u) == 0 || ReadEnchantments(Reader, OutQualities.Enchantments))
			&& ((Mask & 0x008u) == 0 || ReadEventFilter(Reader, OutQualities.EventFilter))
			&& ReadOptionalPackableTable(Reader, Mask, 0x010u, OutQualities.EmoteTable, ReadEmoteSets, 4u)
			&& ((Mask & 0x020u) == 0 || ReadPackableList(Reader, 24u, ReadCreationProfile, OutQualities.CreationProfiles))
			&& ((Mask & 0x040u) == 0 || ReadPages(Reader, OutQualities.Pages.emplace()))
			&& ((Mask & 0x080u) == 0 || ReadPackableList(Reader, 80u, ReadGeneratorProfile, OutQualities.GeneratorTable))
			&& ReadOptionalPackableTable(Reader, Mask, 0x400u, OutQualities.GeneratorRegistry, ReadGeneratorRegistryNode, 32u)
			&& ((Mask & 0x800u) == 0 || ReadPackableList(Reader, 12u, ReadGeneratorQueueNode, OutQualities.GeneratorQueue));
	}

	static bool ReadInventoryItem(FByteReader& Reader, FPlayerDescriptionInventoryItem& OutItem)
	{
		return Reader.ReadU32(OutItem.ObjectId) && Reader.ReadU32(OutItem.ContainerProperties);
	}

	static bool ReadEquipmentItem(FByteReader& Reader, FPlayerDescriptionEquipmentItem& OutItem)
	{
		return Reader.ReadU32(OutItem.ObjectId) && Reader.ReadU32(OutItem.LocationMask) && Reader.ReadU32(OutItem.Priority);
	}

	bool DecodePlayerDescription(const uint8_t* Message, size_t Size, FPlayerDescription& OutMessage)
	{
		FGameEventEnvelope Envelope{};
		FPlayerDescription Description{};
		if (DecodeGameEventEnvelope(Message, Size, Envelope) && Envelope.EventType == PlayerDescriptionEventType)
		{
			// The envelope is 16 bytes, so the payload cursor has the same alignment.
			constexpr size_t EnvelopeSize = 16;
			FByteReader Reader(Message + EnvelopeSize, Size - EnvelopeSize);
			if (ReadQualities(Reader, Description.Qualities)
				&& ReadPlayerOptions(Reader, Description.Options)
				&& ReadPackableList(Reader, 8u, ReadInventoryItem, Description.Inventory)
				&& ReadPackableList(Reader, 12u, ReadEquipmentItem, Description.Equipment))
			{
				Description.ObjectId = Envelope.ObjectId;
				Description.Sequence = Envelope.Sequence;
				OutMessage = std::move(Description);
				return true;
			}
		}
		OutMessage = {};
		return false;
	}
}
