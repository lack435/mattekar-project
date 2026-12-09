#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Fonts/SlateFontInfo.h"
#include "HAL/Platform.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Math/Color.h"
#include "Math/Quat.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

#include "AcOriginalViewRetailWindow.h"
#include "AcOriginalViewTextRun.h"
#include "AcOriginalViewWindowPlacement.h"

struct FAcUiInventoryItem;
struct FAcUiItemArt;
struct FSlateBrush;
class UTexture2D;

namespace AcCore
{
	struct FSpellBase;
	struct FUiLayoutDat;
	struct FUiSurface;
}

enum class EAcOriginalViewItemArtUse : uint8
{
	Slot,
	Drag,
};

/**
 * Retail's paper-doll figure for one heritage (re/wire/ui-paperdoll.md), in AC meters and AC frame rotations
 * (+X right, +Y forward, +Z up): the pose animation's frame each setup part holds, before the figure's scale and
 * heading, and where the doll's camera stands.
 */
struct FAcOriginalViewDollPose
{
	struct FPart
	{
		FVector Origin{FVector::ZeroVector};
		FQuat Rotation{FQuat::Identity};
	};
	TArray<FPart> Parts;
	FVector Camera{FVector::ZeroVector};
};

struct FAcRetailSpellComponent
{
	uint32 Id = 0;
	uint32 Category = 0;
	uint32 Icon = 0;
	FString Name;
	/** The component's item (SpellComponentTable::SCIDtoWCID); 0 for none. */
	uint32 WeenieClass = 0;
};

/** Presentation supplied to the DAT layout preview. The native widgets still own text and input. */
class ACBRIDGE_API IAcOriginalViewUiAppearance
{
public:
	virtual ~IAcOriginalViewUiAppearance() = default;

	virtual FAcUiItemArt ResolveItemArt(const FAcUiInventoryItem& Item, EAcOriginalViewItemArtUse Use) const = 0;
	virtual UTexture2D* CreateRetailDragIcon(const FAcOriginalViewItemSlot& Slot) const { return nullptr; }
	virtual bool FindRetailSpellComponent(uint32 WeenieClass, FAcRetailSpellComponent& Out) const { return false; }
	/** A component by its id in the installed component table (a formula's entry). */
	virtual bool FindRetailSpellComponentById(uint32 ComponentId, FAcRetailSpellComponent& Out) const { return false; }
	/** A spell of the installed spell table, valid while this appearance lives; null for an unknown id. */
	virtual const AcCore::FSpellBase* FindRetailSpell(uint32 SpellId) const { return nullptr; }
	/** The weenie class of a magic school's pack (a focus), or zero for a school without one. */
	virtual uint32 FindRetailMagicSchoolPack(uint32 School) const { return 0; }
	/** The glyph source for a named content label, using its native text size and effects as defaults. */
	virtual FSlateFontInfo ResolveFont(FName Element, const FSlateFontInfo& StockFont) const = 0;
	/** The installed bitmap font for a FONT enum, or zero if its record is unavailable. */
	virtual uint32 FindRetailFontId(uint32 FontEnum) const { return 0; }
	/** The decoded descriptor, valid while this appearance lives. */
	virtual const AcCore::FUiLayoutDat* FindRetailLayout(uint32 LayoutId) const { return nullptr; }
	virtual const AcCore::FUiSurface* FindRetailEnumImage(uint32 Category, uint32 Value) const { return nullptr; }
	/**
	 * The retail drawing of the window whose root element has RootKey in the layout, or null when this
	 * appearance keeps the native look.
	 */
	virtual TSharedPtr<IAcOriginalViewRetailWindow> CreateRetailWindow(uint32 LayoutId, uint32 RootKey) const;
	/** One tab of a retail page, with the common controls and only the displayed tab's content instantiated. */
	virtual TSharedPtr<IAcOriginalViewRetailWindow> CreateRetailWindowTab(uint32 LayoutId, uint32 RootKey,
		TConstArrayView<uint32> HiddenTabContents) const { return nullptr; }
	/**
	 * The frame of such a window (it and its own children, without what they hold): for a window whose pages their owners
	 * draw, as the panels window's. Null when this appearance keeps the native look.
	 */
	virtual TSharedPtr<IAcOriginalViewRetailWindow> CreateRetailWindowFrame(uint32 LayoutId, uint32 RootKey) const;
	/** The SmartBox resize-bar art, rasterized in the visible part of its box. */
	virtual TSharedPtr<IAcOriginalViewRetailWindow> CreateSmartBoxFrame(const FIntPoint& Size,
		const FIntRect& VisiblePixels) const { return nullptr; }
	/** Expands a game text row with its localized variables from the installed language DAT. */
	virtual FString FormatRetailText(uint32 Table, const char* Row, const TMap<uint32, FString>& Values) const { return {}; }
	virtual FString FormatRetailText(uint32 Table, uint32 Row, const TMap<uint32, FString>& Values) const { return {}; }
	/** The icon field in the installed skill table, or zero without a matching entry. */
	virtual uint32 FindRetailSkillIcon(uint32 Skill) const { return 0; }
	virtual uint32 FindRetailAttributeIcon(uint32 Attribute, bool bVital) const { return 0; }
	virtual FString FindRetailHeritageAndGender(uint32 Heritage, uint32 Gender) const { return {}; }
	virtual FString FindRetailRankTitle(uint32 Rank, uint32 Heritage, uint32 Gender) const { return {}; }
	/** Retail's paper-doll pose for a heritage (quality 0xBC); false when this appearance draws no retail doll. */
	virtual bool FindPaperDollPose(int32 Heritage, FAcOriginalViewDollPose& OutPose) const { return false; }
	/** The body region at a pixel relative to the figure's hit button, or zero over blank space. */
	virtual uint32 FindPaperDollRegion(const FIntPoint& Pixel) const { return 0; }
	/** The authored drop mark on its own surface, to draw above the figure. */
	virtual TSharedPtr<IAcOriginalViewRetailWindow> CreatePaperDollDragMark() const { return nullptr; }
	/** The barber's preview room and swatches from the installed character generation data and palettes. */
	virtual bool FindBarberArt(uint32 Heritage, uint32 Gender, TArray<uint32>& OutHair, TArray<uint32>& OutEyes,
		uint32& OutSkin, uint32& OutEnvironmentSetup) const { return false; }
	/**
	 * Retail's in-game windows placed by the gameplay layout for a screen in pixels, in its drawing order (bottom first);
	 * empty when the DATs lack it.
	 */
	virtual TArray<FAcOriginalViewWindowPlacement> FindGameplayWindows(const FIntPoint& ScreenPixels) const { return {}; }

	static TSharedRef<const IAcOriginalViewUiAppearance> GetDefault();
	/** The appearance that draws with the player's own DAT art, or the default when the DATs do not load. */
	static TSharedRef<const IAcOriginalViewUiAppearance> GetRetail();
};
