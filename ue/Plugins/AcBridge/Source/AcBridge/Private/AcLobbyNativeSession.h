#pragma once

#include "AcLobbyLink.h"
#include "AcNativeDecalSidecar.h"
#include "AcNativeRenderDegrades.h"
#include "AcNativeSession.h"
#include "Containers/UnrealString.h"
#include "Templates/UniquePtr.h"

// The lobby's native backend state (UAcLobbyDomain::Native): the session, its plugin host and the launcher link.
struct FAcNativeLobbySession
{
	// Before Session, so it is destroyed after it: the closed endpoint lets the plugin host exit on its own.
	FAcNativeDecalSidecar DecalHost;
	TUniquePtr<FAcNativeSession> Session;
	FAcNativeSessionUpdate Update;
	FAcNativeRenderDegrades RenderDegrades;
	uint32 SessionEpoch = 0;
	FString AccountScope;
	FString PreviousAccountScope;
	FAcLobbyStatusMessage LocalContentStatus;
	// The last raw server ErrorText logged for this session, so Closing + Closed/Failed log it cleanly once (#9910).
	FString LoggedServerEndText;
	// The custom DAT folder this login uses, by its Setup name; empty for the retail folder (#8013).
	FString CustomDatFolderName;
	bool bQuitAfterClose = false;
	bool bEnterRequested = false;
	// #10007: ac.Native.Login defaulted to ACE because the server was not saved in the lobby.
	bool bUnsavedDefaultAceLogin = false;
	// -MattekarNativeDecal: the developer attaches a plugin host by hand, so the lobby starts none.
	bool bManualDecalHost = false;
	// The plugin host was started (or found running) for the current world entry; one start per entry.
	bool bDecalHostEntry = false;
	// The same for the current stay at the character list (#5956: filters act there, before any entry).
	bool bDecalHostList = false;
	FAcDecalHostRestartPolicy DecalRestarts;
	/** #9030: when a host that ended on its own, or that the player asked to restart, is started again. */
	TOptional<double> DecalRestartAt;

	bool HasWorldEpoch(uint32 Epoch) const
	{
		return Session && SessionEpoch == Epoch && Session->IsCurrentWorldEntry(Update.WorldEntrySequence);
	}

	void AdvanceSessionEpoch()
	{
		if (++SessionEpoch == 0)
		{
			++SessionEpoch;
		}
	}
	TUniquePtr<FAcLobbyLink> LauncherLink;
	FString LauncherPipe;
	FString LauncherCharacter;
	double LauncherDeadline = 0.0;
};
