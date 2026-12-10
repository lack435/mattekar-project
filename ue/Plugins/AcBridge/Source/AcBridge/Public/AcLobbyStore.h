#pragma once

#include "CoreMinimal.h"

// The built-in server lobby's saved state (ADR 0054 "Persisted state"): lobby.json under
// %LocalAppData%\Mattekar\Login, and the account passwords in the Windows Credential Manager. Stateless
// units: the lobby domain owns the loaded state and the path it is read from.

/** The login an emulator takes (the host builds the client's arguments from it). */
enum class EAcLobbyEmulator : uint8
{
	Ace,
	Gdle,
};

/** A server the player saved: their own, or one copied from the community directory. */
struct FAcLobbyServer
{
	/** A GUID, lower case with hyphens; unique in the file. */
	FString Id;
	FString Name;
	/** A host name or IPv4 address, no port. */
	FString Host;
	int32 Port = 0;
	EAcLobbyEmulator Emulator = EAcLobbyEmulator::Ace;
	FString Description;
	/** http or https only (AcLobbyStore::IsOfferableLink); empty when none. */
	FString WebsiteUrl;
	FString DiscordUrl;
	/** A configured DAT folder ID, empty for the install's default. */
	FString DatFolderId;
};

/** A saved account: shared by every server. Its password is in the Credential Manager, never here. */
struct FAcLobbyAccount
{
	FString Id;
	/** What the picker shows instead of the user name; may be empty. */
	FString Alias;
	FString UserName;
};

struct FAcLobbyState
{
	TArray<FAcLobbyServer> Servers;
	TArray<FAcLobbyAccount> Accounts;
	FString LastServerId;
	FString LastAccountId;
	/** Load Decal's plugins into the client a login starts (ADR 0054 "Decal"); every server, off by default. */
	bool bLoadDecal = false;
	/** Connect native logins to the player's RynthHost, off by default. */
	bool bLoadRynthCore = false;

	const FAcLobbyServer* FindServer(const FString& Id) const;
	FAcLobbyServer* FindServer(const FString& Id);
	const FAcLobbyServer* FindServerAt(const FString& Host, int32 Port) const;
	const FAcLobbyAccount* FindAccount(const FString& Id) const;
};

namespace AcLobbyStore
{
	/** %LocalAppData%\Mattekar\Login, or empty when LOCALAPPDATA is unset. */
	FString DefaultDirectory();
	/** lobby.json in Directory. */
	FString StatePath(const FString& Directory);

	/**
	 * Read lobby.json. A missing file is an empty state (true). A file that is not a lobby document is an
	 * empty state too (false, OutDiagnostic says why; the file is copied aside to lobby.json.unreadable so
	 * the next save does not lose it). Entries that do not validate are skipped; unknown fields are ignored.
	 */
	bool Load(const FString& Path, FAcLobbyState& OutState, FString& OutDiagnostic);
	/** Write lobby.json atomically (AcUtil::AcWriteFileAtomically). */
	bool Save(const FString& Path, const FAcLobbyState& State, FString& OutDiagnostic);
	/** Read or update the default lobby's Decal preference when no lobby owns the state. */
	ACBRIDGE_API bool ReadSavedLoadDecal();
	ACBRIDGE_API bool WriteSavedLoadDecal(bool bLoad);

	/** "ACE" or "GDLE": the link's EMULATOR field and the file's emulator value. */
	const TCHAR* EmulatorKey(EAcLobbyEmulator Emulator);
	/** ACE, GDLE (and the directory's GDL), in any case; false for anything else. */
	bool ParseEmulator(const FString& Text, EAcLobbyEmulator& OutEmulator);
	/** A host the client can be pointed at: a DNS name or IPv4 address, no port, no spaces. */
	bool IsValidHost(const FString& Host);
	bool IsValidPort(int32 Port);
	/** An http or https URL with a host and no spaces (all a link button opens). */
	bool IsOfferableLink(const FString& Url);
	/** A new id: a GUID, lower case with hyphens. */
	FString NewId();
	bool IsValidId(const FString& Id);
	/**
	 * Decal's Inject.dll when Decal is installed (HKLM\SOFTWARE\Decal\Agent AgentPath in the 32-bit registry
	 * view, where the 32-bit Decal registers, and the file there), else empty.
	 */
	ACBRIDGE_API FString FindDecalInject();
}

namespace AcLobbyCredentials
{
	/** The generic credential's target: Mattekar/Login/<account id>. */
	FString TargetName(const FString& AccountId);
	/** Store (or replace) the account's password, local machine persistence. */
	bool Write(const FString& AccountId, const FString& UserName, const FString& Password);
	/** Read the account's password; false when there is none. The caller scrubs OutPassword after use. */
	bool Read(const FString& AccountId, FString& OutPassword);
	/** ADR 0019 developer profile stored under Mattekar/ac/. */
	bool ReadDeveloperProfile(const FString& Profile, FString& OutAccount, FString& OutPassword);
	/** Delete the account's password; true when it is gone (or was never there). */
	bool Delete(const FString& AccountId);
	/** Overwrite a string's characters with zeros, then empty it. */
	void Scrub(FString& Secret);
}
