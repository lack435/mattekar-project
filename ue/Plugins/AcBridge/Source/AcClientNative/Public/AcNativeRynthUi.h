#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Templates/SharedPointer.h"

#include "AcCore/AcRynthLink.h"

using FAcRynthUiFrameRef = TSharedPtr<const AcCore::RynthLink::FUiFrame, ESPMode::ThreadSafe>;

/** Rynth's panels (RynthLink's "ui"; re/wire/native-rynthlink.md "Panels") as the game thread takes them. */
struct FAcNativeRynthUi
{
	// Changes when the connection to Rynth does: every texture taken before belongs to the last connection.
	uint32 Generation = 0;
	// Texture sets and deletes since the last take, in the order Rynth sent them.
	TArray<AcCore::RynthLink::FUiTexture> Textures;
	// The latest frame; null before the first one of this connection.
	FAcRynthUiFrameRef Frame;
};

/** UI_VIEW: the area Rynth's windows cover, in pixels, the DPI scale (1 = 96 dpi) and whether they show. */
struct FAcNativeRynthUiView
{
	float Width = 0.0f;
	float Height = 0.0f;
	float Scale = 1.0f;
	bool bVisible = false;

	bool operator==(const FAcNativeRynthUiView& Other) const
	{
		return Width == Other.Width && Height == Other.Height && Scale == Other.Scale && bVisible == Other.bVisible;
	}
};
