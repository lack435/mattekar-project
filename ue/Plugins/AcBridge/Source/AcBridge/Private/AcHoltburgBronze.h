#pragma once

#include "HAL/Platform.h"

class UStaticMeshComponent;

namespace AcHoltburgBronze
{
	inline constexpr uint32 ExteriorId = 0x01002A1B;
	inline constexpr uint32 MemorialId = 0x0100213F;
	inline constexpr const TCHAR* MemorialMeshPath = TEXT("/Game/Mattekar/Rendition/Holtburg/Town/AdvocateMemorial/SM_Pedestal");
	inline constexpr uint32 DoorSetupId = 0x02000D55;
	bool IsSupported(uint32 ModelOrShape);
	void Attach(UStaticMeshComponent& Source, uint32 ModelOrShape);
}
