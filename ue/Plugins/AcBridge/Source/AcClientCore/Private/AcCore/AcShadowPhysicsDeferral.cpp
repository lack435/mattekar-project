#include "AcCore/AcShadowState.h"

namespace AcCore
{
	static constexpr size_t ObjectInstanceTimestamp = 8;
	static constexpr size_t MaxDeferredPhysicsEvents = 256;

	std::optional<FShadowState::FPhysicsTarget> FShadowState::FindPhysicsTarget(const FInboundMessage& Message)
	{
		const FInboundPayload& Payload = Message.Payload;
		const uint32_t Id = Message.ObjectId;
		if (const FUpdatePosition* Position = std::get_if<FUpdatePosition>(&Payload))
		{
			return FPhysicsTarget{Id, Position->Position.InstanceTimestamp};
		}
		if (const FUpdateMotion* Movement = std::get_if<FUpdateMotion>(&Payload))
		{
			return FPhysicsTarget{Id, Movement->InstanceTimestamp};
		}
		if (const FUpdatePositionAndMovement* Combined = std::get_if<FUpdatePositionAndMovement>(&Payload))
		{
			return FPhysicsTarget{Id, Combined->Position.InstanceTimestamp};
		}
		if (const FParentEvent* Parent = std::get_if<FParentEvent>(&Payload))
		{
			return FPhysicsTarget{Parent->ParentId, Parent->ParentInstanceTimestamp, Parent->ChildId};
		}
		if (const FPickupEvent* Pickup = std::get_if<FPickupEvent>(&Payload))
		{
			return FPhysicsTarget{Id, Pickup->InstanceTimestamp};
		}
		if (const FSetState* State = std::get_if<FSetState>(&Payload))
		{
			return FPhysicsTarget{Id, State->InstanceTimestamp};
		}
		if (const FVectorUpdate* Vector = std::get_if<FVectorUpdate>(&Payload))
		{
			return FPhysicsTarget{Id, Vector->InstanceTimestamp};
		}
		if (const FObjectDescriptionUpdate* Appearance = std::get_if<FObjectDescriptionUpdate>(&Payload))
		{
			return FPhysicsTarget{Id, Appearance->InstanceTimestamp};
		}
		if (const FDeleteObject* Delete = std::get_if<FDeleteObject>(&Payload))
		{
			return FPhysicsTarget{Id, Delete->InstanceSequence};
		}
		// Retail's HandlePlayScriptID / HandlePlayScriptType (#5818) and HandleSoundEvent (#5819) queue a script or
		// sound for an object not yet created and play it once the object exists; the message carries no instance stamp.
		if (const FSoundEvent* Sound = std::get_if<FSoundEvent>(&Payload))
		{
			return FPhysicsTarget{Sound->ObjectId, 0, 0, true};
		}
		if (const FPlayScriptId* Direct = std::get_if<FPlayScriptId>(&Payload))
		{
			return FPhysicsTarget{Direct->ObjectId, 0, 0, true};
		}
		if (const FPlayScriptType* Typed = std::get_if<FPlayScriptType>(&Payload))
		{
			return FPhysicsTarget{Typed->ObjectId, 0, 0, true};
		}
		return {};
	}

	bool FShadowState::IsLaterPhysicsStamp(uint16_t Candidate, uint16_t Previous)
	{
		const uint16_t Difference = static_cast<uint16_t>(Candidate - Previous);
		return (Difference != 0 && Difference < 0x8000) || (Difference == 0x8000 && Candidate < Previous);
	}

	FShadowState::EPhysicsReadiness FShadowState::GetPhysicsReadiness(const FPhysicsTarget& Target) const
	{
		if (!Target.ObjectId)
		{
			return EPhysicsReadiness::Obsolete;
		}
		const auto Object = Objects.find(Target.ObjectId);
		if (Object == Objects.end())
		{
			return EPhysicsReadiness::WaitingForObject;
		}
		const uint16_t Current = Object->second.Description.Physics.Timestamps[ObjectInstanceTimestamp];
		if (!Target.bAnyInstance && Current != Target.Instance)
		{
			return IsLaterPhysicsStamp(Target.Instance, Current) ?
				EPhysicsReadiness::WaitingForObject : EPhysicsReadiness::Obsolete;
		}
		return Target.ChildId && !Objects.count(Target.ChildId) ?
			EPhysicsReadiness::WaitingForChild : EPhysicsReadiness::Ready;
	}

	void FShadowState::Dispatch(FInboundMessage& Message, double ReceivedAt, const FMessageObserver& Observe,
		FInboundDispatchObservation& Observation)
	{
		if (const FDeleteObject* Delete = std::get_if<FDeleteObject>(&Message.Payload))
		{
			const auto Expired = RecentlyExpiredObjects.find(Delete->ObjectId);
			if (Expired != RecentlyExpiredObjects.end() && Expired->second.Instance == Delete->InstanceSequence)
			{
				// This delete acknowledges an already unloaded instance. Do not defer it against a later reentry.
				Observation.Disposition = EInboundDisposition::Obsolete;
				return;
			}
		}
		if (const std::optional<FPhysicsTarget> Target = FindPhysicsTarget(Message))
		{
			const EPhysicsReadiness Readiness = GetPhysicsReadiness(*Target);
			if (Readiness == EPhysicsReadiness::WaitingForObject || Readiness == EPhysicsReadiness::WaitingForChild)
			{
				Observation.Disposition = EInboundDisposition::Deferred;
				if (DeferredPhysics.size() == MaxDeferredPhysicsEvents)
				{
					Observation.EvictedObjectId = DeferredPhysics.front().Target.ObjectId;
					DeferredPhysics.pop_front();
				}
				const uint32_t QueueObjectId = Readiness == EPhysicsReadiness::WaitingForChild ?
					Target->ChildId : Target->ObjectId;
				DeferredPhysics.push_back({*Target, QueueObjectId, Message});
			}
			if (Readiness != EPhysicsReadiness::Ready)
			{
				if (Readiness == EPhysicsReadiness::Obsolete)
				{
					Observation.Disposition = EInboundDisposition::Obsolete;
				}
				return;
			}
		}
		const FCreateObject* Create = std::get_if<FCreateObject>(&Message.Payload);
		if (Create)
		{
			const auto Current = Objects.find(Message.ObjectId);
			if (Current != Objects.end() && IsLaterPhysicsStamp(
				Current->second.Description.Physics.Timestamps[ObjectInstanceTimestamp],
				Create->Physics.Timestamps[ObjectInstanceTimestamp]))
			{
				Observation.Disposition = EInboundDisposition::Obsolete;
				return;
			}
		}
		Observation.Disposition = EInboundDisposition::Dispatched;
		Apply(Message, ReceivedAt, &Observation);
		if (Observe)
		{
			Observe(Message);
		}
		if (Create)
		{
			ReplayDeferredPhysics(Message.ObjectId, ReceivedAt, Observe);
		}
	}

	void FShadowState::ReplayDeferredPhysics(uint32_t ObjectId, double ReceivedAt, const FMessageObserver& Observe)
	{
		for (auto Next = DeferredPhysics.begin(); Next != DeferredPhysics.end();)
		{
			const auto Event = Next++;
			if (Event->QueueObjectId != ObjectId)
			{
				continue;
			}
			const EPhysicsReadiness Readiness = GetPhysicsReadiness(Event->Target);
			if (Readiness == EPhysicsReadiness::WaitingForObject || Readiness == EPhysicsReadiness::WaitingForChild)
			{
				const uint32_t QueueObjectId = Readiness == EPhysicsReadiness::WaitingForChild ?
					Event->Target.ChildId : Event->Target.ObjectId;
				if (QueueObjectId != ObjectId)
				{
					// A ParentEvent can move behind messages already waiting on its other object.
					Event->QueueObjectId = QueueObjectId;
					DeferredPhysics.splice(DeferredPhysics.end(), DeferredPhysics, Event);
				}
				continue;
			}
			if (Readiness == EPhysicsReadiness::Ready)
			{
				Apply(Event->Message, ReceivedAt);
				if (Observe)
				{
					Observe(Event->Message);
				}
			}
			DeferredPhysics.erase(Event);
		}
	}
}
