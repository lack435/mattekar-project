#include "AcCharacterSceneFraming.h"

#include "AcCharacterSceneSpots.h"
#include "AcPreWorldCreationAppearance.h"
#include "Math/UnrealMathUtility.h"

/** Every close-up is a portrait lens's. */
static constexpr double CloseUpFieldOfView = 28.0;
/** The creator's preview has a lens of its own: its face distance times this frames the same face in a scene. */
static constexpr double CloseUpDistanceScale = 1.88;

namespace
{
	/** What the frames need to know of a body's model, in centimetres. */
	struct FSceneBody
	{
		/** Its top, high hair and all, and its knees. */
		double Tall = 200.0;
		double Knee = 50.0;
		/** How much larger than a person it stands: the camera steps back by it. */
		double Scale = 1.0;
	};
}

static FSceneBody FindModel(uint32 Heritage)
{
	switch (Heritage)
	{
	case 6u:
		// Its helm sits down between its shoulders, and those are broad.
		return {190.0, 45.0, 1.0};
	case 7u:
		// With its crest.
		return {214.0, 50.0, 1.0};
	case 12u:
		return {290.0, 72.0, 1.45};
	case 13u:
		return {400.0, 100.0, 2.0};
	default:
		return {};
	}
}

static FSceneBody FindBody(uint32 Heritage, double Size)
{
	const FSceneBody Model = FindModel(Heritage);
	return {Model.Tall * Size, Model.Knee * Size, Model.Scale * Size};
}

/** The middle of the close-up over the feet. The Gear Knight's helm sits down between its shoulders. */
static double FindFaceHeight(uint32 Heritage)
{
	return Heritage == 6u ? 138.0 : static_cast<double>(AcPreWorldCreationAppearance::FaceFramingHeight(Heritage));
}

/** The tangent of half the angle that a 16:9 screen sees across, from the one it sees from top to bottom. */
static double FindAcross(double HalfDown)
{
	return FMath::Tan(HalfDown) * 16.0 / 9.0;
}

/** Sets Frame's edges so that Upper and Lower, heights over the feet, stand at these shares of the picture from its top. */
static void SetEdges(FAcCharacterSceneFrame& Frame, double Upper, double UpperShare, double Lower, double LowerShare)
{
	const double PerShare = (Upper - Lower) / (LowerShare - UpperShare);
	Frame.High = Upper + UpperShare * PerShare;
	Frame.Low = Lower - (1.0 - LowerShare) * PerShare;
	// A camera that looks up or down spaces the shares unevenly, so the edges are found in a few steps.
	for (int32 Step = 0; Step < 8; ++Step)
	{
		const FAcCharacterSceneView View = AcCharacterSceneFraming::FindView(Frame);
		const auto FindShare = [&View](double Height)
		{
			const double Under = FMath::Atan((View.Height - Height) / View.Distance) + FMath::DegreesToRadians(View.Pitch);
			return 0.5 + 0.5 * FMath::Tan(Under) / AcCharacterSceneFraming::FindHalfHeight(View);
		};
		Frame.High += (UpperShare - FindShare(Upper)) * PerShare;
		Frame.Low += (LowerShare - FindShare(Lower)) * PerShare;
	}
}

/** The picture from Distance and Height with Body's top under what covers the view's top, and Foot, a height on it, over
 *  what covers its foot. */
static FAcCharacterSceneFrame StandBetween(const FAcCharacterSceneSpot& Spot, double Distance, double Height,
	const FSceneBody& Body, double Foot, const FVector2f& Covered)
{
	/** The least there is over the head's top, and the most of the view that what is shown of a body takes. */
	static constexpr double HeadRoom = 0.06;
	static constexpr double MostShare = 0.74;
	/** The least it stands in, however much is covered: past that it goes behind the name. */
	static constexpr double LeastRoom = 0.12;
	const double Over = FMath::Max(static_cast<double>(Covered.X), HeadRoom);
	const double Under = FMath::Max(1.0 - FMath::Max(static_cast<double>(Covered.Y), 0.0), Over + LeastRoom);
	const double Head = FMath::Max(Over, Under - MostShare);
	FAcCharacterSceneFrame Frame;
	Frame.Distance = Distance * Body.Scale;
	Frame.Height = Height * Body.Scale;
	SetEdges(Frame, Body.Tall, Head, Foot, Under);
	// Much covered makes a wide picture. Past the widest lens the camera steps back instead: behind it may be a wall.
	const double Widest = FMath::Tan(FMath::DegreesToRadians(0.5 * Spot.WidestView));
	for (int32 Step = 0; Step < 4; ++Step)
	{
		const double Wide = FMath::Tan(FMath::DegreesToRadians(0.5 * AcCharacterSceneFraming::FindView(Frame).FieldOfView)) / Widest;
		if (Wide <= 1.0)
		{
			break;
		}
		Frame.Distance *= Wide;
		SetEdges(Frame, Body.Tall, Head, Foot, Under);
	}
	return Frame;
}

void FAcCharacterSceneFrame::Step(double Times)
{
	const double Middle = 0.5 * (Low + High);
	Distance *= Times;
	Low = Middle + (Low - Middle) * Times;
	High = Middle + (High - Middle) * Times;
}

FVector3f AcCharacterSceneFraming::FindShares(float Closeness)
{
	const float Near = FMath::Clamp(Closeness, FullFigure, Face);
	const float Full = FMath::Max(0.0f, (Usual - Near) / (Usual - FullFigure));
	const float Close = FMath::Max(0.0f, (Near - Usual) / (Face - Usual));
	return FVector3f(Full, 1.0f - Full - Close, Close);
}

FAcCharacterSceneFrame AcCharacterSceneFraming::FindFrame(
	const FAcCharacterSceneSpot& Spot, uint32 Heritage, double Size, const FVector3f& Shares, const FVector2f& Covered)
{
	const FSceneBody Body = FindBody(Heritage, Size);
	const FAcCharacterSceneFrame Full = StandBetween(Spot, Spot.FullDistance, Spot.FullHeight, Body, 0.0, Covered);
	// Where large text covers much of the view, less of the legs shows over it rather than a small figure.
	const double Hidden = FMath::Clamp((static_cast<double>(Covered.Y) - 0.25) / 0.2, 0.0, 1.0);
	const FAcCharacterSceneFrame Cut = StandBetween(Spot, Spot.CameraDistance, Spot.CameraHeight, Body,
		FMath::Lerp(Body.Knee, 1.6 * Body.Knee, Hidden), Covered);
	FAcCharacterSceneFrame Close;
	Close.Height = FindFaceHeight(Heritage) * Size;
	Close.Distance = AcPreWorldCreationAppearance::FaceFramingDistance(Heritage) * CloseUpDistanceScale * Size;
	const double Reach = Close.Distance * FMath::Tan(FMath::DegreesToRadians(0.5 * CloseUpFieldOfView)) * 9.0 / 16.0;
	Close.Low = Close.Height - Reach;
	Close.High = Close.Height + Reach;

	const double Sum = FMath::Max(static_cast<double>(Shares.X + Shares.Y + Shares.Z), UE_KINDA_SMALL_NUMBER);
	const auto Blend = [&Shares, Sum](double InFull, double InCut, double InClose)
	{
		return (InFull * Shares.X + InCut * Shares.Y + InClose * Shares.Z) / Sum;
	};
	FAcCharacterSceneFrame Frame;
	// By ratio, so the figure grows evenly all the way in.
	Frame.Distance = FMath::Exp(Blend(FMath::Loge(Full.Distance), FMath::Loge(Cut.Distance), FMath::Loge(Close.Distance)));
	Frame.Height = Blend(Full.Height, Cut.Height, Close.Height);
	Frame.Low = Blend(Full.Low, Cut.Low, Close.Low);
	Frame.High = Blend(Full.High, Cut.High, Close.High);
	return Frame;
}

double AcCharacterSceneFraming::FindFarthest(const FAcCharacterSceneSpot& Spot)
{
	/** The Olthoi Spitter's model at its full size, and more than the largest text covers. */
	static constexpr uint32 Largest = 13;
	static const FVector2f MostCovered(0.3f, 0.45f);
	return MostSteps * FMath::Max(FindFrame(Spot, Largest, 1.0, FindShares(FullFigure), MostCovered).Distance,
		FindFrame(Spot, Largest, 1.0, FindShares(Usual), MostCovered).Distance);
}

FAcCharacterSceneView AcCharacterSceneFraming::FindView(const FAcCharacterSceneFrame& Frame)
{
	const double Upper = FMath::Atan((Frame.High - Frame.Height) / Frame.Distance);
	const double Lower = FMath::Atan((Frame.Low - Frame.Height) / Frame.Distance);
	FAcCharacterSceneView View;
	View.Distance = Frame.Distance;
	View.Height = Frame.Height;
	View.Pitch = FMath::RadiansToDegrees(0.5 * (Upper + Lower));
	View.FieldOfView = 2.0 * FMath::RadiansToDegrees(FMath::Atan(FindAcross(0.5 * (Upper - Lower))));
	return View;
}

double AcCharacterSceneFraming::FindReach(
	const FAcCharacterSceneSpot& Spot, uint32 Heritage, double Size, const FVector3f& Shares, const FVector2f& Covered)
{
	const FAcCharacterSceneFrame Frame = FindFrame(Spot, Heritage, Size, Shares, Covered);
	return 0.5 * (Frame.High - Frame.Low);
}

double AcCharacterSceneFraming::FindHalfHeight(const FAcCharacterSceneView& View)
{
	return FMath::Tan(FMath::DegreesToRadians(0.5 * View.FieldOfView)) * 9.0 / 16.0;
}

float AcCharacterSceneFraming::FindStepCloseness(int32 Page, bool bClothing)
{
	static constexpr int32 AppearancePage = 3;
	static constexpr int32 SummaryPage = 5;
	if (Page == AppearancePage)
	{
		return bClothing ? FullFigure : Face;
	}
	return Page == SummaryPage ? FullFigure : Usual;
}

void FAcCreationZoom::ShowStep(int32 Page, bool bClothing)
{
	bByHand &= Page == StepPage;
	StepPage = Page;
	StepCloseness = AcCharacterSceneFraming::FindStepCloseness(Page, bClothing);
	if (!bByHand)
	{
		Closeness = StepCloseness;
	}
}

void FAcCreationZoom::Move(float Nearer)
{
	if (Nearer == 0.0f)
	{
		return;
	}
	const float From = GetCloseness();
	bByHand = true;
	Closeness = FMath::Clamp(From + Nearer, AcCharacterSceneFraming::FullFigure, AcCharacterSceneFraming::Face);
}

float FAcCreationZoom::GetCloseness() const
{
	return bHasBow && !bByHand ? FMath::Min(Closeness, AcCharacterSceneFraming::WithBow) : Closeness;
}

void FAcCreationZoom::Reset()
{
	bByHand = false;
	Closeness = StepCloseness;
}
