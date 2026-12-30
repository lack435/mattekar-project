#include "AcCharacterSceneSpots.h"

#include "AcCharacterSceneFraming.h"
#include "Algo/Find.h"
#include "Algo/Sort.h"
#include "Containers/ArrayView.h"
#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"

static FAcCharacterSceneSpot MakeSpot(uint32 Heritage, uint16 Landblock, double X, double Y, double CameraYaw, float DayPhase)
{
	FAcCharacterSceneSpot Spot;
	Spot.Heritage = Heritage;
	Spot.Landblock = Spot.Landmark = Landblock;
	Spot.X = X;
	Spot.Y = Y;
	Spot.CameraYaw = CameraYaw;
	Spot.DayPhase = DayPhase;
	return Spot;
}

/** Holtburg at sundown: the paved road past the timbered houses, a window lit and the chimneys smoking. */
static FAcCharacterSceneSpot MakeAluvian()
{
	FAcCharacterSceneSpot Spot = MakeSpot(1, 0xA9B4, 158.5, 118.0, 204.5, 0.895f);
	Spot.bGroundWorn = true;
	Spot.SceneryRadius = 5;
	// The street lamp's side of the house: the sun is behind it, and its wall would be one dark shape.
	FAcCharacterSceneGlow& Glow = Spot.Glows.AddDefaulted_GetRef();
	Glow.Forward = 4425.0;
	Glow.Right = 570.0;
	Glow.Height = 200.0;
	Glow.Reach = 2000.0f;
	Glow.Intensity = 750.0f;
	Glow.Color = FLinearColor(1.0f, 0.50f, 0.22f);
	Glow.bFlickers = true;
	// The hearth in the house, for its open doorway.
	FAcCharacterSceneGlow& Hearth = Spot.Glows.AddDefaulted_GetRef();
	Hearth.Forward = 5600.0;
	Hearth.Right = -640.0;
	Hearth.Height = 120.0;
	Hearth.Reach = 900.0f;
	Hearth.Intensity = 2000.0f;
	Hearth.Color = FLinearColor(1.0f, 0.42f, 0.16f);
	Hearth.bFlickers = true;
	return Spot;
}

/** Yaraq's street between the plastered halls, running down to the sea as the sun goes. */
static FAcCharacterSceneSpot MakeGharundim()
{
	FAcCharacterSceneSpot Spot = MakeSpot(2, 0x7D64, 107.0, 97.0, 196.0, 0.905f);
	Spot.CameraHeight = 40.0;
	Spot.CameraDistance = 600.0;
	Spot.FullHeight = 120.0;
	Spot.FullDistance = 750.0;
	Spot.SceneryRadius = 3;
	Spot.KeyColor = FLinearColor(1.0f, 0.88f, 0.70f);
	Spot.KeyScale = 1.5f;
	Spot.GroundScale = 2.2f;
	Spot.Face = {FLinearColor(0.88f, 0.92f, 1.0f), 0.75f, FLinearColor(1.0f, 0.96f, 0.95f), 1.87f, 0.6f};
	FAcCharacterSceneGlow& Glow = Spot.Glows.AddDefaulted_GetRef();
	Glow.Forward = 1100.0;
	Glow.Right = 100.0;
	Glow.Height = 170.0;
	Glow.Reach = 3200.0f;
	Glow.Intensity = 600.0f;
	Glow.Color = FLinearColor(1.0f, 0.53f, 0.24f);
	return Spot;
}

/** Shoushi, inside the red gate, its lanterns lit. */
static FAcCharacterSceneSpot MakeSho()
{
	FAcCharacterSceneSpot Spot = MakeSpot(3, 0xDA55, 87.6, 108.4, 109.5, 0.89f);
	Spot.SceneryRadius = 3;
	Spot.KeyColor = FLinearColor(1.0f, 0.89f, 0.78f);
	Spot.KeyScale = 0.85f;
	Spot.Face = {FLinearColor(0.68f, 0.79f, 1.0f), 0.58f, FLinearColor(0.88f, 0.88f, 1.0f), 1.77f, 0.5f};
	return Spot;
}

/** Sanamar, before the north gate at dusk: its arch and banners, the fires on the columns, the snowfields beyond. */
static FAcCharacterSceneSpot MakeViamontian()
{
	FAcCharacterSceneSpot Spot = MakeSpot(4, 0x33D9, 57.0, 13.0, -87.0, 0.89f);
	Spot.SceneryRadius = 5;
	Spot.CameraHeight = 40.0;
	Spot.CameraDistance = 800.0;
	Spot.Face = {FLinearColor(1.0f, 0.92f, 0.85f), 0.19f, FLinearColor(1.0f, 0.84f, 0.62f), 1.77f, 0.5f};
	// The fires' own light on the gate.
	FAcCharacterSceneGlow& Glow = Spot.Glows.AddDefaulted_GetRef();
	Glow.Forward = 5200.0;
	Glow.Right = 250.0;
	Glow.Height = 420.0;
	Glow.Reach = 2800.0f;
	Glow.Intensity = 500.0f;
	Glow.Color = FLinearColor(1.0f, 0.55f, 0.24f);
	Glow.bFlickers = true;
	return Spot;
}

/** Caul, level ground before the Raven Hand's spire, its red fire in the dusk. */
static FAcCharacterSceneSpot MakeUmbraen()
{
	FAcCharacterSceneSpot Spot = MakeSpot(5, 0x0409, 92.0, 21.5, 71.0, 0.905f);
	Spot.bGroundWorn = true;
	Spot.Landmark = 0x0408;
	Spot.CameraHeight = -35.0;
	Spot.CameraDistance = 480.0;
	Spot.FullHeight = 0.0;
	Spot.FullDistance = 480.0;
	Spot.KeyColor = FLinearColor(1.00f, 0.86f, 0.82f);
	Spot.KeyScale = 0.7f;
	Spot.FillColor = FLinearColor(0.68f, 0.76f, 1.00f);
	Spot.FillScale = 1.0f;
	Spot.RimScale = 1.6f;
	// The tower's fire on its own stone, which hides the foot of it.
	FAcCharacterSceneGlow& Glow = Spot.Glows.AddDefaulted_GetRef();
	Glow.Forward = 6600.0;
	Glow.Right = 940.0;
	Glow.Height = 1550.0;
	Glow.Reach = 1500.0f;
	Glow.Intensity = 1600.0f;
	Glow.Color = FLinearColor(1.0f, 0.18f, 0.28f);
	Glow.bFlickers = true;
	return Spot;
}

/** The Mana Siphon, its plume beside the figure and never behind it: the helm sits low between the shoulders. */
static FAcCharacterSceneSpot MakeGearKnight()
{
	FAcCharacterSceneSpot Spot = MakeSpot(6, 0x2172, 88.0, 144.0, 25.0, 0.91f);
	Spot.CameraHeight = 70.0;
	Spot.CameraDistance = 560.0;
	Spot.FullHeight = 115.0;
	Spot.FullDistance = 600.0;
	Spot.KeyColor = FLinearColor(1.00f, 0.88f, 0.78f);
	Spot.KeyScale = 0.8f;
	return Spot;
}

/** Timaru, before the great hall, its hearth and torch burning. */
static FAcCharacterSceneSpot MakeTumerok()
{
	FAcCharacterSceneSpot Spot = MakeSpot(7, 0x1DB6, 180.0, 166.0, 94.0, 0.905f);
	FAcCharacterSceneGlow& Glow = Spot.Glows.AddDefaulted_GetRef();
	Glow.Forward = 2000.0;
	Glow.Right = 250.0;
	Glow.Height = 380.0;
	Glow.Reach = 2600.0f;
	Glow.Intensity = 600.0f;
	Glow.Color = FLinearColor(1.0f, 0.55f, 0.24f);
	Glow.bFlickers = true;
	return Spot;
}

/** Level ground on the ridge south of Linvak Tukal, between its two keeps, the great tower behind. */
static FAcCharacterSceneSpot MakeLugian()
{
	FAcCharacterSceneSpot Spot = MakeSpot(8, 0xA21D, 88.0, 85.0, 280.0, 0.895f);
	Spot.CameraHeight = 20.0;
	Spot.CameraDistance = 520.0;
	Spot.FullHeight = 30.0;
	Spot.FullDistance = 560.0;
	Spot.KeyScale = 1.2f;
	Spot.GroundScale = 1.6f;
	Spot.RimScale = 1.6f;
	FAcCharacterSceneGlow& Glow = Spot.Glows.AddDefaulted_GetRef();
	Glow.Forward = 10800.0;
	Glow.Right = -300.0;
	Glow.Height = 500.0;
	Glow.Reach = 4500.0f;
	Glow.Intensity = 900.0f;
	Glow.Color = FLinearColor(1.0f, 0.55f, 0.24f);
	return Spot;
}

/** The level ledge below Asheron's Castle, looking up at its lit windows. The Empyrean hover just off the ground, so the
 *  snow under them shows; the bank below the ledge is too steep for that. */
static FAcCharacterSceneSpot MakeEmpyrean()
{
	FAcCharacterSceneSpot Spot = MakeSpot(9, 0xD69A, 80.0, 95.5, 128.0, 0.895f);
	Spot.bGroundWorn = true;
	Spot.Landmark = 0xD599;
	Spot.CameraHeight = 8.0;
	Spot.CameraDistance = 330.0;
	// From the chest the bank hides the castle.
	Spot.FullHeight = 20.0;
	Spot.FullDistance = 330.0;
	Spot.WidestView = 80.0;
	// Enough from the front to read a dark face under a hat, against the castle's own light.
	Spot.KeyScale = 2.2f;
	Spot.GroundScale = 2.2f;
	Spot.FillScale = 1.9f;
	Spot.RimScale = 1.4f;
	FAcCharacterSceneGlow& Glow = Spot.Glows.AddDefaulted_GetRef();
	Glow.Forward = 9400.0;
	Glow.Right = 610.0;
	Glow.Height = 3000.0;
	Glow.Reach = 3600.0f;
	Glow.Intensity = 700.0f;
	Glow.Color = FLinearColor(1.00f, 0.62f, 0.32f);
	return Spot;
}

/** The court of Xaa Xiil: a thorn tree in the light of its core, which stays out of the view. */
static FAcCharacterSceneSpot MakePenumbraen()
{
	FAcCharacterSceneSpot Spot = MakeSpot(10, 0x0806, 119.0, 128.0, 176.0, 0.9f);
	Spot.bGroundWorn = true;
	Spot.CameraHeight = 30.0;
	Spot.CameraDistance = 750.0;
	// Bright enough that the figure, not the tree, is what is seen first.
	Spot.KeyColor = FLinearColor(1.00f, 0.90f, 0.94f);
	Spot.KeyScale = 1.5f;
	Spot.GroundScale = 2.2f;
	Spot.FillColor = FLinearColor(0.74f, 0.77f, 1.00f);
	Spot.FillScale = 1.1f;
	Spot.RimScale = 2.0f;
	return Spot;
}

/** The ruins of Mhoire Castle. Its burning skull is the brightest thing there. */
static FAcCharacterSceneSpot MakeUndead()
{
	FAcCharacterSceneSpot Spot = MakeSpot(11, 0x462D, 84.0, 119.0, 134.0, 0.905f);
	Spot.CameraHeight = 30.0;
	Spot.CameraDistance = 750.0;
	Spot.KeyColor = FLinearColor(0.90f, 0.90f, 1.00f);
	Spot.GroundScale = 0.7f;
	Spot.FillColor = FLinearColor(0.64f, 0.79f, 1.00f);
	Spot.RimScale = 1.6f;
	return Spot;
}

/** The hive's field at dusk, a great spined pod close behind. */
static FAcCharacterSceneSpot MakeOlthoiSoldier()
{
	FAcCharacterSceneSpot Spot = MakeSpot(12, 0xCBCA, 180.0, 119.0, 187.0, 0.91f);
	Spot.Landmark = 0;
	Spot.CameraHeight = 30.0;
	Spot.CameraDistance = 900.0;
	Spot.FullHeight = 120.0;
	Spot.FullDistance = 1070.0;
	Spot.KeyColor = FLinearColor(1.00f, 0.86f, 0.70f);
	// Strong enough to show in the shell of a black one.
	Spot.KeyScale = 16.0f;
	Spot.GroundScale = 2.2f;
	Spot.FillScale = 1.7f;
	Spot.RimScale = 2.4f;
	FAcCharacterSceneGlow& Glow = Spot.Glows.AddDefaulted_GetRef();
	Glow.Forward = 1400.0;
	Glow.Right = -500.0;
	Glow.Height = 250.0;
	Glow.Reach = 1400.0f;
	Glow.Intensity = 1500.0f;
	Glow.Color = FLinearColor(1.00f, 0.45f, 0.16f);
	return Spot;
}

/** The same field from its other side, toward the pods and the open sky. */
static FAcCharacterSceneSpot MakeOlthoiSpitter()
{
	FAcCharacterSceneSpot Spot = MakeSpot(13, 0xCBCA, 180.0, 106.0, 216.0, 0.91f);
	Spot.Landmark = 0;
	Spot.CameraHeight = 30.0;
	Spot.CameraDistance = 750.0;
	Spot.KeyColor = FLinearColor(1.00f, 0.86f, 0.70f);
	Spot.KeyScale = 0.9f;
	Spot.GroundScale = 1.3f;
	Spot.RimScale = 2.2f;
	FAcCharacterSceneGlow& Glow = Spot.Glows.AddDefaulted_GetRef();
	Glow.Forward = 2200.0;
	Glow.Right = 450.0;
	Glow.Height = 250.0;
	Glow.Reach = 1400.0f;
	Glow.Intensity = 1500.0f;
	Glow.Color = FLinearColor(0.62f, 1.00f, 0.35f);
	return Spot;
}

/** In the order of the creator's list of heritages. */
static TConstArrayView<FAcCharacterSceneSpot> GetSpots()
{
	static const FAcCharacterSceneSpot Spots[] = {MakeAluvian(), MakeGharundim(), MakeSho(), MakeViamontian(), MakeUmbraen(),
		MakeGearKnight(), MakeTumerok(), MakeLugian(), MakeEmpyrean(), MakePenumbraen(), MakeUndead(), MakeOlthoiSoldier(),
		MakeOlthoiSpitter()};
	return Spots;
}

FVector AcCharacterSceneSpots::FindFieldBehind(const FVector& FigurePlace, double CameraYaw, double HalfSizeCm)
{
	static constexpr double Gap = 300.0;
	const FVector Ahead = FRotator(0.0, CameraYaw, 0.0).Vector();
	// The nearest corner's reach back toward the figure.
	return FigurePlace + Ahead * (HalfSizeCm * (FMath::Abs(Ahead.X) + FMath::Abs(Ahead.Y)) + Gap);
}

/** How deep the foot on the highest stone may sink: that hides nothing one would miss, and the other foot stands so much
 *  nearer to its own, where daylight under a sole reads as floating. */
static constexpr double MostSunkCm = 0.5;

FAcCharacterSceneFeet AcCharacterSceneSpots::FindFeet(TConstArrayView<FVector> Parts, TConstArrayView<FVector> AtRest)
{
	/** An ankle or a toe is no higher than this over the ground, in centimetres. */
	static constexpr double HighestFoot = 20.0;
	FVector Sums[] = {FVector::ZeroVector, FVector::ZeroVector};
	int32 Counts[] = {0, 0};
	for (int32 Index = 0; Index < FMath::Min(Parts.Num(), AtRest.Num()); ++Index)
	{
		if (Parts[Index].Z < HighestFoot)
		{
			const int32 Side = AtRest[Index].X < 0.0 ? 0 : 1;
			Sums[Side] += Parts[Index];
			++Counts[Side];
		}
	}
	const auto Average = [](const FVector& Sum, int32 Count)
	{
		return Count ? Sum / Count : FVector{FVector::ZeroVector};
	};
	return {Average(Sums[0] + Sums[1], Counts[0] + Counts[1]), Average(Sums[0], Counts[0]), Average(Sums[1], Counts[1])};
}

double AcCharacterSceneSpots::FindRiseUnder(
	TConstArrayView<FVector> Soles, TFunctionRef<bool(const FVector&, double&)> FindTop)
{
	double Rise = 0.0;
	for (const FVector& Sole : Soles)
	{
		if (double Top = 0.0; FindTop(Sole, Top))
		{
			Rise = FMath::Max(Rise, Top - Sole.Z - MostSunkCm);
		}
	}
	return Rise;
}

/** Half the view across a screen of this shape with the lens at its widest: every screen keeps a 16:9 one's height. */
static double FindWidestHalfView(const FAcCharacterSceneSpot& Spot, double AspectRatio)
{
	/** Room for the camera's drift and for a zoom's way between two frames, where the lens is a little wider than in
	 *  either; and the least there is: a shadow or a light from beside the view falls into it. */
	static constexpr double Spare = 4.0;
	static constexpr double Least = 38.0;
	const double Half = FMath::RadiansToDegrees(
		FMath::Atan(FMath::Tan(FMath::DegreesToRadians(0.5 * Spot.WidestView)) * AspectRatio * 9.0 / 16.0));
	// In steps, so that dragging a window wider does not stream the place anew in every frame.
	return FMath::Max(Least, FMath::CeilToDouble((Half + Spare) / 2.0) * 2.0);
}

AcGroundWindow::FScenePlace AcCharacterSceneSpots::FindScenePlace(const FAcCharacterSceneSpot& Spot, double AspectRatio)
{
	const double X = (Spot.Landblock >> 8) * static_cast<double>(AcUtil::AcLandblockMeters) + Spot.X;
	const double Y = (Spot.Landblock & 0xFF) * static_cast<double>(AcUtil::AcLandblockMeters) + Spot.Y;
	// To the camera where it stands farthest off, and what would stand right before it.
	static constexpr double Before = 150.0;
	const double Farthest = AcCharacterSceneFraming::FindFarthest(Spot);
	AcGroundWindow::FScenePlace Place{
		Spot.Landblock, FVector(X, -Y, 0.0) * AcUtil::AcToUe, Spot.CameraYaw, Farthest + Before, FindWidestHalfView(Spot, AspectRatio)};
	Place.MostRadius = Spot.SceneryRadius;
	// The view from there holds the camera's own, as far off as it stands and to either side.
	Place.ViewBehindCm = FMath::Max(Place.ViewBehindCm, Farthest *
		(1.0 + AcCharacterSceneFraming::MostSideStep / FMath::Tan(FMath::DegreesToRadians(Place.HalfView))));
	return Place;
}

const FAcCharacterSceneSpot& AcCharacterSceneSpots::Find(uint32 Heritage)
{
	for (const FAcCharacterSceneSpot& Spot : GetSpots())
	{
		if (Spot.Heritage == Heritage)
		{
			return Spot;
		}
	}
	return GetSpots()[0];
}

/** Spot with its light on the character, moved to a place with none of the lights of its own. */
static FAcCharacterSceneSpot MoveSpot(FAcCharacterSceneSpot Spot, uint16 Landblock, double X, double Y, double CameraYaw)
{
	Spot.Landblock = Spot.Landmark = Landblock;
	Spot.X = X;
	Spot.Y = Y;
	Spot.CameraYaw = CameraYaw;
	Spot.Glows.Empty();
	return Spot;
}

/** Stonehold, a lit lodge under the snow beside its keep. */
static FAcCharacterSceneSpot MakePlainerViamontian()
{
	FAcCharacterSceneSpot Spot = MoveSpot(MakeViamontian(), 0x64D5, 50.0, 54.0, 325.0);
	Spot.CameraHeight = 40.0;
	Spot.CameraDistance = 700.0;
	Spot.FullHeight = 110.0;
	Spot.FullDistance = 800.0;
	return Spot;
}

/** Under the walls and towers of Fort Tethana. */
static FAcCharacterSceneSpot MakePlainerGearKnight()
{
	FAcCharacterSceneSpot Spot = MoveSpot(MakeGearKnight(), 0x2581, 36.0, 120.0, 60.0);
	Spot.CameraHeight = 50.0;
	Spot.CameraDistance = 600.0;
	Spot.FullHeight = 115.0;
	Spot.FullDistance = 650.0;
	return Spot;
}

/** Before the columns of the temple at Qalabar, in the snow. */
static FAcCharacterSceneSpot MakePlainerUndead()
{
	FAcCharacterSceneSpot Spot = MoveSpot(MakeUndead(), 0x9722, 62.0, 126.0, 194.0);
	Spot.CameraHeight = 35.0;
	Spot.CameraDistance = 650.0;
	Spot.FullHeight = 110.0;
	Spot.FullDistance = 750.0;
	return Spot;
}

const FAcCharacterSceneSpot* AcCharacterSceneSpots::FindPlainer(uint32 Heritage)
{
	static const FAcCharacterSceneSpot Plainer[] = {MakePlainerViamontian(), MakePlainerGearKnight(), MakePlainerUndead()};
	return Algo::FindBy(Plainer, Heritage, &FAcCharacterSceneSpot::Heritage);
}

/** The heritages whose spots are the starting towns are the first ones, 1 and on. */
static const TCHAR* const StartingTowns[] = {TEXT("Holtburg"), TEXT("Yaraq"), TEXT("Shoushi"), TEXT("Sanamar")};

uint32 AcCharacterSceneSpots::FindTown(const FString& Name)
{
	for (uint32 Index = 0; Index < UE_ARRAY_COUNT(StartingTowns); ++Index)
	{
		if (Name == StartingTowns[Index])
		{
			return Index + 1u;
		}
	}
	return 0u;
}

TArray<uint32> AcCharacterSceneSpots::ListNearest(uint32 Heritage, bool bTownsFirst)
{
	static constexpr uint32 Towns = UE_ARRAY_COUNT(StartingTowns);
	TArray<uint32> Heritages;
	for (const FAcCharacterSceneSpot& Spot : GetSpots())
	{
		Heritages.Add(Spot.Heritage);
	}
	const auto FindRank = [Heritage, bTownsFirst](uint32 Each)
	{
		const int32 Away = FMath::Abs(static_cast<int32>(Each) - static_cast<int32>(Heritage));
		return bTownsFirst && Away > 0 && Each > Towns ? Away + 100 : Away;
	};
	// Of two as near, the one further down the list: a player reads on more than back.
	Algo::Sort(Heritages, [&FindRank](uint32 A, uint32 B)
	{
		const int32 First = FindRank(A);
		const int32 Second = FindRank(B);
		return First != Second ? First < Second : A > B;
	});
	return Heritages;
}
