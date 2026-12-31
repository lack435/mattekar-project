#pragma once

#include "HAL/Platform.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

struct FAcCharacterSceneSpot;

/** Where the camera stands before a figure: its distance, its height over the feet, its pitch, and how wide it sees. */
struct FAcCharacterSceneView
{
	double Distance = 0.0;
	double Height = 0.0;
	double Pitch = 0.0;
	double FieldOfView = 0.0;
};

/**
 * The same as the picture it makes: where the camera stands, and the heights over the figure's feet, in centimetres, that
 * the picture's lower and upper edges cross at the figure. A figure has one size in every place this way, whatever the
 * camera's distance there, and between two frames it only grows or shrinks.
 */
struct FAcCharacterSceneFrame
{
	double Distance = 0.0;
	double Height = 0.0;
	double Low = 0.0;
	double High = 0.0;

	/** The camera Times as far off through the same lens, what is in the middle of the picture staying there. */
	void Step(double Times);
};

/** How a character stands in the picture behind character select and create (#9987). */
namespace AcCharacterSceneFraming
{
	/** How near the camera stands: the whole figure down to its feet, as the server list and character select open;
	 *  cut around the knees with the place standing tall behind it, as the creator opens; its face. */
	inline constexpr float FullFigure = 0.0f;
	inline constexpr float Usual = 0.4f;
	/** Far enough for all of a drawn bow, which stands higher than the head, or an aimed crossbow, which reaches far to
	 *  the side. */
	inline constexpr float WithBow = 0.1f;
	inline constexpr float Face = 1.0f;
	/** How much nearer one press of a zoom button or one notch of the wheel is. */
	inline constexpr float ZoomNotch = 0.2f;

	/** How much of each of the three (X the whole figure, Y the usual, Z the face) a camera this near has. The camera eases
	 *  these, so it goes from any one straight to any other. */
	FVector3f FindShares(float Closeness);
	/** The picture of Heritage's body (0: a person's), drawn at Size times its model, at Spot. The camera stands back and
	 *  up by Size with it, so it looks the same and only the place behind is seen from there. Covered is how much of the view's height the screen covers,
	 *  from the top (X) and from the bottom up (Y): the head stays under the one and the feet, or in the usual frame the
	 *  knees, over the other. */
	FAcCharacterSceneFrame FindFrame(const FAcCharacterSceneSpot& Spot, uint32 Heritage, double Size, const FVector3f& Shares,
		const FVector2f& Covered = FVector2f::ZeroVector);
	FAcCharacterSceneView FindView(const FAcCharacterSceneFrame& Frame);
	/** Half the height of what FindFrame's picture takes in at the figure, in centimetres. */
	double FindReach(const FAcCharacterSceneSpot& Spot, uint32 Heritage, double Size, const FVector3f& Shares,
		const FVector2f& Covered);
	/** How much farther off the camera starts: as it moves in on a figure that is new, and at most where one that stays was
	 *  smaller in the picture of the place before. */
	inline constexpr double ArrivalStep = 0.05;
	inline constexpr double MostStayStep = 0.1;
	inline constexpr double MostSteps = (1.0 + ArrivalStep) * (1.0 + MostStayStep);
	/** The farthest from the figure that the camera stands at Spot: before the largest body, as much covered as may be, as
	 *  it arrives. */
	double FindFarthest(const FAcCharacterSceneSpot& Spot);
	/** The camera steps to the figure's side to leave room for a panel: at most by this much of its distance. */
	inline constexpr double MostSideStep = 0.38;
	/** Half the height that View takes in at one centimetre; every screen keeps it, a wider one sees more to the sides. */
	double FindHalfHeight(const FAcCharacterSceneView& View);

	/** How near the camera stands as a step of the creator opens: its page, and whether that page is about the clothes. */
	float FindStepCloseness(int32 Page, bool bClothing);
}

/** The creator's zoom: each step opens in its own frame, and what the player chooses by hand stays until the next step. */
class FAcCreationZoom final
{
public:
	/** The step shown now; the same one again changes nothing the player chose. */
	void ShowStep(int32 Page, bool bClothing);
	/** Whether a drawn bow or an aimed crossbow has to be in the picture: a step's own frame is no nearer then. */
	void MakeRoomForBow(bool bInHasBow) { bHasBow = bInHasBow; }
	/** Nearer, or farther below 0. */
	void Move(float Nearer);
	/** Back to the step's own frame. */
	void Reset();
	/** The creator closed: it opens as new. */
	void Close() { *this = FAcCreationZoom(); }
	float GetCloseness() const;

private:
	int32 StepPage = INDEX_NONE;
	float StepCloseness = AcCharacterSceneFraming::Usual;
	float Closeness = AcCharacterSceneFraming::Usual;
	bool bByHand = false;
	bool bHasBow = false;
};
