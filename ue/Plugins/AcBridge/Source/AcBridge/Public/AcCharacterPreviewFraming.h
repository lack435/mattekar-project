#pragma once

#include "HAL/Platform.h"

/**
 * How a character preview (UAcCharacterPreviewStage) frames the figure: the whole body, the face, or the whole
 * figure filling the view edge to edge whatever its shape (the Inventory's paper doll, which stands its figure in
 * a column of its own size; the camera neither turns, pans nor zooms then).
 */
enum class EAcCharacterPreviewFraming : uint8
{
	Body,
	Face,
	Fill,
};
