#pragma once

#include "AcOriginalViewVisibility.h"
#include "Templates/UniquePtr.h"

namespace AcOriginalView
{
	struct FDatSource;
	struct FVisibleRoom
	{
		uint32 CellId = 0;
		TArray<FPortalWindow> Windows;
	};

	struct FRoomViews
	{
		uint32 ViewerCell = 0;
		TArray<FVisibleRoom> Rooms;
		TArray<FPortalWindow> Landscape;
	};

	class FIndoor final
	{
	public:
		explicit FIndoor(const FDatSource& DatSource);
		~FIndoor();
		bool BuildViews(uint32 PlayerCell, uint32 ViewerCell, const FVector& AbsoluteCamera,
			const FMatrix44f& ViewProjection, FRoomViews& OutViews);
		/** Starts opening the cell and portal DATs on a worker, so the first BuildViews need not wait for them (#7157). */
		void Prewarm();

	private:
		class FSource;
		TUniquePtr<FSource> Source;
	};

	/** Drains background DAT-directory release tasks queued by FIndoor teardown before module unload. */
	void WaitForIndoorDatReleases();
}
