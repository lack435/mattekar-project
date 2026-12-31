#pragma once

#include "AcDomain.h"
#include "AcUiChatTypes.h"
#include "AcUiModel.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "UObject/ObjectKey.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "AcUiChat.generated.h"

class UAcBridgeSubsystem;
class UAcChatDomain;

// Pass FAcUiChatCommandInvocation by value so Blueprint functions with a normal struct input bind via Create Event
// without needing the hidden Pass-by-Reference flag.
DECLARE_DYNAMIC_DELEGATE_OneParam(FAcUiChatCommandDelegate, FAcUiChatCommandInvocation, Invocation);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FAcUiOnChatCommandsChanged);

/**
 * #10581, UiModelVersion 19: mod slash commands, mod-attributed local chat lines, and recent system messages
 * (UAcUiModel::GetChat). Published like UAcUiModel: additive only.
 *
 * Mod commands respond only to leading '/' ("/word ..."). Lines starting with '@' ("@word ...") always skip mods
 * and continue to plugins and the server so players always have a way around clashes with unknown plugin or custom
 * server commands. Lines sent through UAcUiModel::SendChat never trigger mod commands.
 */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcUiChat final : public UAcDomain
{
	GENERATED_BODY()

public:
	static constexpr int32 MaxCommandWordLength = 32;
	static constexpr int32 MaxCommandHelpLength = 160;
	static constexpr int32 MaxLocalLineLength = 300;
	static constexpr int32 MaxRecentSystemMessages = 100;
	/** Per-mod burst allows listing 30-50 items from one command while filling at most half of the 100-line view. */
	static constexpr int32 LocalLineBurstPerMod = 50;
	static constexpr double LocalLineRefillPerModPerSecond = 2.0;
	/** Shared cap across all mods matches FAcChatLog::MaxViewLines (100). */
	static constexpr int32 LocalLineBurstGlobal = 100;
	static constexpr double LocalLineRefillGlobalPerSecond = 5.0;
	/** Tokens required before a paused mod's throttle notice may fire again. */
	static constexpr double ThrottleNoticeResetTokens = 5.0;

	//~ UAcDomain
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** True while in the world and chat mod state is loaded; false at login or after leaving the world. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Chat")
	bool IsLoaded() const { return bLoaded; }

	/**
	 * Register a slash command word for Owner (defaults to Self in Blueprint).
	 * Fails (returns false, sets OutStatus, logs a warning) if not in the world, Owner/Handler is invalid,
	 * Word is malformed, Word is a built-in Mattekar/client/stock server command, or another mod already owns it.
	 * Re-registering by the same live Owner updates HelpText and Handler in place. Ends automatically when Owner's
	 * panel is removed, Owner is destroyed, or the character leaves the world.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Chat", meta = (DefaultToSelf = "Owner"))
	bool RegisterCommand(UObject* Owner, const FString& Word, const FString& HelpText,
		const FAcUiChatCommandDelegate& Handler, EAcUiChatCommandStatus& OutStatus);

	/**
	 * Unregister a command word previously registered by Owner. Returns false if Word is not registered
	 * or is owned by another object.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Chat", meta = (DefaultToSelf = "Owner"))
	bool UnregisterCommand(UObject* Owner, const FString& Word);

	/** Unregister every command registered by Owner. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Chat", meta = (DefaultToSelf = "Owner"))
	void UnregisterAllCommands(UObject* Owner);

	// Callable, not pure: Blueprint evaluates a pure node again for every step of a loop over its list.

	/**
	 * All currently registered mod commands, sorted by Word. Returns false while not loaded (out of world);
	 * returns true with an empty list when loaded and no mod commands are registered.
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Chat")
	bool GetRegisteredCommands(TArray<FAcUiChatCommandInfo>& OutCommands) const;

	/**
	 * Show a local-only line in the player's chat, prefixed with "[Mod: <Name>] ". Never sent to the server or
	 * other players, and never fires OnChatMessage or OnSystemMessage. Control characters and line breaks are
	 * flattened to spaces, text past MaxLocalLineLength is truncated with "...", empty text returns false, and
	 * rapid calls are rate-limited (returns false and prints one warning notice when throttled).
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Chat", meta = (DefaultToSelf = "Owner"))
	bool WriteLocalLine(UObject* Owner, const FString& Text, EAcUiChatLineTone Tone = EAcUiChatLineTone::Normal);

	/**
	 * Recent game system messages in arrival order, oldest first (up to 100, cleared on leaving the world).
	 * Display text only. Returns false while not loaded (out of world); returns true with an empty list
	 * when loaded and none have arrived yet.
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Chat")
	bool GetRecentSystemMessages(TArray<FAcUiSystemMessage>& OutMessages) const;

	/** Fired when a mod command is registered or unregistered, or cleared on leaving the world. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI|Chat")
	FAcUiOnChatCommandsChanged OnCommandsChanged;

	// --- Internal C++ seams (not UFUNCTION, not part of the mod contract) ---

	/** Try to dispatch a player-typed chat draft ("/word ..."). Always returns false for "@word ...". */
	bool TryDispatchTypedCommand(const FString& Draft);
	/** True when Word (normalized lowercase) is a Mattekar, client, or stock ACE server command. */
	static bool IsReservedCommandWord(FStringView Word);
	/** Normalize a command word (trim, strip one optional '/', reject '@', ASCII letter start + [a-z0-9_-], <= 32). */
	static bool NormalizeCommandWord(const FString& Raw, FString& OutNormalized);
	/** Flatten control chars / newlines and clamp to MaxLocalLineLength (truncating with "..."). False if empty. */
	static bool SanitizeLocalLineText(const FString& Raw, FString& OutText);
	/** Authoritative display name for Owner (plugin name, panel id, or class name), sanitized for chat prefixing. */
	static FString ResolveModDisplayName(const UObject* Owner);

private:
	/** Automation tests drive it without a bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;

	struct FRegisteredCommand
	{
		FString Word;
		FString HelpText;
		FString ModName;
		TWeakObjectPtr<UObject> Owner;
		FAcUiChatCommandDelegate Handler;
	};

	struct FRateBucket
	{
		TWeakObjectPtr<const UObject> Owner;
		double Tokens = static_cast<double>(LocalLineBurstPerMod);
		double LastRefillSeconds = 0.0;
		bool bThrottleNoticed = false;
	};

	UFUNCTION()
	void HandleSystemMessage(const FAcUiSystemMessage& Message);

	void Bind(UAcUiModel* InModel, UAcChatDomain* InChatDomain);
	void Unbind();
	void Clear(bool bBroadcast);
	bool PruneStaleCommands();
	void PruneStaleBuckets();
	double NowSeconds() const;
	bool ConsumeLocalLineToken(const UObject* Owner, const FString& ModName);
	void PostModLineToChat(const FString& FormattedLine, EAcUiChatLineTone Tone);
	bool TryHandleModHelp(const FString& Arguments);

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiModel> UiModel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcChatDomain> ChatDomain = nullptr;

	bool bLoaded = false;
	TMap<FString, FRegisteredCommand> Commands;
	TArray<FAcUiSystemMessage> RecentSystemMessages;

	TMap<FObjectKey, FRateBucket> OwnerBuckets;
	double GlobalTokens = static_cast<double>(LocalLineBurstGlobal);
	double GlobalLastRefillSeconds = 0.0;
	bool bGlobalThrottleNoticed = false;

	/** Optional test clock override (returns platform seconds when unset). */
	TFunction<double()> ClockForTesting;
};
