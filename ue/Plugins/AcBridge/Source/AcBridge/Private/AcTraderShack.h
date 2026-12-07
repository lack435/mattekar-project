#pragma once

#include "HAL/Platform.h"

class UStaticMeshComponent;

namespace AcTraderShack
{
	inline constexpr uint32 ExteriorId = 0x01002DE9;
	inline constexpr uint32 RoomId = 0x05610000;
	inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/Holtburg/Town/TraderShack/");
	bool IsSupported(uint32 ModelOrShape);
	void Attach(UStaticMeshComponent& Source, uint32 ModelOrShape);
}
