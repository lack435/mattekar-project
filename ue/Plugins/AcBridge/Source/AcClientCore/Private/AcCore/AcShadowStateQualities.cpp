#include "AcCore/AcShadowState.h"
#include "AcShadowStateConstants.h"

#include <algorithm>
#include <limits>
#include <utility>

// FShadowState's quality stamps and private and public quality updates.
namespace AcCore
{
	bool FShadowState::AcceptQualityStamp(uint32_t Id, uint32_t StampKey, uint8_t Timestamp)
	{
		std::map<uint32_t, uint8_t>& Stamps = QualityTimestamps[Id];
		const auto Previous = Stamps.find(StampKey);
		if (Previous != Stamps.end() && !IsCurrentQualityStamp(Timestamp, Previous->second))
		{
			return false;
		}
		Stamps.insert_or_assign(StampKey, Timestamp);
		return true;
	}

	static void ApplyPublicBooleanFlag(FPublicWeenieDesc& Description, uint32_t Key, int32_t Value)
	{
		uint32_t Mask = 0;
		bool bSet = Value != 0;
		switch (Key)
		{
		case 1: Mask = 0x4u; break; // Stuck
		case 3: Mask = 0x1u; bSet = !bSet; break; // Locked clears Openable.
		case 22: Mask = 0x2u; break; // Inscribable
		case 24: Mask = 0x80u; break; // Hidden from UI
		case 25: Mask = 1u << 22; break; // Cell barrier immune
		case 26: Mask = 0x40u; break; // Hidden admin
		default: return;
		}
		if (bSet)
		{
			Description.DescriptionFlags |= Mask;
		}
		else
		{
			Description.DescriptionFlags &= ~Mask;
		}
	}

	static uint32_t GetPlayerKillerFlag(int32_t Status)
	{
		switch (Status)
		{
		case 4: return 0x20u; // Player killer
		case 0x20: return 0x200000u; // Free
		case 0x40: return 0x2000000u; // Player killer lite
		default: return 0;
		}
	}

	// The integers retail copies onto the object's public description, so its icon, tooltip, price and radar dot
	// follow the server (re/wire/quality-deltas.md). The current wield location comes with the item's move instead.
	static void ApplyPublicInteger(FPublicWeenieDesc& Description, uint32_t Key, int32_t Value)
	{
		const uint32_t Word = static_cast<uint32_t>(Value);
		switch (Key)
		{
		case 1: Description.ItemType = Word; break;
		case 4: Description.Priority = Word; break;
		case 6: Description.ItemCapacity = static_cast<int8_t>(Value); break;
		case 7: Description.ContainerCapacity = static_cast<int8_t>(Value); break;
		case 9: Description.ValidLocations = Word; break;
		case 11: Description.MaxStackSize = static_cast<uint16_t>(Value); break;
		case 16: Description.Useability = Word; break;
		case EffectsQuality: Description.Effects = Word; break;
		case 19: Description.Value = Word; break;
		case 50: Description.AmmoType = static_cast<uint16_t>(Value); break;
		case 51: Description.CombatUse = static_cast<uint8_t>(Value); break;
		case 91: Description.MaxStructure = static_cast<uint16_t>(Value); break;
		case StructureQuality:
			if (Value >= 0 && Value <= std::numeric_limits<uint16_t>::max())
			{
				Description.Structure = static_cast<uint16_t>(Value);
			}
			break;
		case 95: Description.RadarBlipColor = static_cast<uint8_t>(Value); break;
		case 133: Description.RadarBehavior = static_cast<uint8_t>(Value); break;
		case 134:
		{
			constexpr uint32_t PlayerKillerFlags = 0x2200020u;
			Description.DescriptionFlags = (Description.DescriptionFlags & ~PlayerKillerFlags) | GetPlayerKillerFlag(Value);
			break;
		}
		case 151: Description.HookType = static_cast<uint16_t>(Value); break;
		case 152: Description.HookItemTypes = Word; break;
		default: break;
		}
	}

	static void ApplyPublicDataId(FPublicWeenieDesc& Description, uint32_t Key, uint32_t Value)
	{
		switch (Key)
		{
		case 8: Description.IconId = Value; break;
		case 44: Description.PhysicsScript = static_cast<uint16_t>(Value); break;
		case 50: Description.IconOverlayId = Value; break;
		case 52: Description.IconUnderlayId = Value; break;
		default: break;
		}
	}

	static void ApplyPublicInstanceId(FPublicWeenieDesc& Description, uint32_t Key, uint32_t Value)
	{
		switch (Key)
		{
		case 26: Description.MonarchId = Value; break;
		case 32: Description.HouseOwnerId = Value; break;
		case 44: Description.PetOwnerId = Value; break;
		default: break;
		}
	}

	void FShadowState::ApplyQualityDelta(const FQualityDelta& Delta, FInboundMessageType Source)
	{
		const uint32_t Id = Delta.ObjectId.value_or(PlayerId);
		const bool bPlayer = Id != 0 && Id == PlayerId && Qualities.has_value();
		const auto Object = Objects.find(Id);
		if (Id == 0 || (!bPlayer && Object == Objects.end()))
		{
			return;
		}
		// The retail stat type keys each stamp group (Int 1, Float 2, Position 3, String 5, DataID 6, InstanceID 7,
		// Bool 13, Int64 14), and a removal shares its kind's stamps.
		EPrivateQualityType Type = EPrivateQualityType::None;
		uint32_t StampGroup = 0;
		switch (GetQualityKind(Delta.Type))
		{
		case EQualityKind::Integer: Type = EPrivateQualityType::Integer; StampGroup = IntegerStamp; break;
		case EQualityKind::LongInteger: Type = EPrivateQualityType::LongInteger; StampGroup = LongIntegerStamp; break;
		case EQualityKind::Boolean: Type = EPrivateQualityType::Boolean; StampGroup = BooleanStamp; break;
		case EQualityKind::Float: Type = EPrivateQualityType::Float; StampGroup = FloatStamp; break;
		case EQualityKind::String: Type = EPrivateQualityType::String; StampGroup = StringStamp; break;
		case EQualityKind::DataId: Type = EPrivateQualityType::DataId; StampGroup = DataIdStamp; break;
		case EQualityKind::InstanceId: Type = EPrivateQualityType::InstanceId; StampGroup = InstanceIdStamp; break;
		case EQualityKind::Position: Type = EPrivateQualityType::Position; StampGroup = PositionStamp; break;
		default: return;
		}
		if (!AcceptQualityStamp(Id, StampGroup | Delta.Key, Delta.Timestamp))
		{
			return;
		}

		FPlayerDescriptionProperties& Properties = bPlayer ? Qualities->Properties : ObjectQualityDeltas[Id];
		if (bPlayer)
		{
			QualityChanges.insert_or_assign({Type, Delta.Key}, std::make_pair(Delta.Timestamp, Source));
		}

		if (IsQualityRemoval(Delta.Type))
		{
			// #5817: the removal events (retail's RemoveXEvent handlers) erase the key.
			switch (Type)
			{
			case EPrivateQualityType::Integer:
				Properties.Integers.Entries.erase(Delta.Key);
				if (Delta.Key == StackSizeQuality)
				{
					// SetIntegerQuality caches the stack size on the item; its consumers fall back to the description.
					if (const auto Item = Items.find(Id); Item != Items.end())
					{
						Item->second.StackSize.reset();
						Item->second.StackSource = Source;
					}
				}
				break;
			case EPrivateQualityType::LongInteger: Properties.LongIntegers.Entries.erase(Delta.Key); break;
			case EPrivateQualityType::Boolean:
				Properties.WireBooleans.Entries.erase(Delta.Key);
				if (Object != Objects.end())
				{
					ApplyPublicBooleanFlag(Object->second.Description.Weenie, Delta.Key, 0);
				}
				break;
			case EPrivateQualityType::Float: Properties.Floats.Entries.erase(Delta.Key); break;
			case EPrivateQualityType::String: Properties.Strings.Entries.erase(Delta.Key); break;
			case EPrivateQualityType::DataId: Properties.DataIds.Entries.erase(Delta.Key); break;
			case EPrivateQualityType::InstanceId: Properties.InstanceIds.Entries.erase(Delta.Key); break;
			case EPrivateQualityType::Position: Properties.Positions.Entries.erase(Delta.Key); break;
			default: break;
			}
			return;
		}

		switch (Type)
		{
		case EPrivateQualityType::Integer:
			SetIntegerQuality(Properties, Id, Delta.Key, std::get<int32_t>(Delta.Value), Source);
			break;
		case EPrivateQualityType::LongInteger:
			Properties.LongIntegers.Entries.insert_or_assign(Delta.Key, std::get<int64_t>(Delta.Value));
			break;
		case EPrivateQualityType::Boolean:
		{
			const int32_t Value = std::get<int32_t>(Delta.Value);
			Properties.WireBooleans.Entries.insert_or_assign(Delta.Key, Value);
			if (Object != Objects.end())
			{
				ApplyPublicBooleanFlag(Object->second.Description.Weenie, Delta.Key, Value);
			}
			break;
		}
		case EPrivateQualityType::Float:
			Properties.Floats.Entries.insert_or_assign(Delta.Key, std::get<double>(Delta.Value));
			break;
		case EPrivateQualityType::String:
			Properties.Strings.Entries.insert_or_assign(Delta.Key, std::get<FPackedName>(Delta.Value));
			break;
		case EPrivateQualityType::DataId:
			Properties.DataIds.Entries.insert_or_assign(Delta.Key, std::get<uint32_t>(Delta.Value));
			if (Object != Objects.end())
			{
				ApplyPublicDataId(Object->second.Description.Weenie, Delta.Key, std::get<uint32_t>(Delta.Value));
			}
			break;
		case EPrivateQualityType::InstanceId:
		{
			const uint32_t Value = std::get<uint32_t>(Delta.Value);
			Properties.InstanceIds.Entries.insert_or_assign(Delta.Key, Value);
			if (Object != Objects.end())
			{
				ApplyPublicInstanceId(Object->second.Description.Weenie, Delta.Key, Value);
			}
			if (Delta.Key == ContainerInstanceId && Value != 0 && Value != Id)
			{
				if (Object != Objects.end())
				{
					Object->second.Description.Weenie.ContainerId = Value;
					Object->second.Description.Weenie.WielderId = 0;
				}
				const auto Item = Items.find(Id);
				if (Item == Items.end() || Item->second.ParentId != Value || Item->second.bWielded)
				{
					Place(Id, Value, false, 0, Source);
				}
			}
			break;
		}
		case EPrivateQualityType::Position:
			Properties.Positions.Entries.insert_or_assign(Delta.Key, std::get<FObjectPosition>(Delta.Value));
			break;
		default:
			break;
		}
	}

	void FShadowState::SetItemStackSize(uint32_t Id, uint32_t Size, FInboundMessageType Source)
	{
		FShadowItem& Item = Items[Id];
		if (const auto Object = Objects.find(Id); Object != Objects.end())
		{
			// #9655: a new count comes without a burden, and retail keeps the old one. A stack weighs its units.
			FPublicWeenieDesc& Description = Object->second.Description.Weenie;
			if (const uint32_t OldSize = Item.StackSize.value_or(Description.StackSize))
			{
				const uint64_t Burden = (uint64_t{Description.Burden} * Size + OldSize / 2) / OldSize;
				Description.Burden = static_cast<uint16_t>((std::min)(Burden, uint64_t{UINT16_MAX}));
			}
		}
		Item.StackSize = Size;
		Item.StackSource = Source;
	}

	void FShadowState::SetIntegerQuality(FPlayerDescriptionProperties& Properties, uint32_t Id, uint32_t Key,
		int32_t Value, FInboundMessageType Source)
	{
		Properties.Integers.Entries.insert_or_assign(Key, Value);
		if (Key == StackSizeQuality)
		{
			SetItemStackSize(Id, static_cast<uint32_t>(Value), Source);
		}
		else if (const auto Object = Objects.find(Id); Object != Objects.end())
		{
			ApplyPublicInteger(Object->second.Description.Weenie, Key, Value);
		}
	}

	void FShadowState::ApplyQuality(const FPrivateQualityUpdate& Update, FInboundMessageType Source)
	{
		// Retail keeps these stats only for an object whose qualities it has: the player.
		if (!Qualities || Update.ObjectId.value_or(PlayerId) != PlayerId)
		{
			return;
		}
		using Type = EPrivateQualityType;
		Type RecordType = Update.Type;
		switch (RecordType)
		{
		case Type::SkillLevel:
		case Type::SkillClass:
			RecordType = Type::Skill;
			break;
		case Type::AttributeLevel:
			RecordType = Type::Attribute;
			break;
		case Type::VitalLevel:
			RecordType = Type::Vital;
			break;
		default:
			break;
		}
		const uint32_t Key = Update.Key;
		const auto Record = std::make_pair(RecordType, Key);
		if (RecordType == Type::Integer || RecordType == Type::LongInteger || RecordType == Type::Boolean)
		{
			// The public deltas for the player share these stamp groups (ApplyQualityDelta).
			const uint32_t StampGroup = RecordType == Type::Integer ? IntegerStamp
				: RecordType == Type::LongInteger ? LongIntegerStamp : BooleanStamp;
			if (!AcceptQualityStamp(PlayerId, StampGroup | Key, Update.Timestamp))
			{
				return;
			}
		}
		else if (const auto Found = QualityChanges.find(Record);
			Found != QualityChanges.end() && !IsCurrentQualityStamp(Update.Timestamp, Found->second.first))
		{
			return;
		}
		QualityChanges.insert_or_assign(Record, std::make_pair(Update.Timestamp, Source));
		FPlayerDescriptionAttributes& Attributes = Qualities->Attributes;
		switch (Update.Type)
		{
		case Type::Integer:
			SetIntegerQuality(Qualities->Properties, PlayerId, Key, std::get<int32_t>(Update.Value), Source);
			break;
		case Type::LongInteger:
			Qualities->Properties.LongIntegers.Entries.insert_or_assign(Key, std::get<int64_t>(Update.Value));
			break;
		case Type::Boolean:
		{
			// #5779: PrivateUpdateBool, such as the AFK quality (110) the server sets for @afk.
			const int32_t Value = std::get<int32_t>(Update.Value);
			Qualities->Properties.WireBooleans.Entries.insert_or_assign(Key, Value);
			if (const auto Player = Objects.find(PlayerId); Player != Objects.end())
			{
				ApplyPublicBooleanFlag(Player->second.Description.Weenie, Key, Value);
			}
			break;
		}
		case Type::Skill:
			Qualities->Skills.Entries.insert_or_assign(Key, std::get<FPlayerDescriptionSkill>(Update.Value));
			break;
		case Type::SkillLevel:
		{
			// CACQualities::SetSkillLevel sets the initial level and leaves the invested ranks. A record
			// whose version word is zero holds its start as experience, so that moves to the experience first.
			FPlayerDescriptionSkill& Skill = Qualities->Skills.Entries[Key];
			if (!Skill.WireVersion)
			{
				Skill.WireExperienceSpent += std::min(Skill.WireInitialLevel,
					std::numeric_limits<uint32_t>::max() - Skill.WireExperienceSpent);
				Skill.WireVersion = 1;
			}
			Skill.WireInitialLevel = std::get<uint32_t>(Update.Value);
			break;
		}
		case Type::SkillClass:
			Qualities->Skills.Entries[Key].AdvancementClass = std::get<uint32_t>(Update.Value);
			break;
		case Type::Attribute:
		case Type::AttributeLevel:
			if (Key >= 1 && Key <= Attributes.Attributes.size())
			{
				FPlayerDescriptionAttribute& Attribute = Attributes.Attributes[Key - 1];
				if (Update.Type == Type::Attribute)
				{
					Attribute = std::get<FPlayerDescriptionAttribute>(Update.Value);
				}
				else
				{
					// AttributeCache::SetAttribute sets the initial level, adding a missing attribute.
					Attribute.InitialLevel = std::get<uint32_t>(Update.Value);
				}
				Attributes.WireMask |= 1u << (Key - 1);
			}
			break;
		case Type::Vital:
		case Type::VitalLevel:
			if (Key >= 1 && Key <= 6)
			{
				const uint32_t Index = (Key - 1) / 2;
				FPlayerDescriptionVital& Vital = Attributes.Vitals[Index];
				if (Update.Type == Type::Vital)
				{
					const FPlayerDescriptionVital& Next = std::get<FPlayerDescriptionVital>(Update.Value);
					if (Key % 2 == 0) { Vital.CurrentValue = Next.CurrentValue; }
					else { Vital = Next; }
					Attributes.WireMask |= 1u << (Index + Attributes.Attributes.size());
				}
				else if (Key % 2 == 0) { Vital.CurrentValue = std::get<uint32_t>(Update.Value); }
				else { Vital.Attribute.InitialLevel = std::get<uint32_t>(Update.Value); }
			}
			break;
		default:
			break;
		}
	}
}
