#include "AcCreatureWaterBasin.h"

#include "Math/UnrealMathUtility.h"

namespace
{
	// A section of a sheet or a free stream. Travel is its age on the foam clock.
	struct FWaterSection
	{
		FVector Center = FVector::ZeroVector;
		FVector Across = FVector::ForwardVector;
		FVector Face = FVector::RightVector;
		double Width = 0.0;
		double Travel = 0.0;
		double Tear = 0.0;
		double Foam = 0.0;
		double Visibility = 1.0;
	};
}

static constexpr int32 WaterRows = 21;
static constexpr int32 WaterColumns = 9;
static constexpr double WaterGravity = 980.0;
static constexpr double ReleaseCarry = 0.42;
// Match water_flow_time in the material builder.
static constexpr double WaterFlowRate = 0.65;
static constexpr double ShinHeight = 70.0;
static constexpr double FilmSpeed = 100.0;
static constexpr double FilmTravelScale = 2.45;

static double FlightTime(double Drop, double Speed, double Acceleration = WaterGravity)
{
	return (FMath::Sqrt(Speed * Speed + 2.0 * Acceleration * FMath::Max(0.0, Drop)) - Speed) / Acceleration;
}

void FAcCreatureWaterBasinSim::Reset(int32 Seed)
{
	Streams.Reset();
	Contacts.Reset();
	Springs.Reset();
	PhaseOffset = FMath::Frac(static_cast<double>(static_cast<uint32>(Seed)) * 0.61803398875) * 17.0;
}

void FAcCreatureWaterBasinSim::FStream::Record(const FRelease& Origin, double Scale)
{
	FRelease Next = Origin;
	if (!History.IsEmpty())
	{
		const FRelease& Last = History.Last();
		const double Delta = Next.Time - Last.Time;
		const FVector Move = Next.Position - Last.Position;
		if (Delta <= 0.0)
		{
			return;
		}
		if (Move.SizeSquared() > FMath::Square(155.0 * Scale) || Delta > 0.24)
		{
			History.Reset();
		}
		else
		{
			Next.Velocity = FMath::Lerp(Last.Velocity, Move / Delta, 1.0 - FMath::Exp(-22.0 * Delta))
				.GetClampedToMaxSize(410.0 * Scale);
		}
	}
	// Keep at most one sample per 1/90 s, plus the current tip. Preserve the previous
	// interval for interpolation even if the rendering frame rate is very low.
	if (History.Num() >= 2 && Next.Time - History.Last(1).Time < 1.0 / 90.0)
	{
		History.Last() = Next;
	}
	else
	{
		History.Add(Next);
	}
	while (History.Num() > 2 && History[1].Time < Next.Time - 1.0)
	{
		History.RemoveAt(0, 1, EAllowShrinking::No);
	}
}

FAcCreatureWaterBasinSim::FRelease FAcCreatureWaterBasinSim::FStream::Sample(double Time) const
{
	for (int32 Index = History.Num() - 1; Index > 0; --Index)
	{
		const FRelease& Earlier = History[Index - 1];
		const FRelease& Later = History[Index];
		if (Earlier.Time <= Time)
		{
			const double Weight = FMath::Clamp((Time - Earlier.Time) / (Later.Time - Earlier.Time), 0.0, 1.0);
			return {Time, FMath::Lerp(Earlier.Position, Later.Position, Weight),
				FMath::Lerp(Earlier.Velocity, Later.Velocity, Weight),
				FMath::Lerp(Earlier.Across, Later.Across, Weight).GetSafeNormal(UE_SMALL_NUMBER, Later.Across)};
		}
	}
	return History[0];
}

// Give each sheet a rippled cross section. The same time of release drives the shape,
// the ragged borders and the fine foam in the material. Features accelerate together.
template<typename SectionFunction>
static void AppendWaterSheet(FAcWaterBasinMeshBuffers& OutMesh, double Seconds, double Phase,
	double Scale, const SectionFunction& SectionAt)
{
	const int32 Start = OutMesh.Positions.Num();
	for (int32 Row = 0; Row < WaterRows; ++Row)
	{
		const double Progress = static_cast<double>(Row) / (WaterRows - 1);
		const FWaterSection Section = SectionAt(Progress);
		const double Age = Section.Travel;
		const double Pulse = Phase + (Seconds - Age) * 5.6;
		const double Surge = FMath::Sin(Pulse) + 0.55 * FMath::Cos(1.73 * Pulse + Phase);
		const double Width = Section.Width * (1.0 + 0.17 * Surge);
		const FVector Mid = Section.Center + Section.Across * (Width * (0.15 + 0.24 * Section.Tear) * FMath::Sin(Pulse * 0.67));
		for (int32 Column = 0; Column < WaterColumns; ++Column)
		{
			const double U = static_cast<double>(Column) / (WaterColumns - 1);
			const double Lateral = U * 2.0 - 1.0;
			const double Fold = FMath::Sin(U * 14.0 + Phase + Surge * 1.4)
				+ 0.55 * FMath::Sin(U * 27.0 - Pulse * 1.72);
			const double Depth = Width * (0.22 * Fold - Lateral * Lateral * 0.46 + Surge * 0.14);
			const double Fray = Scale * Section.Tear * (3.8 * Fold + 2.5 * FMath::Sin(Pulse + Column));
			OutMesh.Positions.Add(Mid + Section.Across * (Width * Lateral) + Section.Face * Depth
				+ FVector::UpVector * Fray);
			OutMesh.Uvs.Emplace(U + Phase, Age);
			const double Edge = FMath::Abs(Lateral);
			const double Crest = FMath::Clamp(Section.Foam + Fold * 0.11 + Surge * 0.08 + Edge * 0.13, 0.0, 1.0);
			const double Coverage = Section.Visibility * (1.0 - FMath::SmoothStep(0.70, 1.0, Edge));
			OutMesh.Colors.Emplace(Crest, 0.0, Section.Tear, Coverage);
		}
	}
	for (int32 Row = 0; Row < WaterRows; ++Row)
	{
		for (int32 Column = 0; Column < WaterColumns; ++Column)
		{
			const int32 Vertex = Start + Row * WaterColumns + Column;
			const FVector Across = OutMesh.Positions[Vertex + (Column < WaterColumns - 1 ? 1 : 0)]
				- OutMesh.Positions[Vertex - (Column > 0 ? 1 : 0)];
			const FVector Along = OutMesh.Positions[Vertex + (Row < WaterRows - 1 ? WaterColumns : 0)]
				- OutMesh.Positions[Vertex - (Row > 0 ? WaterColumns : 0)];
			OutMesh.Normals.Add(FVector::CrossProduct(Across, Along).GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector));
			OutMesh.Tangents.Emplace(Across.GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector), false);
		}
	}
}

// Roll the same fixed grid into rings for free-falling water. A ribbon
// turning edge-on folds into a bright straight line, especially on a swing.
template<typename SectionFunction>
static void AppendWaterStream(FAcWaterBasinMeshBuffers& OutMesh, double Seconds, double Phase,
	double Scale, const SectionFunction& SectionAt)
{
	FWaterSection Flow[WaterRows];
	for (int32 Row = 0; Row < WaterRows; ++Row)
	{
		Flow[Row] = SectionAt(static_cast<double>(Row) / (WaterRows - 1));
		if (Row > 0)
		{
			// A rapid turn can leave a gap. Close both ends, leaving the
			// detached water below it in flight.
			const double Separation = FVector::Distance(Flow[Row - 1].Center, Flow[Row].Center) / Scale;
			const double Joined = 1.0 - FMath::SmoothStep(11.0, 24.0, Separation);
			Flow[Row - 1].Visibility *= Joined;
			Flow[Row].Visibility *= Joined;
		}
	}

	// Round off kinks from discrete rig samples without pulling the stream
	// across a gap. Pinching the radius gives the ends a real silhouette.
	FVector Centers[WaterRows];
	double Radii[WaterRows] = {};
	for (int32 Row = 0; Row < WaterRows; ++Row)
	{
		const FWaterSection& Section = Flow[Row];
		Centers[Row] = Section.Center;
		if (Row > 0 && Row + 1 < WaterRows)
		{
			const double Joined = FMath::Min3(Section.Visibility, Flow[Row - 1].Visibility, Flow[Row + 1].Visibility);
			Centers[Row] += (Flow[Row - 1].Center + Flow[Row + 1].Center - 2.0 * Section.Center) * (0.25 * Joined);
		}
		Radii[Row] = Section.Width * FMath::Sqrt(Section.Visibility);
	}

	// Carry the cross section along the curve, independent of the camera.
	FVector Across = Flow[0].Across;
	for (int32 Row = 0; Row < WaterRows; ++Row)
	{
		const FWaterSection& Section = Flow[Row];
		const int32 Before = FMath::Max(0, Row - 1);
		const int32 After = FMath::Min(WaterRows - 1, Row + 1);
		const FVector Span = Centers[After] - Centers[Before];
		const FVector Along = Span.GetSafeNormal(UE_SMALL_NUMBER, -FVector::UpVector);
		const FVector Face = FVector::CrossProduct(Across, Along).GetSafeNormal(UE_SMALL_NUMBER, Section.Face);
		Across = FVector::CrossProduct(Along, Face).GetSafeNormal(UE_SMALL_NUMBER, Section.Across);
		const double Slope = (Radii[After] - Radii[Before]) / FMath::Max(Scale, Span.Size());
		const double Wave = Phase + (Seconds - Section.Travel) * 16.0;
		for (int32 Column = 0; Column < WaterColumns; ++Column)
		{
			// The final vertex repeats the first, including its shading and UV.
			const double Angle = (Column % (WaterColumns - 1)) * (UE_DOUBLE_TWO_PI / (WaterColumns - 1));
			const double X = FMath::Sin(Angle);
			const double Y = FMath::Cos(Angle);
			const FVector Radial = Across * X + Face * Y;
			const double Flute = 0.16 * FMath::Sin(2.0 * Angle + Wave) + 0.09 * FMath::Cos(3.0 * Angle - 1.6 * Wave);
			OutMesh.Positions.Add(Centers[Row] + Radial * (Radii[Row] * (1.0 + Flute)));
			OutMesh.Normals.Add((Radial - Along * Slope).GetSafeNormal(UE_SMALL_NUMBER, Radial));
			OutMesh.Tangents.Emplace(Across * Y - Face * X, false);
			OutMesh.Uvs.Emplace(Phase + 0.38 * X + 0.12 * Y, Section.Travel);
			OutMesh.Colors.Emplace(FMath::Clamp(Section.Foam + Flute, 0.0, 1.0), 0.0, Section.Tear, Section.Visibility);
		}
	}
}

// Use one grid for three independent drops. Their poles collapse to points
// with zero coverage, so the triangles between drops are invisible.
template<typename SectionFunction>
static void AppendWaterDrops(FAcWaterBasinMeshBuffers& OutMesh, double Seconds, double Phase, double Duration,
	const SectionFunction& SectionAt)
{
	constexpr int32 Count = 3;
	constexpr int32 Rows = WaterRows / Count;
	static_assert(Rows * Count == WaterRows);
	for (int32 Drop = 0; Drop < Count; ++Drop)
	{
		// Advance the age with the world clock. Each drop keeps the same
		// release instant (and therefore its momentum) for its whole flight.
		const double Seed = Phase + 2.38 * Drop;
		const double Cycle = Seconds / Duration + Seed;
		const double T = Cycle - FMath::FloorToDouble(Cycle);
		const FWaterSection Section = SectionAt(T);
		const double Radius = Section.Width * (0.5 + 0.22 * FMath::Sin(Seed + FMath::FloorToDouble(Cycle) * 1.72));
		const double Elongation = 1.2 + 1.1 * T;
		const double Visibility = Section.Visibility * FMath::SmoothStep(0.12, 0.31, T) * (1.0 - FMath::SmoothStep(0.82, 1.0, T));
		for (int32 Row = 0; Row < Rows; ++Row)
		{
			const double Pitch = Row * (UE_DOUBLE_PI / (Rows - 1));
			const double Height = FMath::Cos(Pitch);
			const double Width = FMath::Sin(Pitch);
			const double Coverage = (Row == 0 || Row == Rows - 1) ? 0.0 : Visibility;
			for (int32 Column = 0; Column < WaterColumns; ++Column)
			{
				const double Angle = (Column % (WaterColumns - 1)) * (UE_DOUBLE_TWO_PI / (WaterColumns - 1));
				const FVector Radial(FMath::Sin(Angle), FMath::Cos(Angle), 0.0);
				OutMesh.Positions.Add(Section.Center + (Radial * Width + FVector::UpVector * (Height * Elongation)) * Radius);
				OutMesh.Normals.Add((Radial * Width + FVector::UpVector * (Height / Elongation)).GetSafeNormal());
				OutMesh.Tangents.Emplace(FVector(Radial.Y, -Radial.X, 0.0), false);
				OutMesh.Uvs.Emplace(Seed + 0.10 * Width * Radial.X, Section.Travel - 0.025 * Height);
				OutMesh.Colors.Emplace(0.57, 0.0, 0.16, Coverage);
			}
		}
	}
}

// A fast lip outruns the released water. Shorten only the part still
// connected to the body. The detached drops keep their original flight.
static double FreeStreamBreakFraction(double StillFraction, const FVector& Velocity, double Scale, double Duration)
{
	const double SlipSpeed = (1.0 - ReleaseCarry) * Velocity.Size() / Scale;
	const double MaxSlip = 11.0 + 7.0 * StillFraction;
	return FMath::Min(StillFraction, MaxSlip / FMath::Max(1.0, SlipSpeed * Duration));
}

// Water pours freely over the chest lip.
// Keep its motion in world time, with a matching age on the slower foam clock.
void FAcCreatureWaterBasinSim::FStream::AppendChestFall(FAcWaterBasinMeshBuffers& OutMesh, const FVector& Front,
	double Scale, double Seconds, double Seed, double GroundZ) const
{
	constexpr double Speed = 56.0;
	constexpr double Drop = 99.0;
	const double Duration = FlightTime(Drop, Speed);
	// Place the outlets just under the curved chest surface. Once a
	// parcel leaves its outlet only gravity changes its velocity.
	struct FOutlet
	{
		double Offset;
		double Depth;
		double Radius;
		double LateralSpeed;
	};
	constexpr FOutlet Outlets[] = {
		{-21.0, -4.0, 3.6, 15.0}, {-7.0, -0.5, 2.1, -6.0},
		{2.0, 1.5, 4.8, -4.0}, {20.0, -2.5, 3.1, -11.0},
		{0.0, -61.0, 3.4, 0.0}
	};
	for (int32 Lane = 0; Lane < UE_ARRAY_COUNT(Outlets); ++Lane)
	{
		const FOutlet& Outlet = Outlets[Lane];
		const bool bBack = Lane == 4;
		const bool bCenter = Lane == 2;
		const double Phase = Seed + 2.19 * Lane;
		const auto SectionAt = [&](double T, bool bDrop)
		{
			const double Age = T * Duration;
			const double ReleaseTime = Seconds - Age;
			const FRelease Released = Sample(ReleaseTime);
			const double Distance = Age * (Speed + WaterGravity * Age * 0.5);
			const double Progress = Distance / Drop;
			const double FlowTime = WaterFlowRate * ReleaseTime;
			const double Fold = FMath::Sin(Phase + 4.9 * FlowTime);
			// Sample at release so the fork travels down the stream. A full
			// side channel feeds the main fall, then pinches off as it drains.
			const double Swell = FMath::Cos(Phase + (5.4 + 0.37 * Lane) * FlowTime + 0.72 * Fold);
			const double Feed = FMath::SmoothStep(-0.72, 0.74, Swell);
			const FVector Forward = FVector::CrossProduct(FVector::UpVector, Released.Across)
				.GetSafeNormal(UE_SMALL_NUMBER, Front);
			const FVector Face = bBack ? -Forward : Forward;
			const FVector Falling = Released.Position + Released.Velocity * (Age * ReleaseCarry)
				- FVector::UpVector * (Scale * Distance);

			const double Reach = Age * (19.0 + 5.0 * Fold);
			const double CrossSpeed = Outlet.LateralSpeed * (0.4 + 0.7 * Feed) + 6.0 * Fold;
			const double Drift = Outlet.Offset + 1.5 * Fold + Age * CrossSpeed;
			FWaterSection Section;
			Section.Center = Falling + Scale * (Released.Across * Drift + Forward * Outlet.Depth + Face * Reach);
			Section.Across = Released.Across;
			Section.Face = Face;
			Section.Travel = WaterFlowRate * Age;
			Section.Visibility = FMath::SmoothStep(0.0, 8.0 * Scale, Section.Center.Z - GroundZ);

			// Conserve flow as the stream accelerates. Thin patches leave
			// the lip at different times and open into gaps on the way down.
			const double Ripple = FMath::Sin(ReleaseTime * 17.0 + Phase + 1.4 * Fold)
				+ 0.52 * FMath::Sin(ReleaseTime * 29.0 - Phase);
			const double Flux = FMath::SmoothStep(-1.12, 0.86, Ripple + 0.52 * Swell);
			const double Neck = (1.0 - Flux) * FMath::SmoothStep(0.02, bCenter ? 0.48 : 0.28, Progress);
			// A weak pulse separates sooner. Beads inherit the outlet and
			// momentum of the part of the stream that pinched off.
			const double Breakup = FreeStreamBreakFraction((bCenter ? 0.58 : 0.37) + 0.16 * Feed + 0.12 * Flux,
				Released.Velocity, Scale, Duration);
			const double Detached = FMath::SmoothStep(Breakup - 0.12, Breakup + 0.08, T);
			if (bDrop)
			{
				Section.Width = Scale * Outlet.Radius * (0.30 + 0.16 * Flux);
				Section.Visibility *= FMath::Max(Detached, Neck);
				return Section;
			}
			const double Taper = FMath::Sqrt(Speed / (Speed + WaterGravity * Age));
			const double Beading = FMath::Sin(ReleaseTime * 44.0 + Phase + Ripple);
			Section.Width = Scale * Outlet.Radius * Taper * (0.78 + 0.48 * Flux - 0.38 * Neck + 0.16 * Beading);
			Section.Tear = 0.21 + 0.48 * Progress + 0.30 * Neck;
			Section.Foam = (bCenter ? 0.38 : 0.24) + 0.29 * Flux + 0.16 * Neck;
			if (!bCenter && !bBack)
			{
				const double Shutoff = 1.0 - FMath::SmoothStep(0.18, 0.89, T);
				Section.Visibility *= FMath::Lerp(Shutoff * Shutoff, 1.0, Feed);
			}
			Section.Visibility *= (1.0 - FMath::SmoothStep(bCenter ? 0.61 : 0.42, 0.92, Neck)) * (1.0 - Detached);
			Section.Visibility *= (bBack ? 0.60 : 0.94) * FMath::SmoothStep(0.0, 0.16, T);
			return Section;
		};
		AppendWaterStream(OutMesh, WaterFlowRate * Seconds, Phase, Scale, [&](double T)
		{
			return SectionAt(T, false);
		});
		if (!bBack)
		{
			AppendWaterDrops(OutMesh, Seconds, Phase, Duration, [&](double T)
			{
				return SectionAt(T, true);
			});
		}
	}
}

// A thin lip surges away from the guiding surface, falls, then fragments.
// Sample the same wave at the time each row left the lip. Only the leading
// edge of the swell sheds spray, with the momentum of that patch of water.
static void AppendBreakingLip(FAcWaterBasinMeshBuffers& OutMesh, FAcWaterSplashSource& OutSpray,
	const FVector& Origin, const FVector& Outward, const FVector& Across,
	const FVector& Motion, double Scale, double Seconds, double Seed, double GroundZ, bool bKnee)
{
	const double Frequency = bKnee ? 4.4 : 3.6;
	const auto SwellAt = [&](double Time)
	{
		const double Phase = Time * Frequency + Seed;
		return FMath::SmoothStep(-0.65, 1.04, FMath::Sin(Phase) + 0.33 * FMath::Sin(1.63 * Phase + Seed));
	};
	const auto ExitVelocity = [&](double Swell)
	{
		const double SideSpeed = (bKnee ? 42.0 : 46.0) * (0.41 + 0.59 * Swell);
		// On the knees the water is already descending when it clears the joint.
		const double Lift = bKnee ? -54.0 + 39.0 * Swell : -86.0;
		return (Outward * SideSpeed + FVector::UpVector * Lift) * Scale;
	};
	// Knee impacts throw spray immediately. At the wrist it comes off
	// the stretched outer film after the water has fallen past the hand.
	const double SprayAge = bKnee ? 0.0 : 0.17;
	const double Swell = SwellAt(Seconds - SprayAge);
	const FVector Edge = Origin + Outward * (Scale * 4.0 * Swell);
	const FVector Gravity = -FVector::UpVector * (WaterGravity * Scale);
	OutSpray.WorldPosition = Edge + (ExitVelocity(Swell) + Gravity * (0.5 * SprayAge)) * SprayAge
		- Motion * (0.24 * SprayAge);
	OutSpray.WorldVelocity = ExitVelocity(Swell) + Gravity * SprayAge + Motion * 0.68;
	if (bKnee)
	{
		// The outer edge shears off faster than the runback on the shin.
		OutSpray.WorldVelocity += (Outward * 14.0 + FVector::UpVector * 28.0) * (Scale * Swell);
	}
	OutSpray.Intensity = static_cast<float>(FMath::SmoothStep(0.42, 0.94, Swell)
		* FMath::SmoothStep(0.0, 12.0 * Scale, OutSpray.WorldPosition.Z - GroundZ) * (bKnee ? 0.75 : 0.68));
	OutSpray.RadiusCm = static_cast<float>(Scale * (bKnee ? 7.0 : 4.0));

	for (int32 Lane = 0; Lane < 2; ++Lane)
	{
		const double Duration = (bKnee ? 0.22 : 0.29) + 0.04 * Lane;
		const double Side = Lane == 0 ? 1.0 : -1.0;
		AppendWaterSheet(OutMesh, Seconds, Seed + 2.35 * Lane, Scale, [&](double T)
		{
			const double Age = Duration * T;
			const double Wave = SwellAt(Seconds - Age);
			const double Reach = Wave * (4.0 - 2.0 * Lane);
			const double Split = Side * (3.0 + T * (5.0 + 4.0 * Wave));
			FWaterSection Section;
			Section.Center = Origin + (Outward * Reach + Across * Split) * Scale
				+ ExitVelocity(Wave) * (Age * (1.0 - 0.26 * Lane))
				+ Gravity * (0.5 * Age * Age)
				- Motion * (0.24 * Age * T);
			Section.Across = (Across + Outward * (0.62 * Side * T)).GetSafeNormal();
			Section.Face = (Outward + Across * Side * 0.48).GetSafeNormal();
			Section.Width = Scale * 7.0 * (1.0 - 0.79 * T) * (0.52 + 0.64 * Wave);
			Section.Travel = Age;
			Section.Tear = bKnee ? 0.44 + 0.56 * T : 0.22 + 0.77 * T;
			Section.Foam = (bKnee ? 0.32 : 0.53) + 0.27 * Wave;
			Section.Visibility = FMath::SmoothStep(0.0, 0.11, T) * (1.0 - FMath::SmoothStep(0.54, 1.0, T))
				* FMath::SmoothStep(0.09, 0.72, Wave) * FMath::SmoothStep(0.0, 6.0 * Scale, Section.Center.Z - GroundZ);
			return Section;
		});
	}
}

// Bridge the moving torso and upper arm with an open, rolling crest. Its top
// edge can pull free of the arm and then fall back under its own weight.
static void AppendShoulderFlow(FAcWaterBasinMeshBuffers& OutMesh, FAcWaterSplashSource& OutSpray,
	const FVector& Motion, const FVector& Wake, const FVector& Inlet,
	const FVector& Rim, const FVector& Outward, const FVector& Front, const FVector& Up,
	double Seconds, double Seed, double Scale)
{
	const FVector Control = Rim + (Outward * 19.0 + Up * 8.0) * Scale + Wake;
	const FVector Elbow = Rim + (Outward * 25.0 - Up * 94.0) * Scale;
	const auto AlongArch = [&](double T, double Angle, double Age)
	{
		const double Travel = T * 0.99;
		const double S = T * (0.66 + 0.34 * T);
		const FVector A = FMath::Lerp(Inlet, Control, S);
		const FVector B = FMath::Lerp(Control, Elbow, S);
		const FVector Axis = FMath::Lerp(A, B, S);
		const FVector Tangent = (B - A).GetSafeNormal(UE_SMALL_NUMBER, -Up);
		const FVector Outer = (Up * FVector::DotProduct(Outward, Tangent) - Outward * FVector::DotProduct(Up, Tangent))
			.GetSafeNormal(UE_SMALL_NUMBER, Outward);
		const double Wave = (Seconds - Age - Travel) * 5.1 + Seed + 0.7 * Angle;
		const double Roll = FMath::Sin(Wave) + 0.46 * FMath::Sin(Wave * 1.72 + Seed);
		const double Arch = FMath::Sin(T * UE_DOUBLE_PI);
		const double Lift = FMath::Max(0.0, Roll) * Arch;
		// The top overtakes the foot of a wave as it steepens.
		const double Curl = FMath::SmoothStep(0.12, 1.28, Lift) * FMath::Sin(Angle);
		const double Tilt = Angle + 0.19 * Roll - 0.34 * Curl;
		FWaterSection Section;
		Section.Face = Front * FMath::Cos(Tilt) + Outer * FMath::Sin(Tilt);
		Section.Across = Outer * FMath::Cos(Tilt) - Front * FMath::Sin(Tilt);
		const double Radius = 10.0 + Arch * 5.5 + Roll * 3.6 + Lift * 4.3;
		Section.Center = Axis + (Section.Face * Radius + (Tangent * 10.0 + Up * 5.5) * Curl) * Scale;
		Section.Width = Scale * (11.5 + 4.5 * Arch - 3.5 * Lift - 3.0 * Curl);
		Section.Travel = Travel;
		Section.Tear = FMath::Clamp(0.16 + 0.35 * Lift + 0.27 * S, 0.0, 1.0);
		// Let the water clear behind the moving crest. Only a steep lip
		// should feed the outer spray, even along the top of the shoulder.
		Section.Foam = 0.20 + 0.32 * Lift + 0.07 * FMath::Sin(Angle) + 0.20 * Curl;
		Section.Visibility = FMath::SmoothStep(0.0, 0.17, T) * (1.0 - FMath::SmoothStep(0.73, 1.0, T));
		return Section;
	};
	for (int32 Lane = 0; Lane < 5; ++Lane)
	{
		const double Angle = Lane * UE_DOUBLE_PI / 4.0;
		AppendWaterSheet(OutMesh, Seconds, Seed + Lane * 1.23, Scale, [&](double T)
		{
			return AlongArch(T, Angle, 0.0);
		});
	}

	// The film stays on the arm. Only the tips of a crest pull free,
	// gathering into narrow streams that thin as they accelerate.
	for (int32 Lane = 0; Lane < 3; ++Lane)
	{
		const double Phase = Seed + 2.04 * Lane;
		const double Angle = 0.74 + Lane * 0.69;
		const double Duration = 0.42 - 0.045 * Lane;
		AppendWaterStream(OutMesh, Seconds, Phase, Scale, [&](double T)
		{
			const double Age = T * Duration;
			const double Start = 0.37 + 0.12 * Lane + 0.055 * FMath::Sin((Seconds - Age) * 2.4 + Phase);
			const FWaterSection Source = AlongArch(Start, Angle, Age);
			const double Break = FMath::SmoothStep(0.44, 0.78, Source.Foam);
			const double Speed = 42.0 + 14.0 * Break;
			const FVector Velocity = (Outward * (22.0 + 24.0 * Break) + Source.Face * (10.0 + 13.0 * Break)
				- FVector::UpVector * Speed) * Scale;
			if (Lane == 1 && T == 0.0)
			{
				OutSpray.WorldPosition = Source.Center;
				OutSpray.WorldVelocity = Motion * 0.62 + Velocity;
				OutSpray.Intensity = static_cast<float>(0.53 * Break);
				OutSpray.RadiusCm = static_cast<float>(6.0 * Scale);
			}
			FWaterSection Section;
			Section.Center = Source.Center + (Velocity - Motion * 0.14) * Age
				- FVector::UpVector * (0.5 * WaterGravity * Scale * Age * Age);
			Section.Across = Source.Across;
			Section.Face = Source.Face;
			Section.Width = Scale * (2.2 + 2.6 * Break) * FMath::Sqrt(Speed / (Speed + WaterGravity * Age));
			Section.Travel = Source.Travel + Age;
			Section.Tear = 0.17 + 0.74 * T;
			Section.Foam = 0.26 + 0.34 * Break + 0.12 * T;
			Section.Visibility = FMath::SmoothStep(0.0, 0.09, T) * (1.0 - FMath::SmoothStep(0.53, 1.0, T))
				* FMath::SmoothStep(0.02, 0.54, Break);
			return Section;
		});
	}
}

// Water caught by the light spreads over the basin and folds back up around
// its rim. Leave gaps between the folds. The middle stays clear for the mist.
static void AppendBasinFlow(FAcWaterBasinMeshBuffers& OutMesh, const FVector& Center,
	const FVector& Right, const FVector& Front, const FVector& Up, double Scale,
	double Seconds, double Seed, double Pull)
{
	for (int32 Lane = 0; Lane < 5; ++Lane)
	{
		const double Phase = Seed + Lane * 1.71;
		const double Side = Lane % 2 == 0 ? -1.0 : 1.0;
		const double Arc = Lane * UE_DOUBLE_TWO_PI / 5.0;
		const double Lift = 0.5 + 0.5 * FMath::Sin(Seconds * 2.4 + Phase);
		AppendWaterSheet(OutMesh, Seconds, Phase, Scale, [&](double T)
		{
			const double Travel = T * 0.64;
			const double Angle = Arc + 0.48 * FMath::Sin(Seconds * 1.14 + Phase) + Side * T * (0.46 + Pull);
			const FVector Radial = Right * FMath::Cos(Angle) + Front * FMath::Sin(Angle);
			const FVector Around = Front * FMath::Cos(Angle) - Right * FMath::Sin(Angle);
			const double Reach = FMath::Sin(T * 2.03);
			const double Radius = 5.0 + (14.0 + 8.0 * Lift + 7.0 * (1.0 - Pull)) * Reach;
			const double Curl = (6.0 + 19.0 * Pull * Lift) * FMath::SmoothStep(0.33, 1.0, T);
			const double Height = 16.0 * (1.0 - T) * (1.0 - T) + Curl;
			FWaterSection Section;
			Section.Center = Center + (Radial * Radius + Up * Height) * Scale;
			Section.Across = Around;
			Section.Face = (Radial * (T - 0.38) + Up * 0.52).GetSafeNormal();
			Section.Width = Scale * (5.0 + 8.0 * Reach);
			Section.Travel = Travel;
			Section.Tear = 0.16 + 0.64 * T;
			Section.Foam = 0.25 + 0.49 * Reach;
			Section.Visibility = FMath::SmoothStep(0.0, 0.33, T) * (1.0 - FMath::SmoothStep(0.65, 1.0, T));
			return Section;
		});
	}
}

// The basin sends some of the fall back up around the heart. Follow the
// chest when it leans, but let the current break short of a lunging torso.
static void AppendReturnCurrent(FAcWaterBasinMeshBuffers& OutMesh, const FAcWaterBasinPose& Chest,
	const FVector& Center, const FVector& Heart, const FVector& Right, const FVector& Front,
	double Scale, double Seconds, double Seed, double Pull)
{
	// Aim just inside the raised hem. As the torso lunges out of reach,
	// release the upper end rather than stretching a tether across the gap.
	const FVector Inlet = Chest.BoneWorld.TransformPosition(Chest.LocalCenter - Chest.LocalUp * 42.0);
	const FVector Reach = Inlet - Heart;
	const double Contact = 1.0 - FMath::SmoothStep(72.0 * Scale, 102.0 * Scale, Reach.Size());
	const FVector Rise = Reach.GetClampedToMaxSize(72.0 * Scale);
	for (int32 Lane = 0; Lane < 3; ++Lane)
	{
		const double Phase = Seed + Lane * UE_DOUBLE_TWO_PI / 3.0;
		const double Surge = 0.5 + 0.5 * FMath::Sin(2.1 * Seconds + Phase);
		// Stagger the crests so one stream reaches the chest while its
		// neighbours recede to the heart between pulses.
		const double Crest = Contact * FMath::SmoothStep(0.32, 0.75, Surge);
		const double Lift = FMath::Lerp(Pull * (0.45 + 0.23 * Surge), 1.0, Crest);
		// Draw separate currents from the rim. A single curve through the
		// bend keeps them climbing as they turn toward the chest.
		AppendWaterStream(OutMesh, Seconds, Phase, Scale, [&](double T)
		{
			const double Travel = T * 0.78;
			const double Release = Seconds - Travel;
			const double Wave = Phase + 4.3 * Release;
			const double Gather = 1.0 - FMath::Square(1.0 - T);
			const double Return = T * T * (2.0 - T);
			// Let the current roll around the light, then turn back into
			// the chest. Thin parcels stretch and fray on the exposed arc.
			const double Arc = FMath::Sin(Return * UE_DOUBLE_PI) * Lift;
			const double Neck = FMath::SmoothStep(-0.82, 0.78, FMath::Sin(Phase + 15.0 * Release + 0.86 * FMath::Sin(Wave))
				+ 0.36 * FMath::Sin(27.0 * Release - Phase));
			const double Twist = Phase + 1.42 * T + 0.29 * FMath::Sin(Wave) + 0.72 * Lift + 0.94 * Arc;
			const FVector Radial = Right * FMath::Cos(Twist) + Front * FMath::Sin(Twist);
			const double Radius = 18.0 - (7.0 + 5.0 * Lift) * Gather + 2.5 * FMath::Cos(Wave) + 7.0 * Return
				+ Arc * (3.0 + 2.5 * FMath::Sin(Wave * 1.73));
			const FVector Axis = FMath::Lerp(Center, Heart, Gather) + Rise * (Return * (0.08 + 0.96 * Lift));
			FWaterSection Section;
			Section.Center = Axis + Radial * (Scale * Radius);
			Section.Across = Front * FMath::Cos(Twist) - Right * FMath::Sin(Twist);
			Section.Face = Radial;
			Section.Width = Scale * (6.4 - 4.3 * T + 1.3 * FMath::Sin(Wave) + 1.9 * Return * Crest)
				* (1.0 - Arc * (0.10 + 0.63 * Neck));
			Section.Travel = Travel;
			Section.Tear = 0.11 + Return * (0.85 - 0.18 * Lift - 0.37 * Crest) + Arc * (0.22 + 0.29 * Neck);
			Section.Foam = 0.21 + 0.24 * T + 0.13 * FMath::Sin(Wave) + Arc * (0.18 + 0.23 * Neck);
			const double Fade = FMath::SmoothStep(0.47 + 0.33 * Lift + 0.10 * Crest, 1.0, T);
			Section.Visibility = FMath::SmoothStep(0.0, 0.13, T) * (1.0 - Fade) * (0.47 + 0.43 * Lift);
			return Section;
		});
	}
}

// The shin film reaches the rim before it spreads over the ground. Keep
// the older rows where they landed when the leg lifts or changes direction.
void FAcCreatureWaterBasinSim::FStream::AppendFootRunoff(FAcWaterBasinMeshBuffers& OutMesh,
	FAcWaterSplashSource& OutHit, double Side, double Radius, double Scale, double Seconds, double Seed, double GroundZ) const
{
	struct FFootfall
	{
		FVector Ground = FVector::ZeroVector;
		FVector Direction = FVector::ZeroVector;
		double Clearance = 0.0;
		double Contact = 0.0;
		double Feed = 0.0;
		double Energy = 0.0;
	};

	// Sample the patch once per row for all six directions. Mirror the roll
	// in the outer shin channel, delayed by its travel down to the sole.
	const double ShinTravel = FlightTime(ShinHeight, FilmSpeed) * FilmTravelScale;
	constexpr double SpreadSeconds = 0.78;
	FFootfall Footfalls[WaterRows];
	for (int32 Row = 0; Row < WaterRows; ++Row)
	{
		const double T = static_cast<double>(Row) / (WaterRows - 1);
		const double Age = FMath::Max(0.0, (T - 0.4) / 0.6) * SpreadSeconds;
		const FRelease Release = Age > 0.0 ? Sample(Seconds - Age) : History.Last();
		FFootfall& Patch = Footfalls[Row];
		Patch.Ground = FVector(Release.Position.X, Release.Position.Y, GroundZ + 0.9 * Scale);
		Patch.Clearance = (Release.Position.Z - GroundZ) / Scale;
		Patch.Contact = 1.0 - FMath::SmoothStep(12.0, 26.0, Patch.Clearance);
		Patch.Feed = 0.5 + 0.5 * FMath::Sin(4.6 * (WaterFlowRate * (Seconds - Age) - ShinTravel) + Seed + 1.9);

		// A planted column drains toward its outside edge. A landing ejects
		// water with the foot's momentum, and a sliding sole pushes a bow wave.
		const FVector Motion = Release.Velocity / Scale;
		const FVector Slide(Motion.X, Motion.Y, 0.0);
		const FVector Outward = (Release.Across * Side).GetSafeNormal2D();
		Patch.Direction = (Outward + Slide / 95.0).GetSafeNormal(UE_SMALL_NUMBER, Outward);
		const double Landing = FMath::SmoothStep(30.0, 215.0, -Motion.Z);
		const double Skid = FMath::SmoothStep(45.0, 220.0, Slide.Size());
		Patch.Energy = FMath::Max(Landing, 0.44 * Skid);

		// Two samples far apart belong to separate footprints. Fade both
		// edges of the connecting triangles, including the wet side of a
		// lift-off. A single dry row still stretches the adjacent film.
		if (Age > 0.0)
		{
			FFootfall& Newer = Footfalls[Row - 1];
			const double Gap = FVector::Distance(Newer.Ground, Patch.Ground) / Scale;
			const double Joined = 1.0 - FMath::SmoothStep(0.27 * Radius, 0.65 * Radius, Gap);
			Patch.Contact *= Joined;
			Newer.Contact *= Joined;
		}
	}

	// Only fresh impacts throw airborne spray. The mesh alone carries
	// the continuous runoff, including the last wash after lift-off.
	const FFootfall& Now = Footfalls[0];
	OutHit.WorldPosition = Now.Ground + (Now.Direction * Radius + FVector::UpVector * 3.0) * Scale;
	OutHit.WorldVelocity = (Now.Direction * 49.0 + FVector::UpVector * 32.0) * (Now.Energy * Scale);
	OutHit.Intensity = static_cast<float>(0.56 * Now.Contact * Now.Energy);
	OutHit.RadiusCm = static_cast<float>(FMath::Clamp(Radius * 0.44 * Scale, 6.0, 18.0));

	for (int32 Lane = 0; Lane < 6; ++Lane)
	{
		const double Angle = Lane * UE_DOUBLE_TWO_PI / 6.0;
		const FVector Radial(FMath::Cos(Angle), FMath::Sin(Angle), 0.0);
		AppendWaterSheet(OutMesh, Seconds * WaterFlowRate, Seed + Lane * 1.41, Scale, [&](double T)
		{
			const FFootfall& Patch = Footfalls[FMath::RoundToInt(T * (WaterRows - 1))];
			const double Alignment = FMath::Square(0.5 + 0.5 * FVector::DotProduct(Radial, Patch.Direction));
			const double Flow = Patch.Feed * Alignment;
			const double Surge = Patch.Energy * (0.36 + 0.64 * Alignment);
			const double Flare = FMath::SmoothStep(0.12, 0.48, T);
			const double Spread = FMath::Max(0.0, (T - 0.40) / 0.60);
			const double Reach = Radius * (0.52 + Flare * 0.46 + Spread * (1.32 - 0.32 * Spread)
				* (1.04 + 0.38 * Flow + 0.65 * Surge));
			// The wave lands quickly, then continues to spread flat and slow.
			const double Hop = FMath::Min(1.0, Spread * SpreadSeconds / 0.30);
			const double Rise = (1.2 + 2.9 * Flow + 10.0 * Surge) * 4.0 * Hop * (1.0 - Hop);
			const double Height = (12.0 + Patch.Clearance) * (1.0 - Flare) + Rise;
			const double Impact = FMath::SmoothStep(0.30, 0.46, T) * (1.0 - FMath::SmoothStep(0.53, 0.85, T));
			FWaterSection Section;
			Section.Center = Patch.Ground + Scale * (Radial * Reach + FVector::UpVector * Height);
			Section.Face = Radial;
			Section.Across = FVector::CrossProduct(Radial, FVector::UpVector);
			Section.Width = (0.55 + 0.13 * Surge) * Reach * (1.0 - 0.22 * Spread) * Scale;
			Section.Travel = FMath::Min(T, 0.40) * 0.42 + Spread * SpreadSeconds * WaterFlowRate;
			Section.Tear = 0.11 + 0.42 * Spread + 0.35 * Surge;
			Section.Foam = 0.13 + 0.36 * Impact + (0.22 * Flow + 0.48 * Surge) * Flare * (1.0 - Spread);
			Section.Visibility = Patch.Contact * (0.66 + 0.14 * Flow + 0.20 * Surge) * FMath::SmoothStep(0.04, 0.32, T)
				* (1.0 - FMath::SmoothStep(0.62, 1.0, T));
			return Section;
		});
	}
}

static void FinishWaterMesh(FAcWaterBasinMeshBuffers& OutMesh)
{
	// All strips use the same grid, including dry contacts and fully torn tails.
	if (OutMesh.TopologySignature == OutMesh.Positions.Num())
	{
		return;
	}
	OutMesh.TopologySignature = OutMesh.Positions.Num();
	OutMesh.Triangles.Reset();
	for (int32 Start = 0; Start < OutMesh.Positions.Num(); Start += WaterRows * WaterColumns)
	{
		for (int32 Row = 0; Row + 1 < WaterRows; ++Row)
		{
			for (int32 Column = 0; Column + 1 < WaterColumns; ++Column)
			{
				const int32 A = Start + Row * WaterColumns + Column;
				const int32 B = A + WaterColumns;
				OutMesh.Triangles.Append({A, B, A + 1, A + 1, B, B + 1});
			}
		}
	}
}

// The long punch throws the forearm well beyond the end of the upper arm.
// The main jet carries the punch. Smaller currents peel off and trail
// underneath it. Keep the same grids collapsed at rest.
static void AppendElbowFlow(FAcWaterBasinMeshBuffers& OutMesh, const FAcWaterBasinPose& Shoulder,
	const FAcWaterBasinPose& Forearm, const FVector& Outward, const FVector& Up,
	double Scale, double Seconds, double Seed)
{
	const FVector Root = Shoulder.BoneWorld.GetLocation();
	const double Reach = FVector::Distance(Root, Forearm.BoneWorld.GetLocation()) / Scale;
	const double Extension = FMath::SmoothStep(77.0, 104.0, Reach);
	const FVector Start = Root + (Outward * 39.0 - Up * 62.0) * Scale;
	const FVector End = Forearm.BoneWorld.TransformPosition(Forearm.LocalCenter + Forearm.LocalUp * 24.0);
	const FVector Axis = (End - Start).GetSafeNormal(UE_SMALL_NUMBER, -Up);
	const FVector Tangent = FVector::CrossProduct(Axis, Outward).GetSafeNormal(UE_SMALL_NUMBER, Up);
	const FVector Across = FVector::CrossProduct(Tangent, Axis).GetSafeNormal(UE_SMALL_NUMBER, Outward);
	const double Stretch = FMath::SmoothStep(80.0, 200.0, Reach);
	for (int32 Lane = 0; Lane < 4; ++Lane)
	{
		const bool bMain = Lane == 0;
		const double Phase = Seed + Lane * UE_DOUBLE_TWO_PI / 3.0;
		AppendWaterStream(OutMesh, Seconds, Phase, Scale, [&](double T)
		{
			const double Belly = 4.0 * T * (1.0 - T);
			const double Travel = T * (0.13 + Stretch * 0.21);
			const double Twist = Phase + 1.6 * T + 0.41 * FMath::Sin(5.0 * (Seconds - Travel) + Seed);
			const FVector Face = Tangent * FMath::Cos(Twist) + Across * FMath::Sin(Twist);
			const double Pulse = 0.5 + 0.5 * FMath::Sin(13.0 * (Seconds - Travel) + Phase - 5.0 * T);
			const double Spread = bMain ? 2.0 * Belly : 5.0 + (6.0 + 5.0 * Pulse) * Belly;
			const double Sag = (4.0 + 4.0 * Lane) * Stretch * Belly;
			const double Neck = Stretch * Belly * (1.0 - Pulse);
			FWaterSection Section;
			Section.Center = FMath::Lerp(Start, End, T) + (Face * Spread - FVector::UpVector * Sag) * Scale;
			Section.Across = FVector::CrossProduct(Axis, Face);
			Section.Face = Face;
			Section.Width = Scale * (bMain ? 12.0 - 4.5 * Neck : 5.2 - 3.4 * Neck);
			Section.Travel = Travel;
			Section.Tear = (bMain ? 0.16 : 0.34) + 0.46 * Neck;
			Section.Foam = (bMain ? 0.17 : 0.32) + 0.20 * Pulse;
			Section.Visibility = Extension * FMath::SmoothStep(0.0, 0.10, T) * (1.0 - FMath::SmoothStep(0.90, 1.0, T));
			if (!bMain)
			{
				Section.Visibility *= 1.0 - FMath::SmoothStep(0.46, 0.82, Neck);
			}
			return Section;
		});
	}
}

void FAcCreatureWaterBasinSim::FStream::AppendWristFall(FAcWaterBasinMeshBuffers& OutMesh,
	FAcWaterSplashSource& OutSpray, FAcWaterSplashSource& OutHit, const FVector& Front, const FVector& Lip,
	double Radius, double Scale, double Seconds, double Seed, double GroundZ) const
{
	constexpr double Speed = 90.0;
	constexpr double Acceleration = WaterGravity * 0.48;
	constexpr double Drop = 82.0;
	const double Duration = FlightTime(Drop, Speed, Acceleration);
	const auto FallingCenter = [&](const FRelease& Release, double Age)
	{
		// Retain tangential momentum at separation. Cap the carry of very fast melee swings.
		return Release.Position + Release.Velocity * (Age * ReleaseCarry)
			- FVector::UpVector * (Scale * Age * (Speed + Acceleration * Age * 0.5));
	};
	for (int32 Lane = -1; Lane <= 2; ++Lane)
	{
		const bool bBack = Lane == 2;
		const bool bCenter = Lane == 0;
		const double Offset = bBack ? 0.0 : Lane * Radius * 0.48;
		const double StreamRadius = bBack ? 2.6 : (bCenter ? 4.1 : 2.8);
		const double Phase = Seed + 2.19 * Lane;
		// Both the pour and its detached drops follow the same path.
		// Sample the fold at release so a falling drop keeps its heading.
		const auto SectionAt = [&](double T, bool bDrop)
		{
			const double Age = T * Duration;
			const double ReleaseTime = Seconds - Age;
			const FRelease Released = Sample(ReleaseTime);
			const double Distance = Age * (Speed + Acceleration * Age * 0.5);
			const double Progress = Distance / Drop;
			const double Fold = FMath::Sin(Phase + 4.9 * WaterFlowRate * ReleaseTime);
			const FVector Forward = FVector::CrossProduct(FVector::UpVector, Released.Across)
				.GetSafeNormal(UE_SMALL_NUMBER, Front);
			const FVector Face = bBack ? -Forward : Forward;
			FWaterSection Section;
			const FVector Falling = FallingCenter(Released, Age);
			const double Drift = Offset + 1.6 * Fold + Age * (12.0 * FMath::Sin(Phase) + 7.0 * Fold);
			const double Depth = (bBack ? 6.0 : 4.0) + Age * (9.0 + 7.0 * Fold);
			Section.Center = Falling + Scale * (Released.Across * Drift + Face * Depth);
			Section.Across = Released.Across;
			Section.Face = Face;
			Section.Travel = WaterFlowRate * Age;
			Section.Visibility = FMath::SmoothStep(0.0, 8.0 * Scale, Section.Center.Z - GroundZ);
			// A surge feeds a longer strand. Use the same release instant
			// for its neck and the droplets which continue below it.
			const double Flux = FMath::Sin(Phase + 13.0 * ReleaseTime + 1.2 * Fold)
				+ 0.48 * FMath::Sin(23.0 * ReleaseTime - Phase);
			const double Break = FreeStreamBreakFraction((bCenter ? 0.68 : 0.54) + 0.09 * Fold + 0.06 * Flux,
				Released.Velocity, Scale, Duration);
			// Compare the wrist with the advected outlet, excluding
			// gravity. A sudden lift can sever a stream shed at rest.
			const FVector Outlet = Released.Position + Released.Velocity * (Age * ReleaseCarry);
			const double Slip = FVector::Distance(Outlet, Lip) / Scale;
			const double Detached = FMath::Max(FMath::SmoothStep(8.0, 23.0, Slip),
				FMath::SmoothStep(Break - 0.13, Break + 0.04, T));
			if (bDrop)
			{
				Section.Width = Scale * StreamRadius * (0.43 + 0.08 * Flux);
				Section.Visibility *= Detached;
				return Section;
			}

			const double Pinch = FMath::SmoothStep(0.03, 0.32, Progress) * (1.0 - FMath::SmoothStep(-1.1, 0.63, Flux));
			const double Fray = FMath::SmoothStep(0.25 * Break, Break, T);
			const double Taper = FMath::Sqrt(Speed / (Speed + Acceleration * Age));
			Section.Width = Scale * StreamRadius * Taper * (1.32 - 0.78 * Pinch) * (1.0 - 0.48 * Fray);
			Section.Tear = 0.16 + 0.47 * Fray + 0.25 * Pinch;
			Section.Foam = 0.44 + 0.27 * Fray + 0.15 * Pinch;
			Section.Visibility *= FMath::SmoothStep(0.0, 0.09, T) * (1.0 - FMath::SmoothStep(0.59, 0.92, Pinch))
				* (1.0 - Detached);
			return Section;
		};
		AppendWaterStream(OutMesh, WaterFlowRate * Seconds, Phase, Scale, [&](double T)
		{
			return SectionAt(T, false);
		});
		AppendWaterDrops(OutMesh, Seconds, Phase, Duration, [&](double T)
		{
			return SectionAt(T, true);
		});
	}

	// Shed from the stretched lip, with the launch speed and direction of that water.
	const double ReleaseAge = 0.08;
	const FRelease Released = Sample(Seconds - ReleaseAge);
	const FVector Trail = FallingCenter(Released, ReleaseAge);
	const double Shear = FMath::SmoothStep(16.0, 42.0, FVector::Dist2D(Trail, Lip) / Scale);
	if (Shear > 0.0 && Trail.Z > GroundZ)
	{
		OutSpray.WorldPosition = Trail;
		OutSpray.WorldVelocity = Released.Velocity * 0.58 - FVector::UpVector * ((Speed + ReleaseAge * Acceleration) * Scale);
		OutSpray.Intensity = static_cast<float>(Shear * 0.27);
		OutSpray.RadiusCm = 4.0f;
	}

	// Find the first crossing of the ground by the released water, not the wrist.
	FVector Previous = Lip;
	for (int32 Row = 1; Row <= WaterRows; ++Row)
	{
		const double Age = Duration * Row / WaterRows;
		const FRelease Release = Sample(Seconds - Age);
		const FVector Next = FallingCenter(Release, Age);
		if (Next.Z <= GroundZ && Previous.Z > GroundZ)
		{
			OutHit.WorldPosition = FMath::Lerp(Previous, Next, (Previous.Z - GroundZ) / (Previous.Z - Next.Z));
			OutHit.WorldPosition.Z += 3.0 * Scale;
			OutHit.WorldVelocity = Release.Velocity.GetClampedToMaxSize(50.0 * Scale) * 0.4;
			OutHit.Intensity = 0.065f;
			OutHit.RadiusCm = 5.0f;
			break;
		}
		Previous = Next;
	}
}

void FAcCreatureWaterBasinSim::Step(TConstArrayView<FAcWaterBasinPose> Poses, double Scale, double Seconds,
	double GroundZ, FAcWaterBasinMeshBuffers& OutMesh)
{
	OutMesh.Positions.Reset();
	OutMesh.Normals.Reset();
	OutMesh.Tangents.Reset();
	OutMesh.Uvs.Reset();
	OutMesh.Colors.Reset();
	Streams.SetNum(Poses.Num());
	// Niagara reads left/right pairs for feet, hand impacts, swings, shoulders, knees and wrists.
	Contacts.Reset();
	Contacts.AddDefaulted(MaxSplashSources);
	Springs.Reset();
	Springs.AddDefaulted(MaxBasins);
	static const FName ShinLeft(TEXT("shin_l"));
	static const FName ShinRight(TEXT("shin_r"));
	static const FName ArmLeft(TEXT("forearm_l"));
	static const FName ArmRight(TEXT("forearm_r"));
	static const FName ShoulderLeft(TEXT("shoulder_l"));
	static const FName ShoulderRight(TEXT("shoulder_r"));
	static const FName Torso(TEXT("torso"));
	static const FName Pelvis(TEXT("pelvis"));
	const FAcWaterBasinPose* Chest = Poses.FindByPredicate([](const FAcWaterBasinPose& Pose)
	{
		return Pose.Bone == Torso;
	});

	const FAcWaterBasinPose* Bowl = Poses.FindByPredicate([](const FAcWaterBasinPose& Pose)
	{
		return Pose.Bone == Pelvis;
	});
	// Match water_flow_time in the material builder. Folds and foam travel
	// together. The four-second pulse and rig history stay on game time.
	const double FlowSeconds = WaterFlowRate * Seconds;
	const double Pull = 0.5 + 0.5 * FMath::Sin(Seconds * UE_DOUBLE_HALF_PI);
	FVector Heart = FVector::ZeroVector;
	if (Bowl)
	{
		Heart = Bowl->BoneWorld.TransformPosition(Bowl->LocalCenter + Bowl->LocalUp * 23.5);
	}

	for (int32 Index = 0; Index < Poses.Num(); ++Index)
	{
		const FAcWaterBasinPose& Pose = Poses[Index];
		const bool bFoot = Pose.Bone == ShinLeft || Pose.Bone == ShinRight;
		const bool bHand = Pose.Bone == ArmLeft || Pose.Bone == ArmRight;
		const bool bShoulder = Pose.Bone == ShoulderLeft || Pose.Bone == ShoulderRight;
		const bool bLeft = Pose.Bone == ShinLeft || Pose.Bone == ArmLeft || Pose.Bone == ShoulderLeft;
		const double Side = bLeft ? 1.0 : -1.0;
		const FVector Center = Pose.BoneWorld.TransformPosition(Pose.LocalCenter);
		const FVector Right = Pose.BoneWorld.TransformVectorNoScale(Pose.LocalRight);
		const FVector Front = Pose.BoneWorld.TransformVectorNoScale(Pose.LocalForward);
		const FVector Up = Pose.BoneWorld.TransformVectorNoScale(Pose.LocalUp);
		const FVector Outward = Right * Side;
		const double Seed = PhaseOffset + 0.73 + 1.83 * Index;
		const double Beat = FlowSeconds * UE_DOUBLE_TWO_PI * Pose.SloshHz + Seed;
		const double Radius = Pose.RadiusCm;
		const auto Local = [&](double Lateral, double Depth, double Height)
		{
			// An outlet stretches with the water holding it. Once released,
			// the stream uses the creature's scale and gravity alone.
			return Pose.BoneWorld.TransformPosition(Pose.LocalCenter + Pose.LocalRight * Lateral
				+ Pose.LocalForward * Depth + Pose.LocalUp * Height);
		};
		// Stable left/right pairs for the feet, wrists and shoulders followed
		// by the basin and brow. The pulse arrives later at the extremities.
		const bool bHip = Pose.Bone == Pelvis;
		const int32 SideIndex = bLeft ? 0 : 1;
		int32 SpringIndex = 0;
		double Delay = 0.0;
		FVector SpringCenter = FVector::ZeroVector;
		if (bFoot)
		{
			SpringIndex = SideIndex;
			Delay = 1.55;
			SpringCenter = Local(0.0, 0.0, 9.0);
		}
		else if (bHand)
		{
			SpringIndex = 2 + SideIndex;
			Delay = 2.15;
			SpringCenter = Local(0.0, 4.0, -20.0);
		}
		else if (bShoulder)
		{
			SpringIndex = 4 + SideIndex;
			Delay = 1.05;
			SpringCenter = Local(6.0 * Side, 2.0, -4.0);
		}
		else if (bHip || Pose.Bone == Torso)
		{
			SpringIndex = bHip ? 6 : 7;
			Delay = bHip ? 0.0 : 0.72;
			SpringCenter = bHip ? Local(0.0, 0.0, 6.0) : Local(0.0, 10.0, 2.0);
		}
		else
		{
			continue;
		}
		const double Pulse = 0.5 + 0.5 * FMath::Sin(Seconds * UE_DOUBLE_HALF_PI - Delay);
		FAcWaterSpring& Spring = Springs[SpringIndex];
		Spring.Center = SpringCenter;
		Spring.Brightness = static_cast<float>(0.39 + 0.61 * Pulse);
		const int32 FirstVertex = OutMesh.Positions.Num();
		FStream& Stream = Streams[Index];
		// The front edge of the chest and the lower forearm shed water into free flight.
		const FVector Lip = bHand ? Local(0.0, 0.0, -16.0) :
			(Pose.Bone == Torso ? Local(0.0, 32.0, -27.0) : Center);
		Stream.Record({Seconds, Lip, FVector::ZeroVector, Right}, Scale);

		if (Pose.Bone == Torso)
		{
			Stream.AppendChestFall(OutMesh, Front, Scale, Seconds, Seed, GroundZ);
		}
		else if (bHand)
		{
			Stream.AppendWristFall(OutMesh, Contacts[bLeft ? 4 : 5], Contacts[bLeft ? 2 : 3],
				Front, Lip, Radius, Scale, Seconds, Seed, GroundZ);
		}

		if (bShoulder)
		{
			FVector Inlet = Local(-42.0 * Side, 0.0, 16.0);
			if (Chest)
			{
				// Feed the arch from below the eyes. Only its inner end
				// follows the chest, leaving the arm free to swing overhead.
				const FVector Offset = Chest->LocalRight * (14.0 * Side) - Chest->LocalUp * 17.0;
				Inlet = Chest->BoneWorld.TransformPosition(Chest->LocalCenter + Offset);
			}
			const FVector Wake = (Stream.Sample(Seconds - 0.17).Position - Center).GetClampedToMaxSize(24.0 * Scale);
			AppendShoulderFlow(OutMesh, Contacts[bLeft ? 6 : 7], Stream.History.Last().Velocity, Wake,
				Inlet, Center, Outward, Front, Up, FlowSeconds, Seed, Scale);
			const FName HandBone = bLeft ? ArmLeft : ArmRight;
			if (const FAcWaterBasinPose* Forearm = Poses.FindByPredicate([HandBone](const FAcWaterBasinPose& Candidate)
				{
					return Candidate.Bone == HandBone;
				}))
			{
				AppendElbowFlow(OutMesh, Pose, *Forearm, Outward, Up, Scale, FlowSeconds, Seed);
			}
		}

		if (bFoot || bHand)
		{
			const FVector Origin = bFoot ? Local(8.0 * Side, 3.0, 57.0) : Local(13.0 * Side, 4.0, -5.0);
			const int32 Slot = (bFoot ? 8 : 10) + (bLeft ? 0 : 1);
			AppendBreakingLip(OutMesh, Contacts[Slot], Origin, Outward, Front,
				Stream.History.Last().Velocity, Scale, FlowSeconds, Seed, GroundZ, bFoot);
		}

		if (bHand || bFoot || Pose.Bone == Pelvis)
		{
			// Guided flows on the arm and leg arc around the rim, then bend toward gravity.
			if (bHip)
			{
				AppendBasinFlow(OutMesh, Center, Right, Front, Up, Scale, FlowSeconds, Seed, Pull);
				if (Chest)
				{
					AppendReturnCurrent(OutMesh, *Chest, Center, Heart, Right, Front, Scale, FlowSeconds, Seed, Pull);
				}
			}
			const int32 Count = bHip ? 4 : 3;
			for (int32 Lane = 0; Lane < Count; ++Lane)
			{
				const double Direction = bHip ? (Lane % 2 == 0 ? -1.0 : 1.0) : Side;
				const bool bRear = bHip ? Lane >= 2 : Lane == 2;
				const bool bEdge = !bHip && Lane == 1;
				const FVector Face = bEdge ? Outward : (bRear ? -Front : Front);
				const double Length = bHand ? 85.0 : (bHip ? 76.0 : 82.0);
				const double Duration = FlightTime(Length, FilmSpeed);
				// The film at the sides of the wrist is still rounding the
				// previous bend while the center changes direction. Draw it
				// back to the actual outlet before the free stream starts.
				const FVector Wake = bHand ? (Stream.Sample(Seconds - 0.13 - 0.045 * Lane).Position - Lip)
					.GetClampedToMaxSize(23.0 * Scale) : FVector::ZeroVector;
				AppendWaterSheet(OutMesh, FlowSeconds, Seed + Lane * 1.35, Scale, [&](double T)
				{
					const double Age = T * Duration;
					const double S = Age * (FilmSpeed + 0.5 * WaterGravity * Age) / Length;
					FVector Axis = FVector::ZeroVector;
					if (bHand)
					{
						const double Bend = FMath::SmoothStep(0.0, 0.40, S) * (1.0 - FMath::SmoothStep(0.40, 0.75, S));
						Axis = Local(0.0, 0.0, 48.0 - Length * S) + Wake * Bend;
					}
					else if (bHip)
					{
						Axis = Local(Direction * (13.0 + 20.0 * FMath::Sin(1.65 * T)), -1.0, 2.0 - Length * S);
					}
					else
					{
						Axis = Local(Direction * (-9.0 + 9.0 * S), 0.0, ShinHeight - Length * S);
					}
					const double Bulge = FMath::Sin(UE_DOUBLE_PI * T);
					const double Depth = bHand ? (11.0 + 4.0 * Bulge) : (bHip ? 15.0 : (12.0 + 7.0 * S * S));
					FWaterSection Section;
					const double Roll = FMath::Sin(4.6 * (FlowSeconds - Age * FilmTravelScale) + Seed + 1.9 * Lane);
					const double Heave = bHip ? 0.0 : (bEdge ? 6.0 : 3.5) * Roll * Bulge;
					Section.Center = Axis + Face * ((Depth + Heave) * Scale);
					Section.Across = bEdge ? Front : Right;
					Section.Face = Face;
					Section.Width = Scale * (bEdge ? 10.0 : 15.0) * (0.72 + 0.36 * Bulge);
					Section.Travel = Age * FilmTravelScale;
					Section.Tear = 0.25 + 0.55 * S;
					Section.Foam = 0.31 + 0.20 * S + (bEdge ? 0.21 : 0.0);
					Section.Visibility = FMath::SmoothStep(0.0, 0.24, T) * (1.0 - FMath::SmoothStep(0.65, 1.0, T));
					if (bFoot)
					{
						// Stagger the crests as the flow rounds the bend. The outside
						// spills first, while the other channels run down the shin.
						const double Surge = 0.5 + 0.5 * FMath::Sin(Beat * 0.49 - 6.0 * S + Lane * 2.1);
						const double Bend = (bEdge ? 0.13 : 0.24) + 0.09 * Surge;
						const double Knee = 1.0 - FMath::SmoothStep(0.0, 0.29, FMath::Abs(S - Bend));
						const double Spill = Knee * Surge * (bEdge ? 1.0 : 0.55);
						Section.Center += Face * (Scale * (Knee + 4.5 * Spill));
						Section.Width *= 0.84 + 0.14 * Spill;
						Section.Foam += 0.28 * Spill;
						Section.Tear += 0.24 * Spill;
					}
					return Section;
				});
			}
		}

		if (bFoot)
		{
			Stream.AppendFootRunoff(OutMesh, Contacts[SideIndex], Side, Radius, Scale, Seconds, Seed, GroundZ);
		}
		// Only light the sheets fed by this spring. The waist also shines
		// through any other sheet that actually swings past it.
		const double ReachSquared = FMath::Square(Scale * (bShoulder ? 44.0 : 36.0));
		for (int32 Vertex = FirstVertex; Vertex < OutMesh.Positions.Num(); ++Vertex)
		{
			const double Range = FVector::DistSquared(OutMesh.Positions[Vertex], Spring.Center) / ReachSquared;
			OutMesh.Colors[Vertex].G = Spring.Brightness * static_cast<float>(FMath::Square(FMath::Max(0.0, 1.0 - Range)));
		}
	}
	if (Bowl)
	{
		const double RadiusSquared = FMath::Square(Scale * (37.0 + 16.0 * Pull));
		for (int32 Index = 0; Index < OutMesh.Positions.Num(); ++Index)
		{
			const double DistanceSquared = FVector::DistSquared(OutMesh.Positions[Index], Heart);
			const double Light = FMath::Max(0.0, 1.0 - DistanceSquared / RadiusSquared);
			OutMesh.Colors[Index].G = FMath::Max(OutMesh.Colors[Index].G,
				static_cast<float>(Light * Light * (0.54 + 0.46 * Pull)));
		}
	}
	FinishWaterMesh(OutMesh);
}
