#pragma once

#include <cstdint>
#include <utility>
#include <vector>

namespace AcCore
{
	inline bool ShouldDispatchAfterPhysics(uint16_t Queue, bool bSharesPhysicsFrame)
	{
		constexpr uint16_t SmartBoxQueueId = 10;
		return Queue == SmartBoxQueueId && bSharesPhysicsFrame;
	}

	// The native socket pump can wake early for transport without running an extra physics step.
	template <typename MessageType>
	class TNativeSmartBoxFrames final
	{
	public:
		// Retail's CPhysics::UseTime waits at least one thirtieth of a second.
		static constexpr double Interval = 1.0 / 30.0;

		double GetDeadline() const { return Deadline; }

		/**
		 * SmartBox messages wait for the next physics frame. A UI message that arrives behind waiting ones waits with
		 * them, as retail handles its UI queue after the frame's SmartBox queue; ahead of them it would undo itself: an
		 * item's removal handled before the item's own update left the item in the pack (#10233).
		 */
		bool MustWait(uint16_t Queue, bool bSharesPhysicsFrame) const
		{
			constexpr uint16_t UiQueueId = 9;
			return ShouldDispatchAfterPhysics(Queue, bSharesPhysicsFrame) ||
				(Queue == UiQueueId && bSharesPhysicsFrame && (bInFrame || !Pending.empty()));
		}

		void Admit(MessageType Message) { Pending.push_back(std::move(Message)); }

		/** Hands over what waits without a physics frame, for a session that stops running them. */
		template <typename DispatchType>
		void Release(const DispatchType& Dispatch)
		{
			std::vector<MessageType> Current;
			Current.swap(Pending);
			HandOver(Current, Dispatch);
		}

		template <typename AdvanceType, typename DispatchType>
		bool Pump(double Now, const AdvanceType& Advance, const DispatchType& Dispatch)
		{
			if (Now < Deadline)
			{
				return false;
			}
			Deadline = Now + Interval;
			std::vector<MessageType> Current;
			Current.swap(Pending);
			bInFrame = true;
			Advance(!Current.empty());
			HandOver(Current, Dispatch);
			return true;
		}

	private:
		template <typename DispatchType>
		void HandOver(const std::vector<MessageType>& Current, const DispatchType& Dispatch)
		{
			bInFrame = true;
			for (const MessageType& Message : Current)
			{
				Dispatch(Message);
			}
			bInFrame = false;
		}

		std::vector<MessageType> Pending;
		double Deadline = 0.0;
		bool bInFrame = false; // A message that arrives meanwhile must not pass the ones being handed over.
	};
}
