#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/StaticArray.h"
#include "Containers/UnrealString.h"

#include <cstdint>
#include <vector>

/**
 * The server overlay records a Local content slot was prepared from (#10013), written beside the slot by Setup
 * (tools/rendition/dat_overlay_v1.py); a world set baked from such an overlay carries its land records the same
 * way. The slot's content stands for a record only while the server's current
 * one has the same content; a record that changed, arrived or was deleted since draws from the DATs. Only
 * drawing asks this: the simulation always reads the current records.
 */
class FAcPreparedOverlay final
{
public:
	/** Read a slot's list. Without one (a retail slot, or an earlier Setup's) nothing patched is prepared. */
	bool Load(const FString& SlotRoot);
	/** Read a list; a damaged one leaves none. */
	bool Read(TConstArrayView<uint8> Bytes);

	/** The cell record is one the slot was prepared from, unchanged since. */
	bool IsCellRecordPrepared(uint32 Id) const;
	/** The slot's terrain, buildings and scenery stand for the landblock: its land records are the ones the slot
	 *  was prepared from (or neither is patched), and no other record it was prepared from changed since. */
	bool IsLandblockPrepared(uint32 LandblockWord) const;
	/** The slot was prepared from this cell record, whatever the server's is now. */
	bool IsCellRecordListed(uint32 Id) const;
	/** The landblock's cell records that are patched now or were when the slot was prepared. */
	TSet<uint32> FindCellRecords(uint32 LandblockWord) const;
	/** The landblock's heights and ground types alone are the ones the slot was prepared from. */
	bool IsLandPrepared(uint32 LandblockWord) const;
	/** Whether both were prepared from the same object list of a landblock. */
	bool HasSameObjects(const FAcPreparedOverlay& Other, uint32 LandblockWord) const;
	/**
	 * A slot prepared before the server's latest records can still serve the session: records may have changed or
	 * left (they are asked one by one), but most are still patched and the Region, which every prepared landblock's
	 * ground was built with, is the same.
	 */
	bool IsUsableWithLaterRecords(const FString& DatDirectory) const;
	/** The slot holds the portal record's content in an earlier state. */
	bool HasPortalRecordChanged(const FString& DatDirectory, uint32 Id) const;
	TSet<uint32> FindChangedPortalRecords(const FString& DatDirectory) const;
	/** Environments (0x0D......) neither the slot nor the installed DATs have: no exported shape fits their rooms. */
	TSet<uint32> FindNewEnvironments(const FString& DatDirectory) const;
	/** How many of the landblocks patched now or in the list are not prepared. */
	int32 CountUnpreparedLandblocks() const;

private:
	using FDigest = TStaticArray<uint8, 32>;
	using FRecords = TMap<uint32, FDigest>;
	/** The current record's content digest: zeros for a deleted one, false when the overlay has none or it is unreadable. */
	static bool HashCurrentRecord(uint8 File, uint32 Id, FDigest& OutDigest);
	static bool IsUnchanged(uint8 File, uint32 Id, const FDigest& Prepared);

	/** By EDatOverlayFile. */
	TStaticArray<FRecords, 3> Records;
	/** Each landblock's prepared cell records. */
	TMultiMap<uint32, uint32> CellRecordsByLandblock;
};
