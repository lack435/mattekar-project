#pragma once

#include "HAL/Platform.h"

class AActor;
class ACameraActor;
class APlayerController;
class UAcBridgeSubsystem;
class UWorld;

/** The camera a character scene is seen through (#9476): UAcCharacterSceneDomain places it. */
namespace AcCharacterSceneCamera
{
	/** Null when World can not spawn one. */
	ACameraActor* Spawn(UWorld& World);
	/** Gives the player's view back to PreviousView (null: the player's own), and goes. */
	void Retire(ACameraActor& Camera, AActor* PreviousView);
	/** Leaves the ground of the other places kept ready out of Controller's view: they stand in the same world as the one
	 *  at Landblock, and high land shows from tens of kilometres off. */
	void HideOtherGround(APlayerController& Controller, uint32 Landblock, UAcBridgeSubsystem& Bridge);
}
