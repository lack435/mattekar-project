#pragma once

#include "AcQuietWorkPace.h"
#include "Containers/Array.h"
#include "Containers/StaticArray.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

enum class EAcFolderState : uint8
{
	Ready,
	Waiting,
	Preparing,
	Failed,
};

/** What Setup says of one game data folder. Ready has nothing more to say. */
struct FAcFolderStatus
{
	EAcFolderState State = EAcFolderState::Ready;
	int32 Percent = 0;
	/** What Setup does now, and why it failed, in its own words for the player. */
	FString Step;
	FString Reason;
	/** Which failure it is: the same again means that Setup has not tried since. */
	FString FailedAt;
};

/**
 * The game's side of the folders the installed Setup prepares after the player is let in (#10296, ADR 0047 point 7):
 * reads this version's prepare-folders.json, names the folder the player waits for in prepare-folders.wanted, and
 * starts or stops Setup's worker. It writes no content. A version without that file has every folder prepared before
 * it is played (the beta channel): IsOn is false and nothing here runs.
 */
class FAcWaitingFolders
{
public:
	/** SetupPath empty: no worker is ever started (tests, the preview). */
	FAcWaitingFolders(const FString& InInstallRoot, const FString& InVersionDirectory, const FString& InSetupPath);
	~FAcWaitingFolders();

	/** Read Setup's file again if it changed. True when it did. */
	bool Refresh();
	bool IsOn() const { return bOn; }
	/** Setup lists the folder: something of it is still missing. */
	bool IsListed(const FString& Directory) const { return FindEntry(Directory) != nullptr; }

	/** Every folder it lists is one of these. If not, some folder is not ready and nobody knows which. */
	bool ListsOnly(const TArray<FString>& Configured) const;

	/** The folder's state; bHasSlot: its content is there, which alone does not make it ready. */
	FAcFolderStatus FindStatus(const FString& Directory, bool bHasSlot) const;

	/** Ask for this folder first. False when the request could not be written. */
	bool Want(const FString& Directory) const;
	/** Setup has not answered that request yet: it takes the file away once the folder is ready or has failed. */
	bool IsWanted() const;
	/** Take the request back, unless another game asked for another folder since. */
	void ForgetWanted(const FString& Directory) const;

	/** Start Setup's worker unless the one started here still runs. Another one's lock ends it at once. */
	bool StartWorker();
	bool IsWorkerRunning();
	/** Any worker of this install, the one an earlier game started included. */
	bool IsAnyWorkerRunning();
	/** The same beside play: from another thread, unless a worker runs or another game of this install wants none now. */
	void StartWorkerBesidePlay();
	/** Some folder is neither ready nor failed. */
	bool HasWork() const;

	/** What this game tells every worker of this install, until it says otherwise, closes or crashes. */
	enum class ESays : uint8
	{
		/** At the server list: work at full speed, unless someone plays another game. */
		Nothing,
		/** A login waits for a folder: at full speed, whoever plays. */
		LoginWaits,
		/** Someone plays: work so that they do not notice. */
		Playing,
		/** Someone plays and needs the whole PC now: stand still. */
		PlayingHold,
	};
	void Say(ESays What);

	/** How the names that a worker listens to end for an install for an install (BackgroundEnvironment.RootEventSuffix). */
	static FString FindEventSuffix(const FString& InstallRoot);

private:
	struct FEntry
	{
		FString Directory;
		FAcFolderStatus Status;
	};
	enum class ESign : uint8
	{
		LoginWaits,
		Hold,
		Playing,
		Count,
	};
	const FEntry* FindEntry(const FString& Directory) const;
	FString FindWantedFile() const;
	FString MakeWorkerArguments() const;
	FString FindSignName(ESign Sign) const;
	void Show(ESign Sign, bool bShown);

	FString InstallRoot;
	FString StatusFile;
	FString SetupPath;
	TArray<FEntry> Entries;
	FString StatusText;
	FProcHandle Worker;
	/** Named objects of Windows, open while this game means them: they go with it, however it ends. */
	TStaticArray<void*, static_cast<uint32>(ESign::Count)> Signs{InPlace, nullptr};
	ESays Said = ESays::Nothing;
	bool bOn = false;
	/** Its file is lost, cannot be read or is damaged: nobody knows which folders wait, so none is ready. */
	bool bUnknown = false;
};

/** The login that waits for its server's folder, as the dialog shows it. */
struct FAcFolderWait
{
	FString Directory;
	/** Empty for a server that is not saved. */
	FString ServerName;
	/** Preparing until the folder is ready, or Failed. */
	FAcFolderStatus Status;
	/** The failure that was there when the login asked: not the answer to it. */
	TOptional<FString> OldFailure;
	/** When Setup last showed that it works on it. */
	double LastSignSeconds = 0.0;
};

/** The lobby's part of it (UAcLobbyDomain::Folders). */
struct FAcLobbyFolders
{
	/** Null outside an installed release. */
	TUniquePtr<FAcWaitingFolders> Setup;
	/** Whether this version holds a folder's own content; tests answer for themselves. */
	TFunction<bool(const FString&)> HasSlot;
	/** The game data folders of the player's settings. */
	TFunction<TArray<FString>()> FindConfigured;
	/** By DAT folder id: only folders that are not ready. */
	TMap<FString, FAcFolderStatus> NotReady;
	TOptional<FAcFolderWait> Wait;
	double NextPollSeconds = 0.0;
	double NextLookSeconds = 0.0;
	double NextStartSeconds = 0.0;
	/** Workers started for no login since the lobby came up or Setup last showed a sign. */
	int32 UnaskedStarts = 0;
	/** The lobby is up, with no login going on, or one waits for a folder: Setup may work at full speed. */
	bool bMayWork = false;
	/** From the login on. */
	FAcQuietWorkPace Pace;
	bool bWorkerSeen = false;
	/** The development preview or a test set the states by hand. */
	bool bPosed = false;

	bool IsOn() const { return Setup && Setup->IsOn(); }
	/** Ready wherever folders are not prepared afterwards. */
	FAcFolderStatus FindStatus(const FString& Directory) const
	{
		return IsOn() ? Setup->FindStatus(Directory, HasSlot(Directory) && Setup->ListsOnly(FindConfigured())) : FAcFolderStatus();
	}
	bool IsListed(const FString& Directory) const { return IsOn() && Setup->IsListed(Directory); }
};
