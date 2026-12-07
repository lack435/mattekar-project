#pragma once

#include <cmath>
#include <optional>

namespace AcCore
{
	class FPhysicsShadowClock final
	{
	public:
		bool ShouldAdvance(double Time)
		{
			if (!std::isfinite(Time))
			{
				return false;
			}
			if (!LastUpdate)
			{
				LastUpdate = Time;
				return true;
			}
			const double Elapsed = Time - *LastUpdate;
			if (Elapsed < 0.0)
			{
				LastUpdate = Time;
				return false;
			}
			if (Elapsed < 1.0 / 30.0)
			{
				return false;
			}
			LastUpdate = Time;
			return true;
		}

	private:
		std::optional<double> LastUpdate;
	};
}
