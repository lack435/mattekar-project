// Engine-free (ADR 0059 section 2). Implements re/wire/motion-messages.md.
#include "AcCore/AcMotionMessages.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcGameEnvelopes.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <utility>

namespace AcCore
{
	static constexpr uint16_t StickyTargetFlag = 0x0100u;
	static constexpr uint16_t StandingLongJumpFlag = 0x0200u;
	static constexpr uint16_t ActionStampMask = 0x7FFFu;
	static constexpr uint16_t AutonomousActionFlag = 0x8000u;
	static constexpr uint32_t ActionCountMask = 0x1Fu;
	static constexpr uint32_t RawActionCountShift = 11u;
	static constexpr uint32_t InterpretedActionCountShift = 7u;
	static constexpr uint8_t ContactFlag = 0x01u;
	static constexpr uint8_t LongJumpModeFlag = 0x02u;
	static constexpr size_t GameActionHeaderSize = 3u * sizeof(uint32_t);

	uint32_t ExpandMotionCommand(uint16_t Index)
	{
		struct FCommandRange
		{
			uint16_t LastIndex;
			uint8_t Prefix;
		};
		// Consecutive indices share the category and attribute byte. See animation-playback-phase.md.
		static constexpr FCommandRange Ranges[] = {
			{0x000, 0x80}, {0x002, 0x85}, {0x003, 0x41}, {0x004, 0x40},
			{0x006, 0x45}, {0x007, 0x44}, {0x00C, 0x40}, {0x010, 0x65},
			{0x011, 0x40}, {0x014, 0x41}, {0x039, 0x40}, {0x03A, 0x20},
			{0x03B, 0x25}, {0x049, 0x80}, {0x04B, 0x10}, {0x04C, 0x13},
			{0x078, 0x10}, {0x09A, 0x13}, {0x09B, 0x12}, {0x0A1, 0x10},
			{0x0A2, 0x08}, {0x0A8, 0x09}, {0x0A9, 0x08}, {0x0B1, 0x09},
			{0x0B4, 0x0D}, {0x0B7, 0x08}, {0x0B9, 0x09}, {0x0BF, 0x0D},
			{0x0C0, 0x09}, {0x0C1, 0x0C}, {0x0C4, 0x09}, {0x0C5, 0x0D},
			{0x0C9, 0x09}, {0x0CC, 0x13}, {0x0D2, 0x10}, {0x0D3, 0x40},
			{0x0D4, 0x12}, {0x0DE, 0x09}, {0x0DF, 0x12}, {0x0E1, 0x40},
			{0x0E3, 0x10}, {0x0E6, 0x40}, {0x0E7, 0x09}, {0x0E9, 0x80},
			{0x0F8, 0x43}, {0x0F9, 0x42}, {0x0FD, 0x43}, {0x10D, 0x09},
			{0x111, 0x10}, {0x117, 0x09}, {0x118, 0x43}, {0x119, 0x13},
			{0x11C, 0x43}, {0x11D, 0x09}, {0x134, 0x10}, {0x135, 0x13},
			{0x139, 0x40}, {0x13A, 0x10}, {0x13C, 0x80}, {0x149, 0x43},
			{0x152, 0x13}, {0x153, 0x10}, {0x164, 0x09}, {0x167, 0x10},
			{0x170, 0x09}, {0x19B, 0x10},
		};
		const FCommandRange* Found = std::lower_bound(std::begin(Ranges), std::end(Ranges), Index,
			[](const FCommandRange& Range, uint16_t Value) { return Range.LastIndex < Value; });
		return Found == std::end(Ranges) ? 0u : (static_cast<uint32_t>(Found->Prefix) << 24) | Index;
	}

	static void ReadMotionVector(FByteReader& Reader, FVector3& OutVector)
	{
		Reader.ReadF32(OutVector.X);
		Reader.ReadF32(OutVector.Y);
		Reader.ReadF32(OutVector.Z);
	}

	bool ReadObjectPosition(FByteReader& Reader, FObjectPosition& OutPosition)
	{
		Reader.ReadU32(OutPosition.CellId);
		ReadMotionVector(Reader, OutPosition.Origin);
		Reader.ReadF32(OutPosition.Rotation.W);
		Reader.ReadF32(OutPosition.Rotation.X);
		Reader.ReadF32(OutPosition.Rotation.Y);
		Reader.ReadF32(OutPosition.Rotation.Z);
		if (Reader.HasFailed())
		{
			OutPosition = FObjectPosition{};
			return false;
		}
		return true;
	}

	static void ReadMotionField(FByteReader& Reader, uint32_t Flags, uint32_t Bit, uint32_t& OutValue)
	{
		if ((Flags & Bit) != 0u)
		{
			Reader.ReadU32(OutValue);
		}
	}

	static void ReadMotionField(FByteReader& Reader, uint32_t Flags, uint32_t Bit, uint16_t& OutValue)
	{
		if ((Flags & Bit) != 0u)
		{
			Reader.ReadU16(OutValue);
		}
	}

	static void ReadMotionField(FByteReader& Reader, uint32_t Flags, uint32_t Bit, float& OutValue)
	{
		if ((Flags & Bit) != 0u)
		{
			Reader.ReadF32(OutValue);
		}
	}

	static bool ReadMotionActions(FByteReader& Reader, uint32_t Count, std::vector<FMotionAction>& OutActions)
	{
		constexpr size_t ActionSize = 2u * sizeof(uint16_t) + sizeof(float);
		if (Reader.HasFailed() || Count > Reader.GetRemaining() / ActionSize)
		{
			return false;
		}
		OutActions.resize(Count);
		for (FMotionAction& Action : OutActions)
		{
			uint16_t StampAndFlags = 0;
			Reader.ReadU16(Action.CommandIndex);
			Reader.ReadU16(StampAndFlags);
			Reader.ReadF32(Action.Speed);
			Action.Stamp = StampAndFlags & ActionStampMask;
			Action.bAutonomous = (StampAndFlags & AutonomousActionFlag) != 0u;
		}
		return true;
	}

	static bool ReadInterpretedMotionState(FByteReader& Reader, uint16_t TypeAndFlags,
		FInterpretedMotionState& OutState)
	{
		Reader.ReadU32(OutState.WireFlags);
		const uint32_t Flags = OutState.WireFlags;
		ReadMotionField(Reader, Flags, 0x01u, OutState.StyleIndex);
		ReadMotionField(Reader, Flags, 0x02u, OutState.ForwardCommandIndex);
		ReadMotionField(Reader, Flags, 0x08u, OutState.SidestepCommandIndex);
		ReadMotionField(Reader, Flags, 0x20u, OutState.TurnCommandIndex);
		ReadMotionField(Reader, Flags, 0x04u, OutState.ForwardSpeed);
		ReadMotionField(Reader, Flags, 0x10u, OutState.SidestepSpeed);
		ReadMotionField(Reader, Flags, 0x40u, OutState.TurnSpeed);
		const uint32_t Count = (Flags >> InterpretedActionCountShift) & ActionCountMask;
		if (!ReadMotionActions(Reader, Count, OutState.Actions) || !Reader.AlignToFour())
		{
			return false;
		}

		OutState.bStandingLongJump = (TypeAndFlags & StandingLongJumpFlag) != 0u;
		if ((TypeAndFlags & StickyTargetFlag) != 0u)
		{
			return Reader.ReadU32(OutState.StickyTargetId.emplace());
		}
		return true;
	}

	static bool ReadMoveToMotion(FByteReader& Reader, bool bHasTarget, FMoveToMotion& OutMotion)
	{
		if (bHasTarget)
		{
			Reader.ReadU32(OutMotion.TargetObjectId.emplace());
		}
		Reader.ReadU32(OutMotion.CellId);
		ReadMotionVector(Reader, OutMotion.Origin);
		Reader.ReadU32(OutMotion.Flags);
		Reader.ReadF32(OutMotion.DistanceToObject);
		Reader.ReadF32(OutMotion.MinimumDistance);
		Reader.ReadF32(OutMotion.FailDistance);
		Reader.ReadF32(OutMotion.Speed);
		Reader.ReadF32(OutMotion.WalkRunThreshold);
		Reader.ReadF32(OutMotion.DesiredHeading);
		return Reader.ReadF32(OutMotion.RunRate);
	}

	static bool ReadTurnToMotion(FByteReader& Reader, bool bHasTarget, FTurnToMotion& OutMotion)
	{
		if (bHasTarget)
		{
			FTurnToObjectTarget& Target = OutMotion.Target.emplace();
			Reader.ReadU32(Target.ObjectId);
			Reader.ReadF32(Target.FallbackHeading);
		}
		Reader.ReadU32(OutMotion.Flags);
		Reader.ReadF32(OutMotion.Speed);
		return Reader.ReadF32(OutMotion.DesiredHeading);
	}

	bool ReadMovementData(FByteReader& Reader, FMovementData& OutMovement)
	{
		OutMovement = FMovementData{};
		FMovementData Movement{};
		if (!Reader.ReadU16(Movement.WireTypeAndFlags) || !Reader.ReadU16(Movement.StyleIndex))
		{
			return false;
		}

		const uint16_t Type = Movement.WireTypeAndFlags & 0xFFu;
		bool bDecoded = false;
		switch (Type)
		{
		case 0:
			bDecoded = ReadInterpretedMotionState(Reader, Movement.WireTypeAndFlags,
				std::get<FInterpretedMotionState>(Movement.Motion));
			break;
		case 6:
		case 7:
			bDecoded = ReadMoveToMotion(Reader, Type == 6, Movement.Motion.emplace<FMoveToMotion>());
			break;
		case 8:
		case 9:
			bDecoded = ReadTurnToMotion(Reader, Type == 8, Movement.Motion.emplace<FTurnToMotion>());
			break;
		default:
			return false;
		}
		if (bDecoded)
		{
			OutMovement = std::move(Movement);
		}
		return bDecoded;
	}

	static bool ReadMovementUpdate(FByteReader& Reader, FMovementUpdate& OutUpdate)
	{
		Reader.ReadU16(OutUpdate.MovementTimestamp);
		Reader.ReadU16(OutUpdate.ServerControlTimestamp);
		Reader.ReadU8(OutUpdate.AutonomousMovement);
		return Reader.AlignToFour() && ReadMovementData(Reader, OutUpdate.Movement);
	}

	bool DecodeUpdateMotion(const uint8_t* Message, size_t Size, FUpdateMotion& OutMessage)
	{
		FByteReader Reader(Message, Size);
		uint32_t Type = 0;
		if (!Reader.ReadU32(Type) || Type != UpdateMotionMessageType ||
			!Reader.ReadU32(OutMessage.ObjectId) || !Reader.ReadU16(OutMessage.InstanceTimestamp) ||
			!ReadMovementUpdate(Reader, OutMessage.Update))
		{
			OutMessage = FUpdateMotion{};
			return false;
		}
		return true;
	}

	bool DecodeUpdatePositionAndMovement(const uint8_t* Message, size_t Size, FUpdatePositionAndMovement& OutMessage)
	{
		FByteReader Reader(Message, Size);
		uint32_t Type = 0;
		if (!Reader.ReadU32(Type) || Type != UpdatePositionAndMovementMessageType ||
			!Reader.ReadU32(OutMessage.ObjectId) || !ReadPositionPack(Reader, OutMessage.Position) ||
			!ReadMovementUpdate(Reader, OutMessage.Update))
		{
			OutMessage = FUpdatePositionAndMovement{};
			return false;
		}
		return true;
	}

	// The read and write paths share the order, presence bits, and default values.
	template <typename StateType, typename VisitType>
	static void VisitRawMotionFields(StateType& State, const VisitType& Visit)
	{
		const FRawMotionState Defaults{};
		Visit(0x001u, State.CurrentHoldKey, Defaults.CurrentHoldKey);
		Visit(0x002u, State.Style, Defaults.Style);
		Visit(0x004u, State.ForwardCommand, Defaults.ForwardCommand);
		Visit(0x008u, State.ForwardHoldKey, Defaults.ForwardHoldKey);
		Visit(0x010u, State.ForwardSpeed, Defaults.ForwardSpeed);
		Visit(0x020u, State.SidestepCommand, Defaults.SidestepCommand);
		Visit(0x040u, State.SidestepHoldKey, Defaults.SidestepHoldKey);
		Visit(0x080u, State.SidestepSpeed, Defaults.SidestepSpeed);
		Visit(0x100u, State.TurnCommand, Defaults.TurnCommand);
		Visit(0x200u, State.TurnHoldKey, Defaults.TurnHoldKey);
		Visit(0x400u, State.TurnSpeed, Defaults.TurnSpeed);
	}

	static bool ReadRawMotionState(FByteReader& Reader, FRawMotionState& OutState)
	{
		OutState = FRawMotionState{};
		Reader.ReadU32(OutState.WireFlags);
		const uint32_t Flags = OutState.WireFlags;
		VisitRawMotionFields(OutState, [&Reader, Flags](uint32_t Bit, auto& OutValue, const auto&)
		{
			ReadMotionField(Reader, Flags, Bit, OutValue);
		});
		return ReadMotionActions(Reader, (Flags >> RawActionCountShift) & ActionCountMask, OutState.Actions);
	}

	static void ReadMotionTimestamps(FByteReader& Reader, FMotionTimestamps& OutTimestamps)
	{
		Reader.ReadU16(OutTimestamps.Instance);
		Reader.ReadU16(OutTimestamps.ServerControl);
		Reader.ReadU16(OutTimestamps.Teleport);
		Reader.ReadU16(OutTimestamps.ForcePosition);
	}

	static std::optional<FByteReader> ReadMotionActionPayload(const uint8_t* Message, size_t Size,
		uint32_t ExpectedActionType, uint32_t& OutSequence)
	{
		FGameActionEnvelope Envelope{};
		if (!DecodeGameActionEnvelope(Message, Size, Envelope) || Envelope.ActionType != ExpectedActionType)
		{
			return std::nullopt;
		}
		OutSequence = Envelope.Sequence;
		return FByteReader(Message + GameActionHeaderSize, Size - GameActionHeaderSize);
	}

	bool DecodeMoveToState(const uint8_t* Message, size_t Size, FMoveToState& OutMessage)
	{
		std::optional<FByteReader> Reader = ReadMotionActionPayload(Message, Size, MoveToStateActionType,
			OutMessage.Sequence);
		if (!Reader || !ReadRawMotionState(*Reader, OutMessage.State) || !ReadObjectPosition(*Reader, OutMessage.Position))
		{
			OutMessage = FMoveToState{};
			return false;
		}
		ReadMotionTimestamps(*Reader, OutMessage.Timestamps);
		Reader->ReadU8(OutMessage.WireFlags);
		if (!Reader->AlignToFour())
		{
			OutMessage = FMoveToState{};
			return false;
		}
		OutMessage.bHasContact = (OutMessage.WireFlags & ContactFlag) != 0u;
		OutMessage.bLongJumpMode = (OutMessage.WireFlags & LongJumpModeFlag) != 0u;
		return true;
	}

	bool DecodeAutonomousPosition(const uint8_t* Message, size_t Size, FAutonomousPosition& OutMessage)
	{
		std::optional<FByteReader> Reader = ReadMotionActionPayload(Message, Size, AutonomousPositionActionType,
			OutMessage.Sequence);
		if (!Reader || !ReadObjectPosition(*Reader, OutMessage.Position))
		{
			OutMessage = FAutonomousPosition{};
			return false;
		}
		ReadMotionTimestamps(*Reader, OutMessage.Timestamps);
		Reader->ReadU8(OutMessage.WireContact);
		if (!Reader->AlignToFour())
		{
			OutMessage = FAutonomousPosition{};
			return false;
		}
		OutMessage.bHasContact = OutMessage.WireContact != 0u;
		return true;
	}

	bool DecodeJump(const uint8_t* Message, size_t Size, FJump& OutMessage)
	{
		std::optional<FByteReader> Reader = ReadMotionActionPayload(Message, Size, JumpActionType, OutMessage.Sequence);
		if (!Reader || !Reader->ReadF32(OutMessage.Extent))
		{
			OutMessage = FJump{};
			return false;
		}
		ReadMotionVector(*Reader, OutMessage.Velocity);
		ReadObjectPosition(*Reader, OutMessage.Position);
		ReadMotionTimestamps(*Reader, OutMessage.Timestamps);
		if (Reader->HasFailed())
		{
			OutMessage = FJump{};
			return false;
		}
		return true;
	}

	bool DecodeNonAutonomousJump(const uint8_t* Message, size_t Size, FNonAutonomousJump& OutMessage)
	{
		std::optional<FByteReader> Reader = ReadMotionActionPayload(Message, Size, NonAutonomousJumpActionType,
			OutMessage.Sequence);
		if (!Reader || !Reader->ReadF32(OutMessage.Extent))
		{
			OutMessage = FNonAutonomousJump{};
			return false;
		}
		return true;
	}

	// Like FByteReader, this relies on the little-endian x86/x64 host.
	template <typename ValueType>
	static void WriteMotionField(std::vector<uint8_t>& Bytes, const ValueType& Value)
	{
		const size_t Offset = Bytes.size();
		Bytes.resize(Offset + sizeof(Value));
		std::memcpy(Bytes.data() + Offset, &Value, sizeof(Value));
	}

	static void WriteMotionVector(std::vector<uint8_t>& Bytes, const FVector3& Vector)
	{
		WriteMotionField(Bytes, Vector.X);
		WriteMotionField(Bytes, Vector.Y);
		WriteMotionField(Bytes, Vector.Z);
	}

	static void WriteObjectPosition(std::vector<uint8_t>& Bytes, const FObjectPosition& Position)
	{
		WriteMotionField(Bytes, Position.CellId);
		WriteMotionVector(Bytes, Position.Origin);
		WriteMotionField(Bytes, Position.Rotation.W);
		WriteMotionField(Bytes, Position.Rotation.X);
		WriteMotionField(Bytes, Position.Rotation.Y);
		WriteMotionField(Bytes, Position.Rotation.Z);
	}

	static void WriteMotionTimestamps(std::vector<uint8_t>& Bytes, const FMotionTimestamps& Timestamps)
	{
		WriteMotionField(Bytes, Timestamps.Instance);
		WriteMotionField(Bytes, Timestamps.ServerControl);
		WriteMotionField(Bytes, Timestamps.Teleport);
		WriteMotionField(Bytes, Timestamps.ForcePosition);
	}

	static void WriteRawMotionState(std::vector<uint8_t>& Bytes, const FRawMotionState& State)
	{
		uint32_t Flags = static_cast<uint32_t>(State.Actions.size()) << RawActionCountShift;
		const size_t FlagsOffset = Bytes.size();
		WriteMotionField(Bytes, Flags);
		VisitRawMotionFields(State, [&Bytes, &Flags](uint32_t Bit, const auto& Value, const auto& Default)
		{
			if (Value != Default)
			{
				Flags |= Bit;
				WriteMotionField(Bytes, Value);
			}
		});
		std::memcpy(Bytes.data() + FlagsOffset, &Flags, sizeof(Flags));
		for (const FMotionAction& Action : State.Actions)
		{
			const uint16_t StampAndFlags = static_cast<uint16_t>((Action.Stamp & ActionStampMask) |
				(Action.bAutonomous ? AutonomousActionFlag : 0u));
			WriteMotionField(Bytes, Action.CommandIndex);
			WriteMotionField(Bytes, StampAndFlags);
			WriteMotionField(Bytes, Action.Speed);
		}
	}

	static std::vector<uint8_t> StartMotionAction(uint32_t Sequence, uint32_t ActionType)
	{
		std::vector<uint8_t> Bytes;
		WriteMotionField(Bytes, GameActionMessageType);
		WriteMotionField(Bytes, Sequence);
		WriteMotionField(Bytes, ActionType);
		return Bytes;
	}

	static void PadMotionAction(std::vector<uint8_t>& Bytes)
	{
		Bytes.resize(Bytes.size() + (4u - Bytes.size() % 4u) % 4u, 0u);
	}

	std::vector<uint8_t> EncodeMoveToState(const FMoveToState& Message)
	{
		if (Message.State.Actions.size() > ActionCountMask)
		{
			return {};
		}
		std::vector<uint8_t> Bytes = StartMotionAction(Message.Sequence, MoveToStateActionType);
		WriteRawMotionState(Bytes, Message.State);
		WriteObjectPosition(Bytes, Message.Position);
		WriteMotionTimestamps(Bytes, Message.Timestamps);
		const uint8_t Flags = static_cast<uint8_t>((Message.bHasContact ? ContactFlag : 0u) |
			(Message.bLongJumpMode ? LongJumpModeFlag : 0u));
		WriteMotionField(Bytes, Flags);
		PadMotionAction(Bytes);
		return Bytes;
	}

	std::vector<uint8_t> EncodeAutonomousPosition(const FAutonomousPosition& Message)
	{
		std::vector<uint8_t> Bytes = StartMotionAction(Message.Sequence, AutonomousPositionActionType);
		WriteObjectPosition(Bytes, Message.Position);
		WriteMotionTimestamps(Bytes, Message.Timestamps);
		WriteMotionField(Bytes, static_cast<uint8_t>(Message.bHasContact));
		PadMotionAction(Bytes);
		return Bytes;
	}

	std::vector<uint8_t> EncodeJump(const FJump& Message)
	{
		std::vector<uint8_t> Bytes = StartMotionAction(Message.Sequence, JumpActionType);
		WriteMotionField(Bytes, Message.Extent);
		WriteMotionVector(Bytes, Message.Velocity);
		WriteObjectPosition(Bytes, Message.Position);
		WriteMotionTimestamps(Bytes, Message.Timestamps);
		return Bytes;
	}

	std::vector<uint8_t> EncodeNonAutonomousJump(const FNonAutonomousJump& Message)
	{
		std::vector<uint8_t> Bytes = StartMotionAction(Message.Sequence, NonAutonomousJumpActionType);
		WriteMotionField(Bytes, Message.Extent);
		return Bytes;
	}
}
