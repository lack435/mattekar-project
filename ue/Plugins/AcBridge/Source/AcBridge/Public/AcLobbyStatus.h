#pragma once

#include "CoreTypes.h"
#include "Internationalization/Text.h"

/** Optional button offered beside a server-select status message (#9910). */
enum class EAcLobbyStatusAction : uint8
{
	None,
	/** Open My Servers for this server focused on Game Data Folder. */
	ChooseDataFolder,
	/** Open My Servers for this server focused on Server Software. */
	ServerSettings,
	/** Hand an unprepared DAT folder to Mattekar Setup (when CanPrepareDatFolder() is true). */
	PrepareDataFolder,
	/** Log in to this server again. */
	TryAgain,
};

/**
 * Structured lobby status (#9910): a short one-line headline, an optional calm next-step line or verbatim server text,
 * an optional action button, and optional raw server words tucked behind "What the Server Said". On the classic server
 * list (ac.CharacterScreens 0) ToFlatText() renders the shorter text in the existing single status line.
 */
struct ACBRIDGE_API FAcLobbyStatusMessage
{
	FText Headline;
	FText Detail;
	FText ServerSaid;
	EAcLobbyStatusAction Action = EAcLobbyStatusAction::None;

	bool IsEmpty() const { return Headline.IsEmpty() && Detail.IsEmpty(); }

	bool operator==(const FAcLobbyStatusMessage& Other) const
	{
		return Action == Other.Action
			&& Headline.EqualTo(Other.Headline)
			&& Detail.EqualTo(Other.Detail)
			&& ServerSaid.EqualTo(Other.ServerSaid);
	}

	bool operator!=(const FAcLobbyStatusMessage& Other) const { return !(*this == Other); }

	static FAcLobbyStatusMessage MakePlain(const FText& InHeadline)
	{
		FAcLobbyStatusMessage Result;
		Result.Headline = InHeadline;
		return Result;
	}

	/** Single flat sentence for ac.CharacterScreens 0 and compact status lines. */
	FText ToFlatText() const
	{
		if (Detail.IsEmpty())
		{
			return Headline;
		}
		if (Headline.IsEmpty())
		{
			return Detail;
		}
		const FString Head = Headline.ToString().TrimEnd();
		const TCHAR Last = Head.IsEmpty() ? TEXT('\0') : Head[Head.Len() - 1];
		const bool bHasPunctuation = Last == TEXT('.') || Last == TEXT('!') || Last == TEXT('?') || Last == TEXT(':');
		return FText::FromString(Head + (bHasPunctuation ? TEXT(" ") : TEXT(". ")) + Detail.ToString());
	}
};
