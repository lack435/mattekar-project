#pragma once

#include "AcCharacterLookDomain.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"

struct FAcLobbyState;

/** The character last played with the server and account chosen on the server list, ready to stand there. */
struct FAcLastPlayedLook
{
	FString AccountScope;
	uint32 CharacterId = 0;
	uint32 Heritage = 0;
	FAcCharacterLook Look;
	FAcComposedLook Composed;
};

/**
 * Finds who stands on the server list (#9476): the record last played of the account chosen there, read and composed
 * through the DATs on a worker, with no login. Game thread.
 */
class FAcLastPlayedLookFinder
{
public:
	/**
	 * Looks again when State's choice is of another account than the last one looked for: at once the first time, and
	 * after that when the choice has held still for SettleSeconds, so a run down the list asks once. FindDatDirectory
	 * searches the machine, so it is asked only for a look, and now and then while it finds no DATs.
	 */
	void Follow(const FAcLobbyState& State, TFunctionRef<FString()> FindDatDirectory, double NowSeconds);
	static constexpr double SettleSeconds = 0.4;
	static constexpr double NoDatsRetrySeconds = 2.0;
	/** Counts the answers, so a caller acts on each once. */
	uint32 GetRevision();
	/** The last answer: null before the first, and when nobody was played with that account here. */
	const FAcLastPlayedLook* Get() const { return Found ? &Found.GetValue() : nullptr; }
	/** There has been an answer since the last Reset. */
	bool HasAnswer() const { return bAnswered; }
	/** The last answer matches the choice now selected, with no settle or background read pending. */
	bool IsCurrent() const { return bAnswered && !Task.IsValid() && Chosen == Wanted; }
	void Reset();

private:
	/** The account chosen now and since when, and the one looked for. */
	FString Chosen;
	double ChosenSeconds = 0.0;
	FString Wanted;
	double LookedSeconds = 0.0;
	bool bNoDats = false;
	bool bAnswered = false;
	UE::Tasks::TTask<TOptional<FAcLastPlayedLook>> Task;
	TOptional<FAcLastPlayedLook> Found;
	uint32 Revision = 0;
};
