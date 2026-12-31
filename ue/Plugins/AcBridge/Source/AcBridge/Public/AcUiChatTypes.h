#pragma once

#include "Containers/UnrealString.h"
#include "UObject/ObjectMacros.h"
#include "AcUiChatTypes.generated.h"

/**
 * What UAcUiChat hands to and accepts from mods. These are published (docs/ui-mods.md): values and fields are only
 * ever added, and a mod must not have to know internal chat types.
 */

/** Outcome of registering a mod slash command (UAcUiChat::RegisterCommand). */
UENUM(BlueprintType)
enum class EAcUiChatCommandStatus : uint8
{
	/** Registered (or updated in place for the same owner). */
	Registered,
	/** Refused: the owner object was null or no longer valid. */
	InvalidOwner,
	/** Refused: the command handler delegate was not bound. */
	InvalidHandler,
	/** Refused: the word was empty, too long, started with '@', or contained disallowed characters. */
	InvalidWord,
	/** Refused: the word is a built-in Mattekar, client, or stock server command. */
	ReservedCommand,
	/** Refused: another mod already registered this word. */
	AlreadyRegistered,
	/** Refused: the character is not currently in the world. */
	NotInWorld
};

/** Visual tone for a mod-written local chat line (UAcUiChat::WriteLocalLine). */
UENUM(BlueprintType)
enum class EAcUiChatLineTone : uint8
{
	/** Ordinary mod output or status. */
	Normal,
	/** Affirmative or success output. */
	Positive,
	/** Caution or warning output. */
	Warning,
	/** Error or refusal output. */
	Error
};

/** One invocation of a mod's registered slash command. */
USTRUCT(BlueprintType)
struct FAcUiChatCommandInvocation
{
	GENERATED_BODY()

	/** Normalized lowercase command word (without leading '/'). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Chat") FString Word;
	/** Everything the player typed after the command word, trimmed of outer whitespace. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Chat") FString Arguments;
	/** The full trimmed line as typed, including its '/' prefix. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Chat") FString RawLine;
};

/** Metadata for one currently registered mod slash command. */
USTRUCT(BlueprintType)
struct FAcUiChatCommandInfo
{
	GENERATED_BODY()

	/** Normalized lowercase command word (without leading '/'). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Chat") FString Word;
	/** Author-provided one-line help text (display only). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Chat") FString HelpText;
	/** Authoritative display name of the owning mod or panel. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Chat") FString ModName;
};
