#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Layout/SlateRect.h"
#include "Math/Box2D.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Math/Vector2D.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

class UWorld;

/**
 * ADR 0046 P1 tooling: crop one panel, or every visible panel, out of a single real `ui`
 * screenshot frame (ac_ui capture, ac.Ui capture). The crops are cut from the frame's own
 * pixels, located by the panel geometry of the paint that produced the frame, and listed in
 * a manifest written last.
 *
 * The frame is cropped from the window back buffer at the viewport's snapped paint bounds.
 * ComputeFrameOrigin uses the same rectangle as AcScreenshot, and OffsetAbsoluteToFrame
 * maps desktop-space panel bounds into that frame.
 */
namespace AcPanelCapture
{
	struct FFrameOrigin
	{
		/** The frame's top-left pixel in Slate absolute (desktop) space. */
		FVector2D OriginAbsolute = FVector2D::ZeroVector;
		/** The size of the composited game viewport in physical pixels. */
		FIntPoint ExpectedSize = FIntPoint::ZeroValue;
	};

	struct FPixelCrop
	{
		/** Frame pixels, Max exclusive; empty when the rect lies wholly outside the frame. */
		FIntRect Rect = FIntRect();
		/** The rect was clamped to the frame (partly or wholly outside it). */
		bool bClipped = false;
	};

	struct FManifestPanel
	{
		FName Id = NAME_None;
		FString File;
		/** The crop in frame pixels (padding included). */
		FIntRect RectPx = FIntRect();
		/** The panel's own rect in layout units (no padding), or invalid when unknown. */
		FBox2D RectUnits = FBox2D(ForceInit);
		int32 ZOrder = INDEX_NONE;
		bool bClipped = false;
	};

	/** ADR 0046 P3: a docked group cropped whole, for a target in it: <Id>_pair.png. */
	struct FManifestPair
	{
		/** The capture's target. */
		FName Id = NAME_None;
		/** Its group's host. */
		FName Host = NAME_None;
		FString File;
		/** The group's union in frame pixels (padding included). */
		FIntRect RectPx = FIntRect();
	};

	struct FManifestSkip
	{
		FName Id = NAME_None;
		/** not_visible, no_frame, offscreen, or write_failed. */
		FString Reason;
	};

	struct FManifest
	{
		FString Name;
		FString Dir;
		FString Frame = TEXT("_frame.png");
		FIntPoint FramePx = FIntPoint::ZeroValue;
		/** "PIE" or "Game". */
		FString World;
		TArray<FManifestPanel> Panels;
		TArray<FManifestSkip> Skipped;
		TArray<FManifestPair> Pairs;
	};

	/** Where the engine's ui-mode frame sits in Slate absolute space, and its size. Pure. */
	FFrameOrigin ComputeFrameOrigin(const FVector2D& ViewportAbsolutePosition,
		const FVector2D& WindowPosition, const FVector2D& ViewportAbsoluteSize);

	/**
	 * A Slate absolute rect as frame pixels: every pixel the rect (grown by PaddingPx on each
	 * side) touches, clamped to the frame. Pure.
	 */
	FPixelCrop OffsetAbsoluteToFrame(const FSlateRect& PanelAbsolute, const FVector2D& FrameOriginAbsolute,
		const FIntPoint& FrameSize, float PaddingPx);

	/** Copy Rect's pixels out of a row-major frame. False, with nothing out, for an empty or out-of-bounds rect. Pure. */
	bool CropPixels(TConstArrayView64<FColor> Frame, const FIntPoint& FrameSize, const FIntRect& Rect,
		TArray<FColor>& OutPixels);

	/** The manifest as one JSON object. Pure. */
	FString ManifestToJson(const FManifest& Manifest);

#if !UE_BUILD_SHIPPING
	/** Called once per started capture: the manifest JSON, or the reason it failed. */
	using FOnFinished = TFunction<void(bool bSucceeded, const FString& ManifestJsonOrError)>;

	/**
	 * Capture World's game viewport once in ui mode on a later frame (AcScreenshot::CaptureGameViewport:
	 * PIE's own viewport, never the level editor's; it waits, to a timeout, while a level viewport does not
	 * show PIE's yet) and crop PanelId (none = every visible registered panel) out of it into
	 * <GameScreenshotSaveDirectory>/panels/<Name>/. One capture runs at a time. On success OutManifestPath
	 * is where manifest.json will appear, and OnFinished runs later (never inside Begin); on failure
	 * OutError says why and OnFinished never runs.
	 */
	bool Begin(UWorld& World, FName PanelId, const FString& Name, int32 PaddingUnits,
		FOnFinished OnFinished, FString& OutManifestPath, FString& OutError);

	/** Drop the capture in flight without finishing it. */
	void Cancel();

	/** Cancel; call from module shutdown. */
	void Shutdown();
#endif
}
