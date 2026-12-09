#pragma once

// The file-local widget helpers shared across the split UAcPreWorldScreen translation units.
// UAcPreWorldScreen is declared once in the public header and implemented across several .cpp files
// (the screen core, the focus/navigation surface, the character-creation surface, the layout
// construction surface, and the input surface); these helpers are used by more than one of those
// TUs, so they live here in namespace AcPreWorldScreenPrivate rather than as a file-local static
// duplicated per TU. The module uses unity builds, so callers qualify them explicitly instead of a
// file-scope using-directive. MakeShellButton and MakeBrandDoubleRule are here because the brightness
// calibration layer (AcBrightnessCalibrationLayer.cpp) builds with them too; the layout TU's other button
// helpers (MakeShellGlyphButton, MakePageTab) and the AcTextStyle role aliases stay file-local.

#include "CoreMinimal.h"

class UTextBlock;
class UWidgetTree;
class UWidget;
class UImage;
class UTexture2D;
class UAcPreWorldArtSubsystem;
class UAcUiButton;
class UHorizontalBox;
class UVerticalBox;
enum class EAcUiButtonRole : uint8;
struct FAcPreWorldArtAsset;

namespace AcPreWorldScreenPrivate
{
	UTextBlock* AddBuildStamp(UWidgetTree& Tree, UHorizontalBox& Header, FName Name);
	UTextBlock* MakePreWorldText(UWidgetTree* Tree, FName Name, const FText& Text, int32 Size);
	void SetPreWorldAccessibleText(UWidget* Widget, const FText& Text);

	/** Load an imported pre-world texture, or null when the art is not installed. */
	UTexture2D* LoadArtTexture(UAcPreWorldArtSubsystem* Art, const FAcPreWorldArtAsset& Asset);
	/** Point an image at a texture and report whether it has one to show. */
	bool ApplyArtTexture(UImage* Image, UAcPreWorldArtSubsystem* Art, const FAcPreWorldArtAsset& Asset);

	/**
	 * A pre-world action on the kit: a shell-focusable UAcUiButton (Enter and Space press it, and it draws
	 * the shell focus edge), its label shrinking to fit as every kit label does. The order is load-bearing:
	 * focusability is build time only, so it is set before anything builds the widget, and nothing here
	 * calls SetPreWorldAccessibleText (it builds the widget; the kit button reads as its label).
	 */
	UAcUiButton* MakeShellButton(UWidgetTree& Tree, FName Name, const FText& Label, EAcUiButtonRole Role);
	/** The Codex block's gilt double rule (the window frame's): two 1 px horn lines 3 px apart, the lower fainter. */
	UVerticalBox* MakeBrandDoubleRule(UWidgetTree& Tree, FName Name);
}
