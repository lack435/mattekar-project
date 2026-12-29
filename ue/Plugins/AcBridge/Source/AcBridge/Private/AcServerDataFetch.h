#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Templates/Atomic.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#include <atomic>

class IFileHandle;
class FRunnableThread;

/** One download for the fetch below. */
struct FAcServerDataGet
{
	FString Url;
	/** Only bytes First to Last of a file of Total bytes, when Total is not 0. */
	uint64 First = 0;
	uint64 Last = 0;
	uint64 Total = 0;
	/** How long the server may take to begin its answer. */
	double AnswerSeconds = 15.0;
	/** How long it may all take, for what the player waits for without a figure to watch; 0 for no end. */
	double TotalSeconds = 0.0;
};

enum class EAcServerDataGetResult : uint8
{
	/** The whole answer came, or the receiver had enough. */
	Complete,
	/** The server answered, with something else than what was asked for. */
	Refused,
	/** No answer, or it broke off. */
	Broken,
	Cancelled,
};

/** How the fetch reads the web; tests stand in for it. */
class IAcServerDataTransport
{
public:
	virtual ~IAcServerDataTransport() = default;
	/**
	 * Waits for the download, on any thread but the game's; several may run at once. Receive gets the bytes as they
	 * come and returns false when it has enough. bCancel ends the wait soon after it is set.
	 */
	virtual EAcServerDataGetResult Get(const FAcServerDataGet& Request,
		TFunctionRef<bool(TConstArrayView<uint8>)> Receive, const std::atomic<bool>& bCancel) = 0;
};

enum class EAcServerDataStep : uint8
{
	Checking,
	Downloading,
	Saving,
};

enum class EAcServerDataOutcome : uint8
{
	/** The overlay holds the server's current records: go on to the login. */
	Current,
	/** The server's web address did not answer; the overlay holds a complete earlier set: go on, and say so. */
	CurrentUnknown,
	/** There are changes, but another Mattekar plays with the complete earlier set: go on, and say so. */
	ChangesWait,
	/** Stop, there is no complete set: the web address did not answer. */
	Unreachable,
	/** Stop: the changes did not arrive whole. */
	DownloadFailed,
	/** Stop: the records could not be written. */
	SaveFailed,
	/** Stop: another Mattekar uses the folder. */
	InUse,
	Cancelled,
};

struct FAcServerDataProgress
{
	EAcServerDataStep Step = EAcServerDataStep::Checking;
	uint64 BytesDone = 0;
	uint64 BytesTotal = 0;
};

struct FAcServerDataResult
{
	EAcServerDataOutcome Outcome = EAcServerDataOutcome::Cancelled;
	/** Unix time the set in use was completed. */
	int64 InstalledAt = 0;
	/** For the log. */
	FString Detail;
	/** Held while the set is in use: no other Mattekar changes it then. */
	TSharedPtr<IFileHandle> InUse;

	bool MayPlay() const
	{
		return Outcome == EAcServerDataOutcome::Current || Outcome == EAcServerDataOutcome::CurrentUnknown ||
			Outcome == EAcServerDataOutcome::ChangesWait;
	}
};

struct FAcServerDataFetchPlan
{
	/** The published data's address, without a slash at its end. */
	FString BaseUrl;
	/** Asked once before the login and the answer ignored: a server that lets in only clients with its data learns so. */
	FString HelloUrl;
	/** The server's DAT overlay for these DATs (AcNativeSession.h AcFindNativeDatOverlayDirectory). */
	FString OverlayDirectory;
	FString DatDirectory;
	/** How long to wait for another user of the folder, and before a second try; tests shorten them. */
	double InUseSeconds = 15.0;
	double RetrySeconds = 1.0;
};

/**
 * Brings a server's DAT overlay up to what the server publishes (#10013), on a thread of its own, before the login.
 * What arrives is checked against the server's manifest (AcCore/AcServerRecords.h) and laid down only when whole.
 */
class FAcServerDataFetch final
{
public:
	FAcServerDataFetch(const FAcServerDataFetchPlan& InPlan, const TSharedRef<IAcServerDataTransport>& InTransport);
	/** Cancels, and waits for the thread. */
	~FAcServerDataFetch();

	/**
	 * Holds a server's overlay folder for a login that fetches nothing, so that no other Mattekar changes the set it
	 * plays with. False while one is changing it; true with nothing held where no such file can be kept.
	 */
	static bool HoldFolder(const FString& OverlayDirectory, TSharedPtr<IFileHandle>& OutInUse);

	void Cancel() { bCancel = true; }
	bool IsCancelled() const { return bCancel; }
	FAcServerDataProgress GetProgress() const;
	/** Null until the fetch has ended. */
	const FAcServerDataResult* FindResult() const { return bFinished ? &Result : nullptr; }

private:
	friend class FAcServerDataFetchRun;

	std::atomic<bool> bCancel{false};
	std::atomic<bool> bFinished{false};
	std::atomic<EAcServerDataStep> Step{EAcServerDataStep::Checking};
	std::atomic<uint64> BytesDone{0};
	std::atomic<uint64> BytesTotal{0};
	/** The thread's until bFinished is set, the owner's after. */
	FAcServerDataResult Result;
	TUniquePtr<class FRunnable> Runnable;
	TUniquePtr<FRunnableThread> Thread;
};
