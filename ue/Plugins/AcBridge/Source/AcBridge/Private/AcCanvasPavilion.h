#pragma once

#include "HAL/Platform.h"

class UStaticMeshComponent;

namespace AcCanvasPavilion
{
	inline constexpr uint32 ExteriorId = 0x01002A53;
	inline constexpr uint32 EntryId = 0x05300000;
	inline constexpr uint32 RoomId = 0x05300001;
	inline constexpr uint32 WeddingExteriorId = 0x01000EFC;
	inline constexpr uint32 WeddingLeftId = 0x03C10000;
	inline constexpr uint32 WeddingRightId = 0x03C10001;
	inline constexpr uint32 WeddingEntryId = 0x03C10002;
	inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/Holtburg/Town/CanvasPavilion/");
	inline constexpr const TCHAR* WeddingAssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/WeddingPavilion/");
	/** Weather identity of the wedding exterior's authored canvas in the streamer's wrapper cache. */
	inline constexpr const TCHAR* WeddingExteriorWeather = TEXT("WeddingCanvasExterior");
	bool IsWedding(uint32 ModelOrShape);
	bool IsSupported(uint32 ModelOrShape);
	/** Attaches the authored part this native shell/cell owns; returns it, or null when the kit is
	 *  incomplete or already attached. The authored material ships dry (CanvasExterior 0): the
	 *  streamer binds the wedding exterior's rain response through its wrapper cache. */
	UStaticMeshComponent* Attach(UStaticMeshComponent& Source, uint32 ModelOrShape);
}
