#include "AcRetailContracts.h"

#include "AcBridgeLog.h"
#include "AcBridgeReaderTypes.h"
#include "AcCore/AcDatContainer.h"
#include "AcOriginalViewUiLayout.h"
#include "AcRetailJournal.h"
#include "AcRetailJournalLayout.h"
#include "AcUiCellLocation.h"
#include "Misc/Paths.h"
#include "ac_bridge_protocol.h"
#include "ac_journal_policy.h"

#include <filesystem>
#include <limits>

namespace AcRetailContracts
{
	static FString Widen(const std::string& Narrow)
	{
		return AcRetailJournal::DecodeNarrow(
			TConstArrayView<uint8>(reinterpret_cast<const uint8*>(Narrow.data()), static_cast<int32>(Narrow.size())));
	}

	/** (int) of a positive time left, as retail truncates it for DeltaTimeToString. */
	static uint32 WholeSeconds(double Seconds)
	{
		return static_cast<uint32>(FMath::Min(Seconds, static_cast<double>(std::numeric_limits<int32>::max())));
	}

	TSharedPtr<const FContractTable> FindTable()
	{
		static TSharedPtr<const FContractTable> Table;
		static bool bReadAttempted = false;
		if (!bReadAttempted)
		{
			bReadAttempted = true;
			const FString Directory = FindOriginalViewDatDirectory(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
			AcCore::FDatContainer Portal;
			TSharedRef<FContractTable> Read = MakeShared<FContractTable>();
			if (!Directory.IsEmpty() && Portal.Open(std::filesystem::path(*Directory) / "client_portal.dat") &&
				AcCore::ReadContractTable(Portal, *Read))
			{
				Table = Read;
			}
			else
			{
				UE_LOG(LogAcUi, Warning, TEXT("Contracts: no contract table in the portal DAT in '%s'; contracts show unnamed."),
					*Directory);
			}
		}
		return Table;
	}

	void ApplyCatalog(const AcCore::FContract& Contract, FAcJournalContractState& Row)
	{
		Row.Flags |= AC_JOURNAL_CONTRACT_METADATA_VALID;
		if (Contract.bTimed)
		{
			Row.Flags |= AC_JOURNAL_CONTRACT_TIMER_DEFINED;
		}
		if (Contract.bRepeatable)
		{
			Row.Flags |= AC_JOURNAL_CONTRACT_REPEATABLE;
		}
		Row.Name = Widen(Contract.Name);
		Row.Description = Widen(Contract.Description);
		Row.DescriptionProgress = Widen(Contract.DescriptionProgress);
		Row.ContactStartName = Widen(Contract.NpcStartName);
		Row.ContactEndName = Widen(Contract.NpcEndName);
		Row.ContactStartCellId = Contract.NpcStartCell;
		Row.ContactEndCellId = Contract.NpcEndCell;
		Row.QuestCellId = Contract.QuestAreaCell;
	}

	FString FormatName(const FRow& Row)
	{
		return Row.Contract ? Widen(Row.Contract->Name) : FString::Printf(TEXT("Contract #%u"), Row.ContractId);
	}

	FString FormatRepeatStatus(bool bRepeatable, TOptional<double> RemainingSeconds)
	{
		if (RemainingSeconds.IsSet())
		{
			return RemainingSeconds.GetValue() > 0.0 ? FString::Printf(TEXT("Done (%s to Repeat)"),
				*AcRetailJournal::FormatDuration(WholeSeconds(RemainingSeconds.GetValue()))) : FString(TEXT("Available"));
		}
		return bRepeatable ? TEXT("Available") : TEXT("Done");
	}

	FString FormatStatus(const FRow& Row, double Now)
	{
		const AcCore::FContract* Contract = Row.Contract;
		if (!Contract)
		{
			return FString();
		}
		switch (Row.Stage)
		{
		case 0u:
			return FString();
		case 1u:
			return TEXT("Available");
		case 2u:
			return TEXT("In Progress");
		case 3u:
			return FormatRepeatStatus(Contract->bRepeatable, Row.TimeWhenRepeats > 0.0
				? TOptional<double>(Row.TimeWhenRepeats - (Now - Row.TimeOfServerUpdate)) : TOptional<double>());
		default:
			// The progress format with the count; never DAT text through a printf.
			return Contract->DescriptionProgress.empty() ? FString(TEXT("In Progress"))
				: Widen(AcCore::FormatContractProgress(Contract->DescriptionProgress, int64{Row.Stage} - 4));
		}
	}

	bool BuildDetail(const FRow& Row, double Now, FDetail& OutDetail)
	{
		const AcCore::FContract* Contract = Row.Contract;
		if (!Contract)
		{
			return false;
		}
		OutDetail = {};
		// Notes: the description, never the progress text.
		OutDetail.Notes = Widen(Contract->Description);
		const bool bStartContact = AcJournal_UseStartContact(Row.Stage, !Contract->NpcStartName.empty(),
			!Contract->NpcEndName.empty()) != 0;
		OutDetail.Contact = Widen(bStartContact ? Contract->NpcStartName : Contract->NpcEndName);
		const uint32 ContactCell = bStartContact ? Contract->NpcStartCell : Contract->NpcEndCell;
		if (ContactCell != 0u)
		{
			OutDetail.ContactLocation = AcUiCellLocation::Format(ContactCell);
		}
		if (Contract->QuestAreaCell != 0u)
		{
			OutDetail.QuestLocation = AcUiCellLocation::Format(Contract->QuestAreaCell);
		}
		OutDetail.Status = FormatStatus(Row, Now);
		if (!Contract->bTimed)
		{
			OutDetail.Timed = TEXT("None");
		}
		else
		{
			const double Left = Row.TimeWhenDone - (Now - Row.TimeOfServerUpdate);
			OutDetail.Timed = Left > 0.0 ? AcRetailJournal::FormatDuration(WholeSeconds(Left)) : FString(TEXT("Finished"));
		}
		return true;
	}

	TArray<FRow> BuildRows(const TArray<FAcJournalContractState>& Trackers, const FContractTable* Table, double Now)
	{
		TArray<FRow> Rows;
		Rows.Reserve(Trackers.Num());
		for (const FAcJournalContractState& Tracker : Trackers)
		{
			FRow& Row = Rows.AddDefaulted_GetRef();
			Row.ContractId = Tracker.ContractId;
			Row.Stage = Tracker.Stage;
			Row.TimeWhenDone = Tracker.TimeWhenDone;
			Row.TimeWhenRepeats = Tracker.TimeWhenRepeats;
			Row.TimeOfServerUpdate = Tracker.TimeOfServerUpdate;
			if (Table)
			{
				const FContractTable::const_iterator Found = Table->find(Tracker.ContractId);
				Row.Contract = Found != Table->end() ? &Found->second : nullptr;
			}
		}
		Rows.StableSort([](const FRow& Left, const FRow& Right) { return Left.ContractId < Right.ContractId; });
		for (FRow& Row : Rows)
		{
			Row.Name = FormatName(Row);
			Row.Status = FormatStatus(Row, Now);
		}
		return Rows;
	}

	static int32 CompareLowered(const FString& Left, const FString& Right)
	{
		return FCString::Strcmp(*Left.ToLower(), *Right.ToLower());
	}

	void Sort(TArray<FRow>& Rows, ESort Sort, bool bReverse, double Now)
	{
		const auto RepeatLeft = [Now](const FRow& Row) { return Row.TimeWhenRepeats - (Now - Row.TimeOfServerUpdate); };
		Rows.StableSort([Sort, bReverse, &RepeatLeft](const FRow& Left, const FRow& Right)
		{
			if (Sort == ESort::Status)
			{
				if (Left.Stage == 3u && Right.Stage == 3u)
				{
					// Two waiting rows by the time left to repeat; the same time left goes by name.
					const double LeftTime = RepeatLeft(Left);
					const double RightTime = RepeatLeft(Right);
					if (LeftTime != RightTime)
					{
						return bReverse ? LeftTime > RightTime : LeftTime < RightTime;
					}
				}
				else if (const int32 Order = CompareLowered(Left.Status, Right.Status); Order != 0)
				{
					return bReverse ? Order > 0 : Order < 0;
				}
			}
			const int32 Order = CompareLowered(Left.Name, Right.Name);
			return bReverse ? Order > 0 : Order < 0;
		});
	}

	void FPage::Reset()
	{
		Trackers.Reset();
		Rows.Reset();
		ShownStatus.Reset();
		Selected = INDEX_NONE;
		SortColumn = ESort::Name;
		bReverse = false;
		NextRefresh = 0.0;
		Detail.Reset();
	}

	void FPage::SetTrackers(TArray<FAcJournalContractState> InTrackers, double Now)
	{
		// The notices rebuild and sort even while the tab is hidden.
		Trackers = MoveTemp(InTrackers);
		Rebuild(Now);
	}

	void FPage::Rebuild(double Now)
	{
		Rows = BuildRows(Trackers, Table.Get(), Now);
		SortRows(Now);
	}

	void FPage::ClickSort(ESort Column, double Now)
	{
		// SortContractList rebuilds the rows before sorting, so a status sort compares each status as it is now.
		bReverse = Column == SortColumn ? !bReverse : false;
		SortColumn = Column;
		Rebuild(Now);
	}

	void FPage::SortRows(double Now)
	{
		Sort(Rows, SortColumn, bReverse, Now);
		// RebuildContractListbox: the rows again, each status recomputed, and the same position selected (when the
		// list still has it), whichever contract is there now.
		ShownStatus.Reset(Rows.Num());
		for (const FRow& Row : Rows)
		{
			ShownStatus.Add(FormatStatus(Row, Now));
		}
		if (!Rows.IsValidIndex(Selected))
		{
			Selected = INDEX_NONE;
		}
		UpdateDetail(Now);
	}

	void FPage::Select(int32 Index, double Now)
	{
		if (Rows.IsValidIndex(Index))
		{
			Selected = Index;
			UpdateDetail(Now);
		}
	}

	void FPage::Tick(double Now)
	{
		if (Now < NextRefresh)
		{
			return;
		}
		NextRefresh = Now + AcRetailJournalLayout::ContractRefreshSeconds;
		for (int32 Index = 0; Index < Rows.Num(); ++Index)
		{
			ShownStatus[Index] = FormatStatus(Rows[Index], Now);
		}
		UpdateDetail(Now);
	}

	uint32 FPage::GetSelectedContractId() const
	{
		return Rows.IsValidIndex(Selected) ? Rows[Selected].ContractId : 0u;
	}

	void FPage::UpdateDetail(double Now)
	{
		// UpdateButtons: no selection, or a contract the table lacks, leaves the text as it was.
		FDetail Built;
		if (!Rows.IsValidIndex(Selected) || !BuildDetail(Rows[Selected], Now, Built))
		{
			return;
		}
		namespace Layout = AcRetailJournalLayout;
		Detail.Add(Layout::ContractNotes, Built.Notes);
		Detail.Add(Layout::ContractContactText, Built.Contact);
		if (Built.ContactLocation)
		{
			Detail.Add(Layout::ContractContactLocationText, *Built.ContactLocation);
		}
		if (Built.QuestLocation)
		{
			Detail.Add(Layout::ContractQuestLocationText, *Built.QuestLocation);
		}
		Detail.Add(Layout::ContractStatusText, Built.Status);
		Detail.Add(Layout::ContractTimedText, Built.Timed);
	}
}
