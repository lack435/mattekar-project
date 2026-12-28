#pragma once

#include "Containers/ArrayView.h"
#include "Math/Vector2D.h"

class UAcCharacterSceneDomain;
class UWidget;
struct FGeometry;
struct FPointerEvent;

/**
 * How the player turns the figure in the character scene (#9476), the same on the server list, character select and the
 * creator: a left drag on the open scene, or the pad's right stick. The side facing the camera follows either. The screen
 * says where its scene is open and passes the degrees to UAcCharacterSceneDomain::TurnFigure.
 */
class FAcCharacterFigureTurn final
{
public:
	/** The view shows a figure's scene to turn it in. */
	static bool IsPossible(const UAcCharacterSceneDomain* Scene);
	/** ScreenPosition is on one of these that is shown: a press there is the panel's, wherever on it. */
	static bool IsOverAny(TConstArrayView<const UWidget*> Panels, const FVector2D& ScreenPosition);
	static float FindStickDegrees(float StickX, float DeltaSeconds);

	/** A press on the open scene; false, with nothing begun, for any button but the left. */
	bool Start(const FGeometry& Geometry, const FPointerEvent& MouseEvent);
	/** The degrees the pointer's move since the last one turns the figure by. */
	float Step(const FGeometry& Geometry, const FPointerEvent& MouseEvent);
	/** Whether this release ended a drag. */
	bool Finish(const FPointerEvent& MouseEvent);
	void Cancel() { bDragging = false; }
	bool IsDragging() const { return bDragging; }

private:
	bool bDragging = false;
	float LastPointer = 0.0f;
};
