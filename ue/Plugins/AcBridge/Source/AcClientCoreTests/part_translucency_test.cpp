#include "AcCore/AcPartTranslucency.h"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <vector>

// A remote object's part translucency from its animation hooks (#5673), as retail's CPhysicsObj runs them:
// TransparentPart and Transparent ramp linearly (FPHook), a whole-object value never below the object's own,
// and NoDraw sets the object's no-draw state.

using AcCore::EAnimationHookType;
using AcCore::FAnimationHookEvent;
using AcCore::FMotionAdvanceEvent;
using AcCore::FMotionDone;
using AcCore::FPartTranslucency;
using AcCore::FPartTranslucencySample;

static uint32_t Bits(float Value)
{
	uint32_t Word = 0;
	std::memcpy(&Word, &Value, sizeof(Word));
	return Word;
}

static FMotionAdvanceEvent Hook(EAnimationHookType Type, std::initializer_list<uint32_t> Words)
{
	FAnimationHookEvent Event;
	Event.Hook.Type = Type;
	for (const uint32_t Word : Words)
	{
		std::memcpy(Event.Hook.Payload.data() + Event.Hook.PayloadSize, &Word, sizeof(Word));
		Event.Hook.PayloadSize += sizeof(Word);
	}
	return Event;
}

static bool Near(float Value, float Expected)
{
	return std::abs(Value - Expected) < 0.0001f;
}

int main()
{
	// The Holtburg monument door: its only part fades to one and keeps the last stored sample.
	{
		FPartTranslucency Door;
		Door.Reset(1, 0.0f);
		FPartTranslucencySample Opaque = Door.Sample(10.0);
		assert(Opaque.LiveParts == 1 && Opaque.TranslucentParts == 0 && Opaque.MaxTranslucency == 0.0f);
		Door.Apply({FMotionDone{}, Hook(EAnimationHookType::TransparentPart, {0, Bits(0.0f), Bits(1.0f), Bits(0.27f)})},
			10.0);
		const FPartTranslucencySample Halfway = Door.Sample(10.135);
		assert(Halfway.TranslucentParts == 1 && Near(Halfway.MinTranslucency, 0.5f) &&
			Near(Halfway.MaxTranslucency, 0.5f));
		const FPartTranslucencySample LastDrawn = Door.Sample(10.2538);
		assert(LastDrawn.NoDrawParts == 0 && Near(LastDrawn.MaxTranslucency, 0.94f));
		const FPartTranslucencySample Cloaked = Door.Sample(11.0, true);
		assert(Cloaked.NoDrawParts == 0 && Near(Cloaked.MaxTranslucency, 0.94f));
		const FPartTranslucencySample Faded = Door.Sample(11.0);
		assert(Faded.NoDrawParts == 1 && Near(Faded.MinTranslucency, 0.94f) && Near(Faded.MaxTranslucency, 0.94f));
		assert(Faded.DrawOverrides.size() == 1 && Faded.DrawOverrides[0].PartIndex == 0 &&
			Faded.DrawOverrides[0].Translucency == 1.0f);
		assert(!Door.IsNoDraw());
		Door.Apply({Hook(EAnimationHookType::NoDraw, {1})}, 11.0);
		assert(Door.IsNoDraw());
		Door.Apply({Hook(EAnimationHookType::NoDraw, {0})}, 12.0);
		assert(!Door.IsNoDraw());
		Door.Apply({Hook(EAnimationHookType::NoDraw, {1})}, 13.0);
		Door.ClearNoDraw();
		assert(!Door.IsNoDraw());
		Door.Apply({Hook(EAnimationHookType::TransparentPart, {0, Bits(1.0f), 0, Bits(0.27f)})}, 14.0);
		assert(Door.Sample(14.0).NoDrawParts == 1);
		const FPartTranslucencySample Returning = Door.Sample(14.135);
		assert(Returning.NoDrawParts == 0 && Near(Returning.MaxTranslucency, 0.5f));
	}

	// One part of three: the others stay opaque, so the sample is a partial set.
	{
		FPartTranslucency Object;
		Object.Reset(3, 0.0f);
		Object.Apply({Hook(EAnimationHookType::TransparentPart, {1, Bits(0.2f), Bits(0.6f), Bits(0.0f)})}, 1.0);
		const FPartTranslucencySample Sample = Object.Sample(1.0);
		assert(Sample.LiveParts == 3 && Sample.TranslucentParts == 1 && Sample.MinTranslucency == 0.0f &&
			Near(Sample.MaxTranslucency, 0.6f));
		assert(Sample.DrawOverrides.size() == 1 && Sample.DrawOverrides[0].PartIndex == 1 &&
			Near(Sample.DrawOverrides[0].Translucency, 0.6f));
		// A part the Setup does not have is ignored.
		Object.Apply({Hook(EAnimationHookType::TransparentPart, {7, 0, Bits(1.0f), 0})}, 1.0);
		assert(Object.Sample(1.0).TranslucentParts == 1);
		Object.Apply({Hook(EAnimationHookType::TransparentPart, {1, 0, Bits(1.0f), 0})}, 2.0);
		const FPartTranslucencySample OneUndrawn = Object.Sample(2.0);
		assert(OneUndrawn.LiveParts == 3 && OneUndrawn.NoDrawParts == 1 && Near(OneUndrawn.MaxTranslucency, 0.6f));
	}

	// A whole-object fade never drops below the object's own translucency; a part fade may.
	{
		FPartTranslucency Ghost;
		Ghost.Reset(2, 0.5f);
		const FPartTranslucencySample Steady = Ghost.Sample(0.0);
		assert(Steady.TranslucentParts == 2 && Near(Steady.MinTranslucency, 0.5f));
		Ghost.Apply({Hook(EAnimationHookType::Transparent, {Bits(1.0f), 0, Bits(1.0f)})}, 0.0);
		assert(Near(Ghost.Sample(0.25).MinTranslucency, 0.75f));
		assert(Near(Ghost.Sample(2.0).MinTranslucency, 0.5f) && Near(Ghost.Sample(2.0).MaxTranslucency, 0.5f));
		Ghost.Apply({Hook(EAnimationHookType::TransparentPart, {0, 0, 0, 0})}, 3.0);
		const FPartTranslucencySample Partial = Ghost.Sample(3.0);
		assert(Partial.TranslucentParts == 1 && Partial.MinTranslucency == 0.0f && Near(Partial.MaxTranslucency, 0.5f));
		assert(Partial.DrawOverrides.size() == 1 && Partial.DrawOverrides[0].PartIndex == 0 &&
			Partial.DrawOverrides[0].Translucency == 0.0f);
	}

	// Values outside 0..1 clamp; a later instance of the object keeps the ramps its parts still have.
	{
		FPartTranslucency Previous;
		Previous.Reset(2, 0.0f);
		Previous.Apply({Hook(EAnimationHookType::TransparentPart, {1, Bits(2.0f), Bits(2.0f), 0})}, 0.0);
		assert(Previous.Sample(0.0).MaxTranslucency == 1.0f);
		FPartTranslucency Next;
		Next.Reset(1, 0.0f);
		Next.KeepHooksFrom(Previous, true);
		assert(Next.Sample(0.0).TranslucentParts == 0);
		FPartTranslucency Same;
		Same.Reset(2, 0.0f);
		Previous.Reset(2, 0.0f);
		Previous.Apply({Hook(EAnimationHookType::TransparentPart, {1, 0, Bits(1.0f), Bits(1.0f)}),
			Hook(EAnimationHookType::NoDraw, {1})}, 0.0);
		Same.KeepHooksFrom(Previous, true);
		assert(Near(Same.Sample(0.5).MaxTranslucency, 0.5f) && Same.IsNoDraw());
		// A newer server state replaces the hook's no-draw.
		FPartTranslucency Restated;
		Restated.Reset(2, 0.0f);
		Restated.KeepHooksFrom(Same, false);
		assert(!Restated.IsNoDraw() && Near(Restated.Sample(0.5).MaxTranslucency, 0.5f));
	}
	return 0;
}
