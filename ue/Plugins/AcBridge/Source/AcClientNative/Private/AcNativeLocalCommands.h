#pragma once

#include "AcCore/AcClientRuleProfile.h"
#include "AcNativeSessionTypes.h"
#include "Containers/StringView.h"
#include "Misc/Optional.h"

#include <vector>

namespace AcCore
{
	class FDatChatPoseTable;
	struct FFriendData;
}

/**
 * Chat commands retail answers in the chat window without the server (#5964 audit).
 * The worker answers with local lines or presentation requests and sends nothing to the server.
 */
enum class EAcNativeLocalCommand : uint8
{
	Version,
	Emotes,
	Help,
	Endurance,
	FrameRate,
	/** /decal restart (#9030); any other use of /decal prints its usage. */
	DecalRestart,
	Corpse,
	/** One fixed line retail prints for a command, or for a wrong use of one (#8173). */
	Notice,
	/** /friends and /friends online: the friends list as retail prints it (#8173). */
	Friends,
};

struct FAcNativeLocalCommand
{
	EAcNativeLocalCommand Kind = EAcNativeLocalCommand::Help;
	bool bHasArguments = false;
	/** /help's topic or command name, lower case; empty for the index. Notice: the line itself. */
	FString Topic;
	/** Notice: its chat type (0x1A also shows it on screen). */
	uint32 ChatType = 0;
	/** Friends: only the friends who are online. */
	bool bOnlineOnly = false;
};

/** A Notice command printing Text at ChatType. */
FAcNativeLocalCommand AcNativeLocalNotice(FString Text, uint32 ChatType);

/** What the answers read from the session. */
struct FAcNativeLocalContext
{
	/** The running Mattekar release ("0.12.3 (stable)"), or empty for a development build. */
	FString ClientVersion;
	/** The character list said the server uses Turbine chat rooms (retail's IsUsingTurbineChat). */
	bool bUsingTurbineChat = false;
	/** The DAT's chat poses, or null when the catalog could not be read. */
	const AcCore::FDatChatPoseTable* Poses = nullptr;
	/** The server's last outside death position, or zero when absent. */
	uint32 LastOutdoorDeathCell = 0;
	/** Help: commands for features the server does not have are left out. */
	const AcCore::FClientRuleProfile* Rules = nullptr;
	/** Friends: the friends list the server last sent, or null when none has arrived. */
	const std::vector<AcCore::FFriendData>* Friends = nullptr;
};

/** A local command by its verb (no prefix), with the rest of the line, or unset when the verb is not one. */
TOptional<FAcNativeLocalCommand> AcParseNativeLocalCommand(FStringView Verb, const FString& Arguments);

/** The lines the command prints, in order. */
TArray<FAcNativeGameplayText> AcAnswerNativeLocalCommand(const FAcNativeLocalCommand& Command, const FAcNativeLocalContext& Context);

/** The release the host named on the game's command line (-MattekarRelease, -MattekarChannel), or empty. */
FString AcNativeClientVersion();

/** A typed example of every command /help lists, so a test can check that each one is supported. */
TArray<FString> AcNativeHelpExamples();
