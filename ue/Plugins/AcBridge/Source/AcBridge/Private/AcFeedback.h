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
	/** The optional way to reach the player (an e-mail address, a Discord or Reddit name). */
	inline constexpr int32 MaximumContactLength = 100;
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

	/** The contact as it is sent: trimmed, cut to MaximumContactLength. */
	FString NormalizeContact(const FString& Contact);
	/** Contact reads as an e-mail address (Sentry's contact_email); anything else is a name or handle. */
	bool IsEmailAddress(const FString& Contact);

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
		/**
		 * A Decal plugin host line (LogAcDecalHost) rebuilt from only what a report uses: a plugin or service that failed
		 * to start (name, CLSID, HRESULT, exception type, a missing assembly), an exception's type, a plugin's start, and
		 * the host's fixed status lines with their numbers. Nothing the host passed through is kept: false for anything
		 * else (a plugin's own output, a stack frame, an exception's message).
		 */
		static bool SummarizeDecalHostLine(const FString& Line, FString& OutSummary);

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

	/** #7824: the graphics adapter the RHI chose, as Sentry's gpu context carries it. */
	struct FGpu
	{
		FString Name;
		/** The driver version players know (NVIDIA "591.44"); the internal one when the vendor has none. */
		FString DriverVersion;
		/** The Windows driver store version ("32.0.15.9144"). */
		FString InternalDriverVersion;
		/** PCI ids; 0 when unknown. */
		uint32 VendorId = 0;
		uint32 DeviceId = 0;
		/** The RHI's name ("D3D12"). */
		FString Api;
	};

	/** The adapter the running RHI reports; empty when no RHI is up. */
	FGpu ReadRhiGpu();

	struct FReport
	{
		EAcFeedbackKind Kind = EAcFeedbackKind::Feedback;
		FString Message;
		/** How the player may be reached, as they wrote it; empty when they gave none. */
		FString Contact;
		/** mattekar@<version>; empty for a developer build. */
		FString Release;
		FString Environment;
		FString OsVersion;
		FGpu Gpu;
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

	/**
	 * #7498: the decal-host.txt attachment: the plugin host's summarized lines (FAcNativeDecalSidecar::GetReportLines)
	 * as UTF-8, each cut to MaximumLogLineCharacters and redacted, any the log's drop rules refuse left out.
	 */
	TArray<uint8> BuildDecalHostExcerpt(const FRedactor& Redactor, const TArray<FString>& Lines);

	/** The Sentry envelope: a feedback item, then one attachment item per attachment. */
	TArray<uint8> BuildEnvelope(const FReport& Report, const FString& EventId, int64 NowUnix);

	/**
	 * #7489: a report that could not be sent, as the player keeps it (report.txt and the clipboard): the kind, the
	 * message, how to reach them, the version and the machine, every tag, and the attachments saved beside it.
	 */
	FString FormatReportText(const FReport& Report, const FString& EventId);

	/** The longest new-issue link opened; GitHub refuses one much past 8 KB. */
	inline constexpr int32 MaximumIssueUrlLength = 7000;

	/**
	 * #7489: NewIssueUrl (a GitHub repository's .../issues/new) with a title and body filled in from Report, for a
	 * player whose report could not reach Sentry. The issue is public: it carries the message, the version, the
	 * machine and the tags, never the contact or the attachments. A message too long for the link is cut short and
	 * says so. Empty when NewIssueUrl is not an https link.
	 */
	FString BuildIssueUrl(const FString& NewIssueUrl, const FReport& Report);

	/** Text percent-encoded as UTF-8 for a URL query value: everything but A-Z a-z 0-9 - _ . ~ is escaped. */
	FString EncodeQueryValue(const FString& Text);
}
