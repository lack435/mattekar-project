#pragma once

#include "AcCore/AcLoginMessages.h"
#include "AcCore/AcMotionMessages.h"
#include "AcCore/AcPhysicsDat.h"

#include <cmath>
#include <deque>
#include <type_traits>

namespace AcCore
{
	class FPlayerMovementReports final
	{
	public:
		void MotionChanged(double Now, const FRawMotionState& State, const FObjectPosition& Position,
			const FMotionTimestamps& Stamps, bool bGrounded, bool bLongJump)
		{
			Actions.emplace_back(FMoveToState{0, State, Position, Stamps, 0, bGrounded, bLongJump});
			LastTime = Now;
		}

		void CheckPosition(double Now, const FObjectPosition& Position, const FMotionTimestamps& Stamps,
			const FDatPlane& Plane, bool bGrounded)
		{
			if (!bGrounded || !Position.CellId)
			{
				return;
			}
			const bool bChanged = Position.CellId != LastPosition.CellId ||
				(Now >= LastTime + 1.0 ? !AreFramesEqual(Position, LastPosition) : !ArePlanesEqual(Plane, LastPlane));
			if (bChanged)
			{
				PositionChanged(Now, Position, Stamps, Plane);
			}
		}

		void PositionChanged(double Now, const FObjectPosition& Position, const FMotionTimestamps& Stamps,
			const FDatPlane& Plane)
		{
			Actions.emplace_back(FAutonomousPosition{0, Position, Stamps, 0, true});
			LastTime = Now;
			LastPosition = Position;
			LastPlane = Plane;
		}

		void Jump(float Extent, const FVector3& Velocity, const FObjectPosition& Position,
			const FMotionTimestamps& Stamps)
		{
			Actions.emplace_back(FJump{0, Extent, Velocity, Position, Stamps});
		}

		void TeleportComplete()
		{
			Actions.emplace_back(FLoginComplete{});
		}

		std::vector<uint8_t> TakeAction(uint32_t Sequence)
		{
			if (Actions.empty())
			{
				return {};
			}
			std::vector<uint8_t> Bytes = std::visit([Sequence](auto& Message)
			{
				Message.Sequence = Sequence;
				using FMessage = std::decay_t<decltype(Message)>;
				if constexpr (std::is_same_v<FMessage, FMoveToState>)
				{
					return EncodeMoveToState(Message);
				}
				else if constexpr (std::is_same_v<FMessage, FAutonomousPosition>)
				{
					return EncodeAutonomousPosition(Message);
				}
				else if constexpr (std::is_same_v<FMessage, FJump>)
				{
					return EncodeJump(Message);
				}
				else
				{
					return EncodeLoginComplete(Message);
				}
			}, Actions.front());
			Actions.pop_front();
			return Bytes;
		}

	private:
		static constexpr float Epsilon = 0.0002f;

		static double Difference(float Left, float Right)
		{
			return std::abs(static_cast<double>(Left) - Right);
		}

		static bool AreFramesEqual(const FObjectPosition& Left, const FObjectPosition& Right)
		{
			return Difference(Left.Origin.X, Right.Origin.X) <= Epsilon &&
				Difference(Left.Origin.Y, Right.Origin.Y) <= Epsilon &&
				Difference(Left.Origin.Z, Right.Origin.Z) <= Epsilon &&
				Difference(Left.Rotation.W, Right.Rotation.W) < Epsilon &&
				Difference(Left.Rotation.X, Right.Rotation.X) < Epsilon &&
				Difference(Left.Rotation.Y, Right.Rotation.Y) < Epsilon &&
				Difference(Left.Rotation.Z, Right.Rotation.Z) < Epsilon;
		}

		static bool ArePlanesEqual(const FDatPlane& Left, const FDatPlane& Right)
		{
			return Difference(Left.Normal.X, Right.Normal.X) <= Epsilon &&
				Difference(Left.Normal.Y, Right.Normal.Y) <= Epsilon &&
				Difference(Left.Normal.Z, Right.Normal.Z) <= Epsilon &&
				Difference(Left.Distance, Right.Distance) < Epsilon;
		}

		std::deque<std::variant<FMoveToState, FAutonomousPosition, FJump, FLoginComplete>> Actions;
		FObjectPosition LastPosition;
		FDatPlane LastPlane;
		double LastTime = 0.0;
	};
}
