#include "AcOlthoiDiagonal.h"
#include "AcOlthoiTunnelProfiles.h"

FVector AcOlthoiDiagonal::Point(const FVector& Donor, int32 Bay, int32 BayCount)
{
	// Interpolate between corresponding positions on two perpendicular portal rings.
	const double Along = (Bay + (Donor.Y - 302.) / 198.) / BayCount;
	return FVector(FMath::Lerp(Donor.X, -500., Along), FMath::Lerp(-500., Donor.X, Along), Donor.Z);
}

AcOlthoiTunnel::FProfile AcOlthoiDiagonal::Fit(const AcOlthoiTunnel::FProfile& Arm)
{
	AcOlthoiTunnel::FProfile Result;
	Result.Name = TEXT("diagonal");
	Result.Bounds = FBox(FVector(-5., -5., 0.), FVector(2.6667, 2.6667, 3.75));
	Result.Openings = {
		FBox(FVector(-2.6667, 5., 0.), FVector(2.6667, 5., 3.75)),
		FBox(FVector(-5., -2.6667, 0.), FVector(-5., 2.6667, 3.75))};
	Result.Faces = {
		{0x08000110, FVector(-.7018621, .7018621, .1215692), 1.89295018, 22.39482275},
		{0x08000111, FVector(-.51833731, .51833731, -.68018585), -.71059942, 8.62313469},
		{0x08000111, FVector(-.68481803, .68481803, -.24909569), 1.07478487, 10.92962232},
		{0x08000112, FVector(0., 0., 1.), 0., 23.02910089},
		{0x08000113, FVector(0., 0., -1.), -3.75, 14.50000048},
		{0x08000111, FVector(.51836538, -.51836538, -.68014312), -5.89399338, 3.91677549},
		{0x08000111, FVector(.68480635, -.68480635, -.24915996), -5.77344036, 3.67289266},
		{0x08000110, FVector(.7018593, -.7018593, .12160216), -5.12557983, 7.52561061}};
	for (const AcOlthoiTunnel::FWall& Source : Arm.Walls)
	{
		const int32 Bays = Source.Name == TEXT("left") ? 2 : 4;
		const bool bReverse = Source.Ports[0].Y > Source.Ports[1].Y;
		AcOlthoiTunnel::FWall& Wall = Result.Walls.AddDefaulted_GetRef();
		Wall.Name = Source.Name;
		Wall.Ports = {Point(Source.Ports[0], bReverse ? Bays - 1 : 0, Bays),
			Point(Source.Ports[1], bReverse ? 0 : Bays - 1, Bays)};
		Wall.Length = FVector::Dist(Wall.Ports[0], Wall.Ports[1]);
		for (int32 Bay = 0; Bay < Bays; ++Bay)
		{
			for (int32 Index = 0; Index < Source.Stations.Num(); ++Index)
			{
				Wall.Stations.Add((Bay + Source.Stations[Index] / Source.Length) * Wall.Length / Bays);
				Wall.Anchors.Add(Point(Source.Anchors[Index], bReverse ? Bays - 1 - Bay : Bay, Bays));
			}
		}
	}
	return Result;
}
