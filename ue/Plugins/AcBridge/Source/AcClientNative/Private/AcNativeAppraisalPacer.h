#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Misc/Optional.h"

/** Priority order for paced outbound appraisal requests on servers with a server-side Identify cooldown. */
enum class EAcNativeAppraisePriority : uint8
{
	Player,
	Hover,
	Plugin,
	Background
};

/**
 * Pure explicit-clock pacer for native outbound appraisal (Identify) actions (#9827).
 *
 * Classic GDL (1.17) silently drops Identify requests arriving less than 0.5 s apart. Every native appraisal source
 * (Examine / Details / Original View examination, hovered tooltip, Decal and Rynth plugins, background sweep/world/live)
 * passes through one pacer on the session worker.
 *
 * Priority: Player > Player single retry > Hover > Plugin > Background (with fairness so Background still gets a turn
 * during a plugin burst). Newer Player/Hover requests replace waiting older ones. Duplicate requests for an object
 * already waiting or still awaiting an unanswered in-flight send are collapsed so one wire request serves all callers.
 */
class FAcNativeAppraisalPacer final
{
public:
	/** Seconds after a Player appraisal goes out on the wire before asking once more if no answer arrived. */
	static constexpr double PlayerRetrySeconds = 1.1;
	/** Bounded FIFO capacity for plugin (Decal/Rynth) Identify requests while spaced. */
	static constexpr int32 MaxPluginQueue = 64;
	/** Consecutive plugin sends before one waiting background appraisal gets a fairness turn. */
	static constexpr int32 PluginFairnessStreak = 3;

	struct FNextRequest
	{
		uint32 ObjectId = 0;
		EAcNativeAppraisePriority Priority = EAcNativeAppraisePriority::Background;
		bool bIsRetry = false;
	};

	/** Clear all pending requests, retry tracking and send history (character switch, logoff, server change). */
	void Reset();

	/**
	 * Queue ObjectId at Priority (Now in seconds). Returns false only for ObjectId 0 or a full plugin queue.
	 * Deduplicates against already-waiting and in-flight unanswered sends.
	 */
	bool Enqueue(uint32 ObjectId, EAcNativeAppraisePriority Priority, double Now);

	/**
	 * Take the highest-priority request allowed to go out at Now under MinIntervalSeconds spacing.
	 * Caller must call NoteSent if the wire send succeeds.
	 */
	TOptional<FNextRequest> TakeNext(double Now, double MinIntervalSeconds);

	/** Record that Request actually went out on the wire at Now. */
	void NoteSent(const FNextRequest& Request, double Now);

	/** Record that an appraisal reply for ObjectId arrived from the server. */
	void NoteAppraisal(uint32 ObjectId);

	/** True when ObjectId is currently waiting in any pending slot/queue. */
	bool IsQueued(uint32 ObjectId) const;

	/**
	 * True when ObjectId recently went out at or after AfterSeconds, or is currently in flight unanswered
	 * (serving a deduplicated caller). OutSentAt receives the wire send timestamp.
	 */
	bool FindSent(uint32 ObjectId, double AfterSeconds, double& OutSentAt) const;

	/** Next timestamp when TakeNext could produce a request (or a large value when idle). */
	double GetNextWakeSeconds(double MinIntervalSeconds) const;

	bool HasPendingWork() const;

private:
	static constexpr int32 RecentSendsCapacity = 16;

	struct FRecentSend
	{
		uint32 ObjectId = 0;
		double SentAt = 0.0;
	};

	bool IsInFlightUnanswered(uint32 ObjectId, double Now) const;
	bool IsPlayerRetryDue(double Now) const;

	double LastSendAt = -1.0e9;
	uint32 PendingPlayerId = 0;
	uint32 PendingHoverId = 0;
	uint32 PendingBackgroundId = 0;
	TArray<uint32> PendingPlugins;
	int32 ConsecutivePluginSends = 0;

	uint32 LastSentId = 0;
	double LastSentAt = 0.0;
	bool bLastSentAnswered = true;

	uint32 AwaitingPlayerId = 0;
	double AwaitingPlayerSentAt = 0.0;
	bool bPlayerRetried = false;

	TArray<FRecentSend> RecentSends;
};
