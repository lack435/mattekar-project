#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Templates/FunctionFwd.h"

struct FAcCharacterSceneSpot;

/**
 * Which spot a heritage's scene has in the world being played (#9985). A server's own world may have lost a landmark: its
 * landblock then has no objects in that world's DAT, and the character stands at a plainer spot that is there.
 */
class FAcCharacterSceneLandmarks final
{
public:
	/** The first of Heritage's own spot, its plainer one and the Aluvian one whose Landmark Stands has;
	 *  its own where none does. */
	static const FAcCharacterSceneSpot& Choose(uint32 Heritage, TFunctionRef<bool(uint16)> Stands);
	/** The same in the world whose DATs are in DatDirectory. One that can not be read has every landmark. */
	const FAcCharacterSceneSpot& Find(uint32 Heritage, const FString& DatDirectory);
	/** Asks the DAT again: a server's patches may have come. */
	void Forget() { Known.Reset(); }

private:
	FString Directory;
	TMap<uint16, bool> Known;
};
