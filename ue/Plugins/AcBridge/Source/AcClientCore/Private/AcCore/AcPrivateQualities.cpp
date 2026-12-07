#include "AcCore/AcPrivateQualities.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcGameEnvelopes.h"
#include "AcCore/AcQualityMessages.h"
#include "AcPlayerAttributeReader.h"

namespace AcCore
{
	bool DecodePrivateQualityUpdate(const uint8_t* Bytes, size_t Size, FPrivateQualityUpdate& OutUpdate)
	{
		OutUpdate = {};
		uint32_t Opcode = 0;
		if (!ReadMessageType(Bytes, Size, Opcode))
		{
			return false;
		}
		size_t Offset = 4;
		if (Opcode == GameEventMessageType)
		{
			FGameEventEnvelope Envelope{};
			if (!DecodeGameEventEnvelope(Bytes, Size, Envelope))
			{
				return false;
			}
			Opcode = Envelope.EventType;
			Offset = 16;
		}

		FPrivateQualityUpdate Update{};
		Update.Type = static_cast<EPrivateQualityType>(Opcode);
		if (Update.Type == EPrivateQualityType::Integer)
		{
			FPrivateUpdateInt Integer{};
			if (!DecodePrivateUpdateInt(Bytes, Size, Integer))
			{
				return false;
			}
			OutUpdate = {Update.Type, Integer.UpdateSequence, Integer.QualityKey, Integer.Value};
			return true;
		}
		FByteReader Reader(Bytes + Offset, Size - Offset);
		if (!Reader.ReadU8(Update.Timestamp) || !Reader.ReadU32(Update.Key))
		{
			return false;
		}
		switch (Update.Type)
		{
		case EPrivateQualityType::LongInteger:
			Reader.ReadI64(Update.Value.emplace<int64_t>());
			break;
		case EPrivateQualityType::Boolean:
			Reader.ReadI32(Update.Value.emplace<int32_t>());
			break;
		case EPrivateQualityType::Skill:
			ReadPlayerSkill(Reader, Update.Value.emplace<FPlayerDescriptionSkill>());
			break;
		case EPrivateQualityType::Attribute:
			ReadPlayerAttribute(Reader, Update.Value.emplace<FPlayerDescriptionAttribute>());
			break;
		case EPrivateQualityType::Vital:
			ReadPlayerVital(Reader, Update.Value.emplace<FPlayerDescriptionVital>());
			break;
		case EPrivateQualityType::SkillRanks:
		case EPrivateQualityType::SkillClass:
		case EPrivateQualityType::AttributeRanks:
		case EPrivateQualityType::VitalLevel:
			Reader.ReadU32(Update.Value.emplace<uint32_t>());
			break;
		default:
			return false;
		}
		if (Reader.HasFailed())
		{
			return false;
		}
		OutUpdate = Update;
		return true;
	}
}
