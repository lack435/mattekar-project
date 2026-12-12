#include "AcCore/AcShadowState.h"
#include "AcShadowStateConstants.h"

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
			break;
		case EPrivateQualityType::InstanceId:
		{
			const uint32_t Value = std::get<uint32_t>(Delta.Value);
			Properties.InstanceIds.Entries.insert_or_assign(Delta.Key, Value);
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

	void FShadowState::SetIntegerQuality(FPlayerDescriptionProperties& Properties, uint32_t Id, uint32_t Key,
		int32_t Value, FInboundMessageType Source)
	{
		Properties.Integers.Entries.insert_or_assign(Key, Value);
		if (Key == StackSizeQuality)
		{
			FShadowItem& Item = Items[Id];
			Item.StackSize = static_cast<uint32_t>(Value);
			Item.StackSource = Source;
		}
		else if (Key == EffectsQuality)
		{
			if (const auto Object = Objects.find(Id); Object != Objects.end())
			{
				Object->second.Description.Weenie.Effects = static_cast<uint32_t>(Value);
			}
		}
		else if (Key == StructureQuality && Value >= 0 && Value <= std::numeric_limits<uint16_t>::max())
		{
			if (const auto Object = Objects.find(Id); Object != Objects.end())
			{
				Object->second.Description.Weenie.Structure = static_cast<uint16_t>(Value);
			}
		}
	}

	void FShadowState::ApplyQuality(const FPrivateQualityUpdate& Update, FInboundMessageType Source)
	{
		if (!Qualities)
		{
			return;
		}
		using Type = EPrivateQualityType;
		Type RecordType = Update.Type;
		switch (RecordType)
		{
		case Type::SkillRanks:
		case Type::SkillClass:
			RecordType = Type::Skill;
			break;
		case Type::AttributeRanks:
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
		case Type::SkillRanks:
			Qualities->Skills.Entries[Key].WireRanks = static_cast<uint16_t>(std::get<uint32_t>(Update.Value));
			break;
		case Type::SkillClass:
			Qualities->Skills.Entries[Key].AdvancementClass = std::get<uint32_t>(Update.Value);
			break;
		case Type::Attribute:
		case Type::AttributeRanks:
			if (Key >= 1 && Key <= Attributes.Attributes.size())
			{
				FPlayerDescriptionAttribute& Attribute = Attributes.Attributes[Key - 1];
				if (Update.Type == Type::Attribute)
				{
					Attribute = std::get<FPlayerDescriptionAttribute>(Update.Value);
					Attributes.WireMask |= 1u << (Key - 1);
				}
				else
				{
					Attribute.Ranks = std::get<uint32_t>(Update.Value);
				}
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
