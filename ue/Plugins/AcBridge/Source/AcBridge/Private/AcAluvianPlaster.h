#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "UObject/SoftObjectPath.h"

namespace AcAluvianPlaster
{
enum class ELayout : uint8
{
	Panel,
	Gable,
	Infill,
	TavernGable,
	Wall,
	FramedCap,
	FramedCross
};

const TCHAR* MaterialPath(ELayout Layout);
// Called only by the Aluvian exterior owner; native surface ids are not culture selectors.
const TCHAR* NativeSurfacePath(uint32 Surface);
TArray<FSoftObjectPath> AssetPaths();
}
