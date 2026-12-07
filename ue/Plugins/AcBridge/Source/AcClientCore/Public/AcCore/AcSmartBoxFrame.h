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

		void Admit(MessageType Message) { Pending.push_back(std::move(Message)); }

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
			Advance(!Current.empty());
			for (const MessageType& Message : Current)
			{
				Dispatch(Message);
			}
			return true;
		}

	private:
		std::vector<MessageType> Pending;
		double Deadline = 0.0;
	};
}
