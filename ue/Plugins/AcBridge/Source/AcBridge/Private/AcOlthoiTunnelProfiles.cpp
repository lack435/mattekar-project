#include "AcOlthoiTunnelProfiles.h"
#include "AcOlthoiTunnel.h"
#include "AcOlthoiTunnelExtensions.h"
#include "AcOlthoiCompactJunction.h"
#include "AcOlthoiDiagonal.h"
#include "AcOlthoiTunnelTransitions.h"
#include "AcWorldStreamerTypes.h"

#include "AcOlthoiTunnelData.inl"

static TArray<FTransform> RepeatedFrames(const AcOlthoiTunnel::FProfile& Profile, const AcOlthoiTunnel::FProfile& Donor)
{
	const double Minimum = FMath::Min(Donor.Walls[0].Ports[0].Y, Donor.Walls[0].Ports[1].Y);
	const double Span = FMath::Abs(Donor.Walls[0].Ports[1].Y - Donor.Walls[0].Ports[0].Y);
	const double Length = Profile.Bounds.GetSize().Y * 100 / Profile.Repetitions;
	const double Scale = Length / Span;
	TArray<FTransform> Result;
	for (int32 Index = 0; Index < Profile.Repetitions; ++Index)
	{
		Result.Emplace(FQuat::Identity, FVector(0, Profile.Bounds.Min.Y * 100 + Index * Length - Minimum * Scale,
			Profile.Grade * Index * Length), FVector(1, Scale, 1));
	}
	return Result;
}

static AcOlthoiTunnel::FProfile StraightProfile(const AcOlthoiTunnel::FProfile& Arm)
{
	AcOlthoiTunnel::FProfile Result = Arm;
	Result.Repetitions = 5;
	Result.Bounds.Min.Y = -5;
	Result.Bounds.Max.Y = 5;
	for (AcOlthoiTunnel::FFace& Face : Result.Faces)
	{
		Face.Area *= Result.Bounds.GetSize().Y / Arm.Bounds.GetSize().Y;
	}
	for (int32 Index = 0; Index < Result.Openings.Num(); ++Index)
	{
		Result.Openings[Index].Min.Y = Result.Openings[Index].Max.Y = Index ? -5 : 5;
	}
	const TArray<FTransform> Frames = RepeatedFrames(Result, Arm);
	for (int32 Index = 0; Index < Result.Walls.Num(); ++Index)
	{
		AcOlthoiTunnel::FWall& Wall = Result.Walls[Index];
		const AcOlthoiTunnel::FWall& Donor = Arm.Walls[Index];
		const bool bReverse = Donor.Ports[0].Y > Donor.Ports[1].Y;
		Wall.Length = Result.Bounds.GetSize().Y * 100;
		Wall.Stations.Reset();
		Wall.Anchors.Reset();
		Wall.Ports = {Frames[bReverse ? Frames.Num() - 1 : 0].TransformPosition(Donor.Ports[0]),
			Frames[bReverse ? 0 : Frames.Num() - 1].TransformPosition(Donor.Ports[1])};
		for (int32 Segment = 0; Segment < Frames.Num(); ++Segment)
		{
			const FTransform& Frame = Frames[bReverse ? Frames.Num() - 1 - Segment : Segment];
			for (int32 Station = 0; Station < Donor.Stations.Num(); ++Station)
			{
				Wall.Stations.Add(Segment * Wall.Length / Frames.Num() + Donor.Stations[Station] * Frame.GetScale3D().Y);
				Wall.Anchors.Add(Frame.TransformPosition(Donor.Anchors[Station]));
			}
		}
	}
	return Result;
}

static AcOlthoiTunnel::FProfile SlopedStraight(const AcOlthoiTunnel::FProfile& Straight)
{
	AcOlthoiTunnel::FProfile Result = Straight;
	// In the reflected mesh frame the floor falls from Y=-5 to Y=5. Both end rings stay upright.
	Result.Grade = -.6;
	Result.FittedMesh = TEXT("slope_y");
	Result.Bounds.Min.Z = -6.;
	Result.Faces = {
		{0x08000111, FVector(.54704654, .43068549, -.71780914), -1.33157444, 11.88198777},
		{0x08000111, FVector(-.54706454, .43067944, -.71779913), -1.33159328, 11.88159704},
		{0x08000112, FVector(0., -.51449579, .85749292), -2.57247901, 53.67857760},
		{0x08000113, FVector(0., .51449579, -.85749286), -.64312005, 33.81952092},
		{0x08000111, FVector(.92057598, .20094319, -.33490533), -2.15348482, 10.86276283},
		{0x08000110, FVector(.98019648, -.10188436, .16980729), -2.76671648, 21.42427595},
		{0x08000111, FVector(-.92056054, .20096198, -.33493662), -2.15341592, 10.86294513},
		{0x08000110, FVector(-.97988898, -.10266434, .17110725), -2.76706648, 21.43100086}};
	for (FBox& Opening : Result.Openings)
	{
		// Portal boxes are in the native (unreflected) frame, in metres.
		const double Rise = Result.Grade * (-Opening.Min.Y - Result.Bounds.Min.Y);
		Opening.Min.Z += Rise;
		Opening.Max.Z += Rise;
	}
	for (AcOlthoiTunnel::FWall& Wall : Result.Walls)
	{
		for (FVector& Point : Wall.Ports) { Point.Z += Result.Grade * (Point.Y - Result.Bounds.Min.Y * 100.); }
		for (FVector& Point : Wall.Anchors) { Point.Z += Result.Grade * (Point.Y - Result.Bounds.Min.Y * 100.); }
	}
	return Result;
}

const TArray<AcOlthoiTunnel::FProfile>& AcOlthoiTunnel::Profiles()
{
	static const TArray<FProfile> Result = []
	{
		TArray<FProfile> All = TunnelProfiles;
		All.Add(StraightProfile(All[0]));
		All.Add(SlopedStraight(All.Last()));
		All.Add(AcOlthoiCompactJunction::Fit(*All.FindByPredicate([](const FProfile& Item) { return Item.Name == TEXT("junction"); })));
		All.Add(AcOlthoiDiagonal::Fit(All[0]));
		return All;
	}();
	return Result;
}

TArray<FTransform> AcOlthoiTunnel::MeshFrames(const FProfile& Profile)
{
	if (Profile.Repetitions == 1)
	{
		return {FTransform::Identity};
	}
	const FProfile* Donor = Profiles().FindByPredicate([&Profile](const FProfile& Candidate)
	{
		return Candidate.Name == Profile.Name && Candidate.Repetitions == 1;
	});
	return Donor ? RepeatedFrames(Profile, *Donor) : TArray<FTransform>{};
}

static bool TunnelMatches(const FAcEnvCell& Cell, const AcOlthoiTunnel::FProfile& Profile)
{
	return AcEnvCellProfile::Matches(Cell, Profile.Faces, Profile.Bounds, Profile.Openings);
}

const AcOlthoiTunnel::FProfile* AcOlthoiTunnel::FindProfile(const FAcEnvCell& Cell)
{
	if (const FProfile* Transition = AcOlthoiTunnelTransitions::FindProfile(Cell)) { return Transition; }
	if (!Cell.Surfaces.Contains(0x08000110) || !Cell.Surfaces.Contains(0x08000113))
	{
		return nullptr;
	}
	if (const FProfile* Profile = Profiles().FindByPredicate([&Cell](const FProfile& Candidate) { return TunnelMatches(Cell, Candidate); }))
	{
		return Profile;
	}
	return AcOlthoiTunnelExtensions::FindProfile(Cell);
}

bool AcOlthoiTunnel::IsStyled(const FAcEnvCell& Cell)
{
	return FindProfile(Cell) != nullptr;
}
