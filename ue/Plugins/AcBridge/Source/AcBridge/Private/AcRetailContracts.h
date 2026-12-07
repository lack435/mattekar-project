#pragma once

#include "AcBridgeReaderTypes.h"
#include "AcCore/AcContractTable.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

#include <map>

/**
 * Retail's Contracts tab (gmContractsUI; re/wire/ui-journal.md, "The Contracts tab"): the portal's contract table and
 * the text, detail and sort rules the tab applies to the player's trackers against the game clock. Engine-free but for
 * the containers; Original View's retail journal (UAcRetailJournalDomain) drives it.
 */
namespace AcRetailContracts
{
	using FContractTable = std::map<uint32, AcCore::FContract>;

	/** The portal's contract table from the player's DATs, read once; null when it cannot be read. */
	TSharedPtr<const FContractTable> FindTable();
	/** Row's catalog text and flags from Contract into Row, as the bridge's journal capture copies them. */
	void ApplyCatalog(const AcCore::FContract& Contract, FAcJournalContractState& Row);

	/** One of the player's trackers, with its contract (null: the id is not in the table). */
	struct FRow
	{
		uint32 ContractId = 0;
		uint32 Stage = 0;
		double TimeWhenDone = 0.0;
		double TimeWhenRepeats = 0.0;
		/** When the row arrived, on the game clock (time_of_server_update). */
		double TimeOfServerUpdate = 0.0;
		const AcCore::FContract* Contract = nullptr;
		/** The name and status as the list was last rebuilt (ContractInfo), which the sorts compare. */
		FString Name;
		FString Status;
	};

	enum class ESort : uint8
	{
		Name,
		Status,
	};

	/** The detail under the list (UpdateButtons). An unset location leaves the old text, as a zero cell does in retail. */
	struct FDetail
	{
		FString Status;
		FString Contact;
		TOptional<FString> ContactLocation;
		TOptional<FString> QuestLocation;
		FString Timed;
		FString Notes;
	};

	/** The name a row shows: the contract's, or "Contract #<id>" for an id missing from the table (retail crashes). */
	FString FormatName(const FRow& Row);
	/** Completed status shared by both views; a set remaining time is a repeat lockout, not an active quest timer. */
	FString FormatRepeatStatus(bool bRepeatable, TOptional<double> RemainingSeconds);
	/**
	 * GetStatusText at Now: stage 1 "Available"; 2 "In Progress"; 3 "Done (<left> to Repeat)" while the repeat timer runs,
	 * then "Available", or with no repeat time "Done" ("Available" for a repeatable contract); 4 and up the progress
	 * format with stage - 4, or "In Progress"; otherwise empty, and empty for a contract not in the table.
	 */
	FString FormatStatus(const FRow& Row, double Now);
	/** The detail of Row at Now; false (leave the old text) when its contract is not in the table. */
	bool BuildDetail(const FRow& Row, double Now, FDetail& OutDetail);
	/** The rows from the player's trackers, in id order (the tracker table's), each named and given its status. */
	TArray<FRow> BuildRows(const TArray<FAcJournalContractState>& Trackers, const FContractTable* Table, double Now);
	/**
	 * SortContractList: Name compares the lower-cased names; Status puts two stage-3 rows in order of the time left to
	 * repeat, else compares the lower-cased statuses, ties by name. Reverse flips the comparison. A stable sort, as
	 * retail's is for the short lists it sorts (insertion below 16 rows).
	 */
	void Sort(TArray<FRow>& Rows, ESort Sort, bool bReverse, double Now);

	/**
	 * The tab (gmContractsUI): the trackers last read, the rows built from them, the sort, the selection by position,
	 * and the text the detail last took, which stays when nothing replaces it.
	 */
	class FPage final
	{
	public:
		/** The table to name the rows from (null: every row is unknown). */
		void SetTable(TSharedPtr<const FContractTable> InTable) { Table = MoveTemp(InTable); }
		bool HasTable() const { return Table.IsValid(); }
		/** A login ended: no trackers, rows, selection or detail; the sort back to name, ascending. The table stays. */
		void Reset();
		/** The player's trackers changed (a table or an update): the rows rebuilt and sorted. */
		void SetTrackers(TArray<FAcJournalContractState> InTrackers, double Now);
		/** RebuildContractList, then SortContractList: the selection stays at its position. */
		void Rebuild(double Now);
		/** A sort header: the active column again flips the order, another starts ascending; then rebuilt and sorted. */
		void ClickSort(ESort Column, double Now);
		/** A press on a row: it is selected and the detail filled. */
		void Select(int32 Index, double Now);
		/** While shown, every half second of game time: the rows' statuses and the detail rewritten. */
		void Tick(double Now);
		/** The selected row's contract id, 0 for none (Abandon). */
		uint32 GetSelectedContractId() const;

		const TArray<FRow>& GetRows() const { return Rows; }
		/** The status a row's field shows, recomputed at each rebuild and refresh. */
		const FString& GetShownStatus(int32 Index) const { return ShownStatus[Index]; }
		int32 GetSelected() const { return Selected; }
		/** The detail's texts by element, as last set; an element not yet set keeps its layout text. */
		const TMap<uint32, FString>& GetDetail() const { return Detail; }

	private:
		void SortRows(double Now);
		void UpdateDetail(double Now);

		TSharedPtr<const FContractTable> Table;
		TArray<FAcJournalContractState> Trackers;
		TArray<FRow> Rows;
		TArray<FString> ShownStatus;
		int32 Selected = INDEX_NONE;
		ESort SortColumn = ESort::Name;
		bool bReverse = false;
		double NextRefresh = 0.0;
		TMap<uint32, FString> Detail;
	};
}
