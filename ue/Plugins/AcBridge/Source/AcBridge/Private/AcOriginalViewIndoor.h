#pragma once

#include "AcOriginalViewVisibility.h"
#include "Math/Quat.h"
#include "Templates/UniquePtr.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace AcCore
{
	struct FDatEnvCell;
	struct FDatEnvironment;
}
#endif

namespace AcOriginalView
{
	struct FDatSource;
	struct FVisibleRoom
	{
		uint32 CellId = 0;
		TArray<FPortalWindow> Windows;
		/** Reached through an outdoor building entrance rather than directly from ViewerCell. */
		bool bFromLandscape = false;
	};

	struct FRoomViews
	{
		uint32 ViewerCell = 0;
		TArray<FVisibleRoom> Rooms;
		TArray<FPortalWindow> Landscape;
	};

#if WITH_DEV_AUTOMATION_TESTS
	struct FTestBuildingEntrance
	{
		uint32 Block = 0;
		uint32 Cell = 0;
		int32 Reciprocal = INDEX_NONE;
		FVector OriginMeters = FVector::ZeroVector;
		FQuat Rotation = FQuat::Identity;
		uint16 Flags = 0;
		TArray<uint16> Candidates;
		TArray<FVector> VerticesMeters;
	};
#endif

	class FIndoor final
	{
	public:
		explicit FIndoor(const FDatSource& DatSource);
		~FIndoor();
		bool BuildViews(uint32 PlayerCell, uint32 ViewerCell, const FVector& AbsoluteCamera,
			const FMatrix44f& ViewProjection, FRoomViews& OutViews);
		/** Starts opening the cell and portal DATs on a worker, so the first BuildViews need not wait for them (#7157). */
		void Prewarm();
#if WITH_DEV_AUTOMATION_TESTS
		/** Populates an in-memory cell/shape/entrance fixture so tests exercise BuildViews without DAT files. */
		void SetTestFixture(TArray<AcCore::FDatEnvCell>&& TestCells, TArray<AcCore::FDatEnvironment>&& TestShapes,
			TConstArrayView<FTestBuildingEntrance> TestEntrances);
#endif

	private:
		class FSource;
		TUniquePtr<FSource> Source;
	};

	/** Drains background DAT-directory release tasks queued by FIndoor teardown before module unload. */
	void WaitForIndoorDatReleases();
}
