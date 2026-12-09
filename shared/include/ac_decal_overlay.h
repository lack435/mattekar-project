#pragma once

#include <stdint.h>

// Private, local Windows section between one native character session (UE, x64) and its x86
// Decal sidecar. The sidecar draws the loaded Decal services' 2D pass (Virindi View Service and
// Decal's own views) on its own D3D9 device and publishes the result here, so UE can composite
// Decal's own look over Original View or the Mattekar view (ADR 0059 section 5, ADR 0008 B1).
//
// The native session creates the section beside its message ring, with the same endpoint
// suffix, and owns its lifetime. UE writes FOverlayControl and FOverlayUiGeometry; the sidecar
// writes FOverlayProducer, FOverlayFrame, FPostedKeyboard and the pixels. Changes are additive:
// a layout change bumps OverlayVersion, which is part of the section name.
namespace AcDecal
{
	inline constexpr uint32_t OverlayVersion = 9;
	inline constexpr wchar_t OverlayPrefix[] = L"Local\\Mattekar.Decal.Overlay.v9.";
	inline constexpr uint32_t OverlayMaxWidth = 3840;
	inline constexpr uint32_t OverlayMaxHeight = 2160;
	inline constexpr uint32_t OverlayFormatA8R8G8B8 = 21; // D3DFMT_A8R8G8B8: BGRA bytes

	enum EOverlayFrameFlags : uint32_t
	{
		OverlayFramePresent = 1u << 0,       // the pixels hold a frame from the live producer
		OverlayFramePremultiplied = 1u << 1, // color is premultiplied by alpha
	};

	// Written by UE. The sidecar draws at this size (clamped to the maximum); zero means no
	// presentation wants the overlay and the sidecar may stop drawing.
	struct FOverlayControl
	{
		uint32_t Version = OverlayVersion;
		uint32_t RequestedWidth = 0;
		uint32_t RequestedHeight = 0;
		uint32_t Reserved = 0;
	};

	// Written by the sidecar when it attaches. A new producer (a restarted sidecar) changes
	// Generation, so the reader drops any frame published by the previous one. InputWindow is
	// the sidecar's window that receives forwarded mouse and keyboard messages.
	struct FOverlayProducer
	{
		uint32_t Generation = 0;
		uint32_t ProcessId = 0;
		uint64_t ProcessCreationTime = 0; // FILETIME, with ProcessId identifies the live sidecar
		uint64_t InputWindow = 0;         // HWND widened to 64 bits
	};

	// The pixel buffer follows the header: OverlayMaxWidth * OverlayMaxHeight * 4 bytes, rows
	// top-down at Pitch. Sequence is a seqlock (odd while the sidecar writes); the reader copies
	// only when it changed and re-checks it afterwards. Only the dirty rectangle is rewritten,
	// and the rest of the Width x Height frame keeps its previous contents.
	struct FOverlayFrame
	{
		uint32_t Sequence = 0;
		uint32_t Generation = 0; // the producer generation that wrote this frame
		uint32_t Width = 0;
		uint32_t Height = 0;
		uint32_t Pitch = 0;
		uint32_t Format = 0;
		uint32_t Flags = 0;
		uint32_t DirtyLeft = 0;
		uint32_t DirtyTop = 0;
		uint32_t DirtyRight = 0;  // exclusive
		uint32_t DirtyBottom = 0; // exclusive
		uint32_t Reserved = 0;
	};

	// Only UE's native-host forwarding uses this envelope. Ordinary plugin posts retain their
	// WM_KEY* IDs. Translation and Decal sinks see the original message in either case.
	inline constexpr uint32_t ForwardedKeyboardBase = 0x9000;
	inline constexpr uint32_t KeyboardFirst = 0x0100;
	inline constexpr uint32_t KeyboardLast = 0x0109;
	inline constexpr uint32_t PostedKeyCapacity = 64;

	inline bool IsForwardedKeyboard(uint32_t Message)
	{
		return Message >= ForwardedKeyboardBase && Message <= ForwardedKeyboardBase + KeyboardLast - KeyboardFirst;
	}

	inline uint32_t UnwrapKeyboard(uint32_t Message)
	{
		return IsForwardedKeyboard(Message) ? Message - ForwardedKeyboardBase + KeyboardFirst : Message;
	}

	// v3 (#6686): while a Decal window holds the keyboard, UE tags each key it forwards with its press's
	// sequence in WParam's high word. The sidecar strips the tag before any sink sees the key; when no sink
	// ate a tagged key, it comes back on the posted-key ring in this envelope with the tagged WParam as
	// VirtualKey and the same LParam, so UE gives the game exactly the presses Decal declined, as retail
	// Decal passes them on to the game window. Untagged keys (UE's copies during play) never come back.
	inline constexpr uint32_t ReturnedKeyboardBase = 0x9100;
	inline constexpr uint32_t VerdictSequenceShift = 16;

	inline uint32_t ForwardedVirtualKey(uint32_t WParam)
	{
		return WParam & 0xFFFFu;
	}

	inline uint32_t VerdictSequence(uint32_t WParam)
	{
		return WParam >> VerdictSequenceShift;
	}

	inline bool IsReturnedKeyboard(uint32_t Message)
	{
		return Message >= ReturnedKeyboardBase && Message <= ReturnedKeyboardBase + KeyboardLast - KeyboardFirst;
	}

	inline uint32_t ReturnKeyboard(uint32_t Message)
	{
		return ReturnedKeyboardBase + Message - KeyboardFirst;
	}

	// v6 (#7045): UE's forwarded mouse messages come in this envelope too, so the sidecar can tell them from a
	// plugin's own posts to its window. A plugin's posted mouse message no sink ate goes on the posted-key ring
	// with its own ID (VirtualKey the WParam, LParam the window pixel), so UE can give it to its retail UI as stock
	// acclient's window procedure gives a posted message to the game.
	inline constexpr uint32_t ForwardedMouseBase = 0x9200;
	inline constexpr uint32_t MouseFirst = 0x0200;
	inline constexpr uint32_t MouseLast = 0x020E;

	inline bool IsForwardedMouse(uint32_t Message)
	{
		return Message >= ForwardedMouseBase && Message <= ForwardedMouseBase + MouseLast - MouseFirst;
	}

	inline uint32_t ForwardMouse(uint32_t Message)
	{
		return Message >= MouseFirst && Message <= MouseLast ? ForwardedMouseBase + Message - MouseFirst : Message;
	}

	inline uint32_t UnwrapMouse(uint32_t Message)
	{
		return IsForwardedMouse(Message) ? Message - ForwardedMouseBase + MouseFirst : Message;
	}

	// The plugin-posted mouse messages UE replays: the move and the left, right and middle buttons.
	inline bool IsPostedMouse(uint32_t Message)
	{
		return Message >= MouseFirst && Message <= 0x0209;
	}

	inline uint32_t NormalizePostedVirtualKey(uint32_t VirtualKey, uint32_t LParam)
	{
		if (VirtualKey == 0x10)
		{
			return ((LParam >> 16) & 0xFF) == 0x36 ? 0xA1 : 0xA0;
		}
		if (VirtualKey == 0x11 || VirtualKey == 0x12)
		{
			return (VirtualKey == 0x11 ? 0xA2 : 0xA4) + ((LParam >> 24) & 1u);
		}
		// The numpad Enter shares VK_RETURN with the main Enter.
		return VirtualKey == 0x0D && (LParam & (1u << 24)) ? VirtualKey | 0x100u : VirtualKey;
	}

	struct FPostedKey
	{
		uint32_t Message = 0;
		uint32_t VirtualKey = 0;
		uint32_t LParam = 0;
	};

	// A separate seqlock from the pixels: short press/release pairs survive between UE ticks,
	// and a stalled GPU cannot hold input. Published is a wrapping count, not an array index.
	// The sidecar's single pump thread owns this stream; the reader never writes it.
	struct FPostedKeyboard
	{
		uint32_t Sequence = 0;
		uint32_t Published = 0;
		FPostedKey Keys[PostedKeyCapacity]{};
	};

	// Keep the first four positions for the existing HUD and opaque lookup tokens. Window
	// Tool also reads the remaining Original View layout boxes, including closed windows.
	inline constexpr uint32_t OverlayUiElementIds[] = {
		0x10000601u, 0x100005FAu, 0x100006D2u, 0x100005FFu, // Main chat, stacked vitals, radar, panels.
		0x1000049Au, 0x10000505u, 0x1000050Eu, 0x1000050Fu, 0x10000510u, // SmartBox and floating chats.
		0x100005F7u, 0x100005FDu, 0x10000603u, 0x10000611u, 0x10000613u, 0x100006B5u, 0x100006D5u,
	};
	inline constexpr uint32_t OverlayPanelsIndex = 3;
	inline constexpr uint32_t OverlayVitalsIndex = 1;
	inline constexpr uint32_t OverlayLookupElementCount = OverlayPanelsIndex + 1;
	inline constexpr uint32_t OverlayUiElementCount = sizeof(OverlayUiElementIds) / sizeof(uint32_t);

	struct FOverlayUiRect
	{
		int32_t Left = 0;
		int32_t Top = 0;
		int32_t Right = 0; // exclusive
		int32_t Bottom = 0; // exclusive
	};

	// UE publishes Original View's placed window boxes or the shown Remastered HUD panels,
	// whether a chat entry owns keyboard focus, and whether the retail UI is showing. The
	// bitmask marks available boxes. Coordinates are relative to the sidecar's render region.
	struct FOverlayUiElements
	{
		uint32_t Visible = 0;
		FOverlayUiRect Rectangles[OverlayLookupElementCount]{};
		uint32_t ChatEntryFocused = 0;
		uint32_t RetailUi = 0;
		FOverlayUiRect RetailRectangles[OverlayUiElementCount - OverlayLookupElementCount]{};
		// An in-world snapshot whose visible Vitals frame has been laid out. The
		// sidecar can use this even when the player has hidden every HUD panel.
		uint32_t LayoutReady = 0;

		FOverlayUiRect& Rectangle(uint32_t Index)
		{
			return Index < OverlayLookupElementCount ? Rectangles[Index] : RetailRectangles[Index - OverlayLookupElementCount];
		}
		const FOverlayUiRect& Rectangle(uint32_t Index) const
		{
			return Index < OverlayLookupElementCount ? Rectangles[Index] : RetailRectangles[Index - OverlayLookupElementCount];
		}
	};

	struct FOverlayUiGeometry
	{
		uint32_t Sequence = 0;
		FOverlayUiElements Elements;
	};

	enum class EOverlayUiEdit : uint32_t { Move, Resize };
	struct FOverlayUiEdit
	{
		uint32_t Generation = 0;
		uint32_t ElementId = 0;
		EOverlayUiEdit Kind = EOverlayUiEdit::Move;
		int32_t Horizontal = 0;
		int32_t Vertical = 0;
		uint32_t SourceWidth = 0;
		uint32_t SourceHeight = 0;
	};
	// One profile can move and resize all 16 windows before UE reads the changes. The
	// sidecar owns Published and UE owns Consumed. A full queue never overwrites edits.
	inline constexpr uint32_t OverlayUiEditCapacity = 64;
	struct FOverlayUiEdits
	{
		uint32_t Published = 0;
		uint32_t Consumed = 0;
		FOverlayUiEdit Entries[OverlayUiEditCapacity]{};
	};

	struct FOverlayHeader
	{
		FOverlayControl Control;
		FOverlayProducer Producer;
		FOverlayFrame Frame;
		FPostedKeyboard Keyboard;
		FOverlayUiGeometry UiGeometry;
		FOverlayUiEdits UiEdits;
	};

	inline constexpr uint64_t OverlayPixelBytes = uint64_t{OverlayMaxWidth} * OverlayMaxHeight * 4u;
	inline constexpr uint64_t OverlaySectionBytes = sizeof(FOverlayHeader) + OverlayPixelBytes;

	static_assert(sizeof(FOverlayControl) == 16, "Decal overlay control must agree across x86 and x64");
	static_assert(sizeof(FOverlayProducer) == 24, "Decal overlay producer must agree across x86 and x64");
	static_assert(sizeof(FOverlayFrame) == 48, "Decal overlay frame must agree across x86 and x64");
	static_assert(sizeof(FPostedKey) == 12, "Decal posted key must agree across x86 and x64");
	static_assert(sizeof(FPostedKeyboard) == 776, "Decal keyboard must agree across x86 and x64");
	static_assert(sizeof(FOverlayUiElements) == 272, "Decal UI elements must agree across x86 and x64");
	static_assert(sizeof(FOverlayUiGeometry) == 276, "Decal UI geometry must agree across x86 and x64");
	static_assert(sizeof(FOverlayUiEdit) == 28, "Decal UI edit must agree across x86 and x64");
	static_assert(sizeof(FOverlayUiEdits) == 1800, "Decal UI edits must agree across x86 and x64");
	static_assert(sizeof(FOverlayHeader) == 2944, "Decal overlay header must agree across x86 and x64");
	static_assert(sizeof(FOverlayHeader) % 8 == 0, "Decal overlay pixels must start 8-byte aligned");
}
