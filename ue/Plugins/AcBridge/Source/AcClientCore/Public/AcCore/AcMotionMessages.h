#pragma once

// Engine-free (ADR 0059 section 2). See re/wire/motion-messages.md.
#include "AcCore/AcPhysicsMessages.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

namespace AcCore
{
	constexpr uint32_t UpdateMotionMessageType = 0xF74Cu;
	constexpr uint32_t UpdatePositionAndMovementMessageType = 0xF619u;
	constexpr uint32_t MoveToStateActionType = 0xF61Cu;
	constexpr uint32_t AutonomousPositionActionType = 0xF753u;
	constexpr uint32_t JumpActionType = 0xF61Bu;
	constexpr uint32_t NonAutonomousJumpActionType = 0xF7C9u;

	struct FObjectPosition
	{
		uint32_t CellId = 0;
		FVector3 Origin;
		FQuaternion Rotation{1.0f, 0.0f, 0.0f, 0.0f};
	};

	struct FMotionAction
	{
		uint16_t CommandIndex = 0;
		uint16_t Stamp = 0;
		bool bAutonomous = false;
		float Speed = 1.0f;
	};

	struct FInterpretedMotionState
	{
		uint32_t WireFlags = 0;
		uint16_t StyleIndex = 0x3Du;
		uint16_t ForwardCommandIndex = 3;
		uint16_t SidestepCommandIndex = 0;
		uint16_t TurnCommandIndex = 0;
		float ForwardSpeed = 1.0f;
		float SidestepSpeed = 1.0f;
		float TurnSpeed = 1.0f;
		std::vector<FMotionAction> Actions;
		std::optional<uint32_t> StickyTargetId;
		bool bStandingLongJump = false;
	};

	struct FMoveToMotion
	{
		std::optional<uint32_t> TargetObjectId;
		uint32_t CellId = 0;
		FVector3 Origin;
		uint32_t Flags = 0;
		float DistanceToObject = 0.0f;
		float MinimumDistance = 0.0f;
		float FailDistance = 0.0f;
		float Speed = 0.0f;
		float WalkRunThreshold = 0.0f;
		float DesiredHeading = 0.0f;
		float RunRate = 0.0f;
	};

	struct FTurnToObjectTarget
	{
		uint32_t ObjectId = 0;
		float FallbackHeading = 0.0f;
	};

	struct FTurnToMotion
	{
		std::optional<FTurnToObjectTarget> Target;
		uint32_t Flags = 0;
		float Speed = 0.0f;
		float DesiredHeading = 0.0f;
	};

	struct FMovementData
	{
		uint16_t WireTypeAndFlags = 0;
		uint16_t StyleIndex = 0;
		std::variant<FInterpretedMotionState, FMoveToMotion, FTurnToMotion> Motion;
	};

	struct FMovementUpdate
	{
		uint16_t MovementTimestamp = 0;
		uint16_t ServerControlTimestamp = 0;
		uint8_t AutonomousMovement = 0;
		FMovementData Movement;
	};

	struct FUpdateMotion
	{
		uint32_t ObjectId = 0;
		uint16_t InstanceTimestamp = 0;
		FMovementUpdate Update;
	};

	struct FUpdatePositionAndMovement
	{
		uint32_t ObjectId = 0;
		FPositionPack Position;
		FMovementUpdate Update;
	};

	struct FRawMotionState
	{
		uint32_t WireFlags = 0;
		uint32_t CurrentHoldKey = 1;
		uint32_t Style = 0x8000003Du;
		uint32_t ForwardCommand = 0x41000003u;
		uint32_t ForwardHoldKey = 0;
		float ForwardSpeed = 1.0f;
		uint32_t SidestepCommand = 0;
		uint32_t SidestepHoldKey = 0;
		float SidestepSpeed = 1.0f;
		uint32_t TurnCommand = 0;
		uint32_t TurnHoldKey = 0;
		float TurnSpeed = 1.0f;
		std::vector<FMotionAction> Actions;
	};

	struct FMotionTimestamps
	{
		uint16_t Instance = 0;
		uint16_t ServerControl = 0;
		uint16_t Teleport = 0;
		uint16_t ForcePosition = 0;
	};

	struct FMoveToState
	{
		uint32_t Sequence = 0;
		FRawMotionState State;
		FObjectPosition Position;
		FMotionTimestamps Timestamps;
		uint8_t WireFlags = 0;
		bool bHasContact = false;
		bool bLongJumpMode = false;
	};

	struct FAutonomousPosition
	{
		uint32_t Sequence = 0;
		FObjectPosition Position;
		FMotionTimestamps Timestamps;
		uint8_t WireContact = 0;
		bool bHasContact = false;
	};

	struct FJump
	{
		uint32_t Sequence = 0;
		float Extent = 0.0f;
		FVector3 Velocity;
		FObjectPosition Position;
		FMotionTimestamps Timestamps;
	};

	struct FNonAutonomousJump
	{
		uint32_t Sequence = 0;
		float Extent = 0.0f;
	};

	/** Read a full Position. The reader preserves the cell and frame components as sent. */
	bool ReadObjectPosition(FByteReader& Reader, FObjectPosition& OutPosition);

	/** Expand a compact motion index for sequence selection, or return zero if out of range. */
	uint32_t ExpandMotionCommand(uint16_t Index);

	/** Read MovementData at an aligned cursor. False for a truncated or unknown form. */
	bool ReadMovementData(FByteReader& Reader, FMovementData& OutMovement);

	/** False with the output reset for the wrong type or invalid layout. Trailing bytes are ignored. */
	bool DecodeUpdateMotion(const uint8_t* Message, size_t Size, FUpdateMotion& OutMessage);
	bool DecodeUpdatePositionAndMovement(const uint8_t* Message, size_t Size, FUpdatePositionAndMovement& OutMessage);
	bool DecodeMoveToState(const uint8_t* Message, size_t Size, FMoveToState& OutMessage);
	bool DecodeAutonomousPosition(const uint8_t* Message, size_t Size, FAutonomousPosition& OutMessage);
	bool DecodeJump(const uint8_t* Message, size_t Size, FJump& OutMessage);
	bool DecodeNonAutonomousJump(const uint8_t* Message, size_t Size, FNonAutonomousJump& OutMessage);

	/** Pack complete GameActions with canonical flags and padding. MoveToState returns empty for more than 31 actions. */
	std::vector<uint8_t> EncodeMoveToState(const FMoveToState& Message);
	std::vector<uint8_t> EncodeAutonomousPosition(const FAutonomousPosition& Message);
	std::vector<uint8_t> EncodeJump(const FJump& Message);
	std::vector<uint8_t> EncodeNonAutonomousJump(const FNonAutonomousJump& Message);
}
