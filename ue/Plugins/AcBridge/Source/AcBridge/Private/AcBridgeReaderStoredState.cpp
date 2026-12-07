#include "AcBridgeReader.h"
#include "AcBridgeReaderScratch.h"

#include "AcBookSessionState.h"
#include "AcDomainSources.h"
#include "AcLobbyDomain.h"
#include "AcNativeBookSnapshot.h"
#include "AcNativeCharacterData.h"
#include "AcNativeItemCooldowns.h"
#include "HAL/PlatformTime.h"
#include "AcBookCodePage.h"

// Published seqlock sequences are even. Reserve the low bit in the consumer's
// cursor so a switch re-reads the new source even when both sequences coincide.
static constexpr uint32 CoreSourceBit = 1u;

enum class EAcStoredFallback : uint8
{
	None,
	Bridge,
	WaitForBridge
};

template <typename StateType, typename BridgeReadType>
static bool ReadSelectedChannel(EAcStoredDomain Domain, uint32& InOutSequence, StateType& Out,
	BridgeReadType ReadBridge, uint32 CoreSequence = 0,
	TFunctionRef<bool(StateType&)> ReadCore = [](StateType&) { return false; },
	EAcStoredFallback Fallback = EAcStoredFallback::None)
{
	if (AcDomainSources::UsesCore(Domain) && (CoreSequence != 0 || Fallback == EAcStoredFallback::None))
	{
		const uint32 Cursor = CoreSequence | CoreSourceBit;
		if (InOutSequence == Cursor)
		{
			return false;
		}
		if (CoreSequence == 0 || !ReadCore(Out))
		{
			Out = StateType{};
		}
		InOutSequence = Cursor;
		return true;
	}

	if ((InOutSequence & CoreSourceBit) != 0u)
	{
		uint32 BridgeSequence = 0;
		if (!ReadBridge(BridgeSequence, Out))
		{
			// A writer racing the read did not close the session. Keep the
			// old view and retry with the same source cursor on the next frame.
			if (Fallback == EAcStoredFallback::WaitForBridge)
			{
				return false;
			}
			Out = StateType{};
		}
		InOutSequence = BridgeSequence;
		return true;
	}
	return ReadBridge(InOutSequence, Out);
}

bool FAcBridgeReader::ReadInventory(uint32& InOutSequence, FAcInventorySnapshotState& Out) const
{
	if (NativeLobby)
	{
		const uint32 Sequence = HasCoreInventory() ? CoreInventorySequence : 0u;
		if (InOutSequence == Sequence)
		{
			return false;
		}
		InOutSequence = Sequence;
		if (!Sequence || !DecodeInventorySnapshot(*CoreInventory, CoreInventoryBridgeEpoch, Out))
		{
			Out = {};
		}
		return true;
	}
	return ReadSelectedChannel<FAcInventorySnapshotState>(EAcStoredDomain::Inventory, InOutSequence, Out,
		[this](uint32& Sequence, FAcInventorySnapshotState& Snapshot)
		{
			return ReadBridgeInventory(Sequence, Snapshot);
		}, HasCoreInventory() ? CoreInventorySequence : 0u,
		[this](FAcInventorySnapshotState& Snapshot)
		{
			return DecodeInventorySnapshot(*CoreInventory, CoreInventoryBridgeEpoch, Snapshot);
		}, EAcStoredFallback::Bridge);
}

FAcInventoryBurdenState FAcBridgeReader::ResolveInventoryBurden(uint32 PlayerIid, uint32 BridgeEpoch,
	const FAcInventoryBurdenState& InventoryBurden) const
{
	if (NativeLobby || !AcDomainSources::UsesCore(EAcStoredDomain::Inventory) || !HasCoreInventory() ||
		PlayerIid != CoreInventory->header.player_iid || BridgeEpoch != CoreInventoryBridgeEpoch)
	{
		return InventoryBurden;
	}
	return CoreInventoryBurden;
}

bool FAcBridgeReader::ReadExternalContainer(uint32& InOutSequence, FAcExternalContainerSnapshotState& Out) const
{
	if (NativeLobby)
	{
		AcExternalContainerSnapshot* Snapshot = GetScratch().GetExternalContainer();
		uint32 Revision = InOutSequence;
		if (!NativeEpoch || !NativeLobby->CopyNativeExternalContainer(Revision, *Snapshot))
		{
			return false;
		}
		Snapshot->header.player_epoch = NativeEpoch;
		return DecodeExternalContainerSnapshot(Snapshot, NativeEpoch, InOutSequence, Out);
	}
	return ReadBridgeExternalContainer(InOutSequence, Out);
}

bool FAcBridgeReader::ReadItemCooldowns(uint32& InOutSequence, FAcItemCooldownsState& Out) const
{
	if (NativeLobby)
	{
		// #7100: remaining time runs down every frame, so this is a fresh read each call; the inventory
		// domain announces only a change. The session stamps its registry with FPlatformTime too.
		Out = NativeEpoch && NativeCharacterData
			? AcProjectNativeItemCooldowns(NativeCharacterData->Enchantments, NativeCharacterData->PlayerId,
				FPlatformTime::Seconds())
			: FAcItemCooldownsState{};
		return true;
	}
	return ReadBridgeItemCooldowns(InOutSequence, Out);
}

template <typename StateType>
static bool ReadNativeStoredChannel(uint32 Sequence, uint32& InOutSequence, const StateType& State, StateType& Out)
{
	if (InOutSequence == Sequence)
	{
		return false;
	}
	InOutSequence = Sequence;
	Out = Sequence ? State : StateType{};
	return true;
}

bool FAcBridgeReader::ReadCharacter(uint32& InOutSequence, FAcCharacterSnapshotState& Out) const
{
	if (NativeLobby)
	{
		return ReadNativeStoredChannel(HasCoreCharacter() ? CoreCharacterSequence : 0u,
			InOutSequence, CoreCharacter, Out);
	}
	return ReadSelectedChannel<FAcCharacterSnapshotState>(EAcStoredDomain::Character, InOutSequence, Out,
		[this](uint32& Sequence, FAcCharacterSnapshotState& Snapshot)
		{
			return ReadBridgeCharacter(Sequence, Snapshot);
		}, HasCoreCharacter() ? CoreCharacterSequence : 0u,
		[this](FAcCharacterSnapshotState& Snapshot)
		{
			Snapshot = CoreCharacter;
			return true;
		}, EAcStoredFallback::Bridge);
}

bool FAcBridgeReader::ReadCharacterBuffSplit(uint32& InOutSequence, FAcCharacterBuffSplitState& Out) const
{
	if (NativeLobby)
	{
		return ReadNativeStoredChannel(HasCoreCharacter() ? CoreCharacterSequence : 0u,
			InOutSequence, CoreCharacterSplit, Out);
	}
	return ReadSelectedChannel<FAcCharacterBuffSplitState>(EAcStoredDomain::Character, InOutSequence, Out,
		[this](uint32& Sequence, FAcCharacterBuffSplitState& Snapshot)
		{
			return ReadBridgeCharacterBuffSplit(Sequence, Snapshot);
		}, HasCoreCharacter() ? CoreCharacterSequence : 0u,
		[this](FAcCharacterBuffSplitState& Snapshot)
		{
			Snapshot = CoreCharacterSplit;
			return true;
		}, EAcStoredFallback::Bridge);
}

bool FAcBridgeReader::ReadVitals(uint32& InOutSequence, FAcVitalsState& Out) const
{
	if (NativeLobby)
	{
		if (InOutSequence == NativeVitalsSequence)
		{
			return false;
		}
		InOutSequence = NativeVitalsSequence;
		Out = NativeVitals;
		return true;
	}
	return ReadSelectedChannel<FAcVitalsState>(EAcStoredDomain::Character, InOutSequence, Out,
		[this](uint32& Sequence, FAcVitalsState& Snapshot)
		{
			return ReadBridgeVitals(Sequence, Snapshot);
		}, HasCoreCharacter() ? CoreCharacterSequence : 0u,
		[this](FAcVitalsState& Snapshot)
		{
			const TArray<FAcCharacterStatState>& Vitals = CoreCharacter.Vitals;
			Snapshot = {true, CoreCharacter.PlayerIid, Vitals[0].CurrentValue, Vitals[0].EffectiveValue,
				Vitals[1].CurrentValue, Vitals[1].EffectiveValue, Vitals[2].CurrentValue, Vitals[2].EffectiveValue};
			return true;
		}, EAcStoredFallback::Bridge);
}

bool FAcBridgeReader::ReadSocial(uint32& InOutSequence, FAcSocialSnapshotState& Out,
	bool* OutRejected) const
{
	if (OutRejected)
	{
		*OutRejected = false;
	}
	return ReadSelectedChannel<FAcSocialSnapshotState>(EAcStoredDomain::Fellowship, InOutSequence, Out,
		[this, OutRejected](uint32& Sequence, FAcSocialSnapshotState& Snapshot)
		{
			return ReadBridgeSocial(Sequence, Snapshot, OutRejected);
		}, HasCoreFellowship() ? RetailFellowshipSequence : 0u,
		[this](FAcSocialSnapshotState& Snapshot)
		{
			Snapshot = CoreFellowship;
			return true;
		}, EAcStoredFallback::WaitForBridge);
}

bool FAcBridgeReader::ReadAllegiance(uint32& InOutSequence, FAcAllegianceSnapshotState& Out,
	bool* OutRejected) const
{
	if (OutRejected)
	{
		*OutRejected = false;
	}
	return ReadSelectedChannel<FAcAllegianceSnapshotState>(EAcStoredDomain::Allegiance, InOutSequence, Out,
		[this, OutRejected](uint32& Sequence, FAcAllegianceSnapshotState& Snapshot)
		{
			return ReadBridgeAllegiance(Sequence, Snapshot, OutRejected);
		}, HasCoreAllegiance() ? RetailAllegianceSequence : 0u,
		[this](FAcAllegianceSnapshotState& Snapshot)
		{
			Snapshot = CoreAllegiance;
			return true;
		}, EAcStoredFallback::WaitForBridge);
}

bool FAcBridgeReader::ReadFriends(uint32& InOutSequence, FAcFriendsSnapshotState& Out,
	bool* OutRejected) const
{
	if (OutRejected)
	{
		*OutRejected = false;
	}
	return ReadSelectedChannel<FAcFriendsSnapshotState>(EAcStoredDomain::Friends, InOutSequence, Out,
		[this, OutRejected](uint32& Sequence, FAcFriendsSnapshotState& Snapshot)
		{
			return ReadBridgeFriends(Sequence, Snapshot, OutRejected);
		}, HasCoreFriends() ? RetailFriendsSequence : 0u,
		[this](FAcFriendsSnapshotState& Snapshot)
		{
			Snapshot = CoreFriends;
			return true;
		}, EAcStoredFallback::WaitForBridge);
}

bool FAcBridgeReader::ReadSquelch(uint32& InOutSequence, FAcSquelchSnapshotState& Out,
	bool* OutRejected) const
{
	if (OutRejected)
	{
		*OutRejected = false;
	}
	return ReadSelectedChannel(EAcStoredDomain::Social, InOutSequence, Out,
		[this, OutRejected](uint32& Sequence, FAcSquelchSnapshotState& Snapshot)
		{
			return ReadBridgeSquelch(Sequence, Snapshot, OutRejected);
		});
}

bool FAcBridgeReader::ReadMagic(uint32& InOutSequence, FAcMagicSnapshotState& Out,
	bool* OutRejected) const
{
	if (OutRejected)
	{
		*OutRejected = false;
	}
	if (NativeLobby)
	{
		return ReadMagicChannel(InOutSequence, Out, OutRejected);
	}
	return ReadSelectedChannel<FAcMagicSnapshotState>(EAcStoredDomain::Magic, InOutSequence, Out,
		[this, OutRejected](uint32& Sequence, FAcMagicSnapshotState& Snapshot)
		{
			return ReadMagicChannel(Sequence, Snapshot, OutRejected);
		}, HasCoreMagic() ? RetailMagicSequence : 0u,
		[this](FAcMagicSnapshotState& Snapshot)
		{
			Snapshot = CoreMagic;
			return true;
		}, EAcStoredFallback::WaitForBridge);
}

bool FAcBridgeReader::ReadActionBar(uint32& InOutSequence, FAcActionBarState& Out) const
{
	if (NativeLobby)
	{
		return ReadActionBarChannel(InOutSequence, Out);
	}
	return ReadSelectedChannel<FAcActionBarState>(EAcStoredDomain::SpellBars, InOutSequence, Out,
		[this](uint32& Sequence, FAcActionBarState& Snapshot)
		{
			return ReadActionBarChannel(Sequence, Snapshot);
		}, HasCoreSpellBars() ? RetailSpellBarsSequence : 0u,
		[this](FAcActionBarState& Snapshot)
		{
			Snapshot = CoreSpellBars;
			return true;
		}, EAcStoredFallback::WaitForBridge);
}

bool FAcBridgeReader::ReadVendor(uint32& InOutSequence, FAcVendorSnapshotState& Out,
	bool& bOutSourceChanged) const
{
	bOutSourceChanged = false;
	if (NativeLobby)
	{
		AcVendorSnapshot* Snapshot = GetScratch().GetVendor();
		uint32 Revision = InOutSequence;
		if (!NativeEpoch || !NativeLobby->CopyNativeVendor(Revision, *Snapshot))
		{
			return false;
		}
		Snapshot->header.player_epoch = NativeEpoch;
		return DecodeVendorSnapshot(Snapshot, NativeEpoch, InOutSequence, Out);
	}
	const uint32 PreviousSequence = InOutSequence;
	const bool bCurrentCore = Shared && HasCoreVendor() &&
		Shared->inventory_extension.vendor.header.seq == RetailVendorSequence;
	const bool bRead = ReadSelectedChannel<FAcVendorSnapshotState>(EAcStoredDomain::Vendor, InOutSequence, Out,
		[this](uint32& Sequence, FAcVendorSnapshotState& Snapshot)
		{
			return ReadBridgeVendor(Sequence, Snapshot);
		}, bCurrentCore ? RetailVendorSequence : 0u,
		[this](FAcVendorSnapshotState& Snapshot)
		{
			Snapshot = CoreVendor;
			return true;
		}, EAcStoredFallback::WaitForBridge);
	bOutSourceChanged = ((PreviousSequence ^ InOutSequence) & CoreSourceBit) != 0u;
	return bRead;
}

bool FAcBridgeReader::ReadTradeSession(uint32& InOutSequence, FAcTradeSessionState& Out) const
{
	if (NativeLobby)
	{
		AcTradeSession* Snapshot = GetScratch().GetTrade();
		uint32 CompletionCount = 0;
		if (!NativeEpoch || !NativeLobby->CopyNativeTrade(InOutSequence, *Snapshot, CompletionCount))
		{
			return false;
		}
		Snapshot->bridge_epoch = NativeEpoch;
		if (!DecodeTradeSnapshot(Snapshot, Out))
		{
			return false;
		}
		Out.NativeCompletionCount = CompletionCount;
		return true;
	}
	const bool bCurrentCore = Shared && HasCoreTrade() && Shared->trade.session.seq == RetailTradeSequence;
	return ReadSelectedChannel<FAcTradeSessionState>(EAcStoredDomain::Trade, InOutSequence, Out,
		[this](uint32& Sequence, FAcTradeSessionState& Snapshot)
		{
			return ReadBridgeTradeSession(Sequence, Snapshot);
		}, bCurrentCore ? RetailTradeSequence : 0u,
		[this](FAcTradeSessionState& Snapshot)
		{
			Snapshot = CoreTrade;
			return true;
		}, EAcStoredFallback::WaitForBridge);
}

template <typename StateType, typename BridgeReadType>
static bool ReadPairedChannel(EAcStoredDomain Domain, uint32& InOutSequence, StateType& Out,
	BridgeReadType ReadBridge, uint32 CoreSequence, const StateType* Core)
{
	const uint32 PreviousPublication = InOutSequence & ~CoreSourceBit;
	// Paired fields match the same retail publication. A fallback or
	// source switch alone must not broadcast a second change to the model.
	return ReadSelectedChannel<StateType>(Domain, InOutSequence, Out, ReadBridge,
		CoreSequence, [Core](StateType& Snapshot)
		{
			if (!Core)
			{
				return false;
			}
			Snapshot = *Core;
			return true;
		}, EAcStoredFallback::WaitForBridge) && PreviousPublication != (InOutSequence & ~CoreSourceBit);
}

bool FAcBridgeReader::ReadHousing(uint32& InOutSequence, FAcHousingSnapshotState& Out,
	bool* OutRejected) const
{
	if (OutRejected)
	{
		*OutRejected = false;
	}
	if (NativeLobby)
	{
		return ReadNativeHousing(InOutSequence, Out);
	}
	return ReadPairedChannel(EAcStoredDomain::Housing, InOutSequence, Out,
		[this, OutRejected](uint32& Sequence, FAcHousingSnapshotState& Snapshot)
		{
			return ReadBridgeHousing(Sequence, Snapshot, OutRejected);
		}, GetCoreHouseSequence(), &CoreHouse);
}

bool FAcBridgeReader::ReadHousingProfile(uint32& InOutSequence, FAcHousingProfileState& Out,
	bool* OutRejected) const
{
	if (OutRejected)
	{
		*OutRejected = false;
	}
	if (NativeLobby)
	{
		return ReadNativeHousingProfile(InOutSequence, Out);
	}
	return ReadPairedChannel(EAcStoredDomain::Housing, InOutSequence, Out,
		[this, OutRejected](uint32& Sequence, FAcHousingProfileState& Snapshot)
		{
			return ReadBridgeHousingProfile(Sequence, Snapshot, OutRejected);
		}, GetCoreHouseProfileSequence(), &CoreHouseProfile);
}

bool FAcBridgeReader::ReadHousingAccess(uint32& InOutSequence, FAcHousingAccessState& Out,
	bool* OutRejected) const
{
	if (OutRejected)
	{
		*OutRejected = false;
	}
	if (NativeLobby)
	{
		return ReadNativeHousingAccess(InOutSequence, Out);
	}
	return ReadPairedChannel(EAcStoredDomain::Housing, InOutSequence, Out,
		[this, OutRejected](uint32& Sequence, FAcHousingAccessState& Snapshot)
		{
			return ReadBridgeHousingAccess(Sequence, Snapshot, OutRejected);
		}, GetCoreHouseAccessSequence(), &CoreHouseAccess);
}

bool FAcBridgeReader::ReadBookSession(uint32& InOutSequence, FAcBookSessionState& Out) const
{
	if (NativeLobby)
	{
		FAcNativeBookSnapshot Book;
		if (!NativeEpoch || !NativeLobby->CopyNativeBook(InOutSequence, Book))
		{
			return false;
		}
		const AcCore::FBookContents& Contents = Book.Contents;
		Out = {};
		Out.bNative = true;
		Out.bValid = true;
		Out.bOpen = Out.bShown = Book.bOpen;
		Out.bRequestPending = Book.bRequestPending;
		Out.bCloseForRange = Book.bCloseForRange;
		Out.BridgeEpoch = NativeEpoch;
		Out.BookIid = Book.BookId;
		Out.BookGeneration = Book.OpenGeneration;
		Out.MaxPages = static_cast<uint32>(FMath::Max(0, Contents.PageLimit));
		Out.MaxCharsPerPage = static_cast<uint32>(FMath::Max(0, Contents.CharactersPerPage));
		Out.SourcePageCount = static_cast<uint32>(Contents.Pages.size());
		Out.CurrentPage = Book.CurrentPage;
		Out.LastRequestSeq = Book.LastRequest;
		Out.LastRefusal = Book.LastRefusal;
		Out.LastResult = !Book.LastRequest ? AC_BOOK_RESULT_NONE : Book.LastRefusal
			? AC_BOOK_RESULT_REFUSED : AC_BOOK_RESULT_DONE;
		Out.ScribeId = Contents.ScribeId;
		Out.Title = AcBookCodePage::Decode(Book.Title.data(), static_cast<int32>(Book.Title.size()));
		Out.ScribeName = AcBookCodePage::Decode(Contents.ScribeName.data(),
			static_cast<int32>(Contents.ScribeName.size()));
		Out.Pages.Reserve(static_cast<int32>(Contents.Pages.size()));
		for (const AcCore::FBookPage& Source : Contents.Pages)
		{
			FAcBookPageState& Page = Out.Pages.AddDefaulted_GetRef();
			Page.AuthorId = Source.AuthorId;
			Page.Author = AcBookCodePage::Decode(Source.AuthorName.data(), static_cast<int32>(Source.AuthorName.size()));
			Page.bTextIncluded = Source.TextIncluded != 0;
			Page.bEditable = (Source.AuthorId == Book.PlayerId || Source.IgnoreAuthor != 0) &&
				Source.Text.size() < AC_BOOK_PAGE_TEXT_MAX;
			if (Page.bTextIncluded)
			{
				Page.Text = AcBookCodePage::Decode(Source.Text.data(), static_cast<int32>(Source.Text.size()));
			}
		}
		return true;
	}
	return ReadPairedChannel(EAcStoredDomain::Books, InOutSequence, Out,
		[this](uint32& Sequence, FAcBookSessionState& Snapshot)
		{
			return ReadBridgeBookSession(Sequence, Snapshot);
		}, GetCoreBookSequence(), CoreBook.Get());
}

bool FAcBridgeReader::ReadJournal(uint32& InOutSequence, FAcJournalSnapshotState& Out,
	bool* OutRejected) const
{
	if (OutRejected)
	{
		*OutRejected = false;
	}
	if (NativeLobby)
	{
		return ReadNativeJournal(InOutSequence, Out);
	}
	return ReadPairedChannel(EAcStoredDomain::Contracts, InOutSequence, Out,
		[this, OutRejected](uint32& Sequence, FAcJournalSnapshotState& Snapshot)
		{
			return ReadBridgeJournal(Sequence, Snapshot, OutRejected);
		}, GetCoreJournalSequence(), &CoreJournal);
}

bool FAcBridgeReader::ReadTitles(uint32& InOutSequence, FAcTitleSnapshotState& Out,
	bool* OutRejected) const
{
	if (OutRejected)
	{
		*OutRejected = false;
	}
	if (NativeLobby)
	{
		return ReadNativeStoredChannel(HasCoreTitles() ? NativeTitleSequence : 0u, InOutSequence, CoreTitles, Out);
	}
	return ReadSelectedChannel<FAcTitleSnapshotState>(EAcStoredDomain::Titles, InOutSequence, Out,
		[this, OutRejected](uint32& Sequence, FAcTitleSnapshotState& Snapshot)
		{
			return ReadBridgeTitles(Sequence, Snapshot, OutRejected);
		}, HasCoreTitles() ? RetailTitlesSequence : 0u,
		[this](FAcTitleSnapshotState& Snapshot)
		{
			Snapshot = CoreTitles;
			return true;
		}, EAcStoredFallback::WaitForBridge);
}
