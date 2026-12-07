#pragma once

#include "AcBridgeReader.h"

/**
 * Owns the large fixed-POD copies used to turn each shared-memory seqlock into
 * a memory-safety boundary. Reader calls are game-thread-only, so one lazily
 * allocated buffer per channel is sufficient and avoids per-publish churn.
 */
struct FAcBridgeReaderScratch
{
	AcActionBar* GetActionBar()
	{
		return GetOrCreate(ActionBarScratch);
	}

	AcMagicSnapshot* GetMagic()
	{
		return GetOrCreate(MagicScratch);
	}

	AcJournalSnapshot* GetJournal()
	{
		return GetOrCreate(JournalScratch);
	}

	AcInventorySnapshot* GetInventory()
	{
		return GetOrCreate(InventoryScratch);
	}

	AcItemDetailSnapshot* GetItemDetails()
	{
		return GetOrCreate(ItemDetailScratch);
	}
	AcItemExamineTail* GetItemExamine()
	{
		return GetOrCreate(ItemExamineScratch);
	}
	AcItemUseTail* GetItemUse()
	{
		return GetOrCreate(ItemUseScratch);
	}
	AcItemInscriptionTail* GetItemInscription()
	{
		return GetOrCreate(ItemInscriptionScratch);
	}
	AcItemLinesTail* GetItemLines()
	{
		return GetOrCreate(ItemLinesScratch);
	}

	AcExternalContainerSnapshot* GetExternalContainer()
	{
		return GetOrCreate(ExternalScratch);
	}

	AcVendorSnapshot* GetVendor()
	{
		return GetOrCreate(VendorScratch);
	}

	AcTradeSession* GetTrade()
	{
		return GetOrCreate(TradeScratch);
	}

	AcCharacterSnapshot* GetCharacter()
	{
		return GetOrCreate(CharacterScratch);
	}

	AcPreWorldSnapshot* GetPreWorld()
	{
		return GetOrCreate(PreWorldScratch);
	}

	AcPreWorldCreationCatalog* GetPreWorldCatalog()
	{
		return GetOrCreate(PreWorldCatalogScratch);
	}

	AcPreWorldCreationState* GetPreWorldCreation()
	{
		return GetOrCreate(PreWorldCreationScratch);
	}

	AcBookSession* GetBook()
	{
		return GetOrCreate(BookScratch);
	}

private:
	template <typename T>
	static T* GetOrCreate(TUniquePtr<T>& Value)
	{
		if (!Value.IsValid())
		{
			Value = MakeUnique<T>();
		}
		return Value.Get();
	}

	TUniquePtr<AcActionBar> ActionBarScratch;
	TUniquePtr<AcMagicSnapshot> MagicScratch;
	TUniquePtr<AcJournalSnapshot> JournalScratch;
	TUniquePtr<AcInventorySnapshot> InventoryScratch;
	TUniquePtr<AcItemDetailSnapshot> ItemDetailScratch;
	TUniquePtr<AcItemExamineTail> ItemExamineScratch;
	TUniquePtr<AcItemUseTail> ItemUseScratch;
	TUniquePtr<AcItemInscriptionTail> ItemInscriptionScratch;
	TUniquePtr<AcItemLinesTail> ItemLinesScratch;
	TUniquePtr<AcExternalContainerSnapshot> ExternalScratch;
	TUniquePtr<AcVendorSnapshot> VendorScratch;
	TUniquePtr<AcTradeSession> TradeScratch;
	TUniquePtr<AcCharacterSnapshot> CharacterScratch;
	TUniquePtr<AcPreWorldSnapshot> PreWorldScratch;
	TUniquePtr<AcPreWorldCreationCatalog> PreWorldCatalogScratch;
	TUniquePtr<AcPreWorldCreationState> PreWorldCreationScratch;
	TUniquePtr<AcBookSession> BookScratch;
};
