#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <utility>

namespace AcCore
{
	// One clock per resident sender, including while it has no observers.
	class FMoveToTargetNotifications final
	{
	public:
		void Enable(uint32_t ObjectId)
		{
			Senders.try_emplace(ObjectId);
		}

		void SeedClock(uint32_t ObjectId, double LastCheck)
		{
			Senders[ObjectId].LastCheck = LastCheck;
		}

		void Track(uint32_t ObserverId, uint32_t TargetId)
		{
			Enable(ObserverId);
			Senders[TargetId].Observers.insert(ObserverId);
		}

		void Untrack(uint32_t ObserverId, uint32_t TargetId)
		{
			if (const auto Sender = Senders.find(TargetId); Sender != Senders.end())
			{
				Sender->second.Observers.erase(ObserverId);
			}
		}

		const std::set<uint32_t>* BeginSubstep(uint32_t ObjectId, double SubstepTime)
		{
			const auto Sender = Senders.find(ObjectId);
			if (Sender == Senders.end() || SubstepTime - Sender->second.LastCheck < 0.5)
			{
				return nullptr;
			}
			Sender->second.LastCheck = SubstepTime;
			return &Sender->second.Observers;
		}

		std::set<uint32_t> Remove(uint32_t ObjectId)
		{
			auto Sender = Senders.extract(ObjectId);
			return Sender.empty() ? std::set<uint32_t>{} : std::move(Sender.mapped().Observers);
		}

		void Reset() { Senders.clear(); }

	private:
		struct FSender
		{
			double LastCheck = 0.0;
			std::set<uint32_t> Observers;
		};

		std::map<uint32_t, FSender> Senders;
	};
}
