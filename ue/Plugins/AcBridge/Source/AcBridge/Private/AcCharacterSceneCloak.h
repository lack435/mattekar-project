#pragma once

#include "Math/MathFwd.h"

class AActor;
class UWorld;

/** Who stands in a character scene for a character never seen in world on this PC (#10342): the server's list says neither
 *  heritage nor gender, so it is one dark cloaked shape that could be any of them. */
namespace AcCharacterSceneCloak
{
	/** Out of sight at Place, facing as a dressed body does; with nothing to see when its content is missing, so that
	 *  whoever stood there still leaves. */
	AActor* Spawn(UWorld& World, const FTransform& Place);
}
