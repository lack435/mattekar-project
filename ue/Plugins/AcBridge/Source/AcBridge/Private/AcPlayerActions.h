#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"

class UAcBridgeSubsystem;
class UAcSocialModel;

/** #10119: what the gamepad's wheel over another player offers, clockwise from the top. The places never move. */
enum class EAcPlayerAction : uint8
{
	Trade,
	Examine,
	Tell,
	AddFriend,
	SwearAllegiance,
	Recruit,
	Count
};

struct FAcPlayerAction
{
	EAcPlayerAction Action = EAcPlayerAction::Trade;
	FText Label;
	/** Why not now, in a few words; empty when it can be done. */
	FText WhyNot;
};

namespace AcPlayerActions
{
	/** Every one of them, in order, as far as the client knows; the server may still refuse. */
	TArray<FAcPlayerAction> Describe(const UAcBridgeSubsystem& Subsystem, uint32 PlayerIid);
	/** Does it to that player, who is the selection; nothing when it can't be done now. */
	void Do(const UAcBridgeSubsystem& Subsystem, uint32 PlayerIid, EAcPlayerAction Action);

	FText WhyNotAddFriend(const UAcSocialModel& Social, const FString& Name);
	FText WhyNotSwear(const UAcSocialModel& Social, uint32 PlayerIid);
	FText WhyNotRecruit(const UAcSocialModel& Social, uint32 PlayerIid);
}
