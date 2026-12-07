#include "AcCore/AcUiPanel.h"

#include <algorithm>

// Retail's item lists (re/wire/ui-items.md, re/wire/ui-env-panel.md): each slot's parts and states, the grid the
// slots stand in, their empty places, and the list's scroll down or across.
namespace AcCore
{
	static constexpr uint32_t TypeListBox = 5;
	static constexpr uint32_t PropertyFillRows = 0x5C;
	static constexpr uint32_t PropertyMaxColumns = 0x5F;
	static constexpr uint32_t PropertyHorizontalScrollbar = 0x71;
	static constexpr uint32_t PropertyVerticalScrollbar = 0x72;
	// An item list's place count (-1: the list's items, with the empty places UpdateEmptySlots adds) and whether
	// a full list keeps one empty place after its items.
	static constexpr uint32_t PropertyItemListPlaces = 0x10000015;
	// A list box's entry states: normal and selected (UICore_ListBox_item_normal_state, _selected_state).
	static constexpr uint32_t PropertyListNormalState = 0x5D;
	static constexpr uint32_t PropertyListSelectedState = 0x5E;
	static constexpr uint32_t PropertyItemListTrailingEmpty = 0x10000017;
	// An item slot's parts and states (the slot layouts' element ids).
	static constexpr uint32_t SlotIconElementId = 0x1000033B;
	static constexpr uint32_t SlotOverlaysElementId = 0x1000033C;
	static constexpr uint32_t SlotNameElementId = 0x10000344;
	static constexpr uint32_t SlotSelectedElementId = 0x10000342;
	static constexpr uint32_t SlotOpenContainerElementId = 0x10000450;
	static constexpr uint32_t SlotCapacityElementId = 0x10000347;
	static constexpr uint32_t SlotStructureElementId = 0x10000348;
	// The cooldown overlays, 10% to 100% in ten consecutive ids.
	static constexpr uint32_t SlotFirstCooldownElementId = 0x1000054F;
	static constexpr int32_t SlotCooldownStages = 10;
	// The shortcut number badge inside a slot's overlays, and its image arrays (indexed by shortcut slot).
	static constexpr uint32_t SlotShortcutNumberElementId = 0x1000034A;
	static constexpr uint32_t PropertyShortcutNumberImages = 0x10000042;
	static constexpr uint32_t PropertyShortcutNumberGhostedImages = 0x10000043;
	static constexpr uint32_t PropertyShortcutNumberEmptyImages = 0x1000005E;
	// SetMediaImage's draw mode 3: alpha-blended.
	static constexpr uint32_t ImageDrawAlpha = 3;
	static constexpr uint32_t SlotEmptyState = 0x1000001C;
	static constexpr uint32_t SlotFilledState = 0x1000001D;
	static constexpr size_t Unplaceable = static_cast<size_t>(-1);
	// Placements and display sizes beyond this many pixels are refused, which keeps every
	// anchoring and drawing sum inside 32 bits.
	static constexpr int64_t MaximumPlacement = int64_t{1} << 24;

	static bool IsPlacementSane(const std::optional<int32_t>& Value)
	{
		return !Value || (*Value >= -MaximumPlacement && *Value <= MaximumPlacement);
	}

	static bool HasSanePlacement(const FUiLayoutElement& Element)
	{
		if (!IsPlacementSane(Element.X) || !IsPlacementSane(Element.Y) || !IsPlacementSane(Element.Width)
			|| !IsPlacementSane(Element.Height) || !IsPlacementSane(Element.ZLevel))
		{
			return false;
		}
		return std::all_of(Element.Children.begin(), Element.Children.end(), HasSanePlacement);
	}

	// A slot starts empty, as the list creates it, and then takes its item: the state goes to the
	// icon, the name and the overlays, the icon shows the item's art, and the selection, the open
	// container frame and the two meters follow the item.
	void FUiPanel::FillSlot(size_t Slot, const FUiItemSlot& Item)
	{
		const size_t Icon = FindDescendant(Slot, SlotIconElementId);
		const size_t Selected = FindDescendant(Slot, SlotSelectedElementId);
		const auto SetSlotState = [&](uint32_t State)
		{
			for (uint32_t Part : {SlotIconElementId, SlotNameElementId, SlotOverlaysElementId})
			{
				const size_t Found = FindDescendant(Slot, Part);
				if (Found != Unplaceable)
				{
					ChangeState(Found, State);
				}
			}
		};
		const auto Show = [&](uint32_t Part, bool bVisible)
		{
			const size_t Found = FindDescendant(Slot, Part);
			if (Found != Unplaceable)
			{
				Nodes[Found].bVisible = bVisible;
			}
			return Found;
		};
		const auto ShowMeter = [&](uint32_t Part, const std::optional<float>& Fill, float Hidden)
		{
			const bool bShown = Fill && *Fill != Hidden;
			const size_t Meter = Show(Part, bShown);
			if (bShown && Meter != Unplaceable)
			{
				Nodes[Meter].bHasMeterValue = true;
				Nodes[Meter].MeterValue = std::clamp(*Fill, 0.0f, 1.0f);
			}
		};
		SetSlotState(SlotEmptyState);
		Show(SlotSelectedElementId, false);
		// UIElement_UIItem::UpdateTooltip sets the slot's own tooltip.
		Nodes[Slot].Tooltip = Item.Tooltip;
		if (const size_t Name = FindDescendant(Slot, SlotNameElementId); Name != Unplaceable)
		{
			Nodes[Name].Text = Item.Name;
			Nodes[Name].bHasText = !Item.Name.empty();
		}
		const bool bFilled = Item.Icon && Icon != Unplaceable;
		if (bFilled)
		{
			SetSlotState(SlotFilledState);
			Nodes[Icon].Surface = Item.Icon;
			if (Selected != Unplaceable)
			{
				Nodes[Selected].bVisible = Item.bSelected;
			}
			Show(SlotOpenContainerElementId, Item.bOpenContainer);
			ShowMeter(SlotCapacityElementId, Item.CapacityFill, 0.0f);
			ShowMeter(SlotStructureElementId, Item.StructureFill, 1.0f);
		}
		// UpdateCooldownDisplay: only a slot with a structure bar shows cooldowns; one overlay for the stage, 10 to 90 for
		// stages 1 to 9 and 100 for 10 and up, the rest hidden (an empty slot's too).
		if (FindDescendant(Slot, SlotStructureElementId) != Unplaceable)
		{
			const int32_t Stage = bFilled ? std::min(Item.CooldownStage, SlotCooldownStages) : 0;
			for (int32_t Index = 1; Index <= SlotCooldownStages; ++Index)
			{
				Show(SlotFirstCooldownElementId + static_cast<uint32_t>(Index - 1), Stage == Index);
			}
		}
		ShowShortcutNumber(Slot, Item.ShortcutNumber, Item.bShortcutGhosted,
			Icon != Unplaceable && Nodes[Icon].State == SlotEmptyState);
	}

	// UIItem's SetShortcutNum: the badge hides for no number; otherwise it shows the number's image from the
	// badge's own image array (ghosted, or the empty-slot one while the icon is in its empty state), alpha-blended.
	void FUiPanel::ShowShortcutNumber(size_t Slot, int32_t Number, bool bGhosted, bool bEmpty)
	{
		const size_t Badge = FindDescendant(Slot, SlotShortcutNumberElementId);
		if (Badge == Unplaceable)
		{
			return;
		}
		if (Number < 0)
		{
			Nodes[Badge].bVisible = false;
			return;
		}
		const uint32_t ArrayName = bEmpty ? PropertyShortcutNumberEmptyImages
			: bGhosted ? PropertyShortcutNumberGhostedImages : PropertyShortcutNumberImages;
		const FUiLayoutProperty* Images = FindProperty(Nodes[Badge], ArrayName);
		if (!Images)
		{
			return;
		}
		if (static_cast<size_t>(Number) < Images->Words.size())
		{
			// SetMediaImage: the image alone, the element's media machine untouched.
			Nodes[Badge].bHasImage = Images->Words[static_cast<size_t>(Number)] != 0;
			Nodes[Badge].Image = {Images->Words[static_cast<size_t>(Number)], ImageDrawAlpha};
			Nodes[Badge].Surface = nullptr;
		}
		Nodes[Badge].bVisible = true;
	}

	bool FUiPanel::SetItemList(uint32_t ElementId, const FUiLayoutElement& ResolvedSlot,
		const std::vector<FUiItemSlot>& Slots)
	{
		FNode* Found = FindNode(ElementId);
		if (!Found || Found->bHasItems || !HasSanePlacement(ResolvedSlot)
			|| Slots.size() > static_cast<size_t>(MaximumPlacement))
		{
			return false;
		}
		const size_t List = static_cast<size_t>(Found - Nodes.data());
		const auto Word = [&](uint32_t Name)
		{
			const FUiLayoutProperty* Property = FindProperty(Nodes[List], Name);
			return Property ? Property->Word : 0u;
		};
		// The empty places after the entries: up to a place count set at run time; or, on a strip (all in one row)
		// that counts its own places, UpdateEmptySlots' places: as many whole places as the view has left after the
		// items, and, when none fit and the list asks for it, one after a full list.
		std::vector<FUiItemSlot> Places = Slots;
		const int32_t Cell = ResolvedSlot.Width.value_or(0);
		const std::optional<int32_t> SetPlaces = Nodes[List].ItemPlaces;
		if (SetPlaces && *SetPlaces >= 0)
		{
			if (*SetPlaces > MaximumPlacement)
			{
				return false;
			}
			Places.resize(std::max(Places.size(), static_cast<size_t>(*SetPlaces)));
		}
		else if ((SetPlaces ? static_cast<uint32_t>(*SetPlaces) : Word(PropertyItemListPlaces)) == 0xFFFFFFFFu &&
			Word(PropertyMaxColumns) == 0xFFFFFFFFu && Cell > 0)
		{
			const int64_t View = int64_t{Nodes[List].Box.X1} - Nodes[List].Box.X0 + 1;
			const int64_t Used = static_cast<int64_t>(Places.size()) * Cell;
			const int64_t Empty = Used < View ? (View - Used) / Cell : 0;
			Places.resize(Places.size() + static_cast<size_t>(Empty));
			if (Word(PropertyItemListTrailingEmpty) != 0u && !Places.empty() && Places.back().Icon)
			{
				Places.emplace_back();
			}
			if (Places.size() > static_cast<size_t>(MaximumPlacement))
			{
				return false;
			}
		}
		Nodes[List].bHasItems = true;
		SlotTemplates.push_back(std::make_unique<FUiLayoutElement>(ResolvedSlot));
		const FUiLayoutElement& Template = *SlotTemplates.back();
		// Creating nodes moves the node array, so the list is addressed by index from here.
		const FBox ListOriginal = Nodes[List].Original;
		const FBox ListCurrent = Nodes[List].Box;
		std::vector<size_t> Created;
		for (const FUiItemSlot& Item : Places)
		{
			const size_t Slot = Create(Template, ListOriginal, ListCurrent);
			if (Slot == Unplaceable)
			{
				return false;
			}
			FillSlot(Slot, Item);
			Nodes[Slot].Parent = List;
			Created.push_back(Slot);
		}
		Nodes[List].Children.insert(Nodes[List].Children.end(), Created.begin(), Created.end());
		Nodes[List].Slots = Created;
		SortChildren(List);
		if (!LayoutListSlots(List, Word(PropertyFillRows) != 0u))
		{
			return false;
		}
		// A list with only a horizontal scrollbar (a strip, as the loot window's) scrolls across.
		Nodes[List].bScrollsAcross = Word(PropertyHorizontalScrollbar) != 0u && Word(PropertyVerticalScrollbar) == 0u;
		SetListScroll(List, 0, 0.0f);
		const FBox ListBox = Nodes[List].Box;
		const size_t Horizontal = FindListScrollbar(List, true);
		if (Horizontal != Unplaceable && !Nodes[List].bScrollsAcross)
		{
			SetNodeScrollRange(Horizontal, ListBox.X1 - ListBox.X0 + 1, Nodes[List].ContentWidth, 0.0f);
		}
		return true;
	}

	// The list box's grid: columns up to the list's maximum (all in one row when it is negative), each
	// column as wide and each row as tall as its largest slot, filled across rows or down columns.
	bool FUiPanel::LayoutListSlots(size_t List, bool bFillRows)
	{
		const FUiLayoutProperty* ColumnLimit = FindProperty(Nodes[List], PropertyMaxColumns);
		const int32_t MaxColumns = ColumnLimit ? static_cast<int32_t>(ColumnLimit->Word) : 1;
		const std::vector<size_t>& Slots = Nodes[List].Slots;
		const int64_t Count = static_cast<int64_t>(Slots.size());
		const int64_t Columns = MaxColumns < 0 ? Count : std::min<int64_t>(std::max(MaxColumns, 1), Count);
		const int64_t Rows = MaxColumns < 0 ? (Count != 0 ? 1 : 0) : (Columns == 0 ? 0 : (Count + Columns - 1) / Columns);
		const auto CellOf = [&](int64_t Index)
		{
			return bFillRows ? std::pair<int64_t, int64_t>{Index % Columns, Index / Columns}
				: std::pair<int64_t, int64_t>{Index / Rows, Index % Rows};
		};
		std::vector<int64_t> ColumnWidths(static_cast<size_t>(Columns), 0);
		std::vector<int64_t> RowHeights(static_cast<size_t>(Rows), 0);
		for (int64_t Index = 0; Index < Count; ++Index)
		{
			const FBox& Box = Nodes[Slots[static_cast<size_t>(Index)]].Box;
			const auto [Column, Row] = CellOf(Index);
			ColumnWidths[static_cast<size_t>(Column)] = std::max<int64_t>(ColumnWidths[static_cast<size_t>(Column)], Box.X1 - Box.X0 + 1);
			RowHeights[static_cast<size_t>(Row)] = std::max<int64_t>(RowHeights[static_cast<size_t>(Row)], Box.Y1 - Box.Y0 + 1);
		}
		std::vector<int64_t> ColumnStarts(static_cast<size_t>(Columns) + 1, 0);
		std::vector<int64_t> RowStarts(static_cast<size_t>(Rows) + 1, 0);
		for (size_t Column = 0; Column < ColumnWidths.size(); ++Column)
		{
			ColumnStarts[Column + 1] = ColumnStarts[Column] + ColumnWidths[Column];
		}
		for (size_t Row = 0; Row < RowHeights.size(); ++Row)
		{
			RowStarts[Row + 1] = RowStarts[Row] + RowHeights[Row];
		}
		const int64_t ContentWidth = ColumnStarts.back();
		const int64_t ContentHeight = RowStarts.back();
		if (ContentWidth > MaximumPlacement || ContentHeight > MaximumPlacement)
		{
			return false;
		}
		Nodes[List].SlotOrigins.clear();
		for (int64_t Index = 0; Index < Count; ++Index)
		{
			const auto [Column, Row] = CellOf(Index);
			Nodes[List].SlotOrigins.emplace_back(static_cast<int32_t>(ColumnStarts[static_cast<size_t>(Column)]),
				static_cast<int32_t>(RowStarts[static_cast<size_t>(Row)]));
		}
		Nodes[List].ContentWidth = static_cast<int32_t>(ContentWidth);
		Nodes[List].ContentHeight = static_cast<int32_t>(ContentHeight);
		Nodes[List].ColumnCount = static_cast<int32_t>(Columns);
		Nodes[List].RowCount = static_cast<int32_t>(Rows);
		return true;
	}

	bool FUiPanel::SetTextList(uint32_t ElementId, const FUiLayoutElement& ResolvedEntry,
		const std::vector<std::u16string>& Texts, int32_t Selected)
	{
		if (!HasSanePlacement(ResolvedEntry) || Texts.size() > static_cast<size_t>(MaximumPlacement))
		{
			return false;
		}
		return FillListBox(ElementId, std::vector<const FUiLayoutElement*>(Texts.size(), &ResolvedEntry), &Texts,
			Selected);
	}

	bool FUiPanel::SetLayoutList(uint32_t ElementId, const std::vector<FUiLayoutElement>& ResolvedEntries,
		int32_t Selected, const FUiPanelResources* FitTextResources)
	{
		if (ResolvedEntries.size() > static_cast<size_t>(MaximumPlacement))
		{
			return false;
		}
		std::vector<const FUiLayoutElement*> Entries;
		Entries.reserve(ResolvedEntries.size());
		for (const FUiLayoutElement& Entry : ResolvedEntries)
		{
			if (!HasSanePlacement(Entry))
			{
				return false;
			}
			Entries.push_back(&Entry);
		}
		return FillListBox(ElementId, Entries, nullptr, Selected, FitTextResources);
	}

	size_t FUiPanel::FindRowField(size_t Row, uint32_t FieldId) const
	{
		return Nodes[Row].Element->Id == FieldId ? Row : FindDescendant(Row, FieldId);
	}

	FUiPanel::FNode* FUiPanel::FindListBox(uint32_t ElementId)
	{
		// The Options Config list shares its id with the Character Defaults button.
		FNode* List = FindNode(ElementId, TypeListBox);
		return List ? List : FindNode(ElementId);
	}

	bool FUiPanel::SetListRowImage(uint32_t ListId, size_t RowIndex, uint32_t FieldId, const FUiSurface& Surface)
	{
		const FNode* List = FindListBox(ListId);
		if (!List || RowIndex >= List->Slots.size())
		{
			return false;
		}
		const size_t Field = FindRowField(List->Slots[RowIndex], FieldId);
		if (Field == Unplaceable)
		{
			return false;
		}
		Nodes[Field].ImageOverride = &Surface;
		Nodes[Field].Image.DrawMode = ImageDrawAlpha;
		return true;
	}

	bool FUiPanel::SetListRowText(uint32_t ListId, size_t RowIndex, uint32_t FieldId, const std::u16string& Text)
	{
		const FNode* List = FindListBox(ListId);
		if (!List || RowIndex >= List->Slots.size())
		{
			return false;
		}
		const size_t Field = FindRowField(List->Slots[RowIndex], FieldId);
		if (Field == Unplaceable)
		{
			return false;
		}
		Nodes[Field].Text = Text;
		Nodes[Field].bHasText = true;
		return true;
	}

	bool FUiPanel::FillListBox(uint32_t ElementId, const std::vector<const FUiLayoutElement*>& Entries,
		const std::vector<std::u16string>* Texts, int32_t Selected, const FUiPanelResources* FitTextResources)
	{
		FNode* Found = FindListBox(ElementId);
		if (!Found || Found->bHasItems)
		{
			return false;
		}
		const size_t List = static_cast<size_t>(Found - Nodes.data());
		const auto Word = [&](uint32_t Name)
		{
			const FUiLayoutProperty* Property = FindProperty(Nodes[List], Name);
			return Property ? Property->Word : 0u;
		};
		const uint32_t NormalState = Word(PropertyListNormalState);
		const uint32_t SelectedState = Word(PropertyListSelectedState);
		Nodes[List].bHasItems = true;
		// Creating nodes moves the node array, so the list is addressed by index from here.
		const FBox ListOriginal = Nodes[List].Original;
		const FBox ListCurrent = Nodes[List].Box;
		std::vector<size_t> Created;
		Created.reserve(Entries.size());
		const FUiLayoutElement* PreviousSource = nullptr;
		const FUiLayoutElement* Template = nullptr;
		for (size_t Index = 0; Index < Entries.size(); ++Index)
		{
			if (Entries[Index] != PreviousSource)
			{
				PreviousSource = Entries[Index];
				SlotTemplates.push_back(std::make_unique<FUiLayoutElement>(*PreviousSource));
				Template = SlotTemplates.back().get();
			}
			const size_t Entry = Create(*Template, ListOriginal, ListCurrent);
			if (Entry == Unplaceable)
			{
				return false;
			}
			if (Texts)
			{
				Nodes[Entry].Text = (*Texts)[Index];
				Nodes[Entry].bHasText = true;
			}
			Nodes[Entry].Parent = List;
			const uint32_t State = static_cast<int32_t>(Index) == Selected ? SelectedState : NormalState;
			if (State != 0u)
			{
				ChangeState(Entry, State);
			}
			if (FitTextResources)
			{
				FitListText(Entry, *FitTextResources);
			}
			Created.push_back(Entry);
		}
		Nodes[List].Children.insert(Nodes[List].Children.end(), Created.begin(), Created.end());
		Nodes[List].Slots = Created;
		SortChildren(List);
		if (!LayoutListSlots(List, true))
		{
			return false;
		}
		Nodes[List].bScrollsAcross = false;
		SetListScroll(List, 0, 0.0f);
		return true;
	}

	bool FUiPanel::SetItemListPlaces(uint32_t ElementId, int32_t Places)
	{
		FNode* Found = FindNode(ElementId);
		if (!Found)
		{
			return false;
		}
		Found->ItemPlaces = Places;
		return true;
	}

	// Each slot at its grid place less the scroll, and the scrolling scrollbar at its position.
	void FUiPanel::PlaceSlots(size_t List)
	{
		const bool bAcross = Nodes[List].bScrollsAcross;
		const int32_t Across = bAcross ? Nodes[List].ScrollOffset : 0;
		const int32_t Down = bAcross ? 0 : Nodes[List].ScrollOffset;
		for (size_t Index = 0; Index < Nodes[List].Slots.size() && Index < Nodes[List].SlotOrigins.size(); ++Index)
		{
			const std::pair<int32_t, int32_t> Origin = Nodes[List].SlotOrigins[Index];
			MoveTo(Nodes[List].Slots[Index], Origin.first - Across, Origin.second - Down);
		}
		const size_t Bar = FindListScrollbar(List, bAcross);
		if (Bar != Unplaceable)
		{
			SetNodeScrollRange(Bar, GetScrollView(List), GetScrollContent(List), Nodes[List].ScrollPosition);
		}
	}

	// The list's offset, and its scrollbar's position: the offset's share of the room the content has to
	// move (UpdateScrollbarPosition: 0 when it fits), or the position a thumb drag set.
	void FUiPanel::SetListScroll(size_t List, int32_t Offset, float Position)
	{
		Nodes[List].ScrollOffset = Offset;
		Nodes[List].ScrollPosition = Position;
		PlaceSlots(List);
	}

	bool FUiPanel::ScrollItemList(uint32_t ElementId, int32_t Pixels)
	{
		FNode* Found = FindListBox(ElementId);
		if (!Found || !(Found->bHasItems || Found->bHasLog))
		{
			return false;
		}
		const size_t List = static_cast<size_t>(Found - Nodes.data());
		const int32_t View = GetScrollView(List);
		const int64_t Room = std::max<int64_t>(int64_t{GetScrollContent(List)} - View, 0);
		const int32_t Offset = static_cast<int32_t>(std::clamp<int64_t>(int64_t{Nodes[List].ScrollOffset} + Pixels, 0, Room));
		if (Offset == Nodes[List].ScrollOffset)
		{
			return false;
		}
		SetListScroll(List, Offset, Room > 0 ? static_cast<float>(static_cast<double>(Offset) / static_cast<double>(Room)) : 0.0f);
		return true;
	}

	bool FUiPanel::RevealItemListRow(uint32_t ElementId, size_t Index)
	{
		const FNode* Found = FindListBox(ElementId);
		if (!Found || Index >= Found->Slots.size() || Index >= Found->SlotOrigins.size())
		{
			return false;
		}
		const size_t List = static_cast<size_t>(Found - Nodes.data());
		const FBox& Row = Nodes[Found->Slots[Index]].Box;
		const bool bAcross = Found->bScrollsAcross;
		const int32_t Start = bAcross ? Found->SlotOrigins[Index].first : Found->SlotOrigins[Index].second;
		const int32_t View = GetScrollView(List);
		const int32_t Length = bAcross ? Row.X1 - Row.X0 + 1 : Row.Y1 - Row.Y0 + 1;
		const int32_t Earliest = std::max(Start - std::max(View - Length, 0), 0);
		const int32_t Desired = std::clamp(Found->ScrollOffset, Earliest, Start);
		return ScrollItemList(ElementId, Desired - Found->ScrollOffset);
	}

	int32_t FUiPanel::GetItemListScroll(uint32_t ElementId) const
	{
		for (const FNode& Node : Nodes)
		{
			if (Node.Element->Id == ElementId && (Node.bHasItems || Node.bHasLog))
			{
				return Node.ScrollOffset;
			}
		}
		return 0;
	}
}
