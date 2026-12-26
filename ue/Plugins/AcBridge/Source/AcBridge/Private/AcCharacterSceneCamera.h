#pragma once

class ACameraActor;
class UWorld;
struct FAcCharacterSceneView;

/** The camera a character scene is seen through (#9476): UAcCharacterSceneDomain places it. */
namespace AcCharacterSceneCamera
{
	/** Null when World can not spawn one. */
	ACameraActor* Spawn(UWorld& World);
	/** Focused on the figure as View says, or by WholeFocus (0 to 1) on the whole place instead. */
	void SetLens(ACameraActor& Camera, const FAcCharacterSceneView& View, float WholeFocus);
}
