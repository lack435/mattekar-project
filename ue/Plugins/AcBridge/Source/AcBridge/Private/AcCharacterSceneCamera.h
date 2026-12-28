#pragma once

#include "HAL/Platform.h"
#include "Math/MathFwd.h"

class AActor;
class ACameraActor;
class APlayerController;
class UAcBridgeSubsystem;
class UAcWorldStreamer;
class UWorld;
struct FAcCharacterSceneFrame;
struct FAcCharacterSceneSpot;
struct FAcCharacterSceneView;

/** The camera a character scene is seen through (#9476): UAcCharacterSceneDomain places it. */
namespace AcCharacterSceneCamera
{
	/** Null when World can not spawn one. */
	ACameraActor* Spawn(UWorld& World);
	/** Gives the player's view back to PreviousView (null: the player's own), and goes. */
	void Retire(ACameraActor& Camera, AActor* PreviousView);
	/** Stands Camera where View has it before the figure at Feet, looking along Yaw, the figure at FigureFraction across the
	 *  screen. Sway is how much of the camera's slow wandering there is, 0 for none. */
	void Place(ACameraActor& Camera, const FVector& Feet, double Yaw, const FAcCharacterSceneView& View, float FigureFraction,
		double Sway);
	/** Lifts the camera of Frame, at Spot, out of ground that rises toward it; the figure, on ground FigureGroundCm high,
	 *  stays in the picture as it is, FigureFraction across the screen. */
	void KeepOverGround(FAcCharacterSceneFrame& Frame, const FAcCharacterSceneSpot& Spot, float FigureGroundCm,
		float FigureFraction, const UWorld& World, const UAcWorldStreamer& Streamer);
	/** The game window's width over its height; a 16:9 screen's without one. */
	double FindAspectRatio(const UWorld& World);
	/** Leaves the ground of the other places kept ready out of Controller's view: they stand in the same world as the one
	 *  at Landblock, and high land shows from tens of kilometres off. */
	void HideOtherGround(APlayerController& Controller, uint32 Landblock, UAcBridgeSubsystem& Bridge);
}
