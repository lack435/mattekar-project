#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"

/** Who wrote a centre-screen line: the game itself, or Mattekar (a line the game has no words for). */
enum class EAcNotificationSource : uint8
{
	Game,
	Mattekar,
};

/**
 * How serious a line is. Every line paints in one colour today (the user's call, F6b Q3); the
 * severity is kept so a later tone per severity is a paint change, not a plumbing one.
 */
enum class EAcNotificationSeverity : uint8
{
	Info,
	Warning,
};

struct FAcNotificationLine
{
	FText Text;
	EAcNotificationSource Source = EAcNotificationSource::Game;
	EAcNotificationSeverity Severity = EAcNotificationSeverity::Info;
	/** Retail's chat type for a game line (0x1A = transient); -1 for a Mattekar line. */
	int32 ChatType = -1;
	/** Seconds since the line was shown (or last restarted). */
	float AgeSeconds = 0.0f;
	bool bShowOutsideWorld = false;
	/** #10364: a refusal that Chat has too, but does not show the player now. */
	bool bChatRefusal = false;
};

/**
 * The centre-screen lines as retail's gmSpewBoxUI keeps them (re/offsets/chat.md): newest on top,
 * at most MaxLines (the oldest drops off the bottom), a line equal to the newest replaces it and
 * starts its time again, and each line holds, then fades, then goes. Pure: no widgets, no clock.
 */
class ACBRIDGE_API FAcNotificationStack
{
public:
	/** Retail's UI_SpewBox_MaxMessagesToDisplay. */
	static constexpr int32 MaxLines = 4;
	/** Retail's hold and fade live in DAT media Mattekar can't read yet: a start, tuned at review. */
	static constexpr float HoldSeconds = 4.0f;
	static constexpr float FadeSeconds = 1.0f;

	void Push(FAcNotificationLine Line);
	/**
	 * #10364: a refusal that Chat does not show now. There is one such line at a time, the latest; a line that already
	 * says the same, whoever wrote it, starts its time again in its place instead.
	 */
	void PushChatRefusal(FAcNotificationLine Line);
	/** Ages every line by DeltaSeconds; drops those past hold + fade. True when a line went. */
	bool Tick(float DeltaSeconds);
	void Clear() { Lines.Reset(); }
	void ClearWorldLines();
	/** Drops Mattekar's own lines that say Text, before their time is up. */
	void Withdraw(const FText& Text);

	/** Newest first. */
	const TArray<FAcNotificationLine>& GetLines() const { return Lines; }
	bool IsEmpty() const { return Lines.IsEmpty(); }

	/** 1 while the line holds, falling to 0 across the fade. */
	static float Opacity(const FAcNotificationLine& Line);

private:
	TArray<FAcNotificationLine> Lines;
};
