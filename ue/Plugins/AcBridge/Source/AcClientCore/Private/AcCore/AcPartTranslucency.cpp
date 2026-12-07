#include "AcCore/AcPartTranslucency.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>
#include <variant>

namespace AcCore
{
	// FPHook interpolates only at or above this duration; a shorter one sets the end value at once.
	static constexpr double PartTranslucencyImmediateSeconds = 0.0002;

	static uint32_t PartHookWord(const FDatAnimationHook& Hook, size_t Offset)
	{
		uint32_t Value = 0;
		if (Offset + sizeof(Value) <= Hook.PayloadSize)
		{
			std::memcpy(&Value, Hook.Payload.data() + Offset, sizeof(Value));
		}
		return Value;
	}

	static float PartHookReal(const FDatAnimationHook& Hook, size_t Offset)
	{
		const uint32_t Bits = PartHookWord(Hook, Offset);
		float Value = 0.0f;
		std::memcpy(&Value, &Bits, sizeof(Value));
		return std::isfinite(Value) ? Value : 0.0f;
	}

	static float ClampPartTranslucency(float Value)
	{
		return std::isfinite(Value) ? std::clamp(Value, 0.0f, 1.0f) : 0.0f;
	}

	void FPartTranslucency::Reset(uint32_t InParts, float InBase)
	{
		Ramps.clear();
		Parts = InParts;
		Base = ClampPartTranslucency(InBase);
		bBaseNoDraw = InBase == 1.0f;
		bNoDraw = false;
	}

	void FPartTranslucency::KeepHooksFrom(FPartTranslucency& Previous, bool bKeepNoDraw)
	{
		Ramps = std::move(Previous.Ramps);
		Ramps.erase(Ramps.lower_bound(Parts), Ramps.end());
		bNoDraw = bKeepNoDraw && Previous.bNoDraw;
	}

	void FPartTranslucency::SetRamp(uint32_t Part, FRamp Ramp)
	{
		const auto [Entry, bAdded] = Ramps.try_emplace(Part);
		Ramp.StoredTranslucency = bAdded ? (bBaseNoDraw ? 0.0f : Base) : Entry->second.StoredTranslucency;
		Ramp.bNoDraw = bAdded ? bBaseNoDraw : Entry->second.bNoDraw;
		Entry->second = Ramp;
	}

	void FPartTranslucency::Apply(const std::vector<FMotionAdvanceEvent>& Events, double Time)
	{
		for (const FMotionAdvanceEvent& Event : Events)
		{
			const FAnimationHookEvent* HookEvent = std::get_if<FAnimationHookEvent>(&Event);
			if (!HookEvent)
			{
				continue;
			}
			const FDatAnimationHook& Hook = HookEvent->Hook;
			switch (Hook.Type)
			{
			case EAnimationHookType::TransparentPart:
			{
				// part, start, end, time
				const uint32_t Part = PartHookWord(Hook, 0);
				if (Part < Parts)
				{
					SetRamp(Part, {PartHookReal(Hook, 4), PartHookReal(Hook, 8), Time, PartHookReal(Hook, 12), false});
				}
				break;
			}
			case EAnimationHookType::Transparent:
				// start, end, time, for every part
				for (uint32_t Part = 0; Part < Parts; ++Part)
				{
					SetRamp(Part, {PartHookReal(Hook, 0), PartHookReal(Hook, 4), Time, PartHookReal(Hook, 8), true});
				}
				break;
			case EAnimationHookType::NoDraw:
				bNoDraw = PartHookWord(Hook, 0) != 0;
				break;
			default:
				break;
			}
		}
	}

	float FPartTranslucency::Evaluate(const FRamp& Ramp, double Time) const
	{
		double Alpha = 1.0;
		if (Ramp.Duration >= PartTranslucencyImmediateSeconds)
		{
			Alpha = std::clamp((Time - Ramp.Begin) / Ramp.Duration, 0.0, 1.0);
		}
		const float Value = static_cast<float>(Ramp.Start + (Ramp.End - Ramp.Start) * Alpha);
		return Ramp.bAtLeastBase ? std::max(Value, Base) : Value;
	}

	FPartTranslucencySample FPartTranslucency::Sample(double Time, bool bCloaked)
	{
		FPartTranslucencySample Out;
		Out.LiveParts = Parts;
		for (uint32_t Part = 0; Part < Parts; ++Part)
		{
			float Value = bBaseNoDraw ? 0.0f : Base;
			bool bPartNoDraw = bBaseNoDraw;
			if (const auto Found = Ramps.find(Part); Found != Ramps.end())
			{
				FRamp& Ramp = Found->second;
				if (!bCloaked)
				{
					const float Evaluated = Evaluate(Ramp, Time);
					Ramp.bNoDraw = Evaluated == 1.0f;
					if (!Ramp.bNoDraw)
					{
						Ramp.StoredTranslucency = ClampPartTranslucency(Evaluated);
					}
				}
				Value = Ramp.StoredTranslucency;
				bPartNoDraw = Ramp.bNoDraw;
				const float DrawTranslucency = bPartNoDraw ? 1.0f : Value;
				if (DrawTranslucency != Base)
				{
					Out.DrawOverrides.push_back({Part, DrawTranslucency});
				}
			}
			Out.NoDrawParts += bPartNoDraw ? 1u : 0u;
			Out.TranslucentParts += Value > 0.0f ? 1u : 0u;
			Out.MinTranslucency = Part == 0 ? Value : std::min(Out.MinTranslucency, Value);
			Out.MaxTranslucency = std::max(Out.MaxTranslucency, Value);
		}
		return Out;
	}
}
