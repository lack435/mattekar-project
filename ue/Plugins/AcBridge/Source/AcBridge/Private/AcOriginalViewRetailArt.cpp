#include "AcOriginalViewRetailArt.h"

#include "AcBridgeLog.h"
#include "AcCore/AcCharacterGenerationDat.h"
#include "AcCore/AcDatAnimation.h"
#include "AcCore/AcUiDialog.h"
#include "AcCore/AcUiLayoutState.h"
#include "AcInventoryRetailLayout.h"
#include "AcNativeAllegianceTitles.h"
#include "AcPaperDollPortrait.h"
#include "Algo/Compare.h"
#include "Engine/Texture2D.h"
#include "HAL/PlatformTime.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Kit/AcUiItemSlot.h"
#include "TextureResource.h"
#include <algorithm>
#include <memory>
#include <string>

static constexpr uint32 GAcUiMasterPropertyId = 0x39000001u;
static constexpr uint32 GAcUiMasterEnumMapId = 0x25000000u;
static constexpr uint32 GAcUiStringTableCategory = 4;
static constexpr uint32 GAcUiFontCategory = 9;
static constexpr uint32 GAcUiStringTableIdHighByte = 0x23;
// Retail's item slot layout (DBObj::GetByEnum(0x10000038, 5)), and an item list's property naming its slot.
static constexpr uint32 GAcUiItemSlotLayoutId = 0x21000037u;
static constexpr uint32 GAcUiItemSlotProperty = 0x1000000Eu;

static const AcCore::FUiLayoutElement* FindRetailElement(const std::vector<AcCore::FUiLayoutElement>& Elements,
	uint32 Key)
{
	for (const AcCore::FUiLayoutElement& Element : Elements)
	{
		if (Element.Key == Key)
		{
			return &Element;
		}
		if (const AcCore::FUiLayoutElement* Found = FindRetailElement(Element.Children, Key))
		{
			return Found;
		}
	}
	return nullptr;
}

static const AcCore::FUiLayoutElement* FindRetailElementById(const AcCore::FUiLayoutElement& Element, uint32 Id)
{
	if (Element.Id == Id)
	{
		return &Element;
	}
	for (const AcCore::FUiLayoutElement& Child : Element.Children)
	{
		if (const AcCore::FUiLayoutElement* Found = FindRetailElementById(Child, Id))
		{
			return Found;
		}
	}
	return nullptr;
}

TSharedPtr<FAcRetailUiLibrary> FAcRetailUiLibrary::Open(const AcOriginalView::FDatSource& Source)
{
	if (Source.Directory.IsEmpty())
	{
		return nullptr;
	}
	TSharedPtr<FAcRetailUiLibrary> Library = MakeShared<FAcRetailUiLibrary>();
	if (!Source.Open(Library->Portal, TEXT("client_portal.dat")) ||
		!Source.Open(Library->Language, TEXT("client_local_English.dat"))
		|| !Library->Portal.ReadBytes(GAcUiMasterPropertyId, Library->PropertyTable))
	{
		UE_LOG(LogAcBridge, Warning, TEXT("Original View retail UI art unavailable: the DATs in %s did not open."), *Source.Directory);
		return nullptr;
	}
	return Library;
}

const AcCore::FUiLayoutDat* FAcRetailUiLibrary::FindLayout(uint32 LayoutId)
{
	if (const TUniquePtr<AcCore::FUiLayoutDat>* Found = Layouts.Find(LayoutId))
	{
		return Found->Get();
	}
	TUniquePtr<AcCore::FUiLayoutDat> Layout = MakeUnique<AcCore::FUiLayoutDat>();
	std::vector<uint8_t> Bytes;
	if (!Language.ReadBytes(LayoutId, Bytes) || !AcCore::DecodeUiLayoutDat(Bytes.data(), Bytes.size(),
		PropertyTable.data(), PropertyTable.size(), *Layout) || Layout->Id != LayoutId)
	{
		Layout.Reset();
	}
	return Layouts.Add(LayoutId, MoveTemp(Layout)).Get();
}

static bool DecodeRetailJpeg(AcCore::FUiSurface& Surface)
{
	FImage Image;
	if (!FImageUtils::DecompressImage(Surface.Jpeg.data(), static_cast<int64>(Surface.Jpeg.size()), Image) ||
		Image.Format != ERawImageFormat::BGRA8 || Image.SizeX <= 0 || Image.SizeY <= 0)
	{
		return false;
	}
	Surface.Width = static_cast<uint32>(Image.SizeX);
	Surface.Height = static_cast<uint32>(Image.SizeY);
	Surface.Kind = AcCore::EUiSurfaceKind::Pixels;
	Surface.Pixels.resize(static_cast<size_t>(Image.SizeX) * Image.SizeY);
	FMemory::Memcpy(Surface.Pixels.data(), Image.RawData.GetData(), Image.RawData.Num());
	Surface.Jpeg = {};
	return true;
}

const AcCore::FUiSurface* FAcRetailUiLibrary::FindImage(uint32 SurfaceId)
{
	if (const TUniquePtr<AcCore::FUiSurface>* Found = Images.Find(SurfaceId))
	{
		return Found->Get();
	}
	TUniquePtr<AcCore::FUiSurface> Surface = MakeUnique<AcCore::FUiSurface>();
	std::vector<uint8_t> Bytes;
	if (!Portal.ReadBytes(SurfaceId, Bytes) || !AcCore::DecodeUiSurface(Bytes.data(), Bytes.size(), *Surface)
		|| (Surface->Kind == AcCore::EUiSurfaceKind::Jpeg && !DecodeRetailJpeg(*Surface)))
	{
		Surface.Reset();
	}
	return Images.Add(SurfaceId, MoveTemp(Surface)).Get();
}

const AcCore::FUiFont* FAcRetailUiLibrary::FindFont(uint32 FontId)
{
	if (const TUniquePtr<AcCore::FUiFont>* Found = Fonts.Find(FontId))
	{
		return Found->Get();
	}
	TUniquePtr<AcCore::FUiFont> Font = MakeUnique<AcCore::FUiFont>();
	std::vector<uint8_t> Bytes;
	if (!Portal.ReadBytes(FontId, Bytes) || !AcCore::DecodeUiFont(Bytes.data(), Bytes.size(), *Font))
	{
		Font.Reset();
	}
	return Fonts.Add(FontId, MoveTemp(Font)).Get();
}

uint32 FAcRetailUiLibrary::FindEnumId(uint32 Category, uint32 Value)
{
	const auto LoadMap = [this](uint32 MapId, uint32 Key) -> const AcCore::FUiEnumIdMap*
	{
		if (const TUniquePtr<AcCore::FUiEnumIdMap>* Found = EnumMaps.Find(Key))
		{
			return Found->Get();
		}
		TUniquePtr<AcCore::FUiEnumIdMap> Map = MakeUnique<AcCore::FUiEnumIdMap>();
		std::vector<uint8_t> Bytes;
		if (!MapId || !Portal.ReadBytes(MapId, Bytes) || !AcCore::FUiEnumIdMap::Decode(Bytes.data(), Bytes.size(), *Map))
		{
			Map.Reset();
		}
		return EnumMaps.Add(Key, MoveTemp(Map)).Get();
	};
	// The master map (keyed 0 here: no category is 0) names each category's map.
	const AcCore::FUiEnumIdMap* Master = LoadMap(GAcUiMasterEnumMapId, 0);
	const AcCore::FUiEnumIdMap* Map = Master ? LoadMap(Master->FindId(Category), Category) : nullptr;
	return Map ? Map->FindId(Value) : 0;
}

bool FAcRetailUiLibrary::FindBarberArt(uint32 Heritage, uint32 Gender, TArray<uint32>& OutHair,
	TArray<uint32>& OutEyes, uint32& OutSkin, uint32& OutEnvironmentSetup)
{
	const FIntPoint Key(static_cast<int32>(Heritage), static_cast<int32>(Gender));
	if (!BarberSwatches.Contains(Key))
	{
		AcCore::FBarberCatalog Catalog;
		TOptional<AcCore::FBarberSwatches>& Entry = BarberSwatches.Add(Key);
		if (Catalog.Load(Portal, Heritage, Gender))
		{
			Entry = Catalog.ReadSwatches(Portal);
		}
	}
	const TOptional<AcCore::FBarberSwatches>& Entry = BarberSwatches.FindChecked(Key);
	if (!Entry)
	{
		return false;
	}
	OutHair = TArray<uint32>(Entry->Hair.data(), static_cast<int32>(Entry->Hair.size()));
	OutEyes = TArray<uint32>(Entry->Eyes.data(), static_cast<int32>(Entry->Eyes.size()));
	OutSkin = Entry->Skin;
	OutEnvironmentSetup = Entry->EnvironmentSetupId;
	return true;
}

bool FAcRetailUiLibrary::FindPaperDollPose(int32 Heritage, FAcOriginalViewDollPose& OutPose)
{
	// gmPaperDollUI's pose animation and camera by heritage (UpdateForRace; re/wire/ui-paperdoll.md).
	constexpr uint32 IdCategory = 7;
	const uint32 PoseEnum = Heritage == 12 ? 0x10000011u : Heritage == 13 ? 0x10000013u : 0x10000005u;
	switch (Heritage)
	{
	case 6:
	case 7:
		OutPose.Camera = FVector(0.12, -3.0, 0.88);
		break;
	case 8:
		OutPose.Camera = FVector(0.12, -3.4, 1.0);
		break;
	case 9:
	case 12:
	case 13:
		OutPose.Camera = FVector(0.12, -3.4, 0.88);
		break;
	default:
		OutPose.Camera = FVector(0.12, -2.4, 0.88);
		break;
	}
	const uint32 AnimationId = FindEnumId(IdCategory, PoseEnum);
	TArray<FAcOriginalViewDollPose::FPart>* Parts = DollFrames.Find(AnimationId);
	if (!Parts)
	{
		Parts = &DollFrames.Add(AnimationId);
		std::vector<uint8_t> Bytes;
		AcCore::FDatAnimation Animation;
		if (AnimationId && Portal.ReadBytes(AnimationId, Bytes) &&
			AcCore::DecodeDatAnimation(Bytes.data(), Bytes.size(), Animation) && !Animation.Frames.empty())
		{
			// The doll holds frame 1 (set_sequence_animation's low frame), the last when there is no second.
			const AcCore::FDatAnimationFrame& Held = Animation.Frames[FMath::Min<size_t>(1, Animation.Frames.size() - 1)];
			for (const AcCore::FDatFrame& Frame : Held.Parts)
			{
				Parts->Add({FVector(Frame.Origin.X, Frame.Origin.Y, Frame.Origin.Z),
					FQuat(Frame.X, Frame.Y, Frame.Z, Frame.W).GetNormalized()});
			}
		}
	}
	OutPose.Parts = *Parts;
	return !Parts->IsEmpty();
}

const AcCore::FUiSurface* FAcRetailUiLibrary::FindEnumImage(uint32 Category, uint32 Value)
{
	const uint32 SurfaceId = FindEnumId(Category, Value);
	const AcCore::FUiSurface* Surface = SurfaceId ? FindImage(SurfaceId) : nullptr;
	return Surface && Surface->Kind == AcCore::EUiSurfaceKind::Pixels ? Surface : nullptr;
}

std::u16string FAcRetailUiLibrary::FindString(uint32 StringId, uint32 TableReference,
	const std::map<uint32_t, std::u16string>& Values)
{
	// A layout names the table by data id; code names it by enum, in the string-table category.
	const uint32 TableId = (TableReference >> 24) == GAcUiStringTableIdHighByte ? TableReference
		: FindEnumId(GAcUiStringTableCategory, TableReference);
	if (!TableId)
	{
		return std::u16string();
	}
	const TUniquePtr<AcCore::FUiStringTable>* Found = StringTables.Find(TableId);
	if (!Found)
	{
		TUniquePtr<AcCore::FUiStringTable> Table = MakeUnique<AcCore::FUiStringTable>();
		std::vector<uint8_t> Bytes;
		if (!Language.ReadBytes(TableId, Bytes) || !AcCore::FUiStringTable::Decode(Bytes.data(), Bytes.size(), *Table))
		{
			Table.Reset();
		}
		Found = &StringTables.Add(TableId, MoveTemp(Table));
	}
	const AcCore::FUiStringRow* Row = *Found ? (*Found)->FindRow(StringId) : nullptr;
	return Row ? AcCore::RenderUiString(*Row, Values) : std::u16string();
}

const AcCore::FUiLayoutElement* FAcRetailUiLibrary::FindSlotTemplate(uint32 SlotKey)
{
	return FindTemplate(GAcUiItemSlotLayoutId, SlotKey);
}

const AcCore::FUiLayoutElement* FAcRetailUiLibrary::FindTemplate(uint32 LayoutId, uint32 Key)
{
	const uint64 CacheKey = (static_cast<uint64>(LayoutId) << 32) | Key;
	if (const TUniquePtr<AcCore::FUiLayoutElement>* Found = SlotTemplates.Find(CacheKey))
	{
		return Found->Get();
	}
	TUniquePtr<AcCore::FUiLayoutElement> Resolved = MakeUnique<AcCore::FUiLayoutElement>();
	const AcCore::FUiLayoutDat* Layout = FindLayout(LayoutId);
	const AcCore::FUiLayoutElement* Element = Layout ? FindRetailElement(Layout->Elements, Key) : nullptr;
	const AcCore::FUiLayoutLookup Lookup = [this](uint32_t Id) { return FindLayout(Id); };
	if (!Element || !AcCore::ResolveUiLayoutTree(*Element, Lookup, *Resolved))
	{
		Resolved.Reset();
	}
	return SlotTemplates.Add(CacheKey, MoveTemp(Resolved)).Get();
}

const AcCore::FUiSurface* FAcRetailUiLibrary::FindItemIcon(const AcCore::FUiItemIconSource& Item)
{
	const FItemIconKey Key(Item.Icon, Item.Underlay, Item.Overlay, Item.ItemType, Item.Effects, Item.bIsPlayer, Item.bSpell,
		Item.SpellPowerLevel, Item.SpellBitfield, Item.bDrawBackdrop);
	if (const TUniquePtr<AcCore::FUiSurface>* Found = ItemIcons.Find(Key))
	{
		return Found->Get();
	}
	return ItemIcons.Add(Key, MakeUnique<AcCore::FUiSurface>(AcCore::ComposeUiItemIcon(Item, MakeItemIconArt()))).Get();
}

AcCore::FUiSurface FAcRetailUiLibrary::ComposeDragIcon(const AcCore::FUiItemIconSource& Item)
{
	return AcCore::ComposeUiDragIcon(Item, MakeItemIconArt());
}

AcCore::FUiItemIconArt FAcRetailUiLibrary::MakeItemIconArt()
{
	AcCore::FUiItemIconArt Art;
	Art.FindImage = [this](uint32_t SurfaceId) -> const AcCore::FUiSurface*
	{
		const AcCore::FUiSurface* Surface = FindImage(SurfaceId);
		return Surface && Surface->Kind == AcCore::EUiSurfaceKind::Pixels ? Surface : nullptr;
	};
	Art.FindEnumImage = [this](uint32_t Category, uint32_t Value) { return FindEnumImage(Category, Value); };
	return Art;
}

AcCore::FUiPanelResources FAcRetailUiLibrary::MakeResources()
{
	AcCore::FUiPanelResources Resources;
	Resources.FindImage = [this](uint32_t SurfaceId)
	{
		const AcCore::FUiSurface* Surface = FindImage(SurfaceId);
		return Surface && Surface->Kind == AcCore::EUiSurfaceKind::Pixels ? Surface : nullptr;
	};
	Resources.FindFont = [this](uint32_t FontId) { return FindFont(FontId); };
	Resources.FindString = [this](uint32_t StringId, uint32_t TableReference) { return FindString(StringId, TableReference); };
	Resources.FindAtlases = [this](const AcCore::FUiFont& Font)
	{
		const AcCore::FUiFontMetrics& Metrics = Font.GetMetrics();
		return AcCore::FUiFontAtlases{Metrics.ForegroundSurface ? FindImage(Metrics.ForegroundSurface) : nullptr,
			Metrics.BackgroundSurface ? FindImage(Metrics.BackgroundSurface) : nullptr};
	};
	return Resources;
}

const AcCore::FUiLayoutElement* FindRetailWindowRoot(const AcCore::FUiLayoutDat& Layout, uint32 RootKey)
{
	for (const AcCore::FUiLayoutElement& Root : Layout.Elements)
	{
		if (Root.Key == RootKey)
		{
			return &Root;
		}
	}
	return nullptr;
}

FAcRetailWindow::FAcRetailWindow(FAcRetailWindowSource InSource, AcCore::FUiPanelResources InResources,
	TSharedPtr<void> InOwner)
	: Source(MoveTemp(InSource))
	, Resources(MoveTemp(InResources))
	, Owner(MoveTemp(InOwner))
{
	Brush.DrawAs = ESlateBrushDrawType::Image;
	Brush.Tiling = ESlateBrushTileType::NoTile;
	Rebuild();
}

std::u16string FAcRetailWindow::ToCodeUnits(const FString& Text)
{
	std::u16string CodeUnits;
	CodeUnits.reserve(Text.Len());
	for (const TCHAR Character : Text)
	{
		CodeUnits.push_back(static_cast<char16_t>(Character));
	}
	return CodeUnits;
}

static std::vector<AcCore::FUiTextColorRange> ToTextColors(const TArray<FAcRetailTextColorRange>& Colors)
{
	std::vector<AcCore::FUiTextColorRange> Converted;
	Converted.reserve(Colors.Num());
	for (const FAcRetailTextColorRange& Range : Colors)
	{
		if (Range.Start >= 0 && Range.Count > 0)
		{
			Converted.push_back({static_cast<size_t>(Range.Start), static_cast<size_t>(Range.Count), Range.Color});
		}
	}
	return Converted;
}

static AcCore::FUiRadarView ToRadarView(const FAcOriginalViewRadarView& View)
{
	AcCore::FUiRadarView Converted;
	Converted.RangeMeters = View.RangeMeters;
	Converted.HeadingDegrees = View.HeadingDegrees;
	Converted.bBlank = View.bBlankBlips;
	Converted.Contacts.reserve(View.Contacts.Num());
	for (const FAcOriginalViewRadarContact& Contact : View.Contacts)
	{
		Converted.Contacts.push_back({Contact.Relative.X, Contact.Relative.Y, Contact.Relative.Z, Contact.Shape,
			Contact.Color.R, Contact.Color.G, Contact.Color.B, Contact.bSelected});
	}
	return Converted;
}

// Lines a rebuild replays into a log: past the core's 10000-character cap whatever their length.
static constexpr int32 MaxReplayedLogLines = 1000;

std::vector<AcCore::FUiTextRun> FAcRetailWindow::ToTextRuns(const TArray<FAcOriginalViewTextRun>& Runs)
{
	std::vector<AcCore::FUiTextRun> Converted;
	Converted.reserve(Runs.Num());
	for (const FAcOriginalViewTextRun& Run : Runs)
	{
		std::shared_ptr<const AcCore::FUiTextTag> PluginTag;
		if (Run.PluginTag.PluginId.IsSet())
		{
			PluginTag = std::make_shared<const AcCore::FUiTextTag>(
				AcCore::FUiTextTag{ToCodeUnits(Run.PluginTag.Text), Run.PluginTag.PluginId.GetValue()});
		}
		Converted.push_back({ToCodeUnits(Run.Text), Run.Color, Run.bTag, MoveTemp(PluginTag)});
	}
	return Converted;
}

TMap<uint32, int32> FAcRetailWindow::ReadScrolls() const
{
	TMap<uint32, int32> Scrolls;
	for (const TPair<uint32, TArray<FAcOriginalViewItemSlot>>& List : Lists)
	{
		Scrolls.Add(List.Key, bBuilt ? Panel.GetItemListScroll(List.Key) : 0);
	}
	for (const TPair<uint32, FTextList>& List : TextLists)
	{
		Scrolls.Add(List.Key, bBuilt ? Panel.GetItemListScroll(List.Key) : 0);
	}
	for (const TPair<uint32, FLayoutList>& List : LayoutLists)
	{
		Scrolls.Add(List.Key, bBuilt ? Panel.GetItemListScroll(List.Key) : 0);
	}
	for (const TPair<uint32, TArray<TArray<FAcOriginalViewTextRun>>>& Log : Logs)
	{
		Scrolls.Add(Log.Key, bBuilt ? Panel.GetItemListScroll(Log.Key) : 0);
	}
	return Scrolls;
}

void FAcRetailWindow::Rebuild()
{
	const TMap<uint32, int32> Scrolls = ReadScrolls();
	TSet<uint32> LogsAtEnd;
	for (const TPair<uint32, TArray<TArray<FAcOriginalViewTextRun>>>& Log : Logs)
	{
		if (bBuilt && Panel.IsLogFollowingEnd(Log.Key))
		{
			LogsAtEnd.Add(Log.Key);
		}
	}
	// The media clock is the surfaces' tick clock (UpdatePointer). Seed it before Build starts the base and default
	// state media, so a pause started then runs its full length instead of ending at the first tick (#7101).
	Panel.AdvanceMedia(FPlatformTime::Seconds());
	bBuilt = Panel.Build(Source.Root, Source.LayoutWidth, Source.LayoutHeight,
		static_cast<int32_t>(Source.LayoutWidth), static_cast<int32_t>(Source.LayoutHeight));
	if (!bBuilt)
	{
		return;
	}
	if (RootSize)
	{
		Panel.ResizeRoot(RootSize->X, RootSize->Y);
	}
	if (bWindowLocked)
	{
		Panel.SetWindowLocked(*bWindowLocked);
	}
	// The children created from templates first, so the edits after them reach them too.
	for (const FTemplateChild& Child : TemplateChildren)
	{
		ApplyTemplateChild(Child);
	}
	for (const TPair<uint32, uint32>& Edit : States)
	{
		Panel.SetState(Edit.Key, Edit.Value);
	}
	for (const TPair<TPair<uint32, uint32>, uint32>& Child : ChildStates)
	{
		Panel.SetChildState(Child.Key.Key, Child.Key.Value, Child.Value);
	}
	// A slider's layout shows an enabled bar: before the explicit visibility, which wins.
	for (const TPair<uint32, float>& Edit : Sliders)
	{
		Panel.SetScrollRange(Edit.Key, 1, 2, Edit.Value);
	}
	for (const TPair<uint32, bool>& Edit : Visibility)
	{
		Panel.SetVisible(Edit.Key, Edit.Value);
	}
	for (const TPair<uint32, FIntPoint>& Edit : Positions)
	{
		Panel.MoveElementTo(Edit.Key, Edit.Value.X, Edit.Value.Y);
	}
	for (const TPair<uint32, FIntPoint>& Edit : Sizes)
	{
		Panel.ResizeElement(Edit.Key, Edit.Value.X, Edit.Value.Y);
	}
	for (const TPair<uint32, FImageOverride>& Edit : ImageOverrides)
	{
		Panel.SetImageOverride(Edit.Key, Edit.Value.Surface.Get());
	}
	for (const TPair<uint32, FAcOriginalViewItemSlot>& Edit : ElementItemIcons)
	{
		ApplyElementItemIcon(Edit.Key, Edit.Value);
	}
	for (const TPair<uint32, bool>& Edit : Highlights)
	{
		Panel.SetHighlighted(Edit.Key, Edit.Value);
	}
	for (const TPair<uint32, bool>& Edit : Ghosted)
	{
		Panel.SetGhosted(Edit.Key, Edit.Value);
	}
	for (const TPair<TPair<uint32, uint32>, bool>& Child : GhostedChildren)
	{
		Panel.SetChildGhosted(Child.Key.Key, Child.Key.Value, Child.Value);
	}
	for (const auto& Child : VisibleChildren)
	{
		Panel.SetChildVisible(Child.Key.Key, Child.Key.Value, Child.Value);
	}
	for (const TPair<uint32, float>& Edit : Meters)
	{
		Panel.SetMeterValue(Edit.Key, Edit.Value);
	}
	for (const auto& Child : ChildZLevels)
	{
		Panel.SetChildZLevel(Child.Key.Key, Child.Key.Value, Child.Value);
	}
	for (const TPair<uint32, FString>& Edit : Texts)
	{
		Panel.SetText(Edit.Key, ToCodeUnits(Edit.Value));
	}
	for (const TPair<uint32, FString>& Edit : ElementTooltips)
	{
		Panel.SetTooltip(Edit.Key, ToCodeUnits(Edit.Value));
	}
	for (const TPair<TPair<uint32, uint32>, FString>& Edit : ChildTexts)
	{
		Panel.SetChildText(Edit.Key.Key, Edit.Key.Value, ToCodeUnits(Edit.Value));
	}
	for (const auto& Edit : ChildTextColors)
	{
		Panel.SetChildTextColors(Edit.Key.Key, Edit.Key.Value, ToTextColors(Edit.Value));
	}
	for (const TPair<uint32, FString>& Edit : WrappedTexts)
	{
		Panel.SetWrappedText(Edit.Key, ToCodeUnits(Edit.Value), Resources);
	}
	for (const TPair<uint32, int32>& Edit : Carets)
	{
		Panel.SetTextCaret(Edit.Key, static_cast<size_t>(Edit.Value));
	}
	for (const TPair<uint32, FAcOriginalViewRadarView>& Edit : Radars)
	{
		Panel.SetRadarView(Edit.Key, ToRadarView(Edit.Value));
	}
	for (const TPair<uint32, TArray<FAcOriginalViewItemSlot>>& Edit : Lists)
	{
		ApplyItemList(Edit.Key, Edit.Value);
	}
	for (const TPair<uint32, FTextList>& Edit : TextLists)
	{
		ApplyTextList(Edit.Key, Edit.Value);
	}
	for (const TPair<uint32, FLayoutList>& Edit : LayoutLists)
	{
		ApplyLayoutList(Edit.Key, Edit.Value);
	}
	for (const TPair<uint32, uint32>& Edit : LogFonts)
	{
		Panel.SetLogFont(Edit.Key, Edit.Value, Resources);
	}
	for (const TPair<uint32, TArray<TArray<FAcOriginalViewTextRun>>>& Edit : Logs)
	{
		if (Edit.Value.IsEmpty())
		{
			bool bPinned = false;
			Panel.AppendLogLine(Edit.Key, {}, Resources, bPinned);
		}
		for (const TArray<FAcOriginalViewTextRun>& Line : Edit.Value)
		{
			bool bPinned = false;
			Panel.AppendLogLine(Edit.Key, ToTextRuns(Line), Resources, bPinned);
		}
	}
	// A list or log keeps its scroll across a rebuild, as far as its new content allows.
	for (const TPair<uint32, int32>& Edit : Scrolls)
	{
		if (LogsAtEnd.Contains(Edit.Key))
		{
			Panel.ScrollLogToEnd(Edit.Key);
		}
		else
		{
			Panel.ScrollItemList(Edit.Key, Edit.Value - Panel.GetItemListScroll(Edit.Key));
		}
	}
	for (const TPair<TPair<uint32, int32>, uint32>& Edit : DragStates)
	{
		Panel.SetItemSlotDragState(Edit.Key.Key, static_cast<size_t>(Edit.Key.Value), Edit.Value);
	}
	for (const TPair<TPair<uint32, int32>, bool>& Edit : Ghosts)
	{
		Panel.SetItemSlotGhosted(Edit.Key.Key, static_cast<size_t>(Edit.Key.Value), Edit.Value);
	}
	if (DialogText)
	{
		AcCore::SetUiDialogText(Panel, ToCodeUnits(*DialogText), Resources);
	}
	if (Pointer)
	{
		Panel.MovePointer(Pointer->X, Pointer->Y);
	}
	bDirty = true;
}

void FAcRetailWindow::RegisterTabButton(uint32 ElementId)
{
	Panel.RegisterTabButton(ElementId);
}

void FAcRetailWindow::MovePointer(const FIntPoint& Pixel)
{
	if (Pointer && *Pointer == Pixel)
	{
		return;
	}
	Pointer = Pixel;
	// Only a change of the entered element or a thumb drag redraws.
	bDirty |= bBuilt && Panel.MovePointer(Pixel.X, Pixel.Y);
}

void FAcRetailWindow::LeavePointer()
{
	if (Pointer)
	{
		Pointer.Reset();
		bDirty |= bBuilt && Panel.LeavePointer();
	}
}

uint32 FAcRetailWindow::PressPointer(double Now)
{
	bDirty = true;
	return bBuilt ? Panel.PressPointer(Now) : 0u;
}

bool FAcRetailWindow::HasEnabledButtonPress() const
{
	return bBuilt && Panel.HasEnabledButtonPress();
}

uint32 FAcRetailWindow::ReleasePointer()
{
	bDirty = true;
	const uint32 Clicked = bBuilt ? Panel.ReleasePointer() : 0u;
	// A toggle the click flipped is its owner's to set again: the last setting no longer holds (a button group's
	// selection follows the game, not the press).
	Highlights.Remove(Clicked);
	return Clicked;
}

void FAcRetailWindow::UpdatePointer(double Now)
{
	// A held arrow's or track's repeat: redraw when a list moved.
	const TMap<uint32, int32> Before = ReadScrolls();
	Panel.UpdatePointer(Now);
	bDirty |= !Before.OrderIndependentCompareEqual(ReadScrolls());
	// The elements' media machines resume their pauses on this clock: the toolbar's selection flash ends after its
	// 0.25 s pause (#7101; re/wire/ui-toolbar.md).
	bDirty |= bBuilt && Panel.AdvanceMedia(Now);
}

bool FAcRetailWindow::WheelPointer(int32 Notches)
{
	const bool bMoved = bBuilt && Panel.WheelPointer(Notches);
	bDirty |= bMoved;
	return bMoved;
}

bool FAcRetailWindow::TakesPointerAt(const FIntPoint& Pixel) const
{
	// A window not built yet keeps the point: nothing is known to lie open there.
	return !bBuilt || Panel.TakesPointerAt(Pixel.X, Pixel.Y);
}

void FAcRetailWindow::SetGhosted(uint32 ElementId, bool bGhosted)
{
	if (const bool* Last = Ghosted.Find(ElementId); Last && *Last == bGhosted)
	{
		return;
	}
	Ghosted.Add(ElementId, bGhosted);
	bDirty |= bBuilt && Panel.SetGhosted(ElementId, bGhosted);
}

void FAcRetailWindow::SetHighlighted(uint32 ElementId, bool bHighlighted)
{
	if (const bool* Last = Highlights.Find(ElementId); Last && *Last == bHighlighted)
	{
		return;
	}
	Highlights.Add(ElementId, bHighlighted);
	bDirty |= Panel.SetHighlighted(ElementId, bHighlighted);
}

void FAcRetailWindow::SetItemSlotDragState(uint32 ListElementId, int32 Index, uint32 State)
{
	DragStates.Add(TPair<uint32, int32>(ListElementId, Index), State);
	bDirty |= Panel.SetItemSlotDragState(ListElementId, static_cast<size_t>(Index), State);
}

void FAcRetailWindow::SetItemSlotGhosted(uint32 ListElementId, int32 Index, bool bGhosted)
{
	Ghosts.Add(TPair<uint32, int32>(ListElementId, Index), bGhosted);
	bDirty |= Panel.SetItemSlotGhosted(ListElementId, static_cast<size_t>(Index), bGhosted);
}

void FAcRetailWindow::ApplyItemList(uint32 ListElementId, const TArray<FAcOriginalViewItemSlot>& Slots)
{
	// The list names its slot layout element; each item's icon is composed from its public data.
	uint32 SlotKey = 0;
	if (const AcCore::FUiLayoutElement* List = FindRetailElementById(Source.Root, ListElementId))
	{
		for (const AcCore::FUiLayoutProperty& Property : List->BaseState.Properties)
		{
			if (Property.Name == GAcUiItemSlotProperty)
			{
				SlotKey = Property.Word;
			}
		}
	}
	const AcCore::FUiLayoutElement* Template = SlotKey && Source.FindSlotTemplate ? Source.FindSlotTemplate(SlotKey) : nullptr;
	if (!Template)
	{
		return;
	}
	std::vector<AcCore::FUiItemSlot> Core;
	Core.reserve(Slots.Num());
	for (const FAcOriginalViewItemSlot& Slot : Slots)
	{
		AcCore::FUiItemSlot& Out = Core.emplace_back();
		if (Slot.bHasItem && Source.FindItemIcon)
		{
			Out.Icon = Source.FindItemIcon(ToRetailItemIcon(Slot));
		}
		Out.bSelected = Slot.bSelected;
		Out.bOpenContainer = Slot.bOpenContainer;
		if (Slot.CapacityFill.IsSet())
		{
			Out.CapacityFill = Slot.CapacityFill.GetValue();
		}
		if (Slot.StructureFill.IsSet())
		{
			Out.StructureFill = Slot.StructureFill.GetValue();
		}
		Out.ShortcutNumber = Slot.ShortcutNumber;
		Out.bShortcutGhosted = Slot.bShortcutGhosted;
		Out.Name = ToCodeUnits(Slot.Name);
		Out.Tooltip = ToCodeUnits(Slot.Tooltip);
		Out.CooldownStage = Slot.CooldownStage;
	}
	if (const int32* Places = ListPlaces.Find(ListElementId))
	{
		Panel.SetItemListPlaces(ListElementId, *Places);
	}
	Panel.SetItemList(ListElementId, *Template, Core);
}

// An edit that repeats the last one changes nothing and does not redraw.
void FAcRetailWindow::SetMeterValue(uint32 ElementId, float Value)
{
	if (const float* Last = Meters.Find(ElementId); Last && *Last == Value)
	{
		return;
	}
	Meters.Add(ElementId, Value);
	bDirty |= Panel.SetMeterValue(ElementId, Value);
}

void FAcRetailWindow::SetText(uint32 ElementId, const FString& Text)
{
	if (const FString* Last = Texts.Find(ElementId); Last && Last->Equals(Text, ESearchCase::CaseSensitive))
	{
		return;
	}
	Texts.Add(ElementId, Text);
	bDirty |= Panel.SetText(ElementId, ToCodeUnits(Text));
}

void FAcRetailWindow::SetChildZLevel(uint32 ParentId, uint32 ChildId, int32 ZLevel)
{
	const TPair<uint32, uint32> Target(ParentId, ChildId);
	if (const int32* Last = ChildZLevels.Find(Target); Last && *Last == ZLevel)
	{
		return;
	}
	ChildZLevels.Add(Target, ZLevel);
	bDirty |= Panel.SetChildZLevel(ParentId, ChildId, ZLevel);
}

void FAcRetailWindow::SetChildVisible(uint32 ParentId, uint32 ChildId, bool bVisible)
{
	const TPair<uint32, uint32> Target(ParentId, ChildId);
	if (const bool* Last = VisibleChildren.Find(Target); Last && *Last == bVisible)
	{
		return;
	}
	VisibleChildren.Add(Target, bVisible);
	bDirty |= Panel.SetChildVisible(ParentId, ChildId, bVisible);
}

void FAcRetailWindow::SetChildState(uint32 ParentId, uint32 ChildId, uint32 State)
{
	const TPair<uint32, uint32> Target(ParentId, ChildId);
	if (const uint32* Last = ChildStates.Find(Target); Last && *Last == State)
	{
		return;
	}
	ChildStates.Add(Target, State);
	bDirty |= Panel.SetChildState(ParentId, ChildId, State);
}

void FAcRetailWindow::SetChildText(uint32 ParentId, uint32 ChildId, const FString& Text)
{
	const TPair<uint32, uint32> Target(ParentId, ChildId);
	if (const FString* Last = ChildTexts.Find(Target); Last && Last->Equals(Text, ESearchCase::CaseSensitive))
	{
		return;
	}
	ChildTexts.Add(Target, Text);
	bDirty |= Panel.SetChildText(ParentId, ChildId, ToCodeUnits(Text));
}

void FAcRetailWindow::SetChildTextColors(uint32 ParentId, uint32 ChildId,
	const TArray<FAcRetailTextColorRange>& Colors)
{
	const TPair<uint32, uint32> Target(ParentId, ChildId);
	if (const auto* Last = ChildTextColors.Find(Target); Last && *Last == Colors)
	{
		return;
	}
	ChildTextColors.Add(Target, Colors);
	bDirty |= Panel.SetChildTextColors(ParentId, ChildId, ToTextColors(Colors));
}

void FAcRetailWindow::SetWrappedText(uint32 ElementId, const FString& Text)
{
	if (const FString* Last = WrappedTexts.Find(ElementId); Last && Last->Equals(Text, ESearchCase::CaseSensitive))
	{
		return;
	}
	WrappedTexts.Add(ElementId, Text);
	bDirty |= bBuilt && Panel.SetWrappedText(ElementId, ToCodeUnits(Text), Resources);
}

bool FAcRetailWindow::SetDialogText(const FString& Text)
{
	if (DialogText && DialogText->Equals(Text, ESearchCase::CaseSensitive))
	{
		return true;
	}
	if (DialogText)
	{
		// The box only grows: a new text starts again from the template's own box.
		DialogText = Text;
		Rebuild();
		return bBuilt;
	}
	DialogText = Text;
	const bool bSet = bBuilt && AcCore::SetUiDialogText(Panel, ToCodeUnits(Text), Resources);
	bDirty |= bSet;
	return bSet;
}

bool FAcRetailWindow::AppendLogLine(uint32 ElementId, const TArray<FAcOriginalViewTextRun>& Runs, bool& bOutPinned)
{
	bOutPinned = false;
	TArray<TArray<FAcOriginalViewTextRun>>& Lines = Logs.FindOrAdd(ElementId);
	Lines.Add(Runs);
	if (Lines.Num() > MaxReplayedLogLines)
	{
		Lines.RemoveAt(0, Lines.Num() - MaxReplayedLogLines);
	}
	const bool bAppended = bBuilt && Panel.AppendLogLine(ElementId, ToTextRuns(Runs), Resources, bOutPinned);
	bDirty |= bAppended;
	return bAppended;
}

void FAcRetailWindow::SetRadarView(uint32 ElementId, const FAcOriginalViewRadarView& View)
{
	if (const FAcOriginalViewRadarView* Last = Radars.Find(ElementId); Last && *Last == View)
	{
		return;
	}
	Radars.Add(ElementId, View);
	bDirty |= bBuilt && Panel.SetRadarView(ElementId, ToRadarView(View));
}

bool FAcRetailWindow::FindRadarContactAt(const FIntPoint& Pixel, int32& OutIndex) const
{
	size_t Index = 0;
	if (!bBuilt || !Panel.FindRadarContactAt(Pixel.X, Pixel.Y, Index))
	{
		return false;
	}
	OutIndex = static_cast<int32>(Index);
	return true;
}

void FAcRetailWindow::SetTextCaret(uint32 ElementId, TOptional<int32> CaretIndex)
{
	const int32* Last = Carets.Find(ElementId);
	if (CaretIndex.IsSet() == (Last != nullptr) && (!Last || *Last == *CaretIndex))
	{
		return;
	}
	if (CaretIndex.IsSet())
	{
		Carets.Add(ElementId, FMath::Max(0, *CaretIndex));
	}
	else
	{
		Carets.Remove(ElementId);
	}
	bDirty |= bBuilt && Panel.SetTextCaret(ElementId, CaretIndex.IsSet()
		? std::optional<size_t>(static_cast<size_t>(FMath::Max(0, *CaretIndex))) : std::nullopt);
}

TOptional<int32> FAcRetailWindow::FindWrappedTextCaretAt(uint32 ElementId, const FIntPoint& Pixel) const
{
	const std::optional<size_t> Position = bBuilt
		? Panel.FindWrappedTextCaretAt(ElementId, Pixel.X, Pixel.Y) : std::nullopt;
	return Position ? TOptional<int32>(static_cast<int32>(*Position)) : TOptional<int32>();
}

TOptional<int32> FAcRetailWindow::MoveWrappedTextCaret(uint32 ElementId, int32 CaretIndex, int32 Lines) const
{
	const std::optional<size_t> Position = bBuilt
		? Panel.MoveWrappedTextCaret(ElementId, static_cast<size_t>(FMath::Max(0, CaretIndex)), Lines) : std::nullopt;
	return Position ? TOptional<int32>(static_cast<int32>(*Position)) : TOptional<int32>();
}

void FAcRetailWindow::SetState(uint32 ElementId, uint32 State)
{
	if (const uint32* Last = States.Find(ElementId); Last && *Last == State)
	{
		return;
	}
	States.Add(ElementId, State);
	bDirty |= Panel.SetState(ElementId, State);
	// A state passed down to children would otherwise undo a child's own state.
	for (const TPair<TPair<uint32, uint32>, uint32>& Child : ChildStates)
	{
		bDirty |= Panel.SetChildState(Child.Key.Key, Child.Key.Value, Child.Value);
	}
	for (const auto& Child : VisibleChildren)
	{
		bDirty |= Panel.SetChildVisible(Child.Key.Key, Child.Key.Value, Child.Value);
	}
}

void FAcRetailWindow::SetVisible(uint32 ElementId, bool bVisible)
{
	if (const bool* Last = Visibility.Find(ElementId); Last && *Last == bVisible)
	{
		return;
	}
	Visibility.Add(ElementId, bVisible);
	bDirty |= Panel.SetVisible(ElementId, bVisible);
}

void FAcRetailWindow::SetItemList(uint32 ListElementId, const TArray<FAcOriginalViewItemSlot>& Slots)
{
	const TArray<FAcOriginalViewItemSlot>* Previous = Lists.Find(ListElementId);
	if (Previous && *Previous == Slots)
	{
		return;
	}
	const bool bFirst = Previous == nullptr;
	Lists.Add(ListElementId, Slots);
	// The core fills a list once, so a list that changes takes a fresh panel.
	if (bFirst && bBuilt)
	{
		ApplyItemList(ListElementId, Slots);
		bDirty = true;
	}
	else
	{
		Rebuild();
	}
}

void FAcRetailWindow::RevealItemListRow(uint32 ListElementId, int32 Index)
{
	if (Index >= 0 && Panel.RevealItemListRow(ListElementId, static_cast<size_t>(Index)))
	{
		bDirty = true;
	}
}

bool FAcRetailWindow::FindListRowFieldRect(uint32 ListElementId, int32 Index, uint32 FieldId, FIntRect& Out) const
{
	AcCore::FUiRect Rect;
	if (Index < 0 || !Panel.FindListRowFieldRect(ListElementId, static_cast<size_t>(Index), FieldId, Rect))
	{
		return false;
	}
	Out = FIntRect(Rect.Left, Rect.Top, Rect.Right, Rect.Bottom);
	return true;
}

void FAcRetailWindow::SetItemListPlaces(uint32 ListElementId, int32 Places)
{
	if (const int32* Previous = ListPlaces.Find(ListElementId); Previous && *Previous == Places)
	{
		return;
	}
	ListPlaces.Add(ListElementId, Places);
	// A filled list takes its new places from a fresh panel; one not yet filled takes them when it is.
	if (Lists.Contains(ListElementId))
	{
		Rebuild();
	}
}

bool FAcRetailWindow::FindItemSlotAt(const FIntPoint& Pixel, uint32& OutListId, int32& OutIndex) const
{
	size_t Index = 0;
	uint32_t ListId = 0;
	if (!bBuilt || !Panel.FindItemSlotAt(Pixel.X, Pixel.Y, ListId, Index))
	{
		return false;
	}
	OutListId = ListId;
	OutIndex = static_cast<int32>(Index);
	return true;
}

bool FAcRetailWindow::FindElementRect(uint32 ElementId, FIntRect& OutRect) const
{
	AcCore::FUiRect Rect;
	if (!bBuilt || !Panel.FindElementRect(ElementId, Rect))
	{
		return false;
	}
	OutRect = FIntRect(Rect.Left, Rect.Top, Rect.Right, Rect.Bottom);
	return true;
}

TArray<FAcRetailWindowBar> FAcRetailWindow::GetWindowBars() const
{
	TArray<FAcRetailWindowBar> Bars;
	if (!bBuilt)
	{
		return Bars;
	}
	for (const AcCore::FUiWindowBar& Bar : Panel.GetWindowBars())
	{
		Bars.Add({Bar.ElementId, FIntRect(Bar.Box.Left, Bar.Box.Top, Bar.Box.Right, Bar.Box.Bottom),
			static_cast<uint32>(Bar.Edge), Bar.bVisible});
	}
	return Bars;
}

static FAcRetailWindowLimits ToRetailWindowLimits(const AcCore::FUiWindowLimits& Core)
{
	const auto Convert = [](const std::optional<int32_t>& Value)
	{
		return Value ? TOptional<int32>(*Value) : TOptional<int32>();
	};
	return {Convert(Core.MinWidth), Convert(Core.MaxWidth), Convert(Core.MinHeight), Convert(Core.MaxHeight)};
}

FAcRetailWindowLimits FAcRetailWindow::GetWindowLimits() const
{
	return bBuilt ? ToRetailWindowLimits(Panel.GetWindowLimits()) : FAcRetailWindowLimits{};
}

void FAcRetailWindow::SetChildGhosted(uint32 ParentId, uint32 ChildId, bool bGhosted)
{
	GhostedChildren.Add(TPair<uint32, uint32>(ParentId, ChildId), bGhosted);
	bDirty |= bBuilt && Panel.SetChildGhosted(ParentId, ChildId, bGhosted);
}

void FAcRetailWindow::SetSliderPosition(uint32 ElementId, float Position)
{
	if (const float* Last = Sliders.Find(ElementId); Last && *Last == Position)
	{
		return;
	}
	Sliders.Add(ElementId, Position);
	// A slider has no list behind it: a view shorter than its content keeps it enabled, the thumb at Position. Laying
	// it out shows the bar; a visibility set on it still holds.
	bDirty |= bBuilt && Panel.SetScrollRange(ElementId, 1, 2, Position);
	if (const bool* Shown = Visibility.Find(ElementId); Shown && bBuilt)
	{
		Panel.SetVisible(ElementId, *Shown);
	}
}

void FAcRetailWindow::SetWindowLocked(bool bLocked)
{
	if (bWindowLocked && *bWindowLocked == bLocked)
	{
		return;
	}
	bWindowLocked = bLocked;
	bDirty |= bBuilt && Panel.SetWindowLocked(bLocked);
}

const FSlateBrush& FAcRetailWindow::GetBrush()
{
	if (bDirty)
	{
		bDirty = false;
		Redraw();
	}
	return Brush;
}

void FAcRetailWindow::SetViewportForeground(TConstArrayView<uint32> TextRoots)
{
	if (!Algo::Compare(ViewportTextRoots, TextRoots))
	{
		ViewportTextRoots.Reset();
		ViewportTextRoots.Append(TextRoots.GetData(), TextRoots.Num());
		bDirty = true;
	}
}

const FSlateBrush* FAcRetailWindow::GetViewportForeground() const
{
	return !ViewportTextRoots.IsEmpty() && ViewportForegroundTexture ? &ViewportForegroundBrush : nullptr;
}

#if WITH_DEV_AUTOMATION_TESTS
static TSet<TWeakObjectPtr<UObject>> RetailWindowTextures;

bool AcIsRetailWindowTexture(UObject* Resource)
{
	return Resource && RetailWindowTextures.Contains(TWeakObjectPtr<UObject>(Resource));
}
#endif

static void UploadRetailWindowCanvas(const AcCore::FUiCanvas& Canvas, TObjectPtr<UTexture2D>& Texture, FSlateBrush& Brush)
{
	const int32 Width = static_cast<int32>(Canvas.Width);
	const int32 Height = static_cast<int32>(Canvas.Height);
	if (!Texture || Texture->GetSizeX() != Width || Texture->GetSizeY() != Height)
	{
		// One texel per screen pixel: no filtering, no streaming, and the A8R8G8B8 words are
		// already display (sRGB) values in B, G, R, A byte order.
		// A name of its own: a second transient texture with the same name would replace the first in place, and every
		// window would then show the last one drawn (#5387 hosts several at once).
		Texture = UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8,
			MakeUniqueObjectName(GetTransientPackage(), UTexture2D::StaticClass(), TEXT("AcRetailWindow")));
		if (!Texture)
		{
			return;
		}
		Texture->SRGB = true;
		Texture->Filter = TF_Nearest;
		Texture->LODGroup = TEXTUREGROUP_UI;
		Texture->NeverStream = true;
		Brush.DrawAs = ESlateBrushDrawType::Image;
		Brush.Tiling = ESlateBrushTileType::NoTile;
		Brush.SetResourceObject(Texture);
		Brush.ImageSize = FVector2D(Width, Height);
#if WITH_DEV_AUTOMATION_TESTS
		for (auto It = RetailWindowTextures.CreateIterator(); It; ++It)
		{
			if (!It->IsValid())
			{
				It.RemoveCurrent();
			}
		}
		RetailWindowTextures.Add(TWeakObjectPtr<UObject>(Texture.Get()));
#endif
	}
	FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
	void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
	FMemory::Memcpy(Data, Canvas.Pixels.data(), Canvas.Pixels.size() * sizeof(uint32));
	Mip.BulkData.Unlock();
	Texture->UpdateResource();
}

void FAcRetailWindow::Redraw()
{
	const AcCore::FUiRect Rect = Panel.GetScreenRect();
	const FIntRect Crop = Source.RasterCrop.Get(FIntRect(0, 0, Rect.Right - Rect.Left, Rect.Bottom - Rect.Top));
	const int32 Width = Crop.Width();
	const int32 Height = Crop.Height();
	if (Width <= 0 || Height <= 0)
	{
		return;
	}
	Canvas.Width = static_cast<uint32>(Width);
	Canvas.Height = static_cast<uint32>(Height);
	Canvas.Pixels.assign(static_cast<size_t>(Width) * Height, 0);
	AcCore::FUiPanelTextLayer TextLayer{ViewportTextRoots.GetData(), static_cast<size_t>(ViewportTextRoots.Num())};
	Panel.Draw(Canvas, -Crop.Min.X, -Crop.Min.Y, Resources, TextLayer, &Coverage);
	Panel.ClearElement(Canvas, ReplacedElementId, -Crop.Min.X, -Crop.Min.Y, ReplacedBy ? &ReplacedCoverage : nullptr);
	++DrawCount;
	UploadRetailWindowCanvas(Canvas, Texture, Brush);
	if (!ViewportTextRoots.IsEmpty())
	{
		AcCore::FUiCanvas Foreground{Canvas.Width, Canvas.Height, std::vector<uint32>(Canvas.Pixels.size())};
		TextLayer.bDrawForeground = true;
		Panel.Draw(Foreground, -Crop.Min.X, -Crop.Min.Y, Resources, TextLayer);
		UploadRetailWindowCanvas(Foreground, ViewportForegroundTexture, ViewportForegroundBrush);
	}
}

void FAcRetailWindow::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(Texture);
	Collector.AddReferencedObject(ViewportForegroundTexture);
}

// Draws a whole window (or its frame) from the library: null when its root does not resolve or place.
static TSharedPtr<IAcOriginalViewRetailWindow> CreateLibraryWindow(const TSharedRef<FAcRetailUiLibrary>& Library,
	uint32 LayoutId, uint32 RootKey, bool bFrameOnly, TConstArrayView<uint32> HiddenTabContents)
{
	const AcCore::FUiLayoutDat* Layout = Library->FindLayout(LayoutId);
	const AcCore::FUiLayoutElement* Found = Layout ? FindRetailWindowRoot(*Layout, RootKey) : nullptr;
	FAcRetailWindowSource Source;
	const AcCore::FUiLayoutLookup Lookup = [&Library](uint32_t Id) { return Library->FindLayout(Id); };
	TSharedPtr<FAcRetailWindow> Window;
	// A frame is the window and its own children, without what they hold (the pages its owners draw).
	AcCore::FUiLayoutElement Frame;
	if (Found && bFrameOnly)
	{
		Frame = *Found;
		for (AcCore::FUiLayoutElement& Child : Frame.Children)
		{
			Child.Children.clear();
		}
	}
	const AcCore::FUiLayoutElement* Element = Found && bFrameOnly ? &Frame : Found;
	if (Element && AcCore::ResolveUiLayoutTree(*Element, Lookup, Source.Root))
	{
		std::erase_if(Source.Root.Children, [HiddenTabContents](const AcCore::FUiLayoutElement& Child)
		{
			return HiddenTabContents.Contains(Child.Id);
		});
		Source.LayoutWidth = Layout->DisplayWidth;
		Source.LayoutHeight = Layout->DisplayHeight;
		FAcRetailUiLibrary* Art = &Library.Get();
		Source.FindSlotTemplate = [Art](uint32 SlotKey) { return Art->FindSlotTemplate(SlotKey); };
		Source.FindTemplate = [Art](uint32 LayoutId, uint32 Key) { return Art->FindTemplate(LayoutId, Key); };
		Source.FindItemIcon = [Art](const AcCore::FUiItemIconSource& Item) { return Art->FindItemIcon(Item); };
		// A tooltip's template, drawn from the same library.
		Source.CreateWindow = [Library](uint32 TemplateLayoutId, uint32 TemplateRootKey)
		{
			return CreateLibraryWindow(Library, TemplateLayoutId, TemplateRootKey, false, {});
		};
		Window = MakeShared<FAcRetailWindow>(MoveTemp(Source), Library->MakeResources(), Library);
	}
	if (!Window || !Window->IsBuilt())
	{
		UE_LOG(LogAcBridge, Warning,
			TEXT("Original View retail window 0x%08X root 0x%08X unavailable; using the native look."), LayoutId,
			RootKey);
		return nullptr;
	}
	return Window;
}

namespace
{
	/** Draws whole windows with the player's DAT art; item art and fonts stay the default appearance's. */
	class FRetailOriginalViewUiAppearance final : public IAcOriginalViewUiAppearance
	{
	public:
		FRetailOriginalViewUiAppearance(TSharedRef<FAcRetailUiLibrary> InLibrary, const FString& DatDirectory)
			: Library(MoveTemp(InLibrary))
		{
			AllegianceTitles.LoadInstalled(DatDirectory);
		}

		const AcCore::FUiLayoutDat* FindRetailLayout(uint32 LayoutId) const override { return Library->FindLayout(LayoutId); }
		const AcCore::FUiSurface* FindRetailEnumImage(uint32 Category, uint32 Value) const override { return Library->FindEnumImage(Category, Value); }

		FAcUiItemArt ResolveItemArt(const FAcUiInventoryItem& Item, EAcOriginalViewItemArtUse Use) const override
		{
			return GetDefault()->ResolveItemArt(Item, Use);
		}

		UTexture2D* CreateRetailDragIcon(const FAcOriginalViewItemSlot& Slot) const override
		{
			AcCore::FUiSurface Icon = Library->ComposeDragIcon(ToRetailItemIcon(Slot));
			if (std::none_of(Icon.Pixels.begin(), Icon.Pixels.end(), [](uint32 Pixel) { return (Pixel >> 24) != 0; }))
			{
				return nullptr;
			}
			TObjectPtr<UTexture2D> Texture = nullptr;
			FSlateBrush Brush;
			UploadRetailWindowCanvas({Icon.Width, Icon.Height, MoveTemp(Icon.Pixels)}, Texture, Brush);
			return Texture.Get();
		}

		FSlateFontInfo ResolveFont(FName Element, const FSlateFontInfo& StockFont) const override
		{
			return GetDefault()->ResolveFont(Element, StockFont);
		}

		uint32 FindRetailFontId(uint32 FontEnum) const override
		{
			const uint32 FontId = Library->FindEnumId(GAcUiFontCategory, FontEnum);
			return FontId != 0 && Library->FindFont(FontId) ? FontId : 0;
		}

		FString FormatRetailText(uint32 Table, const char* Row, const TMap<uint32, FString>& Values) const override
		{
			return FormatRetailText(Table, AcCore::HashUiStringToken(Row), Values);
		}

		FString FormatRetailText(uint32 Table, uint32 Row, const TMap<uint32, FString>& Values) const override
		{
			std::map<uint32_t, std::u16string> Variables;
			for (const TPair<uint32, FString>& Entry : Values)
			{
				Variables.emplace(Entry.Key, std::u16string(Entry.Value.begin(), Entry.Value.end()));
			}
			const std::u16string Units = Library->FindString(Row, Table, Variables);
			FString Text;
			Text.Reserve(static_cast<int32>(Units.size()));
			for (const char16_t Unit : Units)
			{
				Text.AppendChar(static_cast<TCHAR>(Unit));
			}
			return Text;
		}

		uint32 FindRetailSkillIcon(uint32 Skill) const override
		{
			return Library->FindSkillIcon(Skill);
		}

		bool FindRetailSpellComponent(uint32 WeenieClass, FAcRetailSpellComponent& Out) const override
		{
			return Library->FindSpellComponent(WeenieClass, Out);
		}

		bool FindRetailSpellComponentById(uint32 ComponentId, FAcRetailSpellComponent& Out) const override
		{
			return Library->FindSpellComponentById(ComponentId, Out);
		}

		const AcCore::FSpellBase* FindRetailSpell(uint32 SpellId) const override
		{
			return Library->FindSpell(SpellId);
		}

		uint32 FindRetailMagicSchoolPack(uint32 School) const override
		{
			return Library->FindMagicSchoolPack(School);
		}

		uint32 FindRetailAttributeIcon(uint32 Attribute, bool bVital) const override
		{
			return Library->FindEnumId(bVital ? 0x10000003u : 0x10000002u, bVital ? Attribute + 1u : Attribute);
		}

		FString FindRetailHeritageAndGender(uint32 Heritage, uint32 Gender) const override
		{
			return Library->FindHeritageAndGender(Heritage, Gender);
		}

		FString FindRetailRankTitle(uint32 Rank, uint32 Heritage, uint32 Gender) const override
		{
			const FString* Title = AllegianceTitles.Find(Rank, Heritage, Gender);
			return Title ? *Title : FString();
		}

		TSharedPtr<IAcOriginalViewRetailWindow> CreateRetailWindow(uint32 LayoutId, uint32 RootKey) const override
		{
			return CreateLibraryWindow(Library, LayoutId, RootKey, false, {});
		}

		TSharedPtr<IAcOriginalViewRetailWindow> CreateRetailWindowFrame(uint32 LayoutId, uint32 RootKey) const override
		{
			return CreateLibraryWindow(Library, LayoutId, RootKey, true, {});
		}

		TSharedPtr<IAcOriginalViewRetailWindow> CreateSmartBoxFrame(const FIntPoint& Size,
			const FIntRect& VisiblePixels) const override
		{
			return AcCreateSmartBoxFrame(Library, Size, VisiblePixels);
		}

		TSharedPtr<IAcOriginalViewRetailWindow> CreateRetailWindowTab(uint32 LayoutId, uint32 RootKey,
			TConstArrayView<uint32> HiddenTabContents) const override
		{
			return CreateLibraryWindow(Library, LayoutId, RootKey, false, HiddenTabContents);
		}

		bool FindPaperDollPose(int32 Heritage, FAcOriginalViewDollPose& OutPose) const override
		{
			return Library->FindPaperDollPose(Heritage, OutPose);
		}

		uint32 FindPaperDollRegion(const FIntPoint& Pixel) const override
		{
			const AcCore::FUiSurface* Map = Library->FindEnumImage(7, 0x1000000Cu);
			if (!Map || Pixel.X < 0 || Pixel.Y < 0 || static_cast<uint32>(Pixel.X) >= Map->Width ||
				static_cast<uint32>(Pixel.Y) >= Map->Height)
			{
				return 0u;
			}
			const size_t Offset = static_cast<size_t>(Pixel.Y) * Map->Width + static_cast<uint32>(Pixel.X);
			return AcPaperDollPortrait::RegionFromClickMapPixel(Map->Pixels[Offset]);
		}

		TSharedPtr<IAcOriginalViewRetailWindow> CreatePaperDollDragMark() const override
		{
			using namespace AcInventoryRetail;
			const AcCore::FUiLayoutDat* Layout = Library->FindLayout(LayoutId);
			const AcCore::FUiLayoutElement* Inventory = Library->FindTemplate(LayoutId, RootKey);
			const AcCore::FUiLayoutElement* Mark = Inventory ? FindRetailElementById(*Inventory, DollDragMark) : nullptr;
			if (!Layout || !Mark)
			{
				return nullptr;
			}
			FAcRetailWindowSource Source;
			Source.Root = *Mark;
			Source.LayoutWidth = Layout->DisplayWidth;
			Source.LayoutHeight = Layout->DisplayHeight;
			TSharedRef<FAcRetailWindow> Window = MakeShared<FAcRetailWindow>(MoveTemp(Source), Library->MakeResources(), Library);
			if (!Window->IsBuilt())
			{
				return nullptr;
			}
			Window->SetVisible(DollDragMark, true);
			return Window;
		}

		bool FindBarberArt(uint32 Heritage, uint32 Gender, TArray<uint32>& OutHair, TArray<uint32>& OutEyes,
			uint32& OutSkin, uint32& OutEnvironmentSetup) const override
		{
			return Library->FindBarberArt(Heritage, Gender, OutHair, OutEyes, OutSkin, OutEnvironmentSetup);
		}

		TArray<FAcOriginalViewWindowPlacement> FindGameplayWindows(const FIntPoint& ScreenPixels) const override
		{
			if (ScreenPixels == PlacedScreen)
			{
				return Placed;
			}
			PlacedScreen = ScreenPixels;
			Placed.Reset();
			const AcCore::FUiLayoutDat* Layout = Library->FindLayout(AcCore::UiGameplayLayoutId);
			const AcCore::FUiLayoutElement* Element = Layout
				? FindRetailWindowRoot(*Layout, AcCore::UiGameplayRootKey) : nullptr;
			const AcCore::FUiLayoutLookup Lookup = [this](uint32_t Id) { return Library->FindLayout(Id); };
			AcCore::FUiLayoutElement Root;
			AcCore::FUiPanel Panel;
			if (!Element || ScreenPixels.X <= 0 || ScreenPixels.Y <= 0 || !AcCore::ResolveUiLayoutTree(*Element, Lookup, Root)
				|| !Panel.Build(Root, Layout->DisplayWidth, Layout->DisplayHeight, ScreenPixels.X, ScreenPixels.Y))
			{
				return Placed;
			}
			for (const AcCore::FUiGameplayWindow& Window : AcCore::FindUiGameplayWindows(Panel))
			{
				Placed.Add({Window.ElementId, Window.WindowId, AcFindGameplayWindowBox(Window, ScreenPixels), Window.bShown,
					ToRetailWindowLimits(Window.Limits)});
			}
			return Placed;
		}

	private:
		TSharedRef<FAcRetailUiLibrary> Library;
		FAcNativeAllegianceTitles AllegianceTitles;
		// The last screen's placements: the gameplay tree is built once per screen size.
		mutable FIntPoint PlacedScreen{0, 0};
		mutable TArray<FAcOriginalViewWindowPlacement> Placed;
	};
}

TSharedRef<const IAcOriginalViewUiAppearance> AcOriginalView::LoadUiAppearance(const FDatSource& Source)
{
	const TSharedPtr<FAcRetailUiLibrary> Library = FAcRetailUiLibrary::Open(Source);
	return Library ? TSharedRef<const IAcOriginalViewUiAppearance>(
		MakeShared<FRetailOriginalViewUiAppearance>(Library.ToSharedRef(), Source.Directory)) : IAcOriginalViewUiAppearance::GetDefault();
}

TSharedRef<const IAcOriginalViewUiAppearance> IAcOriginalViewUiAppearance::GetRetail()
{
	static const TSharedRef<const IAcOriginalViewUiAppearance> Retail =
		AcOriginalView::LoadUiAppearance(AcOriginalView::FDatSource::Resolve(nullptr));
	return Retail;
}
