#pragma once

#include "AcNativeSessionTypes.h"
#include "Containers/StringView.h"
#include "Misc/Optional.h"

namespace AcCore
{
	class FDatChatPoseTable;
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
	Corpse,
};

struct FAcNativeLocalCommand
{
	EAcNativeLocalCommand Kind = EAcNativeLocalCommand::Help;
	bool bHasArguments = false;
	/** /help's topic or command name, lower case; empty for the index. */
	FString Topic;
};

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
};

/** A local command by its verb (no prefix), with the rest of the line, or unset when the verb is not one. */
TOptional<FAcNativeLocalCommand> AcParseNativeLocalCommand(FStringView Verb, const FString& Arguments);

/** The lines the command prints, in order. */
TArray<FAcNativeGameplayText> AcAnswerNativeLocalCommand(const FAcNativeLocalCommand& Command, const FAcNativeLocalContext& Context);

/** The release the host named on the game's command line (-MattekarRelease, -MattekarChannel), or empty. */
FString AcNativeClientVersion();

/** A typed example of every command /help lists, so a test can check that each one is supported. */
TArray<FString> AcNativeHelpExamples();
