#pragma once

#include "Containers/ArrayView.h"
#include "HAL/Platform.h"

class UPrimitiveComponent;
class USceneCaptureComponent2D;

/**
 * Full-resolution textures for a review capture (#4323). A scene capture is not a view the texture streamer
 * plans for, so a close-up of an object the game camera sees from afar renders whatever low mip that distance
 * wanted; a packed atlas then bleeds neighbouring islands into each other and the shot shows flakes the asset does
 * not have. These force every streamed texture the components draw to stay fully resident for a while and, with
 * bWait, stream each one that is short in with the engine's per-asset wait (only these textures' own requests;
 * false, logged, for a texture the streamer caps below full resolution). A capture that runs over several frames
 * waits before its first and passes bWait false before the rest, which only keeps the textures forced.
 */
bool AcStreamInCaptureTextures(TConstArrayView<UPrimitiveComponent*> Components, bool bWait = true);

/** As above, for every component on Capture's show-only list. */
bool AcStreamInCaptureTextures(const USceneCaptureComponent2D& Capture, bool bWait = true);
