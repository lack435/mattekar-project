#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcMotionSequence.h"

#include <cstdint>
#include <map>
#include <vector>

namespace AcCore
{
	struct FPartTranslucencyDrawOverride
	{
		uint32_t PartIndex = 0;
		// Rendering uses 1 for an undrawn part, even when curTranslucency retains its last value.
		float Translucency = 0.0f;
	};

	// One object's part translucency at a moment (retail's CPhysicsPart curTranslucency, 0 opaque to 1
	// invisible): the Setup's part count, how many are above 0, and the minimum and maximum over every part.
	struct FPartTranslucencySample
	{
		uint32_t LiveParts = 0;
		uint32_t TranslucentParts = 0;
		float MinTranslucency = 0.0f;
		float MaxTranslucency = 0.0f;
		uint32_t NoDrawParts = 0;
		// Parts whose draw value differs from the object's base, in part index order.
		std::vector<FPartTranslucencyDrawOverride> DrawOverrides{};
	};

	// What an object's animation hooks do to how its parts draw (#5673), as retail's CPhysicsObj runs them:
	// TransparentPart ramps one part and Transparent every part linearly from start to end over the hook's
	// time (FPHook; under 0.0002 s it is immediate), a whole-object value never below the object's own
	// translucency; NoDraw sets or clears the object's no-draw state, which a server state change replaces.
	class FPartTranslucency
	{
	public:
		/** Parts is the Setup's part count; Base the object's own translucency, every part's until a hook. */
		AC_CORE_API void Reset(uint32_t Parts, float Base);
		/** Keep the ramps another instance of the same object started (an object update keeps its parts), and its
		 *  no-draw unless a newer server state has replaced it. */
		AC_CORE_API void KeepHooksFrom(FPartTranslucency& Previous, bool bKeepNoDraw);
		AC_CORE_API void Apply(const std::vector<FMotionAdvanceEvent>& Events, double Time);
		AC_CORE_API FPartTranslucencySample Sample(double Time, bool bCloaked = false);
		bool IsNoDraw() const { return bNoDraw; }
		void ClearNoDraw() { bNoDraw = false; }

	private:
		struct FRamp
		{
			float Start = 0.0f;
			float End = 0.0f;
			double Begin = 0.0;
			double Duration = 0.0;
			bool bAtLeastBase = false;
			float StoredTranslucency = 0.0f;
			bool bNoDraw = false;
		};
		void SetRamp(uint32_t Part, FRamp Ramp);
		float Evaluate(const FRamp& Ramp, double Time) const;

		std::map<uint32_t, FRamp> Ramps; // by part index
		uint32_t Parts = 0;
		float Base = 0.0f;
		bool bBaseNoDraw = false;
		bool bNoDraw = false;
	};
}
