#pragma once

#include "AcBridgeReaderTypes.h"
#include "AcBookCodePage.h"
#include "AcCore/AcInscription.h"
#include "Containers/StringConv.h"

/** Keep the native appraisal in the existing item-detail channel, beside retail's inscription facts. */
inline FAcItemDetailRecordState AcProjectNativeInscription(const AcCore::FInscriptionAppraisal& Source, uint32 PlayerEpoch)
{
	FAcItemDetailRecordState Result;
	Result.Iid = Source.ItemId;
	Result.PlayerEpoch = PlayerEpoch;
	Result.DetailGeneration = Source.Generation;
	if (!Source.bSuccessful)
	{
		return Result;
	}
	Result.TextState = AC_ITEM_DETAIL_KNOWN;
	Result.Text = AcBookCodePage::Decode(Source.Text.data(), static_cast<int32>(Source.Text.size()));
	Result.Extras.Inscription.ScribeName = AcBookCodePage::Decode(Source.ScribeName.data(),
		static_cast<int32>(Source.ScribeName.size()));
	Result.Extras.Inscription.Flags = AC_ITEM_INSCRIPTION_READ |
		(Source.bInscribable ? AC_ITEM_INSCRIPTION_INSCRIBABLE : 0u) |
		(Source.bScribeIsPlayer ? AC_ITEM_INSCRIPTION_SCRIBE_IS_PLAYER : 0u);
	if (Source.bTruncated || FTCHARToUTF8(*Result.Text, Result.Text.Len()).Length() >= AC_INSCRIPTION_TEXT_MAX ||
		FTCHARToUTF8(*Result.Extras.Inscription.ScribeName, Result.Extras.Inscription.ScribeName.Len()).Length() >=
		AC_ITEM_INSCRIPTION_NAME_MAX)
	{
		Result.Flags |= AC_ITEM_DETAIL_FLAG_TEXT_TRUNCATED;
	}
	return Result;
}
