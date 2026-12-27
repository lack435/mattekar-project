#include "AcCharacterSceneSpots.h"

#include "AcPreWorldCreationAppearance.h"
#include "Algo/Sort.h"
#include "Containers/ArrayView.h"
#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"

/** Every close-up is a portrait lens's. */
static constexpr double CloseUpFieldOfView = 28.0;
/** The creator's preview has a lens of its own: its face distance times this frames the same face in a scene. */
static constexpr double CloseUpDistanceScale = 1.88;

/** How much larger than a person a heritage's body stands: the camera steps back by it. */
static double FindBodyScale(uint32 Heritage)
{
	switch (Heritage)
	{
	case 12u:
		return 1.45;
	case 13u:
		return 2.0;
	default:
		return 1.0;
	}
}

/** The middle of the close-up over the feet. The Gear Knight's helm sits down between its shoulders. */
static double FindFaceHeight(uint32 Heritage)
{
	return Heritage == 6u ? 138.0 : static_cast<double>(AcPreWorldCreationAppearance::FaceFramingHeight(Heritage));
}

static FAcCharacterSceneSpot MakeSpot(uint32 Heritage, uint16 Landblock, double X, double Y, double CameraYaw, float DayPhase)
{
	FAcCharacterSceneSpot Spot;
	Spot.Heritage = Heritage;
	Spot.Landblock = Landblock;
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
	FAcCharacterSceneSpot Spot = MakeSpot(2, 0x7D64, 107.0, 97.0, 184.0, 0.905f);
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
	Spot.KeyColor = FLinearColor(1.0f, 0.89f, 0.78f);
	Spot.KeyScale = 0.85f;
	Spot.Face = {FLinearColor(0.68f, 0.79f, 1.0f), 0.58f, FLinearColor(0.88f, 0.88f, 1.0f), 1.77f, 0.5f};
	return Spot;
}

/** Sanamar, before the north gate at dusk: its arch and banners, the fires on the columns, the snowfields beyond. */
static FAcCharacterSceneSpot MakeViamontian()
{
	FAcCharacterSceneSpot Spot = MakeSpot(4, 0x33D9, 57.0, 13.0, -87.0, 0.89f);
	Spot.Face = {FLinearColor(1.0f, 0.92f, 0.85f), 0.19f, FLinearColor(1.0f, 0.84f, 0.62f), 1.77f, 0.5f};
	// From lower down, so the arch stands over the figure.
	Spot.CameraHeight = 72.0;
	Spot.CameraPitch = 0.45;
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
	Spot.CameraHeight = -35.0;
	Spot.CameraPitch = 11.0;
	Spot.CameraDistance = 650.0;
	Spot.FieldOfView = 41.0;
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
	FAcCharacterSceneSpot Spot = MakeSpot(6, 0x2172, 88.0, 144.0, 23.0, 0.91f);
	Spot.CameraHeight = 30.0;
	Spot.CameraPitch = 3.4;
	Spot.KeyColor = FLinearColor(1.00f, 0.88f, 0.78f);
	Spot.KeyScale = 0.8f;
	return Spot;
}

/** Timaru, before the great hall, its hearth and torch burning. */
static FAcCharacterSceneSpot MakeTumerok()
{
	FAcCharacterSceneSpot Spot = MakeSpot(7, 0x1DB6, 180.0, 166.0, 94.0, 0.905f);
	// Over the grass, which would hide the hall from lower down.
	Spot.CameraHeight = 90.0;
	Spot.CameraPitch = 0.0;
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
	FAcCharacterSceneSpot Spot = MakeSpot(8, 0xA21D, 88.0, 85.0, 274.0, 0.895f);
	Spot.CameraHeight = 20.0;
	Spot.CameraPitch = 7.0;
	Spot.CameraDistance = 800.0;
	Spot.FieldOfView = 40.0;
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
	Spot.CameraHeight = 8.0;
	Spot.CameraPitch = 13.0;
	Spot.CameraDistance = 506.0;
	Spot.FieldOfView = 62.0;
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
	// Bright enough that the figure, not the tree, is what is seen first.
	Spot.CameraHeight = 30.0;
	Spot.CameraPitch = 3.4;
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
	Spot.CameraPitch = 3.4;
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
	Spot.CameraHeight = 30.0;
	Spot.CameraPitch = 3.4;
	// Back until its raised claws are clear of the names of the steps.
	Spot.CameraDistance = 1070.0;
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
	Spot.CameraHeight = 30.0;
	Spot.CameraPitch = 3.4;
	// A wider lens has the camera behind the plant beside it.
	Spot.WidestView = Spot.FieldOfView;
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

AcGroundWindow::FScenePlace AcCharacterSceneSpots::FindScenePlace(const FAcCharacterSceneSpot& Spot)
{
	const double X = (Spot.Landblock >> 8) * static_cast<double>(AcUtil::AcLandblockMeters) + Spot.X;
	const double Y = (Spot.Landblock & 0xFF) * static_cast<double>(AcUtil::AcLandblockMeters) + Spot.Y;
	return {Spot.Landblock, FVector(X, -Y, 0.0) * AcUtil::AcToUe, Spot.CameraYaw};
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

double AcCharacterSceneSpots::FindHalfHeight(const FAcCharacterSceneView& View)
{
	return FMath::Tan(FMath::DegreesToRadians(0.5 * View.FieldOfView)) * 9.0 / 16.0;
}

/** Makes the figure in View Times smaller, by the lens up to WidestView and then by stepping back. */
static void ShowSmaller(FAcCharacterSceneView& View, double WidestView, double Times)
{
	const double Tangent = FMath::Tan(FMath::DegreesToRadians(0.5 * View.FieldOfView));
	const double Widest = FMath::Max(Tangent, FMath::Tan(FMath::DegreesToRadians(0.5 * WidestView)));
	const double Wider = FMath::Clamp(Times, 1.0, Widest / Tangent);
	View.FieldOfView = 2.0 * FMath::RadiansToDegrees(FMath::Atan(Tangent * Wider));
	View.Distance *= FMath::Max(1.0, Times) / Wider;
}

/** Moves the whole figure's View so that it stands between what covers the picture's height from the top and the bottom. */
static void StandBetween(
	FAcCharacterSceneView& View, double WidestView, double BodyScale, const FVector2f& Covered)
{
	/** Where the head's top may be, under the server's name, and how much of the view a whole figure takes, as shares of its height. */
	static constexpr double HeadRoom = 0.1;
	static constexpr double FigureShare = 0.68;
	/** A tall person's, with their hair up. */
	static constexpr double Tallest = 200.0;
	/** The least a figure stands in, however much is covered: past that its feet go behind the name. */
	static constexpr double LeastRoom = 0.12;
	const double Usual = 1.0 - FMath::Clamp(static_cast<double>(Covered.Y), 0.0, 0.45);
	ShowSmaller(View, WidestView, FigureShare / (Usual - HeadRoom));
	// The pitch that puts what is Height over the feet at Share of the picture's height, from the top.
	const auto FindPitch = [&View](double Height, double Share)
	{
		const double HalfHeight = AcCharacterSceneSpots::FindHalfHeight(View);
		return FMath::RadiansToDegrees(
			FMath::Atan((2.0 * Share - 1.0) * HalfHeight) - FMath::Atan((View.Height - Height) / View.Distance));
	};
	if (Covered.X <= 0.0f)
	{
		View.Pitch = FMath::Min(View.Pitch, FindPitch(0.0, Usual));
		return;
	}
	const double Head = Covered.X;
	const double Feet = FMath::Max(1.0 - FMath::Max(static_cast<double>(Covered.Y), 0.0), Head + LeastRoom);
	const double Tall = Tallest * BodyScale;
	// A camera that looks down draws the feet a little further apart from the head, so what it takes is found in a few steps.
	for (int32 Step = 0; Step < 4; ++Step)
	{
		const double Under = FMath::Atan(View.Height / View.Distance) + FMath::DegreesToRadians(FindPitch(Tall, Head));
		const double Down = 0.5 + 0.5 * FMath::Tan(Under) / AcCharacterSceneSpots::FindHalfHeight(View);
		ShowSmaller(View, WidestView, (Down - Head) / (Feet - Head));
	}
	View.Pitch = FMath::Clamp(View.Pitch, FindPitch(Tall, Head), FMath::Max(FindPitch(Tall, Head), FindPitch(0.0, Feet)));
}

FAcCharacterSceneView AcCharacterSceneSpots::FindView(
	const FAcCharacterSceneSpot& Spot, uint32 Heritage, double Closeness, const FVector2f& Covered)
{
	const double BodyScale = FindBodyScale(Heritage);
	const double Whole = Spot.CameraDistance * BodyScale;
	const double Face = FMath::Min(
		AcPreWorldCreationAppearance::FaceFramingDistance(Heritage) * CloseUpDistanceScale, Whole - 1.0);
	FAcCharacterSceneView View;
	// By ratio, so the figure grows evenly all the way in.
	View.Distance = Whole * FMath::Pow(Face / Whole, FMath::Clamp(Closeness, 0.0, 1.0));
	// The rest follows the distance, so the head stays in the picture on the way.
	const double Along = (Whole - View.Distance) / (Whole - Face);
	View.Height = FMath::Lerp(Spot.CameraHeight * BodyScale, FindFaceHeight(Heritage), Along);
	View.Pitch = FMath::Lerp(Spot.CameraPitch, 0.0, Along);
	View.FieldOfView = FMath::Lerp(Spot.FieldOfView, CloseUpFieldOfView, Along);
	// What it takes to keep the whole figure clear, less of it the closer the camera is: a face has none to show.
	FAcCharacterSceneView Over;
	Over.Distance = Whole;
	Over.Height = Spot.CameraHeight * BodyScale;
	Over.Pitch = Spot.CameraPitch;
	Over.FieldOfView = Spot.FieldOfView;
	StandBetween(Over, Spot.WidestView, BodyScale, Covered);
	View.Distance *= FMath::Lerp(Over.Distance / Whole, 1.0, Along);
	View.FieldOfView += (Over.FieldOfView - Spot.FieldOfView) * (1.0 - Along);
	View.Pitch += (Over.Pitch - Spot.CameraPitch) * (1.0 - Along);
	return View;
}
