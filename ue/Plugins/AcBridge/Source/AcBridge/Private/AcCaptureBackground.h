#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/Platform.h"

class UPrimitiveComponent;
class USceneCaptureComponent2D;
class UTextureRenderTarget2D;
struct FImage;

/**
 * Telling an isolated capture's subject from the empty background behind it (a show-only list over nothing), for
 * the object shot, the creature reference and the item studio.
 */

/**
 * Captures Capture's view again as scene colour into Scratch (a float target the picture's size) and returns, per
 * pixel, the share of the empty background the scene lets through: 1 on empty background, 0 on an opaque surface,
 * between on a translucent one. Depth cannot tell this: translucent surfaces write none, so a depth test cut retail
 * and Remastered crystals away as background (#3142, #3152). Leaves Capture drawing scene colour into Scratch.
 * False when the readback fails or is not PixelCount pixels.
 */
bool AcCaptureBackgroundShare(USceneCaptureComponent2D& Capture, UTextureRenderTarget2D& Scratch, int64 PixelCount,
	TArray<float>& OutShare);

/**
 * Makes the empty background of InOutPicture, just captured by Capture, transparent (neutral grey under it, so a
 * viewer that ignores alpha shows a clean background). A lit picture (SCS_FinalColorLDR) is cut out by
 * AcCaptureBackgroundShare, so translucent surfaces keep their colour at partial alpha; the G-buffer views have no
 * translucent surfaces, so they are cut out by depth: every pixel farther than FarthestSubjectDepth. Scratch is a
 * float target the picture's size. False when the second capture's readback fails.
 */
bool AcCutOutBackground(USceneCaptureComponent2D& Capture, UTextureRenderTarget2D& Scratch, double FarthestSubjectDepth,
	FImage& InOutPicture);

/**
 * Sets Capture to the neutral look of Subject: no light, exposure or tonemapper, which wash pale albedo out to white.
 * An opaque subject reads its base colour from the G-buffer. Translucent surfaces write none, so there a translucent
 * section would read as black (#4950): a subject with one is captured as unlit colour instead (the unlit view mode's
 * diffuse colour plus emissive, at the surface's opacity, gamma encoded only), which AcCutOutBackground cuts out
 * like a lit picture; Color, the target the picture is captured into, is then given a display gamma of 1, so the
 * colour is encoded once. Effects (UFXSystemComponent) do not decide: the subject's own surfaces do. Returns
 * whether the unlit source was chosen.
 */
bool AcSetNeutralCaptureSource(USceneCaptureComponent2D& Capture, UTextureRenderTarget2D& Color,
	TConstArrayView<UPrimitiveComponent*> Subject);
