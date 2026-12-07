#pragma once

#include "CoreMinimal.h"
#include "AcLobbyStore.h"

// The community server directory (ADR 0054): acresources/serverslist's Servers.xml, the list
// ThwargLauncher uses. Untrusted input: Parse validates every entry it keeps.

struct FAcLobbyDirectoryEntry
{
	FString Id;
	FString Name;
	FString Description;
	FString Host;
	int32 Port = 0;
	EAcLobbyEmulator Emulator = EAcLobbyEmulator::Ace;
	/** The list's own words ("PvE", "Stable"): shown as given, never acted on. */
	FString Type;
	FString Status;
	/** http or https only; empty otherwise. */
	FString WebsiteUrl;
	FString DiscordUrl;
};

namespace AcLobbyDirectory
{
	/** Where the list is fetched from. */
	const TCHAR* SourceUrl();
	/** Servers.xml next to lobby.json: the last good copy. */
	FString CachePath(const FString& Directory);
	/** The largest body taken from the network or the cache. */
	constexpr int32 MaxBytes = 1024 * 1024;

	/**
	 * Parse an ArrayOfServerItem document. False (OutError says why, OutEntries empty) when it is not
	 * one. Kept entries have a name, a valid host and port and an ACE or GDL(E) emulator; a repeated
	 * host:port keeps its first entry; a website or Discord link that is not http/https is dropped.
	 */
	bool Parse(const FString& Xml, TArray<FAcLobbyDirectoryEntry>& OutEntries, FString& OutError);

	/** The saved-server copy of an entry ("Add to my servers"), with a new id. */
	FAcLobbyServer ToSavedServer(const FAcLobbyDirectoryEntry& Entry);
}
