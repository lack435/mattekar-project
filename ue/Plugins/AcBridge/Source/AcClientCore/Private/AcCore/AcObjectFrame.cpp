#include "AcObjectFrame.h"

#include <cmath>

namespace AcCore::ObjectFrame
{
	static FDatFrame Multiply(const FDatFrame& Left, const FDatFrame& Right)
	{
		const double LeftW = Left.W;
		const double LeftX = Left.X;
		const double LeftY = Left.Y;
		const double LeftZ = Left.Z;
		const float W = static_cast<float>(LeftW * Right.W - LeftX * Right.X - LeftY * Right.Y - LeftZ * Right.Z);
		const float X = static_cast<float>(LeftW * Right.X + LeftY * Right.Z + LeftX * Right.W - LeftZ * Right.Y);
		const float Y = static_cast<float>(LeftY * Right.W + LeftZ * Right.X + (LeftW * Right.Y - LeftX * Right.Z));
		const float Z = static_cast<float>(LeftZ * Right.W + (LeftW * Right.Z + LeftX * Right.Y - LeftY * Right.X));
		const double Length = std::sqrt(static_cast<double>(W) * W + static_cast<double>(X) * X
			+ static_cast<double>(Y) * Y + static_cast<double>(Z) * Z);
		// A rotation that is not finite never spreads: the player's own frame goes back to the server.
		if (Length <= Epsilon || !std::isfinite(Length))
		{
			return Identity;
		}
		return {{}, static_cast<float>(W / Length), static_cast<float>(X / Length),
			static_cast<float>(Y / Length), static_cast<float>(Z / Length)};
	}

	static FDatVector RotateAndAdd(const FDatFrame& Frame, const FDatVector& Vector, const FDatVector& Origin)
	{
		const double W = Frame.W;
		const double X = Frame.X;
		const double Y = Frame.Y;
		const double Z = Frame.Z;
		const float Matrix[3][3] = {
			{static_cast<float>(1.0 - 2.0 * (Y * Y + Z * Z)), static_cast<float>(2.0 * (X * Y - W * Z)),
				static_cast<float>(2.0 * (X * Z + W * Y))},
			{static_cast<float>(2.0 * (X * Y + W * Z)), static_cast<float>(1.0 - 2.0 * (X * X + Z * Z)),
				static_cast<float>(2.0 * (Y * Z - W * X))},
			{static_cast<float>(2.0 * (X * Z - W * Y)), static_cast<float>(2.0 * (Y * Z + W * X)),
				static_cast<float>(1.0 - 2.0 * (X * X + Y * Y))},
		};
		const double VectorX = Vector.X;
		const double VectorY = Vector.Y;
		const double VectorZ = Vector.Z;
		return {
			static_cast<float>(Matrix[0][2] * VectorZ + Matrix[0][0] * VectorX + Matrix[0][1] * VectorY + Origin.X),
			static_cast<float>(Matrix[1][2] * VectorZ + Matrix[1][0] * VectorX + Matrix[1][1] * VectorY + Origin.Y),
			static_cast<float>(Matrix[2][2] * VectorZ + Matrix[2][0] * VectorX + Matrix[2][1] * VectorY + Origin.Z),
		};
	}

	FDatVector Rotate(const FDatFrame& Frame, const FDatVector& Vector)
	{
		return RotateAndAdd(Frame, Vector, {});
	}

	FDatFrame Combine(const FDatFrame& Parent, const FDatFrame& Local)
	{
		FDatFrame Result = Multiply(Parent, Local);
		Result.Origin = RotateAndAdd(Parent, Local.Origin, Parent.Origin);
		return Result;
	}

	FDatFrame Relative(const FDatFrame& Parent, const FDatFrame& Target, const FDatVector& WorldOffset)
	{
		const FDatFrame Inverse{{}, Parent.W, -Parent.X, -Parent.Y, -Parent.Z};
		FDatFrame Result = Multiply(Inverse, Target);
		Result.Origin = Rotate(Inverse, WorldOffset);
		return Result;
	}

	FDatFrame Remove(const FDatFrame& Combined, const FDatFrame& Local)
	{
		FDatFrame Result = Multiply(Combined, {{}, Local.W, -Local.X, -Local.Y, -Local.Z});
		Result.Origin = RotateAndAdd(Result, {-Local.Origin.X, -Local.Origin.Y, -Local.Origin.Z}, Combined.Origin);
		return Result;
	}

	void RotateWorld(FDatFrame& Frame, const FDatVector& AxisAngle)
	{
		const double X = AxisAngle.X;
		const double Y = AxisAngle.Y;
		const double Z = AxisAngle.Z;
		const double LengthSquared = X * X + Y * Y + Z * Z;
		if (LengthSquared < static_cast<double>(Epsilon) * Epsilon)
		{
			return;
		}
		const double Length = std::sqrt(LengthSquared);
		const double Sine = std::sin(0.5 * Length) * static_cast<float>(1.0 / Length);
		const FDatVector Origin = Frame.Origin;
		Frame = Multiply({{}, static_cast<float>(std::cos(0.5 * Length)), static_cast<float>(X * Sine),
			static_cast<float>(Y * Sine), static_cast<float>(Z * Sine)}, Frame);
		Frame.Origin = Origin;
	}

	FDatVector GetOffset(const FTransitionPosition& Start, const FTransitionPosition& End)
	{
		const int32_t BlockX = static_cast<int32_t>(End.CellId >> 24) - static_cast<int32_t>(Start.CellId >> 24);
		const int32_t BlockY = static_cast<int32_t>((End.CellId >> 16) & 0xffu)
			- static_cast<int32_t>((Start.CellId >> 16) & 0xffu);
		return {static_cast<float>(BlockX * 192.0 + End.Origin.X - Start.Origin.X),
			static_cast<float>(BlockY * 192.0 + End.Origin.Y - Start.Origin.Y), End.Origin.Z - Start.Origin.Z};
	}

	double LengthSquared(const FDatVector& Vector)
	{
		const double X = Vector.X;
		const double Y = Vector.Y;
		const double Z = Vector.Z;
		return X * X + Y * Y + Z * Z;
	}

	FDatVector ScaleVector(const FDatVector& Vector, double Scale)
	{
		return {static_cast<float>(Vector.X * Scale), static_cast<float>(Vector.Y * Scale),
			static_cast<float>(Vector.Z * Scale)};
	}

	void SetFacing(FDatFrame& Frame, const FDatVector& Direction)
	{
		const double Horizontal = std::hypot(static_cast<double>(Direction.X), static_cast<double>(Direction.Y));
		if ((Horizontal == 0.0 && Direction.Z == 0.0f) || !std::isfinite(Horizontal) || !std::isfinite(Direction.Z))
		{
			return;
		}
		const double Yaw = std::atan2(-static_cast<double>(Direction.X), static_cast<double>(Direction.Y)) * 0.5;
		const double Pitch = std::atan2(static_cast<double>(Direction.Z), Horizontal) * 0.5;
		Frame.W = static_cast<float>(std::cos(Yaw) * std::cos(Pitch));
		Frame.X = static_cast<float>(std::cos(Yaw) * std::sin(Pitch));
		Frame.Y = static_cast<float>(std::sin(Yaw) * std::sin(Pitch));
		Frame.Z = static_cast<float>(std::sin(Yaw) * std::cos(Pitch));
	}

	void CopyHeading(FDatFrame& Frame, const FDatFrame& HeadingSource)
	{
		const FDatVector Forward = Rotate(HeadingSource, {0, 1, 0});
		const double Angle = std::atan2(static_cast<double>(Forward.Y), static_cast<double>(Forward.X));
		const float Up = Rotate(Frame, {0, 1, 0}).Z;
		SetFacing(Frame, {static_cast<float>(std::cos(Angle)), static_cast<float>(std::sin(Angle)), Up});
	}
}
