#pragma once

#include "CoreMinimal.h"
#include "Fonts/SlateFontInfo.h"

struct FAcUiThemeFaces;
struct FCompositeFont;

/**
 * ADR 0046 P2 typefaces: the theme's `face` group turned into Slate fonts.
 *
 * Faces ship as plain TTFs under Content/Slate/Fonts/Mattekar (staged as UFS by the engine's
 * Slate module rule for $(ProjectDir)/Content/Slate) and are assembled here into one runtime
 * composite font per face, lazily loaded, with the engine default font's fallback typeface
 * for the glyphs a face lacks (IM Fell SC has no arrows). There are no font assets. Roboto
 * is the engine's own default font; a face whose file is missing renders in it.
 */
namespace AcUiThemeFonts
{
	/** Which theme face a text role draws from. */
	enum class ESlot : uint8
	{
		Display,
		Prose,
		Functional,
	};

	/**
	 * The smallest effective size (Slate size x Text Scale) the display face is set at: Slate
	 * size 12 is 16 px at 96 DPI, the ADR's floor at a 1080p reference. A smaller display
	 * request is set in the functional face, untracked.
	 *
	 * Known limit: IM Fell English SC lacks most of Latin Extended-A. Its composite borrows
	 * the engine default font's fallback typeface, which in a packaged build (no last-resort
	 * font) covers the arrows it is there for but not those letters, so they draw as a
	 * missing-glyph box. The display face therefore sets only fixed English strings (window
	 * titles, tabs, the wordmark, shell headings): never localised text, and never a name
	 * or other runtime string (those use the prose or functional face).
	 */
	inline constexpr float DisplayFloor = 12.0f;

	/**
	 * True for a face id this build ships that may fill Slot. Display takes any face; prose
	 * takes any but the small-caps imFellEnglishSc; functional takes only the sans faces
	 * (roboto, firaSans). An unknown or retired id is false, so its theme value is rejected.
	 */
	bool IsFaceAllowed(ESlot Slot, const FString& FaceId);

	/** The ids IsFaceAllowed accepts for Slot, for messages. */
	FString DescribeFacesFor(ESlot Slot);

	/** Where the shipped TTFs are read: <ProjectContentDir>/Slate/Fonts/Mattekar. */
	FString FontDirectory();

	/**
	 * The composite for a face read from Directory, built once per (face, directory) and kept
	 * for the process (Slate's font cache keys on its address). Null for `roboto`, an unknown
	 * id, or a face whose file is missing; the missing file is logged once, by path.
	 */
	TSharedPtr<const FCompositeFont> GetComposite(const FString& FaceId, const FString& Directory);

	/** The face id Faces puts in a slot. */
	const FString& FaceFor(const FAcUiThemeFaces& Faces, ESlot Slot);

	/**
	 * A role's font: pure given its inputs. Size and TextScale multiply as floats; a display
	 * request below DisplayFloor after Text Scale moves to the functional face (with no
	 * letter spacing); the functional
	 * face's sizeScale multiplies in before the 8-point minimum. Weight names a typeface entry
	 * ("Regular", "Medium", "Bold"); a face without it uses its primary entry.
	 */
	FSlateFontInfo MakeFont(const FAcUiThemeFaces& Faces, ESlot Slot, float Size, float TextScale,
		FName Weight, int32 LetterSpacing, const FString& Directory);

	/** MakeFont with the current theme, the player's Text Scale, and the shipped directory. */
	FSlateFontInfo MakeFont(ESlot Slot, float Size, FName Weight, int32 LetterSpacing);

	/**
	 * Build the composite for each face a theme puts in a slot, from the shipped directory,
	 * and log the slots (once per load or reload), so a missing file is reported when the
	 * theme loads rather than when a screen first asks for the face.
	 */
	void PrepareFaces(const FAcUiThemeFaces& Faces, const FString& Source);
}
