#pragma once

#include "AcCore/AcBarberAppearance.h"

#include "AcCore/AcDatContainer.h"
#include "AcCore/AcCharacterGenerationDat.h"
#include "AcCore/AcSpellDat.h"
#include "AcCore/AcUiArt.h"
#include "AcCore/AcUiCanvas.h"
#include "AcCore/AcUiItemIcon.h"
#include "AcCore/AcUiLayoutDat.h"
#include "AcCore/AcUiPanel.h"
#include "AcCore/AcUiStrings.h"
#include "AcOriginalViewDatSource.h"
#include "AcOriginalViewUiAppearance.h"
#include "Containers/Map.h"
#include "Styling/SlateBrush.h"
#include "Templates/Function.h"
#include "Templates/Tuple.h"
#include "Templates/UniquePtr.h"
#include "UObject/GCObject.h"
#include <vector>

class UTexture2D;

namespace AcOriginalView
{
	TSharedRef<const IAcOriginalViewUiAppearance> LoadUiAppearance(const FDatSource& Source);

	class FUiAppearanceCache final
	{
	public:
		TSharedRef<const IAcOriginalViewUiAppearance> Resolve(const FDatSource& Source);

	private:
		FDatSourceTracker DatSource;
		TSharedPtr<const IAcOriginalViewUiAppearance> Appearance;
	};
}

#if WITH_DEV_AUTOMATION_TESTS
bool AcIsRetailWindowTexture(UObject* Resource);
#endif

/** A layout's top-level root element with RootKey, or null when the layout has none. */
const AcCore::FUiLayoutElement* FindRetailWindowRoot(const AcCore::FUiLayoutDat& Layout, uint32 RootKey);
AcCore::FUiItemIconSource ToRetailItemIcon(const FAcOriginalViewItemSlot& Slot, bool bDrawBackdrop = true);

/** The player's UI layouts, images and fonts, read from the DATs on first use and kept. Game thread only. */
class FAcRetailUiLibrary final
{
public:
	/** Opens both UI DATs from the selected source. */
	static TSharedPtr<FAcRetailUiLibrary> Open(const AcOriginalView::FDatSource& Source);

	const AcCore::FUiLayoutDat* FindLayout(uint32 LayoutId);
	const AcCore::FUiSurface* FindImage(uint32 SurfaceId);
	const AcCore::FUiFont* FindFont(uint32 FontId);
	/** The data id an enum-to-id map names for Value in Category; 0 when it names none. */
	uint32 FindEnumId(uint32 Category, uint32 Value);
	/** The image an enum-to-id map names for Value in Category; null when it names none. */
	const AcCore::FUiSurface* FindEnumImage(uint32 Category, uint32 Value);
	/**
	 * A string-table row's text (re/wire/ui-strings.md) by row id and table reference, a string table's data id
	 * or a table enum; empty when it does not resolve.
	 */
	std::u16string FindString(uint32 StringId, uint32 TableReference,
		const std::map<uint32_t, std::u16string>& Values = {});
	uint32 FindSkillIcon(uint32 Skill);
	bool FindSpellComponent(uint32 WeenieClass, FAcRetailSpellComponent& Out);
	bool FindSpellComponentById(uint32 ComponentId, FAcRetailSpellComponent& Out);
	/** A spell of the spell table (0x0E00000E), kept for the library's lifetime; null for an unknown id. */
	const AcCore::FSpellBase* FindSpell(uint32 SpellId);
	/** The weenie class of a school's magic pack (0x27000003); 0 for a school without one. */
	uint32 FindMagicSchoolPack(uint32 School);
	FString FindHeritageAndGender(uint32 Heritage, uint32 Gender);
	/** A slot layout element of the item slot layout (0x21000037), resolved; null when it does not resolve. */
	const AcCore::FUiLayoutElement* FindSlotTemplate(uint32 SlotKey);
	/** The resolved element Key of layout LayoutId (an entry template); null when it does not resolve. */
	const AcCore::FUiLayoutElement* FindTemplate(uint32 LayoutId, uint32 Key);
	/** An item's composed icon (re/wire/ui-items.md), kept for the library's lifetime. */
	const AcCore::FUiSurface* FindItemIcon(const AcCore::FUiItemIconSource& Item);
	AcCore::FUiSurface ComposeDragIcon(const AcCore::FUiItemIconSource& Item);
	/** Callbacks over this library; the library must outlive their use. */
	AcCore::FUiPanelResources MakeResources();
	/** Retail's paper-doll pose for a heritage (gmPaperDollUI; re/wire/ui-paperdoll.md); false when the DATs lack it. */
	bool FindPaperDollPose(int32 Heritage, FAcOriginalViewDollPose& OutPose);
	bool FindBarberArt(uint32 Heritage, uint32 Gender, TArray<uint32>& OutHair, TArray<uint32>& OutEyes,
		uint32& OutSkin, uint32& OutEnvironmentSetup);

private:
	using FItemIconKey = TTuple<uint32, uint32, uint32, uint32, uint32, bool, bool, uint32, uint32, bool>;
	AcCore::FUiItemIconArt MakeItemIconArt();

	/** The component table (0x0E00000F) by component id, each with its weenie class (0x27000002), on first use. */
	void LoadSpellComponents();

	AcCore::FDatContainer Portal;
	AcCore::FDatContainer Language;
	std::vector<uint8_t> PropertyTable;
	// Node-stable entries: a pointer handed out stays valid while later loads add entries.
	TMap<uint32, TUniquePtr<AcCore::FUiLayoutDat>> Layouts;
	TMap<uint32, TUniquePtr<AcCore::FUiSurface>> Images;
	TMap<uint32, TUniquePtr<AcCore::FUiFont>> Fonts;
	TMap<uint32, TUniquePtr<AcCore::FUiEnumIdMap>> EnumMaps;
	TMap<uint32, TUniquePtr<AcCore::FUiStringTable>> StringTables;
	TOptional<TMap<uint32, uint32>> SkillIcons;
	TOptional<TMap<uint32, FAcRetailSpellComponent>> SpellComponents;
	TMap<uint32, uint32> SpellComponentIdsByClass;
	TOptional<std::map<uint32_t, AcCore::FSpellBase>> Spells;
	TOptional<std::map<uint32_t, uint32_t>> MagicSchoolPacks;
	TOptional<AcCore::FCharacterGenerationDat> CharacterGeneration;
	/** Resolved templates by layout (high word) and element key. */
	TMap<uint64, TUniquePtr<AcCore::FUiLayoutElement>> SlotTemplates;
	TMap<FItemIconKey, TUniquePtr<AcCore::FUiSurface>> ItemIcons;
	/** Each pose animation's held frame by animation id; empty when the animation does not decode. */
	TMap<uint32, TArray<FAcOriginalViewDollPose::FPart>> DollFrames;
	TMap<FIntPoint, TOptional<AcCore::FBarberSwatches>> BarberSwatches;
};

/** What a retail window is built from: its resolved root, its layout's display, and its item list art. */
struct FAcRetailWindowSource
{
	AcCore::FUiLayoutElement Root;
	uint32 LayoutWidth = 0;
	uint32 LayoutHeight = 0;
	/** A raster crop in window-local pixels. Unset draws the whole window. */
	TOptional<FIntRect> RasterCrop;
	/** The resolved slot layout element an item list names; null when it does not resolve. */
	TFunction<const AcCore::FUiLayoutElement*(uint32 SlotKey)> FindSlotTemplate;
	/** The resolved element Key of layout LayoutId; null when it does not resolve. */
	TFunction<const AcCore::FUiLayoutElement*(uint32 LayoutId, uint32 Key)> FindTemplate;
	/** An item's composed icon; it stays valid while the window's owner lives. */
	TFunction<const AcCore::FUiSurface*(const AcCore::FUiItemIconSource& Item)> FindItemIcon;
	/** Another window (element RootKey of layout LayoutId) from the same art: a tooltip's template; null for none. */
	TFunction<TSharedPtr<IAcOriginalViewRetailWindow>(uint32 LayoutId, uint32 RootKey)> CreateWindow;
};

/** A retail window rasterized through the core panel into a transient texture shown 1:1. */
class FAcRetailWindow final : public IAcOriginalViewRetailWindow, public FGCObject
{
public:
	/** Owner keeps whatever Source and Resources read alive for the window's lifetime. */
	FAcRetailWindow(FAcRetailWindowSource InSource, AcCore::FUiPanelResources InResources, TSharedPtr<void> InOwner);

	/** False when the root did not place, and the window draws nothing. */
	bool IsBuilt() const { return bBuilt; }
	bool InspectPanel(AcCore::FUiPanelInspection& OutInspection) const override;

	void SetMeterValue(uint32 ElementId, float Value) override;
	void SetText(uint32 ElementId, const FString& Text) override;
	void SetChildText(uint32 ParentId, uint32 ChildId, const FString& Text) override;
	void SetChildTextColors(uint32 ParentId, uint32 ChildId, const TArray<FAcRetailTextColorRange>& Colors) override;
	void SetWrappedText(uint32 ElementId, const FString& Text) override;
	FString ResolveTableText(uint32 TableId, uint32 StringId) const override;
	void SetTableText(uint32 ElementId, uint32 TableId, uint32 StringId) override;
	void SetState(uint32 ElementId, uint32 State) override;
	void SetVisible(uint32 ElementId, bool bVisible) override;
	void SetChildVisible(uint32 ParentId, uint32 ChildId, bool bVisible) override;
	void SetChildState(uint32 ParentId, uint32 ChildId, uint32 State) override;
	void SetChildZLevel(uint32 ParentId, uint32 ChildId, int32 ZLevel) override;
	void SetViewportForeground(TConstArrayView<uint32> TextRoots) override;
	const FSlateBrush* GetViewportForeground() const override;
	void MoveElementTo(uint32 ElementId, const FIntPoint& Position) override;
	void ResizeElement(uint32 ElementId, const FIntPoint& Size) override;
	void AddTemplateChild(uint32 ParentId, uint32 TemplateLayoutId, uint32 TemplateKey, uint32 ElementId,
		const FIntRect& Box) override;
	void SetImage(uint32 ElementId, uint32 SurfaceId, EAcRetailImageColor Mode, uint32 Color) override;
	bool ResizeRoot(const FIntPoint& Size) override;
	bool SetDialogText(const FString& Text) override;
	bool SetTooltipText(uint32 ElementId, const FString& Text) override;
	void SetElementTooltip(uint32 ElementId, const FString& Text) override;
	bool FindPointerTooltip(FAcRetailTooltip& OutTooltip) const override;
	TSharedPtr<IAcOriginalViewRetailWindow> CreateTooltipWindow(uint32 LayoutId, uint32 RootKey) const override;
	void SetItemList(uint32 ListElementId, const TArray<FAcOriginalViewItemSlot>& Slots) override;
	void SetElementItemIcon(uint32 ElementId, const FAcOriginalViewItemSlot& Slot) override;
	void RevealItemListRow(uint32 ListElementId, int32 Index) override;
	bool FindListRowFieldRect(uint32 ListElementId, int32 Index, uint32 FieldId, FIntRect& Out) const override;
	void SetItemListPlaces(uint32 ListElementId, int32 Places) override;
	void SetTextList(uint32 ListElementId, uint32 EntryLayoutId, uint32 EntryKey, const TArray<FString>& Entries,
		int32 Selected) override;
	void SetLayoutList(uint32 ListElementId, uint32 EntryLayoutId, const TArray<FAcRetailListRow>& Rows,
		int32 Selected) override;
	void RegisterTabButton(uint32 ElementId) override;
	void MovePointer(const FIntPoint& Pixel) override;
	void LeavePointer() override;
	uint32 PressPointer(double Now) override;
	bool HasEnabledButtonPress() const override;
	uint32 ReleasePointer() override;
	void UpdatePointer(double Now) override;
	bool WheelPointer(int32 Notches) override;
	bool TakesPointerAt(const FIntPoint& Pixel) const override;
	void SetHighlighted(uint32 ElementId, bool bHighlighted) override;
	void SetGhosted(uint32 ElementId, bool bGhosted) override;
	void SetChildGhosted(uint32 ParentId, uint32 ChildId, bool bGhosted) override;
	void SetSliderPosition(uint32 ElementId, float Position) override;
	void SetItemSlotDragState(uint32 ListElementId, int32 Index, uint32 State) override;
	void SetItemSlotGhosted(uint32 ListElementId, int32 Index, bool bGhosted) override;
	bool FindItemSlotAt(const FIntPoint& Pixel, uint32& OutListId, int32& OutIndex) const override;
	bool FindElementRect(uint32 ElementId, FIntRect& OutRect) const override;
	TArray<FAcRetailWindowBar> GetWindowBars() const override;
	FAcRetailWindowLimits GetWindowLimits() const override;
	void SetWindowLocked(bool bLocked) override;
	bool AppendLogLine(uint32 ElementId, const TArray<FAcOriginalViewTextRun>& Runs, bool& bOutPinned) override;
	void SetLogFont(uint32 ElementId, uint32 FontId) override;
	void ClearLog(uint32 ElementId) override;
	void RebuildLogPreservingSelection(uint32 ElementId, TFunctionRef<void()> Rebuild) override;
	bool SelectLogAt(uint32 ElementId, const FIntPoint& Pixel, bool bExtend) override;
	void ClearLogSelection(uint32 ElementId) override;
	FString GetLogSelectionText(uint32 ElementId) const override;
	FAcOriginalViewTextTag FindLogTagAt(uint32 ElementId, const FIntPoint& Pixel) const override;
	void ScrollLogToEnd(uint32 ElementId) override;
	TOptional<int32> GetUnpinnedLogScroll(uint32 ElementId) const override;
	void ScrollLogToOffset(uint32 ElementId, int32 Offset) override;
	void SetTextDocument(uint32 ElementId, const TArray<FString>& Lines) override;
	void SetTextCaret(uint32 ElementId, TOptional<int32> CaretIndex) override;
	TOptional<int32> FindWrappedTextCaretAt(uint32 ElementId, const FIntPoint& Pixel) const override;
	TOptional<int32> MoveWrappedTextCaret(uint32 ElementId, int32 CaretIndex, int32 Lines) const override;
	void SetRadarView(uint32 ElementId, const FAcOriginalViewRadarView& View) override;
	bool FindRadarContactAt(const FIntPoint& Pixel, int32& OutIndex) const override;
	void SetReplacedElement(uint32 ElementId, const IAcOriginalViewRetailWindow* Over) override
	{
		const AcCore::FUiCanvas* Drawn = Over ? Over->GetCoverage() : nullptr;
		const uint32 Count = Drawn ? Over->GetDrawCount() : 0;
		if (ElementId != ReplacedElementId || Over != ReplacedBy || Count != ReplacedDrawCount)
		{
			// A copy: the other window's drawing is used at this window's next redraw, whenever that comes.
			ReplacedCoverage = Drawn ? *Drawn : AcCore::FUiCanvas{};
			ReplacedElementId = ElementId;
			ReplacedBy = Over;
			ReplacedDrawCount = Count;
			bDirty = true;
		}
	}
	const FSlateBrush& GetBrush() override;
	const AcCore::FUiCanvas* GetCoverage() const override { return bBuilt ? &Coverage : nullptr; }
	uint32 GetDrawCount() const override { return DrawCount; }

	void AddReferencedObjects(FReferenceCollector& Collector) override;
	FString GetReferencerName() const override { return TEXT("FAcRetailWindow"); }

	/** The pixels behind the brush after the last redraw, for tests: A8R8G8B8 rows. */
	const AcCore::FUiCanvas& GetCanvas() const { return Canvas; }
	UTexture2D* GetTexture() const override { return Texture; }

private:
	/** Builds the panel afresh and replays every edit; item lists fill only a new panel. */
	void Rebuild();
	void ApplyItemList(uint32 ListElementId, const TArray<FAcOriginalViewItemSlot>& Slots);
	void ApplyElementItemIcon(uint32 ElementId, const FAcOriginalViewItemSlot& Slot);
	void Redraw();

	FAcRetailWindowSource Source;
	AcCore::FUiPanel Panel;
	AcCore::FUiPanelResources Resources;
	TSharedPtr<void> Owner;
	/** Each list's scroll offset: restored over a rebuild, and compared to see whether a repeat moved one. */
	TMap<uint32, int32> ReadScrolls() const;

	// Every edit, replayed in this order on a rebuild: template children, states, visibility, toggles, meters, texts,
	// lists, each list's scroll, slot marks, then the pointer's place (a press in progress does not survive).
	TMap<uint32, uint32> States;
	TMap<uint32, bool> Visibility;
	TMap<uint32, FIntPoint> Positions;
	TMap<uint32, FIntPoint> Sizes;
	/** The children created from templates (AddTemplateChild), created again in this order before the other edits. */
	struct FTemplateChild
	{
		uint32 ParentId = 0;
		uint32 TemplateLayoutId = 0;
		uint32 TemplateKey = 0;
		uint32 ElementId = 0;
		FIntRect Box;
	};
	TArray<FTemplateChild> TemplateChildren;
	bool ApplyTemplateChild(const FTemplateChild& Child);
	struct FImageOverride
	{
		uint32 SurfaceId = 0;
		EAcRetailImageColor Mode = EAcRetailImageColor::Original;
		uint32 Color = 0;
		TUniquePtr<AcCore::FUiSurface> Surface;
	};
	TMap<uint32, FImageOverride> ImageOverrides;
	TMap<uint32, FAcOriginalViewItemSlot> ElementItemIcons;
	TMap<uint32, bool> Highlights;
	TMap<uint32, bool> Ghosted;
	/** Each compound child's ghosting by (parent, child), both ways: a button can rest ghosted by its default state. */
	TMap<TPair<uint32, uint32>, bool> GhostedChildren;
	TMap<TPair<uint32, uint32>, bool> VisibleChildren;
	TMap<TPair<uint32, uint32>, uint32> ChildStates;
	TMap<TPair<uint32, uint32>, int32> ChildZLevels;
	TMap<uint32, float> Meters;
	TMap<uint32, FString> Texts;
	TMap<uint32, FString> ElementTooltips;
	TMap<TPair<uint32, uint32>, FString> ChildTexts;
	TMap<TPair<uint32, uint32>, TArray<FAcRetailTextColorRange>> ChildTextColors;
	TMap<uint32, FString> WrappedTexts;
	TMap<uint32, TArray<FAcOriginalViewItemSlot>> Lists;
	TMap<uint32, int32> ListPlaces;
	struct FTextList
	{
		uint32 LayoutId = 0;
		uint32 EntryKey = 0;
		TArray<FString> Texts;
		int32 Selected = INDEX_NONE;
		bool operator==(const FTextList& Other) const
		{
			return LayoutId == Other.LayoutId && EntryKey == Other.EntryKey && Texts == Other.Texts && Selected == Other.Selected;
		}
	};
	TMap<uint32, FTextList> TextLists;
	void ApplyTextList(uint32 ListElementId, const FTextList& List);
	struct FLayoutList
	{
		uint32 LayoutId = 0;
		TArray<FAcRetailListRow> Rows;
		int32 Selected = INDEX_NONE;
		bool operator==(const FLayoutList&) const = default;
	};
	TMap<uint32, FLayoutList> LayoutLists;
	void ApplyLayoutList(uint32 ListElementId, const FLayoutList& List);
	bool UpdateLayoutListFields(uint32 ListElementId, const FLayoutList& Previous, const FLayoutList& Updated);
	bool ApplyListRowControl(uint32 ListElementId, int32 RowIndex, const FAcRetailListField& Field);
	static void ApplyListFields(AcCore::FUiLayoutElement& Element, const TArray<FAcRetailListField>& Fields);
	static std::u16string ToCodeUnits(const FString& Text);
	static std::vector<AcCore::FUiTextRun> ToTextRuns(const TArray<FAcOriginalViewTextRun>& Runs);
	TMap<TPair<uint32, int32>, uint32> DragStates;
	TMap<TPair<uint32, int32>, bool> Ghosts;
	// Each log's lines (the newest MaxReplayedLogLines) and each editable element's caret.
	TMap<uint32, TArray<TArray<FAcOriginalViewTextRun>>> Logs;
	TMap<uint32, uint32> LogFonts;
	TMap<uint32, int32> Carets;
	TMap<uint32, FAcOriginalViewRadarView> Radars;
	TMap<uint32, float> Sliders;
	TOptional<FIntPoint> Pointer;
	/** The size the window was resized to (ResizeRoot), replayed first on a rebuild; unset keeps the layout's. */
	TOptional<FIntPoint> RootSize;
	/** The UI lock it shows (SetWindowLocked), replayed after the size; unset keeps the layout's own (unlocked). */
	TOptional<bool> bWindowLocked;
	/** A dialog's text, laid out last on a rebuild (it sizes the box). */
	TOptional<FString> DialogText;
	AcCore::FUiCanvas Canvas;
	/** Where Canvas's drawing replaces what lies under it (FUiPanel::Draw's OutCovered). */
	AcCore::FUiCanvas Coverage;
	TObjectPtr<UTexture2D> Texture = nullptr;
	FSlateBrush Brush;
	TArray<uint32> ViewportTextRoots;
	/** The element another window draws in (SetReplacedElement; zero for none), that window and its drawing. */
	uint32 ReplacedElementId = 0;
	const IAcOriginalViewRetailWindow* ReplacedBy = nullptr;
	uint32 ReplacedDrawCount = 0;
	AcCore::FUiCanvas ReplacedCoverage;
	/** How many times Redraw has drawn the canvas. */
	uint32 DrawCount = 0;
	TObjectPtr<UTexture2D> ViewportForegroundTexture = nullptr;
	FSlateBrush ViewportForegroundBrush;
	bool bBuilt = false;
	bool bDirty = true;
};

TSharedPtr<IAcOriginalViewRetailWindow> AcCreateSmartBoxFrame(const TSharedRef<FAcRetailUiLibrary>& Library,
	const FIntPoint& Size, const FIntRect& VisiblePixels);

namespace AcCore
{
	struct FUiGameplayWindow;
}

/** A gameplay window's layout box for the screen. The 3D view (the SmartBox) fills the screen even past its DAT maximum. */
FIntRect AcFindGameplayWindowBox(const AcCore::FUiGameplayWindow& Window, const FIntPoint& ScreenPixels);
