#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

class FAcOriginalViewCameraControls;
class FJsonObject;
class UAcBridgeSubsystem;
struct FAcOriginalViewViewpoint;

/**
 * #6065: the bug snapshot key (ui.bug_snapshot, Ctrl+Shift+F12) writes Saved/BugSnapshots/<timestamp>/ with a
 * screenshot of the game viewport, snapshot.json and snapshot.md: build, backend, view, key preset, key settings
 * (Invert Vertical Look, Original View mouse turning, the Original View frame), the player's
 * place as a ready @teleloc line, player motion, native attack and move-to state, the camera pose, the selection,
 * the nearest objects, quality, resolution, Decal and the tail of the game log.
 * ac.BugSnapshot.Restore reads a snapshot back: it teleports there (admin) and sets
 * the camera to the saved pose. Nothing records an account name, a password or a token.
 */
namespace AcBugSnapshot
{
	/** Write a snapshot now. The folder written, or empty with OutError. Tells the player and copies the path. */
	FString Take(UAcBridgeSubsystem& Subsystem, FString& OutError);

	/** Read Path (a snapshot folder or its snapshot.json): teleport with its @teleloc and restore its camera pose. */
	bool Restore(UAcBridgeSubsystem& Subsystem, const FString& Path, FString& OutError);

	/** Keep the base viewpoint of a native temporary camera, including its exact in-head offset. */
	void WriteOriginalViewBase(FJsonObject& Pose, const FAcOriginalViewCameraControls& Camera);
	bool ReadOriginalViewBase(const FJsonObject& Pose, FAcOriginalViewViewpoint& OutViewpoint);

	/** ACE's admin teleport for a cell, a landblock-local position and an orientation (w, x, y, z). */
	FString FormatTeleloc(uint32 CellId, float X, float Y, float Z, float Qw, float Qx, float Qy, float Qz);

	/**
	 * The last Count lines of a log's text, without any that could carry a credential: the command line, a line
	 * naming the account, or one mentioning a password or token.
	 */
	TArray<FString> TailLogLines(const FString& LogText, int32 Count, const FString& AccountName);

	/** The last 256 KB of this session's log file, as text; empty when it cannot be read. The feedback report (#7423) reads it too. */
	FString ReadLogTail();
}
