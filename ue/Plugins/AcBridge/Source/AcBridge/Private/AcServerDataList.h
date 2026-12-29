#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"

/** A game server that publishes the DAT records it changed (#10013), and where they are. */
struct FAcServerDataEntry
{
	FString Host;
	int32 Port = 0;
	/** The published data's address, without a slash at its end. */
	FString BaseUrl;
};

struct FAcServerDataList
{
	/** Rises with each list, so an older one cannot replace a newer. */
	uint32 Number = 0;
	FString Date;
	TArray<FAcServerDataEntry> Servers;

	const FAcServerDataEntry* Find(const FString& Host, int32 Port) const;
};

/**
 * Our own signed list of the servers whose published data the game fetches before a login. tools/server_data_list.py
 * writes and signs it. The signature is the release key's over the whole text above it, whose first line says what
 * it is, so a signature made for a release is none for a list and the reverse.
 */
namespace AcServerDataList
{
	inline constexpr int32 MaximumBytes = 64 * 1024;

	/** The release key's public half; tools/player_release.py PRODUCTION_PUBLIC_KEY is the same (a test compares them). */
	const TCHAR* GetProductionPublicKey();

	/**
	 * False, with the reason, for a list that is not whole or not signed with this key; OutList is then empty.
	 * bAllowPlainHttp is for a developer's own web server only.
	 */
	bool Read(TConstArrayView<uint8> Bytes, const FString& PublicKey, bool bAllowPlainHttp, FAcServerDataList& OutList,
		FString& OutError);
}
