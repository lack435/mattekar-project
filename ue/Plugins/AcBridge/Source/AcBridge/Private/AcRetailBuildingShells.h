#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Templates/Function.h"

/**
 * The shared building geometry Holtburg's Remastered presentation is fitted to, dressed the same
 * way wherever it is placed: the building shells (surrounds, plaster and joinery, the generated
 * framing, the bronze pedestal, the tavern exterior), the room Environments their interiors are
 * built from (the tavern's rooms, the shared town rooms) and the structure setups those rooms and
 * streets place. A custom server's world keeps a finish only when its DATs carry the same record:
 * the portal record (its 4-byte id excluded) hashes to the retail value. Place-keyed overlays (a
 * single room's painting, one cottage's lantern) stay keyed by place.
 */
namespace AcRetailBuildingShells
{
	/** Retail portal record digests (SHA-1 hex over the record after its id), by GfxObj, Setup or
	 *  Environment id. */
	const TMap<uint32, FString>& RetailDigests();

	/** A building model Holtburg dresses as a whole shell: generated framing and its finishes. */
	bool IsSharedBuilding(uint32 ModelId);

	/** The Environment record (0x0D......) an env cell's room shape key is built from. */
	constexpr uint32 RoomEnvironment(uint32 ShapeKey)
	{
		return 0x0D000000u | (ShapeKey >> 16);
	}

	/** SHA-1 hex over the record after its 4-byte id; empty when the record is shorter. */
	FString RecordDigest(TConstArrayView<uint8> Record);

	/**
	 * True when the record's shared finishes may dress it: always in the retail world, else only for
	 * a record in Expected whose session record ReadRecord returns with the expected digest.
	 */
	bool ShouldDress(bool bRetailWorld, uint32 RecordId, TFunctionRef<bool(TArray<uint8>&)> ReadRecord,
		const TMap<uint32, FString>& Expected = RetailDigests());

	/** A custom world's answers, each record read once (game thread). They hold for one DAT folder and one state of the
	 *  server's patches, so another server's never carry over. */
	class FRecordChecks final
	{
	public:
		/** ShouldDress for the record in DatDirectory, patches included. No folder means not known yet: false, and asked again. */
		bool CanDress(const FString& DatDirectory, uint32 RecordId, const TMap<uint32, FString>& Expected = RetailDigests());

		void Reset();

	private:
		FString Directory;
		uint64 PortalGeneration = 0;
		TMap<uint32, bool> Known;
	};
}
