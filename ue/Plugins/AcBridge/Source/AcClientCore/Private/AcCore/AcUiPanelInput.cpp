#include "AcCore/AcUiPanel.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

// Retail's pointer over a window (re/wire/ui-input.md): which element the pointer has entered, the press
// that captures it, button hover and press states, scrollbar arrows, tracks and thumbs, the wheel, and the
// drag-over marks an item slot shows.
namespace AcCore
{
	static constexpr size_t NoNode = static_cast<size_t>(-1);
	static constexpr uint32_t TypeButton = 0x01;
	static constexpr uint32_t TypeScrollbar = 0x0B;
	static constexpr uint32_t TypeItemSlot = 0x10000032;
	static constexpr uint32_t TypeOptionCheckbox = 0x10000035;
	// The options page's slider (UIOption_Slider's element class): a scrollbar with a thumb (re/wire/ui-options.md).
	static constexpr uint32_t TypeOptionSlider = 0x10000037;
	static constexpr uint32_t TypeEffectsIndicator = 0x10000002;
	static constexpr uint32_t TypeBurdenIndicator = 0x10000001;
	static constexpr uint32_t TypeLinkIndicator = 0x10000003;
	static constexpr uint32_t TypeMiniGameIndicator = 0x10000004;
	static constexpr uint32_t TypeVitaeIndicator = 0x10000006;
	static constexpr uint32_t PropertyToggle = 0x0B;
	static constexpr uint32_t PropertyGhosted = 0x0D;
	static constexpr uint32_t PropertyHighlighted = 0x0E;
	static constexpr uint32_t PropertyHotButton = 0x0F;
	static constexpr uint32_t PropertyHotFirstInterval = 0x10;
	static constexpr uint32_t PropertyHotInterval = 0x11;
	static constexpr uint32_t PropertyRollover = 0x13;
	static constexpr uint32_t PropertyHorizontalScrollbar = 0x71;
	static constexpr uint32_t PropertyVerticalScrollbar = 0x72;
	static constexpr uint32_t PropertyIncrementButton = 0x77;
	static constexpr uint32_t PropertyDecrementButton = 0x78;
	static constexpr uint32_t PropertyHorizontal = 0x7B;
	static constexpr uint32_t PropertyMoveToTouched = 0x7C;
	// An element's tooltip (re/wire/ui-tooltips.md): its template element and layout, its text, and its hover delay.
	static constexpr uint32_t PropertyTooltipTemplate = 0x47;
	static constexpr uint32_t PropertyTooltipLayout = 0x48;
	static constexpr uint32_t PropertyTooltipText = 0x49;
	static constexpr uint32_t PropertyTooltipDelay = 0x50;
	static constexpr uint32_t ThumbElementId = 1;
	static constexpr uint32_t SlotDragAcceptElementId = 0x1000045A;
	static constexpr uint32_t SlotGhostedElementId = 0x10000349;
	// Scrollbar::SetupDefaultHotClick: a hot button's first repeat and the repeats after it, in seconds,
	// where its descriptor gives none.
	static constexpr float DefaultHotFirstInterval = 0.5f;
	static constexpr float DefaultHotInterval = 0.125f;
	// A thumb drag lets go of the bar while the pointer is this far beside it.
	static constexpr int32_t ThumbDragReach = 100;

	static bool Contains(const FUiRect& Rect, int32_t X, int32_t Y)
	{
		return X >= Rect.Left && X < Rect.Right && Y >= Rect.Top && Y < Rect.Bottom;
	}

	static bool HasState(const FUiLayoutElement& Element, uint32_t State)
	{
		return std::any_of(Element.States.begin(), Element.States.end(),
			[State](const FUiLayoutState& Candidate) { return Candidate.Id == State; });
	}

	bool FUiPanel::IsButton(size_t Node) const
	{
		const uint32_t Type = Nodes[Node].Element->Type;
		return Type == TypeButton || Type == TypeScrollbar || Type == TypeOptionCheckbox || IsIndicatorButton(Node);
	}

	void FUiPanel::RegisterTabButton(uint32_t ElementId)
	{
		if (ElementId && std::find(TabButtons.begin(), TabButtons.end(), ElementId) == TabButtons.end())
		{
			TabButtons.push_back(ElementId);
		}
	}

	bool FUiPanel::IsTabButton(size_t Node) const
	{
		return std::find(TabButtons.begin(), TabButtons.end(), Nodes[Node].Element->Id) != TabButtons.end();
	}

	bool FUiPanel::IsIndicatorButton(size_t Node) const
	{
		const uint32_t Type = Nodes[Node].Element->Type;
		return Type == TypeBurdenIndicator || Type == TypeEffectsIndicator || Type == TypeLinkIndicator ||
			Type == TypeMiniGameIndicator || Type == TypeVitaeIndicator;
	}

	bool FUiPanel::IsGhosted(size_t Node) const
	{
		// SetGhosted's value wins outright; otherwise the element's own attribute, then the layout's property.
		if (Nodes[Node].GhostOverride)
		{
			return *Nodes[Node].GhostOverride;
		}
		return IsGhostedByAttribute(Node);
	}

	// UIElement::InqProperty: the element's own attribute, then its current state's, then its base state's.
	bool FUiPanel::IsGhostedByAttribute(size_t Node) const
	{
		if (Nodes[Node].GhostAttribute)
		{
			return *Nodes[Node].GhostAttribute;
		}
		const FUiLayoutProperty* Ghosted = FindProperty(Nodes[Node], PropertyGhosted);
		return Ghosted && Ghosted->Word;
	}

	// Button::SetState with 0x0D or 1: it writes the ghosted attribute when it differs.
	bool FUiPanel::SetChildGhosted(uint32_t ParentId, uint32_t ChildId, bool bGhosted)
	{
		const FNode* Parent = FindNode(ParentId);
		const size_t Child = Parent ? FindChild(static_cast<size_t>(Parent - Nodes.data()), ChildId) : NoNode;
		if (Child == NoNode || !IsButton(Child) || IsGhostedByAttribute(Child) == bGhosted)
		{
			return false;
		}
		Nodes[Child].GhostAttribute = bGhosted;
		UpdateButton(Child);
		return true;
	}

	// A tab takes the pointer even when its layout element is text. Other images and labels let it through.
	size_t FUiPanel::HitPointer() const
	{
		size_t Hit = NoNode;
		if (!bPointerInside)
		{
			return Hit;
		}
		VisitShown([&](size_t Node, const FUiRect&, const FUiRect& Clip)
		{
			if (Contains(Clip, PointerX, PointerY) &&
				(IsButton(Node) || Nodes[Node].Element->Type == TypeItemSlot || IsTabButton(Node)))
			{
				Hit = Node;
			}
		});
		return Hit;
	}

	bool FUiPanel::TakesPointerAt(int32_t X, int32_t Y) const
	{
		bool bTakes = false;
		VisitShown([&](size_t Node, const FUiRect&, const FUiRect& Clip)
		{
			// UIElement::GetShouldBeMouseVisible: a button always, anything with tooltip text (an item slot carries one).
			if (!bTakes && Contains(Clip, X, Y) && (IsButton(Node) || Nodes[Node].Element->Type == TypeItemSlot || IsTabButton(Node) ||
				!Nodes[Node].Tooltip.empty() || FindProperty(Nodes[Node], PropertyTooltipText)))
			{
				bTakes = true;
			}
		});
		return bTakes;
	}

	// UIElementManager::SwitchMouseOver: while a press holds the capture, only the captured element can be
	// entered, and only while it is the hit.
	bool FUiPanel::Enter(size_t Hit)
	{
		const size_t Entered = CapturedNode == NoNode ? Hit : Hit == CapturedNode ? CapturedNode : NoNode;
		if (Entered == EnteredNode)
		{
			return false;
		}
		const size_t Left = EnteredNode;
		EnteredNode = Entered;
		if (Left != NoNode && IsButton(Left))
		{
			UpdateButton(Left);
		}
		if (Entered != NoNode && IsButton(Entered))
		{
			UpdateButton(Entered);
		}
		return true;
	}

	// Button::UpdateState: ghosted shows 0x0D; otherwise 1 (6 when on), plus 2 while pressed with the
	// pointer over it, or plus 1 while pressed with the pointer off it or hovered when it rolls over; a
	// state the descriptor lacks leaves the current one.
	void FUiPanel::UpdateButton(size_t Node)
	{
		const auto Word = [&](uint32_t Name)
		{
			const FUiLayoutProperty* Property = FindProperty(Nodes[Node], Name);
			return Property ? Property->Word : 0u;
		};
		const bool bOver = Node == EnteredNode;
		const bool bPressed = Nodes[Node].bPressed;
		const bool bOn = Nodes[Node].Highlighted ? *Nodes[Node].Highlighted : Word(PropertyHighlighted) != 0;
		uint32_t State = PropertyGhosted;
		if (!IsGhosted(Node))
		{
			State = (bOn ? 6u : 1u) + (bPressed && bOver ? 2u : bPressed || (Word(PropertyRollover) && bOver) ? 1u : 0u);
			if (Nodes[Node].IndicatorState && State == 1u)
			{
				State = *Nodes[Node].IndicatorState;
			}
		}
		if (HasState(*Nodes[Node].Element, State))
		{
			ChangeState(Node, State);
		}
	}

	size_t FUiPanel::FindListScrollbar(size_t List, bool bHorizontal) const
	{
		const FUiLayoutProperty* Bar = FindProperty(Nodes[List], bHorizontal ? PropertyHorizontalScrollbar
			: PropertyVerticalScrollbar);
		if (!Bar || Bar->Word == 0u)
		{
			return NoNode;
		}
		const auto Matches = [Id = Bar->Word](const FNode& Node)
		{
			return Node.Element->Type == TypeScrollbar && Node.Element->Id == Id;
		};
		// Pages such as Chat and Config can each have a scrollbar of the same ID next to their list.
		const size_t Parent = Nodes[List].Parent;
		if (Parent != NoNode)
		{
			for (size_t Child : Nodes[Parent].Children)
			{
				if (Matches(Nodes[Child]))
				{
					return Child;
				}
			}
		}
		const auto Found = std::find_if(Nodes.begin(), Nodes.end(), Matches);
		return Found == Nodes.end() ? NoNode : static_cast<size_t>(Found - Nodes.begin());
	}

	size_t FUiPanel::FindScrolledList(size_t Scrollbar) const
	{
		for (size_t Node = 0; Node < Nodes.size(); ++Node)
		{
			const bool bScrolls = Nodes[Node].bHasItems || Nodes[Node].bHasLog;
			if (bScrolls && FindListScrollbar(Node, Nodes[Node].bScrollsAcross) == Scrollbar)
			{
				return Node;
			}
		}
		return NoNode;
	}

	int32_t FUiPanel::GetScrollView(size_t List) const
	{
		const FBox& Box = Nodes[List].Box;
		return Nodes[List].bScrollsAcross ? Box.X1 - Box.X0 + 1 : Box.Y1 - Box.Y0 + 1;
	}

	int32_t FUiPanel::GetScrollContent(size_t List) const
	{
		return Nodes[List].bScrollsAcross ? Nodes[List].ContentWidth : Nodes[List].ContentHeight;
	}

	// ListBox's line step: the content over its rows (its columns, across), at most the view. A text log's
	// (InqScrollDelta): the height of the line at the view's top, at most the view.
	int32_t FUiPanel::GetLineStep(size_t List) const
	{
		const int32_t View = GetScrollView(List);
		if (Nodes[List].bScrollsAcross)
		{
			return Nodes[List].ColumnCount > 0 ? std::min(Nodes[List].ContentWidth / Nodes[List].ColumnCount, View) : 0;
		}
		if (Nodes[List].bHasLog)
		{
			const int32_t Line = GetLogLineAt(List, Nodes[List].ScrollOffset);
			return Line < 0 ? 0 : std::min(Nodes[List].LogLines[static_cast<size_t>(Line)].Height, View);
		}
		return Nodes[List].RowCount > 0 ? std::min(Nodes[List].ContentHeight / Nodes[List].RowCount, View) : 0;
	}

	bool FUiPanel::GetScrollbarThumb(size_t Scrollbar, FUiRect& OutThumb) const
	{
		const size_t Thumb = FindChild(Scrollbar, ThumbElementId);
		bool bFound = false;
		VisitShown([&](size_t Node, const FUiRect& Box, const FUiRect&)
		{
			if (Node == Thumb)
			{
				OutThumb = Box;
				bFound = true;
			}
		});
		return Thumb != NoNode && bFound;
	}

	// A hot button's click: an arrow steps its list a line (the increment arrow toward the top), the track
	// pages it toward the pointer (nothing while the pointer is on the thumb).
	void FUiPanel::Fire(size_t Node)
	{
		const size_t Parent = Nodes[Node].Parent;
		const bool bArrow = Parent != NoNode && Nodes[Parent].Element->Type == TypeScrollbar;
		const size_t Scrollbar = bArrow ? Parent : Node;
		const size_t List = Nodes[Scrollbar].Element->Type == TypeScrollbar ? FindScrolledList(Scrollbar) : NoNode;
		if (List == NoNode)
		{
			return;
		}
		int32_t Step = 0;
		if (bArrow)
		{
			const FUiLayoutProperty* Increment = FindProperty(Nodes[Parent], PropertyIncrementButton);
			const FUiLayoutProperty* Decrement = FindProperty(Nodes[Parent], PropertyDecrementButton);
			const uint32_t Id = Nodes[Node].Element->Id;
			Step = Increment && Increment->Word == Id ? -GetLineStep(List) : Decrement && Decrement->Word == Id ? GetLineStep(List) : 0;
		}
		else
		{
			FUiRect Thumb;
			const int32_t View = GetScrollView(List);
			if (GetScrollbarThumb(Scrollbar, Thumb))
			{
				// Retail compares with the thumb's top plus its height, so the first pixel below the thumb
				// still counts as on it (HandlePageClick); across, with its left plus its width.
				// A text log pages by the view less a line (at least a line).
				const int32_t Page = Nodes[List].bHasLog ? std::max(View - GetLineStep(List), GetLineStep(List)) : View;
				const bool bAcross = Nodes[List].bScrollsAcross;
				const int32_t Pointer = bAcross ? PointerX : PointerY;
				const int32_t Start = bAcross ? Thumb.Left : Thumb.Top;
				const int32_t End = bAcross ? Thumb.Right : Thumb.Bottom;
				Step = Pointer < Start ? -Page : Pointer > End ? Page : 0;
			}
		}
		if (Step != 0)
		{
			ScrollItemList(Nodes[List].Element->Id, Step);
		}
	}

	// Scrollbar's thumb drag: relative to where it began, clamped to the track; the list follows at
	// trunc((E - V) * p). Beside the bar by more than the reach, both snap back until the pointer returns.
	bool FUiPanel::DragThumb()
	{
		if (DragScrollbar == NoNode || CapturedNode == NoNode)
		{
			return false;
		}
		const size_t List = FindScrolledList(DragScrollbar);
		FUiRect Bar;
		bool bShown = false;
		VisitShown([&](size_t Node, const FUiRect& Box, const FUiRect&)
		{
			if (Node == DragScrollbar)
			{
				Bar = Box;
				bShown = true;
			}
		});
		if (List == NoNode || !bShown)
		{
			return false;
		}
		const FUiLayoutProperty* Horizontal = FindProperty(Nodes[DragScrollbar], PropertyHorizontal);
		const bool bHorizontal = Horizontal && Horizontal->Word;
		const int32_t Beside = bHorizontal ? PointerY - Bar.Top : PointerX - Bar.Left;
		const int32_t Room = GetScrollContent(List) - GetScrollView(List);
		const auto Apply = [&](float Position)
		{
			const int32_t Offset = static_cast<int32_t>(std::trunc(static_cast<double>(Room) * Position));
			const bool bMoved = Offset != Nodes[List].ScrollOffset || Position != Nodes[List].ScrollPosition;
			SetListScroll(List, Offset, Position);
			return bMoved;
		};
		if (std::abs(Beside) > ThumbDragReach)
		{
			const bool bMoved = bDragActive && Apply(DragReset);
			bDragActive = false;
			return bMoved;
		}
		// The active length: the track between the arrows less the thumb.
		const auto Length = [&](size_t Node)
		{
			if (Node == NoNode)
			{
				return 0;
			}
			const FBox& Box = Nodes[Node].Box;
			return bHorizontal ? Box.X1 - Box.X0 + 1 : Box.Y1 - Box.Y0 + 1;
		};
		const auto Arrow = [&](uint32_t Name)
		{
			const FUiLayoutProperty* Property = FindProperty(Nodes[DragScrollbar], Name);
			return Length(Property ? FindChild(DragScrollbar, Property->Word) : NoNode);
		};
		const int32_t Active = Length(DragScrollbar) - Arrow(PropertyIncrementButton) - Arrow(PropertyDecrementButton)
			- Length(FindChild(DragScrollbar, ThumbElementId));
		const int32_t Along = (bHorizontal ? PointerX : PointerY) - DragStart;
		const float Position = Active != 0 ? DragReset + static_cast<float>(Along) / static_cast<float>(Active) : 0.0f;
		bDragActive = true;
		return Apply(std::clamp(Position, 0.0f, 1.0f));
	}

	bool FUiPanel::MovePointer(int32_t X, int32_t Y)
	{
		PointerX = X;
		PointerY = Y;
		bPointerInside = true;
		const bool bDragged = DragThumb();
		return Enter(HitPointer()) || bDragged;
	}

	bool FUiPanel::LeavePointer()
	{
		bPointerInside = false;
		return Enter(HitPointer());
	}

	uint32_t FUiPanel::PressPointer(double Now)
	{
		if (CapturedNode != NoNode)
		{
			return 0;
		}
		// Release clears the entered element, even if the pointer stays over the button.
		Enter(HitPointer());
		if (EnteredNode == NoNode)
		{
			return 0;
		}
		CapturedNode = EnteredNode;
		const size_t Node = CapturedNode;
		if (!IsButton(Node))
		{
			return Nodes[Node].Element->Id;
		}
		const auto Property = [&](uint32_t Name) { return FindProperty(Nodes[Node], Name); };
		const size_t Parent = Nodes[Node].Parent;
		const bool bInBar = Parent != NoNode && Nodes[Parent].Element->Type == TypeScrollbar;
		if (bInBar && Nodes[Node].Element->Id == ThumbElementId)
		{
			// A thumb drags without its pressed look: retail keeps it hovered (observed).
			const FUiLayoutProperty* Horizontal = FindProperty(Nodes[Parent], PropertyHorizontal);
			const size_t List = FindScrolledList(Parent);
			DragScrollbar = Parent;
			DragStart = Horizontal && Horizontal->Word ? PointerX : PointerY;
			DragReset = List != NoNode ? Nodes[List].ScrollPosition : 0.0f;
			bDragActive = true;
			return Nodes[Node].Element->Id;
		}
		Nodes[Node].bPressed = true;
		UpdateButton(Node);
		// Arrows and the track repeat while held (the track unless it jumps to the pointer).
		const FUiLayoutProperty* Hot = Property(PropertyHotButton);
		const FUiLayoutProperty* Jumps = Property(PropertyMoveToTouched);
		const bool bHot = (Hot && Hot->Word) || bInBar
			|| (Nodes[Node].Element->Type == TypeScrollbar && !(Jumps && Jumps->Word));
		if (bHot && !IsGhosted(Node))
		{
			const FUiLayoutProperty* First = Property(PropertyHotFirstInterval);
			Nodes[Node].bHot = true;
			Nodes[Node].NextRepeat = Now + (First ? First->Float : DefaultHotFirstInterval);
			Fire(Node);
			Enter(HitPointer());
		}
		return Nodes[Node].Element->Id;
	}

	bool FUiPanel::HasEnabledButtonPress() const
	{
		const size_t Node = CapturedNode;
		return Node != NoNode && IsButton(Node) && Nodes[Node].bPressed && !IsGhosted(Node);
	}

	uint32_t FUiPanel::ReleasePointer()
	{
		const size_t Node = CapturedNode;
		if (Node == NoNode)
		{
			return 0;
		}
		uint32_t Clicked = 0;
		if (IsButton(Node))
		{
			const auto Word = [&](uint32_t Name)
			{
				const FUiLayoutProperty* Property = FindProperty(Nodes[Node], Name);
				return Property ? Property->Word : 0u;
			};
			if (Nodes[Node].bPressed && EnteredNode == Node && !IsGhosted(Node))
			{
				Clicked = Nodes[Node].Element->Id;
				if (Word(PropertyToggle))
				{
					const bool bOn = Nodes[Node].Highlighted ? *Nodes[Node].Highlighted : Word(PropertyHighlighted) != 0;
					Nodes[Node].Highlighted = !bOn;
				}
			}
			Nodes[Node].bPressed = false;
			Nodes[Node].bHot = false;
		}
		else if (EnteredNode == Node && IsTabButton(Node) && !IsGhosted(Node))
		{
			Clicked = Nodes[Node].Element->Id;
		}
		DragScrollbar = NoNode;
		bDragActive = false;
		CapturedNode = NoNode;
		// Releasing the capture leaves nothing entered until the pointer next moves or presses (a thumb
		// released under the pointer shows at rest).
		Enter(NoNode);
		if (IsButton(Node))
		{
			UpdateButton(Node);
		}
		return Clicked;
	}

	// Button::ListenToGlobalMessage: the repeats wait while the pointer is off the button and come at
	// once on its return; each one advances the deadline from the last.
	void FUiPanel::UpdatePointer(double Now)
	{
		const size_t Node = CapturedNode;
		if (Node == NoNode || !Nodes[Node].bHot)
		{
			return;
		}
		// A button ghosted while held stops repeating.
		if (IsGhosted(Node))
		{
			Nodes[Node].bHot = false;
			return;
		}
		if (EnteredNode != Node)
		{
			if (Now > Nodes[Node].NextRepeat)
			{
				Nodes[Node].NextRepeat = Now;
			}
			return;
		}
		if (Now >= Nodes[Node].NextRepeat)
		{
			const FUiLayoutProperty* Interval = FindProperty(Nodes[Node], PropertyHotInterval);
			Nodes[Node].NextRepeat += Interval ? Interval->Float : DefaultHotInterval;
			Fire(Node);
			Enter(HitPointer());
		}
	}

	// The wheel scrolls the list under the pointer a line per notch (not when on its scrollbar).
	bool FUiPanel::WheelPointer(int32_t Notches)
	{
		size_t List = NoNode;
		VisitShown([&](size_t Node, const FUiRect&, const FUiRect& Clip)
		{
			if ((Nodes[Node].bHasItems || Nodes[Node].bHasLog) && FindProperty(Nodes[Node], PropertyVerticalScrollbar) && bPointerInside
				&& Contains(Clip, PointerX, PointerY))
			{
				List = Node;
			}
		});
		bool bMoved = false;
		for (int32_t Notch = 0; List != NoNode && Notch < std::abs(Notches); ++Notch)
		{
			bMoved |= ScrollItemList(Nodes[List].Element->Id, Notches > 0 ? -GetLineStep(List) : GetLineStep(List));
		}
		if (bMoved)
		{
			Enter(HitPointer());
		}
		return bMoved;
	}

	bool FUiPanel::SetGhosted(uint32_t ElementId, bool bGhosted)
	{
		FNode* Found = FindNode(ElementId);
		if (!Found)
		{
			return false;
		}
		Found->GhostOverride = bGhosted;
		const size_t Node = static_cast<size_t>(Found - Nodes.data());
		if (IsButton(Node))
		{
			UpdateButton(Node);
		}
		return true;
	}

	bool FUiPanel::SetHighlighted(uint32_t ElementId, bool bHighlighted)
	{
		FNode* Found = FindNode(ElementId);
		if (!Found)
		{
			return false;
		}
		Found->Highlighted = bHighlighted;
		const size_t Node = static_cast<size_t>(Found - Nodes.data());
		if (IsButton(Node))
		{
			UpdateButton(Node);
		}
		return true;
	}

	bool FUiPanel::SetListRowControl(uint32_t ListId, size_t RowIndex, uint32_t FieldId,
		const FUiListRowControl& Control)
	{
		const FNode* List = FindListBox(ListId);
		if (!List || RowIndex >= List->Slots.size())
		{
			return false;
		}
		const size_t Field = FindRowField(List->Slots[RowIndex], FieldId);
		if (Field == NoNode || (Control.SliderPosition && Nodes[Field].Element->Type != TypeScrollbar &&
			Nodes[Field].Element->Type != TypeOptionSlider))
		{
			return false;
		}
		FNode& Node = Nodes[Field];
		if (Control.Highlighted)
		{
			Node.Highlighted = *Control.Highlighted;
		}
		if (Control.Ghosted)
		{
			Node.GhostOverride = *Control.Ghosted;
		}
		if (Control.Tooltip)
		{
			Node.Tooltip = *Control.Tooltip;
		}
		if (Control.ImageOverride)
		{
			Node.ImageOverride = *Control.ImageOverride;
			Node.ImageOverrideMode = Node.ImageOverride ? std::optional<EUiBlitMode>{EUiBlitMode::BlendColor} : std::nullopt;
		}
		if ((Control.Highlighted || Control.Ghosted) && IsButton(Field))
		{
			UpdateButton(Field);
		}
		if (Control.SliderPosition)
		{
			// An unpaired scrollbar is a slider. Use the same fixed range as a named slider.
			SetNodeScrollRange(Field, 1, 2, std::clamp(*Control.SliderPosition, 0.0f, 1.0f));
		}
		return true;
	}

	size_t FUiPanel::FindListSlotPart(uint32_t ListId, size_t Index, uint32_t PartId)
	{
		FNode* List = FindNode(ListId);
		if (!List || !List->bHasItems || Index >= List->Slots.size())
		{
			return NoNode;
		}
		return FindDescendant(List->Slots[Index], PartId);
	}

	bool FUiPanel::SetItemSlotDragState(uint32_t ListId, size_t Index, uint32_t State)
	{
		const size_t Part = FindListSlotPart(ListId, Index, SlotDragAcceptElementId);
		if (Part == NoNode)
		{
			return false;
		}
		ChangeState(Part, State);
		return true;
	}

	bool FUiPanel::SetItemSlotGhosted(uint32_t ListId, size_t Index, bool bGhosted)
	{
		const size_t Part = FindListSlotPart(ListId, Index, SlotGhostedElementId);
		if (Part == NoNode)
		{
			return false;
		}
		Nodes[Part].bVisible = bGhosted;
		return true;
	}

	bool FUiPanel::SetTooltip(uint32_t ElementId, const std::u16string& Text)
	{
		FNode* Found = FindNode(ElementId);
		if (!Found)
		{
			return false;
		}
		Found->Tooltip = Text;
		return true;
	}

	// UIElement::StartTooltipAtMouse: code's text, else the layout's StringInfo 0x49; the template is element 0x47 of
	// layout 0x48 (retail's element without 0x48 uses its own layout; the standard template stands in here).
	bool FUiPanel::FindPointerTooltip(const FUiPanelResources& Resources, FUiTooltip& OutTooltip) const
	{
		if (!bPointerInside)
		{
			return false;
		}
		std::vector<std::pair<size_t, FUiRect>> Under;
		VisitShown([&](size_t Node, const FUiRect&, const FUiRect& Clip)
		{
			if (Contains(Clip, PointerX, PointerY))
			{
				Under.emplace_back(Node, Clip);
			}
		});
		const auto TextOf = [&](const FNode& Node)
		{
			if (!Node.Tooltip.empty())
			{
				return Node.Tooltip;
			}
			std::u16string Truncated = FindTruncationTooltip(Node, Resources);
			if (!Truncated.empty())
			{
				return Truncated;
			}
			const FUiLayoutProperty* Text = FindProperty(Node, PropertyTooltipText);
			if (!Text)
			{
				return std::u16string();
			}
			if (!Text->InlineText.empty())
			{
				return Text->InlineText;
			}
			return Text->StringId && Resources.FindString ? Resources.FindString(Text->StringId, Text->TableId)
				: std::u16string();
		};
		// The last element drawn under the pointer is the topmost.
		for (auto It = Under.rbegin(); It != Under.rend(); ++It)
		{
			const FNode& Node = Nodes[It->first];
			std::u16string Text = TextOf(Node);
			if (Text.empty())
			{
				continue;
			}
			OutTooltip = FUiTooltip();
			OutTooltip.Text = std::move(Text);
			if (const FUiLayoutProperty* Template = FindProperty(Node, PropertyTooltipTemplate))
			{
				OutTooltip.TemplateElementId = Template->Word;
			}
			if (const FUiLayoutProperty* Layout = FindProperty(Node, PropertyTooltipLayout))
			{
				OutTooltip.TemplateLayoutId = Layout->Word;
			}
			if (const FUiLayoutProperty* Delay = FindProperty(Node, PropertyTooltipDelay))
			{
				OutTooltip.HoverDelay = Delay->Float;
			}
			OutTooltip.OwnerElementId = Node.Element->Id;
			OutTooltip.OwnerBox = It->second;
			return true;
		}
		return false;
	}
}
