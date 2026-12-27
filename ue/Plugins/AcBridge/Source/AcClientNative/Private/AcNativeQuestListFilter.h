#pragma once

#include "AcNativeSessionTypes.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"

/**
 * The /myquests replies a RynthCore plugin asked for by itself (#9821): RynthAi asks at each login and on its own timer,
 * and RynthLink has no way for it to hide the reply, one server line per quest. They stay out of chat unless the player
 * asked too, at any time around the plugin's request: a list too many is fine, a hidden one that was asked for is not.
 * The server's lines carry no request id, so this goes by time. The session calls it under UpdateMutex.
 */
class FAcNativeQuestListFilter final
{
public:
	/** A plugin's request whose reply has not begun by then no longer hides anything. */
	static constexpr double ReplySeconds = 15.0;
	/** A reply is through once no line of it came for this long: the server sends the list in one burst, with no end. */
	static constexpr double QuietSeconds = 2.0;
	/** How long a request of the player's shows every list. Longer than ReplySeconds, so a late reply to it shows. */
	static constexpr double PlayerSeconds = 30.0;
	/** A Decal plugin's request this soon after the player's own typing or click is the player's. */
	static constexpr double InputSeconds = 10.0;

	/** Whether a chat line, as typed or as a plugin sends it, is the quest list command. */
	static bool IsRequest(const FString& Line);
	/** Whether a server line is part of the command's reply, in ACE's and GDL's format (the same one). */
	static bool IsReply(const FAcNativeGameplayText& Text);

	/** A RynthCore plugin sent the command. */
	void NotePluginRequest(double Now);
	/** The player asked, or used Rynth, whose request may be theirs. Returns the lines held so far, now to show. */
	TArray<FAcNativeGameplayText> NotePlayerRequest(double Now);
	/** The player typed a line, used a Decal plugin's window or pressed a key its hotkeys see. */
	void NotePlayerInput(double Now) { PlayerInputTime = Now; }
	/** A Decal plugin sent the command: the player's when their input came just before. */
	bool IsPlayerDecalRequest(double Now) const { return Now < PlayerInputTime + InputSeconds; }

	/** Whether a reply line that arrives now answers a plugin's request alone. */
	bool TakesReply(double Now);
	/** Keeps a line TakesReply took out of chat. False when the player asked since: the line shows. */
	bool Hold(const FAcNativeGameplayText& Text, double Now);

private:
	static constexpr double Never = -1.0e9;
	/** More than any character's list, so a held one shows whole. */
	static constexpr int32 MaxHeld = 4096;

	void EndQuietReply(double Now);

	double PluginRequestTime = Never;
	double PlayerRequestTime = Never;
	double PlayerInputTime = Never;
	/** When the reply being hidden last got a line; Never when none is. */
	double LastLineTime = Never;
	TArray<FAcNativeGameplayText> Held;
};
