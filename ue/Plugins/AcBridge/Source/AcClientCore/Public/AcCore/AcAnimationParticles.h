#pragma once

#include "AcCore/AcMotionSequence.h"

namespace AcCore
{
	/** Particle operations actually crossed by an animation advance, before presentation samples it. */
	struct FHookParticle
	{
		uint32_t ObjectId = 0;
		uint16_t Instance = 0;
		FDatAnimationHook Hook;
	};

	inline void CollectHookParticles(uint32_t ObjectId, uint16_t Instance, const std::vector<FMotionAdvanceEvent>& Events,
		std::vector<FHookParticle>& Out)
	{
		constexpr size_t MaximumPending = 512;
		for (const FMotionAdvanceEvent& Event : Events)
		{
			const FAnimationHookEvent* Executed = std::get_if<FAnimationHookEvent>(&Event);
			if (!Executed || Out.size() >= MaximumPending)
			{
				continue;
			}
			switch (Executed->Hook.Type)
			{
			case EAnimationHookType::CreateParticle:
			case EAnimationHookType::CreateBlockingParticle:
			case EAnimationHookType::StopParticle:
			case EAnimationHookType::DestroyParticle:
			case EAnimationHookType::DefaultScript:
			case EAnimationHookType::DefaultScriptPart:
			case EAnimationHookType::CallPES:
				Out.push_back({ObjectId, Instance, Executed->Hook});
				break;
			default:
				break;
			}
		}
	}
}
