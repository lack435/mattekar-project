#include "AcCore/AcQualityDeltas.h"

#include "AcCore/AcByteReader.h"
#include "AcPackableTableReader.h"

#include <utility>

namespace AcCore
{
	EQualityKind GetQualityKind(EQualityDeltaType Type)
	{
		using T = EQualityDeltaType;
		switch (Type)
		{
		case T::PublicInteger: case T::PrivateRemoveInteger: case T::PublicRemoveInteger:
			return EQualityKind::Integer;
		case T::PublicLongInteger: case T::PrivateRemoveLongInteger: case T::PublicRemoveLongInteger:
			return EQualityKind::LongInteger;
		case T::PublicBoolean: case T::PrivateRemoveBoolean: case T::PublicRemoveBoolean:
			return EQualityKind::Boolean;
		case T::PrivateFloat: case T::PublicFloat: case T::PrivateRemoveFloat: case T::PublicRemoveFloat:
			return EQualityKind::Float;
		case T::PrivateString: case T::PublicString: case T::PrivateRemoveString: case T::PublicRemoveString:
			return EQualityKind::String;
		case T::PrivateDataId: case T::PublicDataId: case T::PrivateRemoveDataId: case T::PublicRemoveDataId:
			return EQualityKind::DataId;
		case T::PrivateInstanceId: case T::PublicInstanceId: case T::PrivateRemoveInstanceId: case T::PublicRemoveInstanceId:
			return EQualityKind::InstanceId;
		case T::PrivatePosition: case T::PublicPosition: case T::PrivateRemovePosition: case T::PublicRemovePosition:
			return EQualityKind::Position;
		default:
			return EQualityKind::None;
		}
	}

	bool IsQualityRemoval(EQualityDeltaType Type)
	{
		const uint32_t Opcode = static_cast<uint32_t>(Type);
		return (Opcode >= 0x01D1u && Opcode <= 0x01DEu) || Opcode == 0x02B8u || Opcode == 0x02B9u;
	}

	bool IsPublicQualityDelta(EQualityDeltaType Type)
	{
		using T = EQualityDeltaType;
		switch (Type)
		{
		case T::PublicInteger: case T::PublicLongInteger: case T::PublicBoolean: case T::PublicFloat:
		case T::PublicString: case T::PublicDataId: case T::PublicInstanceId: case T::PublicPosition:
		case T::PublicRemoveInteger: case T::PublicRemoveLongInteger: case T::PublicRemoveBoolean:
		case T::PublicRemoveFloat: case T::PublicRemoveString: case T::PublicRemoveDataId:
		case T::PublicRemoveInstanceId: case T::PublicRemovePosition:
			return true;
		default:
			return false;
		}
	}

	bool DecodeQualityDelta(const uint8_t* Message, size_t Size, FQualityDelta& OutDelta)
	{
		OutDelta = {};
		FByteReader Reader(Message, Size);
		uint32_t Opcode = 0;
		FQualityDelta Delta{};
		Reader.ReadU32(Opcode);
		if (Opcode == GameEventMessageType)
		{
			FGameEventEnvelope& Envelope = Delta.Envelope.emplace();
			Reader.ReadU32(Envelope.ObjectId);
			Reader.ReadU32(Envelope.Sequence);
			Reader.ReadU32(Envelope.EventType);
			Opcode = Envelope.EventType;
		}
		if (!Reader.ReadU8(Delta.Timestamp))
		{
			return false;
		}
		Delta.Type = static_cast<EQualityDeltaType>(Opcode);
		const EQualityKind Kind = GetQualityKind(Delta.Type);
		if (Kind == EQualityKind::None)
		{
			return false;
		}
		if (IsPublicQualityDelta(Delta.Type))
		{
			Reader.ReadU32(Delta.ObjectId.emplace());
		}
		Reader.ReadU32(Delta.Key);
		if (!IsQualityRemoval(Delta.Type))
		{
			switch (Kind)
			{
			case EQualityKind::Integer:
			case EQualityKind::Boolean:
				Reader.ReadI32(Delta.Value.emplace<int32_t>());
				break;
			case EQualityKind::LongInteger:
				Reader.ReadI64(Delta.Value.emplace<int64_t>());
				break;
			case EQualityKind::Float:
				Reader.ReadF64(Delta.Value.emplace<double>());
				break;
			case EQualityKind::String:
				if (!Reader.AlignToFour() || !ReadPackableName(Reader, Delta.Value.emplace<FPackedName>()))
				{
					return false;
				}
				break;
			case EQualityKind::DataId:
			case EQualityKind::InstanceId:
				Reader.ReadU32(Delta.Value.emplace<uint32_t>());
				break;
			case EQualityKind::Position:
				ReadObjectPosition(Reader, Delta.Value.emplace<FObjectPosition>());
				break;
			default:
				return false;
			}
		}
		if (Reader.HasFailed())
		{
			return false;
		}
		OutDelta = std::move(Delta);
		return true;
	}

	bool IsCurrentQualityStamp(uint8_t Candidate, uint8_t Previous)
	{
		const int32_t Difference = static_cast<int32_t>(Candidate) - static_cast<int32_t>(Previous);
		return (Difference >= 0 && Difference < 128) || Difference <= -128;
	}
}
