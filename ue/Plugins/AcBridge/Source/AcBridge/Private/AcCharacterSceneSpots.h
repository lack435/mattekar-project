#pragma once

#include "AcGroundWindow.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Math/MathFwd.h"
#include "Math/Vector2D.h"

/**
 * The light on a face in the creator's close-up, where the player compares it with the skin swatches: set against the
 * place's own light, so that every swatch reads as itself. No component is over 1: a light's colour ends there.
 */
struct FAcCharacterSceneFaceLight
{
	FLinearColor KeyColor = FLinearColor(0.82f, 0.90f, 1.0f);
	float KeyScale = 0.31f;
	FLinearColor FillColor = FLinearColor(0.95f, 0.95f, 1.0f);
	float FillScale = 0.68f;
	float RimScale = 0.5f;
};

/** A light on a character's place: how far beyond the figure, to its right and over its feet, in centimetres. */
struct FAcCharacterSceneGlow
{
	double Forward = 0.0;
	double Right = 0.0;
	double Height = 0.0;
	float Reach = 1000.0f;
	float Intensity = 0.0f;
	FLinearColor Color = FLinearColor(1.0f, 0.62f, 0.32f);
	/** It is a flame's. */
	bool bFlickers = false;
};

/**
 * Where a heritage's character stands behind character select and create (#9476): a corner of the real world, drawn by
 * the ordinary world domains in the game's own light, held at one time of day. A new heritage is one more entry.
 */
struct FAcCharacterSceneSpot
{
	/** ACE's heritage number. */
	uint32 Heritage = 0;
	/** The outdoor landblock (0xXXYY) and the figure's place in it, in metres. */
	uint16 Landblock = 0;
	double X = 0.0;
	double Y = 0.0;
	/** The Unreal yaw the camera looks along, in degrees. */
	double CameraYaw = 0.0;
	/** Camera pitch in degrees, its height over the figure's feet and its distance, in centimetres. */
	double CameraPitch = -1.6;
	double CameraHeight = 105.0;
	double CameraDistance = 942.0;
	/** The view across a 16:9 screen, for the whole figure. A landmark takes a wider view than a street does; the wider the
	 *  view, the nearer the camera for a figure as tall. */
	double FieldOfView = 28.0;
	/** Where the figure must be smaller, to stand clear of large text, the lens widens up to this and then the camera
	 *  steps back: behind it may be a wall. */
	double WidestView = 60.0;
	/** The fraction of the day held. */
	float DayPhase = 0.0f;
	/** How far the figure is turned off the camera, in degrees: positive toward the camera's right. */
	double FigureTurn = -24.0;
	/** The region's day group, which sets the sky (0 to 6 clear, 7 to 9 fair, 12 to 14 cloudy). */
	uint32 DayGroup = 1;
	/** The figure's key light, coloured by what lights the place, and its strength there. */
	FLinearColor KeyColor = FLinearColor(1.0f, 0.90f, 0.78f);
	float KeyScale = 1.0f;
	/** The strength of the pool of light on the ground where it stands. */
	float GroundScale = 1.0f;
	/** The figure's fill light's colour, and the strength of its fill and rim lights. */
	FLinearColor FillColor = FLinearColor(0.80f, 0.84f, 0.86f);
	float FillScale = 1.0f;
	float RimScale = 1.0f;
	FAcCharacterSceneFaceLight Face;
	/** Lights on the place itself, as from a lantern or the low sun. */
	TArray<FAcCharacterSceneGlow> Glows;
	/** Haze over the ground of the place, which sets its far parts back: how far beyond the figure its middle is, its
	 *  reach round it, in centimetres, and how thick it is (0 for none). */
	double HazeForward = 5500.0;
	float HazeReach = 4500.0f;
	float HazeDensity = 0.005f;
};

/** Where the camera stands before a figure: its distance, its height over the feet, its pitch, and how wide it sees. */
struct FAcCharacterSceneView
{
	double Distance = 0.0;
	double Height = 0.0;
	double Pitch = 0.0;
	double FieldOfView = 0.0;
};

namespace AcCharacterSceneSpots
{
	/** Half the height that View takes in at one centimetre; every screen keeps it, a wider one sees more to the sides. */
	double FindHalfHeight(const FAcCharacterSceneView& View);
	/** Spot's view as the camera comes in: Closeness 0 is the whole figure, 1 the face of Heritage's body (0: a person's).
	 *  Covered is how much of the view's height the screen covers, from the top (X) and from the bottom up (Y): the whole
	 *  figure stands between the two, high hair and all, smaller if it must. */
	FAcCharacterSceneView FindView(const FAcCharacterSceneSpot& Spot, uint32 Heritage, double Closeness,
		const FVector2f& Covered = FVector2f::ZeroVector);
	/** The middle of a level square field, HalfSizeCm each way along the axes, that lies wholly behind a figure at
	 *  FigurePlace for a camera looking along CameraYaw. */
	FVector FindFieldBehind(const FVector& FigurePlace, double CameraYaw, double HalfSizeCm);
	/** Spot's camera view for AcGroundWindow frustum checks (landblock, absolute Unreal cm, camera yaw). */
	AcGroundWindow::FScenePlace FindScenePlace(const FAcCharacterSceneSpot& Spot);
	/** Heritage's spot, or the Aluvian one for a heritage that has none yet, or for 0 (unknown). */
	const FAcCharacterSceneSpot& Find(uint32 Heritage);
	/** The heritage whose spot is the starting town Name; 0 for a town with none. */
	uint32 FindTown(const FString& Name);
	/** Every heritage with a spot, in the order a player choosing among them is likely to need them: Heritage, then its
	 *  neighbours in the creator's list by how near they are. The starting towns' come right after Heritage with bTownsFirst. */
	TArray<uint32> ListNearest(uint32 Heritage, bool bTownsFirst);
}
