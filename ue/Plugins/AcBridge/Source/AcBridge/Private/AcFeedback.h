#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Templates/Tuple.h"

/** What the player is sending (#7423): a thought about the game, or a bug. */
enum class EAcFeedbackKind : uint8
{
	Feedback,
	Bug,
};

/**
 * #7423: the pure parts of the in-game feedback report -- the Sentry DSN, the log redactor, the player's
 * limits and the Sentry envelope. UMattekarFeedbackSubsystem gathers the game's state and sends; nothing
 * here touches the network, the world or the clock.
 */
namespace AcFeedback
{
	inline constexpr int32 MinimumMessageLength = 10;
	inline constexpr int32 MaximumMessageLength = 2000;
	/** The redacted log excerpt: at most this many of the log's last lines, and this many characters. */
	inline constexpr int32 MaximumLogLines = 400;
	inline constexpr int32 MaximumLogCharacters = 64 * 1024;
	/** A longer log line is cut to this many characters. */
	inline constexpr int32 MaximumLogLineCharacters = 500;
	inline constexpr int32 MaximumScreenshotBytes = 1024 * 1024;
	/** The whole envelope; Sentry's own request limit is far above it. */
	inline constexpr int32 MaximumEnvelopeBytes = 2 * 1024 * 1024;
	inline constexpr int64 MinimumSecondsBetweenSends = 60;
	inline constexpr int32 MaximumSendsPerDay = 25;

	/** A Sentry DSN: scheme://public_key@host[:port]/project_id. */
	struct FDsn
	{
		FString Scheme;
		FString PublicKey;
		FString Host;
		int32 Port = 0;
		FString ProjectId;

		/** The project's envelope endpoint. */
		FString EnvelopeUrl() const;
		/** The X-Sentry-Auth header value. */
		FString AuthHeader() const;
	};

	/** False (OutDsn untouched) unless Text is a well-formed http(s) DSN with a key and a numeric project. */
	bool ParseDsn(const FString& Text, FDsn& OutDsn);

	/** Empty when the message may be sent, else what the player must change. */
	FText ValidateMessage(const FString& Message);

	/**
	 * Replaces what must not leave the machine in a log: the values it was given (account and character
	 * names, server hosts, the Windows user and computer names and folders) wherever they stand as whole
	 * words, any C:\Users\<name> path, e-mail address, and IPv4 or IPv6 address. RedactLog also drops whole
	 * lines that could carry a credential, a chat line or a console command.
	 */
	class FRedactor
	{
	public:
		/** Value of any length, replaced only as a whole word (a short one would otherwise match all over a log). */
		void Add(const FString& Value, const FString& Placeholder);
		FString Redact(const FString& Text) const;
		/** The redacted last lines of LogText, oldest first, within MaximumLogLines and MaximumLogCharacters. */
		TArray<FString> RedactLog(const FString& LogText) const;
		/** Whether a raw log line is dropped whole rather than redacted. */
		static bool ShouldDropLine(const FString& Line);

	private:
		/** Longest first, so a folder is replaced before the user name inside it. */
		TArray<TPair<FString, FString>> Values;
	};

	/** When the player last sent; kept in the user's settings so a restart does not reset it. */
	struct FSendHistory
	{
		int64 LastSendUnix = 0;
		int64 DayIndex = 0;
		int32 SendsToday = 0;
	};

	/** This machine's local time minus UTC, in seconds: the day limit turns over at the player's midnight. */
	int64 LocalUtcOffsetSeconds();
	/** The player's local calendar day of a Unix time, so "tomorrow" in the window means their tomorrow. */
	int64 LocalDayIndex(int64 NowUnix, int64 UtcOffsetSeconds);

	/** 0 when a report may go now, else the seconds to wait; bOutDailyLimit when today's reports are spent. */
	int64 SecondsUntilAllowed(const FSendHistory& History, int64 NowUnix, int64 UtcOffsetSeconds, bool& bOutDailyLimit);
	void RecordSend(FSendHistory& History, int64 NowUnix, int64 UtcOffsetSeconds);

	struct FAttachment
	{
		FString FileName;
		FString ContentType;
		TArray<uint8> Bytes;
	};

	struct FReport
	{
		EAcFeedbackKind Kind = EAcFeedbackKind::Feedback;
		FString Message;
		/** mattekar@<version>; empty for a developer build. */
		FString Release;
		FString Environment;
		FString OsVersion;
		FString GpuName;
		TArray<TPair<FString, FString>> Tags;
		TArray<FAttachment> Attachments;
	};

	/** The widest a screenshot is sent; a wider capture is scaled down to it. */
	inline constexpr int32 MaximumScreenshotWidth = 1920;

	/** A screenshot as it is sent: a JPEG under MaximumScreenshotBytes, and its pixels for the dialog's preview. */
	struct FScreenshot
	{
		TArray<uint8> Jpeg;
		TArray<FColor> Pixels;
		FIntPoint Size = FIntPoint::ZeroValue;
	};

	/** Scale Pixels down to MaximumScreenshotWidth and encode a JPEG under the cap; false when it cannot be. */
	bool EncodeScreenshot(const TArray<FColor>& Pixels, FIntPoint Size, FScreenshot& OutScreenshot);

	/** A 32-digit lower-case hex event id. */
	FString NewEventId();

	/** The Sentry envelope: a feedback item, then one attachment item per attachment. */
	TArray<uint8> BuildEnvelope(const FReport& Report, const FString& EventId, int64 NowUnix);
}
