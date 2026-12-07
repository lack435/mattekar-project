#include "AcCreatureSeparation.h"

#include "AcObjectFrame.h"

#include <algorithm>
#include <cmath>

namespace AcCore
{
	std::map<uint32_t, FDatVector> ComputeSeparationVelocities(const std::vector<FSeparationBody>& Bodies,
		const FCreatureSeparationTuning& Tuning)
	{
		std::map<uint32_t, FDatVector> Velocities;
		for (size_t Index = 0; Index < Bodies.size(); ++Index)
		{
			for (size_t Other = Index + 1; Other < Bodies.size(); ++Other)
			{
				const FSeparationBody& Left = Bodies[Index];
				const FSeparationBody& Right = Bodies[Other];
				const FDatVector Offset = ObjectFrame::GetOffset(Left.Position, Right.Position);
				const double Distance = std::hypot(static_cast<double>(Offset.X), static_cast<double>(Offset.Y));
				const double Overlap = static_cast<double>(Left.Radius) + Right.Radius - Distance - Tuning.Tolerance;
				if (!(Overlap > 0.0) || std::abs(Offset.Z) > 2.0f || !(Left.bMoving || Right.bMoving))
				{
					continue;
				}
				// Two bodies on the same spot part along an arbitrary but stable axis.
				const double DirectionX = Distance > 1.0e-4 ? Offset.X / Distance : (Left.Id < Right.Id ? 1.0 : -1.0);
				const double DirectionY = Distance > 1.0e-4 ? Offset.Y / Distance : 0.0;
				// A moving body next to a still one takes the whole ease.
				const double Share = Left.bMoving && Right.bMoving ? 0.5 : 1.0;
				const float Speed = static_cast<float>(Share * Tuning.Gain * Overlap);
				if (Left.bMoving)
				{
					FDatVector& LeftVelocity = Velocities[Left.Id];
					LeftVelocity.X -= static_cast<float>(DirectionX) * Speed;
					LeftVelocity.Y -= static_cast<float>(DirectionY) * Speed;
				}
				if (Right.bMoving)
				{
					FDatVector& RightVelocity = Velocities[Right.Id];
					RightVelocity.X += static_cast<float>(DirectionX) * Speed;
					RightVelocity.Y += static_cast<float>(DirectionY) * Speed;
				}
			}
		}
		for (auto& [Id, Velocity] : Velocities)
		{
			const float Speed = std::hypot(Velocity.X, Velocity.Y);
			if (Speed > Tuning.MaxSpeed)
			{
				Velocity.X *= Tuning.MaxSpeed / Speed;
				Velocity.Y *= Tuning.MaxSpeed / Speed;
			}
		}
		return Velocities;
	}
}
