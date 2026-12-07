#include "AcOlthoiCompactJunction.h"
#include "AcOlthoiTunnelProfiles.h"

FVector AcOlthoiCompactJunction::Point(const FVector& Donor)
{
	// Each triangular sector maps between the corresponding portal corners.
	// Keep each opening's full width while shortening the middle of the T.
	constexpr double Outer = 433.5, Inner = 266.67;
	const double Height = FMath::Clamp(Donor.Z, 0., 375.);
	const double Width = Height <= 210. ? FMath::Lerp(230., 266.667, Height / 210.) :
		Height <= 310. ? FMath::Lerp(266.667, 230.29, (Height - 210.) / 100.) :
		FMath::Lerp(230.29, 145., (Height - 310.) / 65.);
	const double X = FMath::Abs(Donor.X), Y = Donor.Y;
	if (Y * Outer <= X * Width) { return FVector(Donor.X * Inner / Outer, Y, Donor.Z); }
	if (X * Outer <= Y * Width) { return FVector(Donor.X, Y * Inner / Outer, Donor.Z); }
	const double Sum = (X + Y) * (Inner + Width) / (Outer + Width);
	const double Difference = (X - Y) * (Inner - Width) / (Outer - Width);
	return FVector(FMath::Sign(Donor.X) * .5 * (Sum + Difference), .5 * (Sum - Difference), Donor.Z);
}

AcOlthoiTunnel::FProfile AcOlthoiCompactJunction::Fit(const AcOlthoiTunnel::FProfile& Donor)
{
	AcOlthoiTunnel::FProfile Result = Donor;
	Result.FittedMesh = TEXT("compact_junction");
	Result.Bounds = FBox(FVector(-2.6667, -2.6667, 0.), FVector(2.6667, 2.6667, 3.75));
	Result.Faces = {
		{0x08000111, FVector(0., -.60614443, -.79535460), -3.86148930, 5.71928219},
		{0x08000111, FVector(0., -.93974411, -.34187874), -3.22396088, 5.67537511},
		{0x08000110, FVector(0., -.98532385, .17069554), -2.26910233, 11.36696289},
		{0x08000112, FVector(0., 0., 1.), 0., 26.37251301},
		{0x08000113, FVector(0., 0., -1.), -3.75, 20.47564799},
		{0x08000111, FVector(.684811, .684811, -.24913411), -4.17555237, .26562065},
		{0x08000111, FVector(.51835412, .51835412, -.68016022), -4.68450928, .99094875},
		{0x08000110, FVector(.70186043, .70186043, .12158891), -3.48796558, .54425315},
		{0x08000111, FVector(-.51835412, .51835412, -.68016028), -4.68450928, .99094901},
		{0x08000111, FVector(-.684811, .684811, -.24913411), -4.17555237, .26562065},
		{0x08000110, FVector(-.70186043, .70186043, .12158891), -3.48796558, .54425315}};
	for (FBox& Opening : Result.Openings)
	{
		Opening.Min = Opening.Min.BoundToBox(Result.Bounds.Min, Result.Bounds.Max);
		Opening.Max = Opening.Max.BoundToBox(Result.Bounds.Min, Result.Bounds.Max);
	}
	for (AcOlthoiTunnel::FWall& Wall : Result.Walls)
	{
		for (FVector& Port : Wall.Ports) { Port = Point(Port); }
		// The inner corners pinch to a point at brace height. Use their floor
		// span for the vein coordinate, where the strip still has a length.
		const double Scale = Wall.Name == TEXT("back") ? 266.67 / 433.5 : (266.67 - 230.) / (433.5 - 230.);
		for (FVector& Anchor : Wall.Anchors) { Anchor = Point(Anchor); }
		for (double& Station : Wall.Stations) { Station *= Scale; }
		Wall.Length *= Scale;
	}
	return Result;
}
