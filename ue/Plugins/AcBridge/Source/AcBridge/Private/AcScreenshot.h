#pragma once

#include "CoreMinimal.h"

class FSceneViewport;
class UGameViewportClient;
class UWorld;

/**
 * In-process screenshot capture for the mirror, shared by the ac.Screenshot console command,
 * the AC_SCREENSHOT dev one-shot, the MCP ac_screenshot tool (AcMcpServer.cpp) and ac_ui capture.
 * ac.Screenshot, ac_screenshot and ac_ui capture read the game viewport directly (CaptureGameViewport);
 * the rest queue the engine's request (Request).
 *
 * The engine already models all three capture modes as arguments to
 * FScreenshotRequest::RequestScreenshot: bShowUI composites the Slate/UMG layer over the scene
 * (UGameViewportClient routes it to FSlateApplication::TakeScreenshot), and
 * bRestrictToGameViewport crops the editor chrome away in PIE. Capturing this way needs no
 * window targeting at all -- no HWND hunt, no topmost raise, no desktop composition -- so unlike
 * an out-of-process GDI grab it cannot capture the wrong window.
 */
namespace AcScreenshot
{
	struct FMode
	{
		const TCHAR* Name;
		bool bShowUI;
		bool bRestrictToGameViewport;
	};

	/** The default mode: the only one that composites a HUD, so the useful default for verification. */
	extern const TCHAR* const DefaultModeName;

	/** The default output file stem (no extension; resolved under Saved/Screenshots). */
	extern const TCHAR* const DefaultFileStem;

	/** The mode names joined with '|', for error messages and tool schemas. */
	FString ModeNames();

	/** The mode matching Name (case-insensitive), or null if there is no such mode. */
	const FMode* FindMode(const FString& ModeName);

	/**
	 * A bare file stem: letters, digits, '_' and '-' are kept and anything else becomes '_',
	 * so a stem can carry no separator, drive letter, or dot and stays inside its directory.
	 */
	FString SanitizeFileStem(const FString& Stem);

	/**
	 * Queue a capture. The request is served at end-of-frame (subscribe to
	 * FScreenshotRequest::OnScreenshotRequestProcessed to learn when the file exists), but the
	 * filename resolves synchronously inside RequestScreenshot, so the returned path is valid on
	 * return. A view rect is never passed: the engine ensures() that the CALLER passed an empty one
	 * whenever bShowUI is set (it does not clear it for you).
	 *
	 * CAVEAT: bShowUI only composites Slate under a GAME viewport (PIE or -game). The editor's own
	 * viewport client ignores it (FEditorViewportClient::ProcessScreenShots always reads the scene),
	 * so with no PIE session running, every mode yields a scene-only capture. Even with PIE running,
	 * the request is served by whichever viewport draws first, and in the editor that can be the
	 * level editor's (#2252): a capture that must show the game uses CaptureGameViewport.
	 *
	 * FScreenshotRequest is a single global slot with no queue, so a later request before this one is
	 * served silently replaces it: callers that need their own file must check it was written.
	 *
	 * @return The path the PNG is expected at.
	 */
	FString Request(const FMode& Mode, const FString& FileStem);

	/**
	 * #2252: why the game viewport cannot be captured now, or null when it can. Client is the game world's
	 * viewport client (PIE's in the editor; may be null). Refusals: no_game_world (no PIE or -game world),
	 * no_game_viewport (no viewport widget in a window), game_viewport_not_shown (its widget shows another
	 * viewport, as a level viewport does until PIE takes it over), game_viewport_empty (zero size), and
	 * game_viewport_window_not_drawable (the window is hidden or minimized).
	 */
	const TCHAR* FindGameCaptureRefusal(const UGameViewportClient* Client);
	/** The same for World's game viewport Scene (both may be null). */
	const TCHAR* FindGameCaptureRefusal(const UWorld* World, const FSceneViewport* Scene);
	/** The composited viewport bounds in window pixels, snapped at both paint edges. */
	FIntRect GetViewportPixelRect(const FVector2D& OriginInWindow, const FVector2D& DrawSize);

	/**
	 * Capture Client's game viewport now and write it as a PNG; OutPath is where (FileStem resolves as
	 * Request's does: a bare stem lands under Saved/Screenshots, ".png" is added). Unlike Request, it reads
	 * the game viewport itself, never whichever viewport the engine draws next: in the editor a queued
	 * request is served by the first viewport that draws, which can be the level editor's (scene only,
	 * the editor grid) instead of PIE's. ui renders the game viewport widget with its Slate/UMG layer,
	 * editor its whole window, viewport the scene alone. False with OutError (a refusal from
	 * FindGameCaptureRefusal, game_viewport_hdr for an HDR viewport, which this 8-bit read does not
	 * handle, or a failed read or write); nothing is written then.
	 */
	bool CaptureGameViewport(UGameViewportClient* Client, const FMode& Mode, const FString& FileStem, FString& OutPath,
		FString& OutError);

	/** CaptureGameViewport's read alone: the game viewport's pixels (opaque, 8-bit sRGB), written nowhere. */
	bool CaptureGameViewportPixels(UGameViewportClient* Client, const FMode& Mode, TArray<FColor>& OutPixels,
		FIntPoint& OutSize, FString& OutError);

	/** A refusal's words, for a caller's error. */
	FString DescribeGameCaptureRefusal(const TCHAR* Refusal);

	/** Cancel any running ac.ScreenshotBurst and drop its ticker/delegate; call from module shutdown. */
	void Shutdown();
}
