#include "AcCore/AcUiPanel.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <set>
#include <utility>

namespace AcCore
{
	static constexpr uint32_t PlacementX = 0x02;
	static constexpr uint32_t PassToChildren = 0x01;
	static constexpr uint32_t TypeText = 0x0C;
	static constexpr uint32_t TypeActionKeyMapping = 0x10000034;
	static constexpr uint32_t TypeMeter = 0x07;
	static constexpr uint32_t TypeScrollbar = 0x0B;
	static constexpr uint32_t PropertyGhosted = 0x0D;
	static constexpr uint32_t PropertyHighlighted = 0x0E;
	static constexpr uint32_t PropertyIncrementButton = 0x77;
	static constexpr uint32_t PropertyDecrementButton = 0x78;
	static constexpr uint32_t PropertyHideWhenDisabled = 0x79;
	static constexpr uint32_t PropertyHorizontal = 0x7B;
	static constexpr uint32_t PropertyProportional = 0x82;
	static constexpr uint32_t PropertyMinimumThumb = 0x89;
	static constexpr uint32_t ScrollbarThumbElementId = 1;
	static constexpr uint32_t ScrollbarLeadingFillElementId = 4;
	static constexpr uint32_t ScrollbarUpperFillElementId = 5;
	static constexpr uint32_t ScrollbarTrailingFillElementId = 6;
	static constexpr uint32_t ScrollbarLowerFillElementId = 7;
	static constexpr uint32_t PropertyHidden = 0x3B;
	static constexpr uint32_t PropertyImageTileOffsetX = 0x54;
	static constexpr uint32_t PropertyImageTileOffsetY = 0x55;
	static constexpr uint32_t MeterFillElementId = 2;
	static constexpr uint32_t PropertyMaxHeight = 0x3C;
	static constexpr uint32_t PropertyMaxWidth = 0x3D;
	static constexpr uint32_t PropertyMinHeight = 0x3E;
	static constexpr uint32_t PropertyMinWidth = 0x3F;
	static constexpr uint32_t PropertyDrawAfterChildren = 0x53;
	static constexpr uint32_t PropertyObjectMode = 0xCD;
	static constexpr uint32_t ObjectModeRegionSurface = 3;
	static constexpr uint32_t PropertyFrameMeter = 0x67;
	static constexpr uint32_t PropertySlideMeter = 0x68;
	static constexpr uint32_t PropertyMeterValue = 0x69;
	static constexpr uint32_t PropertyMeterDirection = 0x6F;
	static constexpr unsigned MaximumBaseDepth = 64;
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

	// ---- Descriptor resolution -------------------------------------------------------------

	static const FUiLayoutElement* FindDescendant(const std::vector<FUiLayoutElement>& Elements, uint32_t Key)
	{
		for (const FUiLayoutElement& Element : Elements)
		{
			if (Element.Key == Key)
			{
				return &Element;
			}
		}
		for (const FUiLayoutElement& Element : Elements)
		{
			if (const FUiLayoutElement* Found = FindDescendant(Element.Children, Key))
			{
				return Found;
			}
		}
		return nullptr;
	}

	// A state's media in order; a state built with images alone plays them in order.
	static std::vector<FUiLayoutMedia> MediaOf(const FUiLayoutState& State)
	{
		if (!State.Media.empty())
		{
			return State.Media;
		}
		std::vector<FUiLayoutMedia> Media;
		for (const FUiLayoutImage& Image : State.Images)
		{
			FUiLayoutMedia Entry;
			Entry.Kind = EUiMediaKind::Image;
			Entry.File = Image.File;
			Entry.DrawMode = Image.DrawMode;
			Media.push_back(Entry);
		}
		return Media;
	}

	static void IncorporateState(FUiLayoutState& Base, const FUiLayoutState& Derived)
	{
		Base.IncorporationFlags |= Derived.IncorporationFlags;
		if (Derived.IncorporationFlags & PassToChildren)
		{
			Base.bPassToChildren = Derived.bPassToChildren;
		}
		std::vector<FUiLayoutMedia> Media = MediaOf(Base);
		const std::vector<FUiLayoutMedia> Appended = MediaOf(Derived);
		Media.insert(Media.end(), Appended.begin(), Appended.end());
		Base.Media = std::move(Media);
		Base.Images.insert(Base.Images.end(), Derived.Images.begin(), Derived.Images.end());
		for (const FUiLayoutProperty& Property : Derived.Properties)
		{
			const auto Same = std::find_if(Base.Properties.begin(), Base.Properties.end(),
				[&](const FUiLayoutProperty& Existing) { return Existing.Name == Property.Name; });
			if (Same == Base.Properties.end())
			{
				Base.Properties.push_back(Property);
			}
			else
			{
				*Same = Property;
			}
		}
	}

	struct FAnchorBox
	{
		int32_t X0 = 0;
		int32_t Y0 = 0;
		int32_t X1 = -1;
		int32_t Y1 = -1;
	};

	static int32_t Half(int32_t Value)
	{
		return Value / 2;
	}

	// Retail's _ftol2: truncate toward zero to 64 bits and keep the low 32, with NaN and
	// values outside the 64-bit range giving 0.
	static int32_t Truncate(double Value)
	{
		if (!(Value > -9.2e18 && Value < 9.2e18))
		{
			return 0;
		}
		return static_cast<int32_t>(static_cast<uint32_t>(static_cast<uint64_t>(static_cast<int64_t>(Value))));
	}

	// The scaled edge of mode 4, exact in 64 bits; NaN or a value beyond any placement gives a
	// value the range check below refuses.
	static int64_t ScaleEdge(int32_t Edge, double Scale)
	{
		const double Value = Edge * Scale;
		return Value > -9.2e18 && Value < 9.2e18 ? static_cast<int64_t>(Value) : INT64_MAX;
	}

	// Retail's edge anchoring of an original box O against a parent whose original extent is
	// (ParentWidth, ParentHeight) and current extent (Width, Height). Mode 0 keeps Current. A
	// result outside the placement range, which retail's 32-bit arithmetic would wrap, is refused.
	static std::optional<FAnchorBox> Anchor(const FAnchorBox& Original, const FAnchorBox& Current, int32_t ParentWidth,
		int32_t ParentHeight, int32_t Width, int32_t Height, const std::array<uint32_t, 4>& Edges)
	{
		const int64_t DeltaWidth = int64_t{Width} - ParentWidth;
		const int64_t DeltaHeight = int64_t{Height} - ParentHeight;
		const float ScaleX = ParentWidth ? static_cast<float>(static_cast<double>(Width) / ParentWidth) : 0.0f;
		const double ScaleY = ParentHeight ? static_cast<double>(Height) / ParentHeight : 0.0;
		const int32_t OriginalWidth = Original.X1 - Original.X0 + 1;
		const int32_t OriginalHeight = Original.Y1 - Original.Y0 + 1;
		struct
		{
			int64_t X0 = 0;
			int64_t Y0 = 0;
			int64_t X1 = -1;
			int64_t Y1 = -1;
		} Box;
		switch (Edges[0])
		{
		case 0: Box.X0 = Current.X0; break;
		case 2: Box.X0 = Original.X0 + DeltaWidth; break;
		case 3: Box.X0 = Half(Width) - Half(OriginalWidth); break;
		case 4: Box.X0 = ScaleEdge(Original.X0, ScaleX); break;
		default: Box.X0 = Original.X0; break;
		}
		switch (Edges[1])
		{
		case 0: Box.Y0 = Current.Y0; break;
		case 2: Box.Y0 = Original.Y0 + DeltaHeight; break;
		case 3: Box.Y0 = Half(Height) - Half(OriginalHeight); break;
		case 4: Box.Y0 = ScaleEdge(Original.Y0, ScaleY); break;
		default: Box.Y0 = Original.Y0; break;
		}
		switch (Edges[2])
		{
		case 0: Box.X1 = Current.X1; break;
		case 1: Box.X1 = Original.X1 + DeltaWidth; break;
		case 3: Box.X1 = Half(Width) + Half(OriginalWidth) - 1; break;
		case 4: Box.X1 = ScaleEdge(Original.X1, ScaleX); break;
		default: Box.X1 = Original.X1; break;
		}
		switch (Edges[3])
		{
		case 0: Box.Y1 = Current.Y1; break;
		case 1: Box.Y1 = Original.Y1 + DeltaHeight; break;
		case 3: Box.Y1 = Half(OriginalHeight) + Half(Height) - 1; break;
		case 4: Box.Y1 = ScaleEdge(Original.Y1, ScaleY); break;
		default: Box.Y1 = Original.Y1; break;
		}
		for (const int64_t Edge : {Box.X0, Box.Y0, Box.X1, Box.Y1})
		{
			if (Edge < -MaximumPlacement || Edge > MaximumPlacement)
			{
				return std::nullopt;
			}
		}
		return FAnchorBox{static_cast<int32_t>(Box.X0), static_cast<int32_t>(Box.Y0), static_cast<int32_t>(Box.X1),
			static_cast<int32_t>(Box.Y1)};
	}

	static FAnchorBox GetOriginalBox(const FUiLayoutElement& Element)
	{
		const int32_t X = Element.X.value_or(0);
		const int32_t Y = Element.Y.value_or(0);
		return {X, Y, X + Element.Width.value_or(0) - 1, Y + Element.Height.value_or(0) - 1};
	}

	// Descriptor-time re-anchoring of an element whose parent changed size while incorporating.
	static bool ReanchorDescriptor(FUiLayoutElement& Element, int32_t OldWidth, int32_t OldHeight,
		int32_t NewWidth, int32_t NewHeight)
	{
		const FAnchorBox Original = GetOriginalBox(Element);
		const std::optional<FAnchorBox> Box = Anchor(Original, Original, OldWidth, OldHeight, NewWidth, NewHeight,
			Element.Edges);
		if (!Box)
		{
			return false;
		}
		Element.X = Box->X0;
		Element.Y = Box->Y0;
		Element.Width = Box->X1 - Box->X0 + 1;
		Element.Height = Box->Y1 - Box->Y0 + 1;
		for (FUiLayoutElement& Child : Element.Children)
		{
			if (!ReanchorDescriptor(Child, Original.X1 - Original.X0 + 1, Original.Y1 - Original.Y0 + 1,
				*Element.Width, *Element.Height))
			{
				return false;
			}
		}
		return true;
	}

	// Layers a derived descriptor over its resolved base, which receives the result. Fails when
	// re-anchoring would leave the representable placement range.
	static bool Incorporate(FUiLayoutElement& Base, const FUiLayoutElement& Derived)
	{
		const int32_t OldWidth = Base.Width.value_or(0);
		const int32_t OldHeight = Base.Height.value_or(0);
		IncorporateState(Base.BaseState, Derived.BaseState);
		const uint32_t Flags = Derived.BaseState.IncorporationFlags;
		std::optional<int32_t>* const Placement[] = {&Base.X, &Base.Y, &Base.Width, &Base.Height, &Base.ZLevel};
		const std::optional<int32_t>* const DerivedPlacement[] = {&Derived.X, &Derived.Y, &Derived.Width,
			&Derived.Height, &Derived.ZLevel};
		for (unsigned Index = 0; Index < 5; ++Index)
		{
			if (Flags & (PlacementX << Index))
			{
				*Placement[Index] = DerivedPlacement[Index]->value_or(0);
			}
		}
		Base.Id = Derived.Id;
		Base.DefaultState = Derived.DefaultState;
		Base.Edges = Derived.Edges;
		Base.ReadOrder = Derived.ReadOrder;
		for (const FUiLayoutState& State : Derived.States)
		{
			const auto Same = std::find_if(Base.States.begin(), Base.States.end(),
				[&](const FUiLayoutState& Existing) { return Existing.Id == State.Id; });
			if (Same == Base.States.end())
			{
				Base.States.push_back(State);
			}
			else
			{
				IncorporateState(*Same, State);
			}
		}
		std::set<uint32_t> DerivedKeys;
		for (const FUiLayoutElement& Child : Derived.Children)
		{
			DerivedKeys.insert(Child.Key);
		}
		std::vector<size_t> BaseOnly;
		for (size_t Index = 0; Index < Base.Children.size(); ++Index)
		{
			if (!DerivedKeys.count(Base.Children[Index].Key))
			{
				BaseOnly.push_back(Index);
			}
		}
		for (const FUiLayoutElement& Child : Derived.Children)
		{
			const auto Same = std::find_if(Base.Children.begin(), Base.Children.end(),
				[&](const FUiLayoutElement& Existing) { return Existing.Key == Child.Key; });
			if (Same == Base.Children.end())
			{
				Base.Children.push_back(Child);
				Base.Children.back().ReadOrder += static_cast<uint32_t>(BaseOnly.size());
			}
			else if (!Incorporate(*Same, Child))
			{
				return false;
			}
		}
		const int32_t NewWidth = Base.Width.value_or(0);
		const int32_t NewHeight = Base.Height.value_or(0);
		if (NewWidth != OldWidth || NewHeight != OldHeight)
		{
			for (size_t Index : BaseOnly)
			{
				if (!ReanchorDescriptor(Base.Children[Index], OldWidth, OldHeight, NewWidth, NewHeight))
				{
					return false;
				}
			}
		}
		return true;
	}

	static bool ResolveElement(const FUiLayoutElement& Element, const FUiLayoutLookup& Lookup,
		std::set<std::pair<uint32_t, uint32_t>>& Visited, unsigned Depth, FUiLayoutElement& OutElement)
	{
		if (!HasSanePlacement(Element))
		{
			return false;
		}
		if (Element.Type != 0)
		{
			OutElement = Element;
			return true;
		}
		const FUiLayoutDat* Layout = Lookup ? Lookup(Element.BaseLayout) : nullptr;
		const FUiLayoutElement* Base = Layout ? FindDescendant(Layout->Elements, Element.BaseElement) : nullptr;
		if (!Base || Depth > MaximumBaseDepth || !Visited.insert({Element.BaseLayout, Element.BaseElement}).second ||
			!ResolveElement(*Base, Lookup, Visited, Depth + 1, OutElement))
		{
			return false;
		}
		return Incorporate(OutElement, Element);
	}

	static bool ResolveTree(const FUiLayoutElement& Element, const FUiLayoutLookup& Lookup, unsigned Depth,
		FUiLayoutElement& OutElement)
	{
		std::set<std::pair<uint32_t, uint32_t>> Visited;
		if (Depth > MaximumBaseDepth || !ResolveElement(Element, Lookup, Visited, 0, OutElement))
		{
			return false;
		}
		for (FUiLayoutElement& Child : OutElement.Children)
		{
			FUiLayoutElement Resolved;
			if (!ResolveTree(Child, Lookup, Depth + 1, Resolved))
			{
				return false;
			}
			Child = std::move(Resolved);
		}
		return true;
	}

	bool ResolveUiLayoutTree(const FUiLayoutElement& Element, const FUiLayoutLookup& Lookup,
		FUiLayoutElement& OutElement)
	{
		FUiLayoutElement Resolved;
		if (!ResolveTree(Element, Lookup, 0, Resolved))
		{
			OutElement = {};
			return false;
		}
		OutElement = std::move(Resolved);
		return true;
	}

	// ---- The element tree ------------------------------------------------------------------

	static const FUiLayoutProperty* FindIn(const FUiLayoutState& State, uint32_t Name)
	{
		for (const FUiLayoutProperty& Property : State.Properties)
		{
			if (Property.Name == Name)
			{
				return &Property;
			}
		}
		return nullptr;
	}

	// Retail's ResizeTo applies the element's size limits: the maximum first, then the minimum.
	static int32_t ClampSize(const FUiLayoutElement& Element, int32_t Size, uint32_t MaxName, uint32_t MinName)
	{
		int64_t Clamped = Size;
		if (const FUiLayoutProperty* Max = FindIn(Element.BaseState, MaxName))
		{
			Clamped = std::min<int64_t>(Clamped, Max->Word);
		}
		if (const FUiLayoutProperty* Min = FindIn(Element.BaseState, MinName))
		{
			Clamped = std::max<int64_t>(Clamped, std::min<int64_t>(Min->Word, MaximumPlacement));
		}
		return static_cast<int32_t>(Clamped);
	}

	static const FUiLayoutState* FindState(const FUiLayoutElement& Element, uint32_t State)
	{
		for (const FUiLayoutState& Candidate : Element.States)
		{
			if (Candidate.Id == State)
			{
				return &Candidate;
			}
		}
		return nullptr;
	}

	bool FUiPanel::Build(const FUiLayoutElement& ResolvedRoot, uint32_t LayoutWidth, uint32_t LayoutHeight,
		int32_t ScreenWidth, int32_t ScreenHeight)
	{
		Nodes.clear();
		Root.reset();
		SlotTemplates.clear();
		EnteredNode = Unplaceable;
		CapturedNode = Unplaceable;
		DragScrollbar = Unplaceable;
		bDragActive = false;
		bPointerInside = false;
		const auto IsSize = [](int64_t Size) { return Size > 0 && Size <= MaximumPlacement; };
		if (!IsSize(LayoutWidth) || !IsSize(LayoutHeight) || !IsSize(ScreenWidth) || !IsSize(ScreenHeight)
			|| !HasSanePlacement(ResolvedRoot))
		{
			return false;
		}
		Root = std::make_unique<FUiLayoutElement>(ResolvedRoot);
		const FBox Layout{0, 0, static_cast<int32_t>(LayoutWidth) - 1, static_cast<int32_t>(LayoutHeight) - 1};
		const FBox Screen{0, 0, ScreenWidth - 1, ScreenHeight - 1};
		if (Create(*Root, Layout, Screen) == Unplaceable)
		{
			Nodes.clear();
			Root.reset();
			return false;
		}
		return true;
	}

	size_t FUiPanel::Create(const FUiLayoutElement& Element, const FBox& ParentOriginal, const FBox& ParentCurrent)
	{
		const FAnchorBox Original = GetOriginalBox(Element);
		const std::optional<FAnchorBox> Anchored = Anchor(Original, Original, ParentOriginal.X1 - ParentOriginal.X0 + 1,
			ParentOriginal.Y1 - ParentOriginal.Y0 + 1, ParentCurrent.X1 - ParentCurrent.X0 + 1,
			ParentCurrent.Y1 - ParentCurrent.Y0 + 1, Element.Edges);
		if (!Anchored)
		{
			return Unplaceable;
		}
		FAnchorBox Box = *Anchored;
		const size_t Index = Nodes.size();
		Nodes.emplace_back();
		Nodes[Index].Element = &Element;
		Nodes[Index].ZLevel = Element.ZLevel.value_or(0);
		Box.X1 = Box.X0 + ClampSize(Element, Box.X1 - Box.X0 + 1, PropertyMaxWidth, PropertyMinWidth) - 1;
		Box.Y1 = Box.Y0 + ClampSize(Element, Box.Y1 - Box.Y0 + 1, PropertyMaxHeight, PropertyMinHeight) - 1;
		Nodes[Index].Box = {Box.X0, Box.Y0, Box.X1, Box.Y1};
		Nodes[Index].Original = {Original.X0, Original.Y0, Original.X1, Original.Y1};
		const FBox Own{Original.X0, Original.Y0, Original.X1, Original.Y1};
		const FBox Current = Nodes[Index].Box;
		std::vector<size_t> Children;
		for (const FUiLayoutElement& Child : Element.Children)
		{
			const size_t ChildIndex = Create(Child, Own, Current);
			if (ChildIndex == Unplaceable)
			{
				return Unplaceable;
			}
			Nodes[ChildIndex].Parent = Index;
			Children.push_back(ChildIndex);
		}
		Nodes[Index].Children = std::move(Children);
		SortChildren(Index);
		Initialize(Index);
		return Index;
	}

	// Retail's sibling list: Z level descending, then read order ascending.
	void FUiPanel::SortChildren(size_t Node)
	{
		std::vector<size_t>& Children = Nodes[Node].Children;
		std::stable_sort(Children.begin(), Children.end(), [&](size_t Left, size_t Right)
		{
			if (Nodes[Left].ZLevel != Nodes[Right].ZLevel)
			{
				return Nodes[Left].ZLevel > Nodes[Right].ZLevel;
			}
			return Nodes[Left].Element->ReadOrder < Nodes[Right].Element->ReadOrder;
		});
	}

	void FUiPanel::Initialize(size_t Node)
	{
		if (CountMedia(Nodes[Node].Element->BaseState) != 0)
		{
			RunMedia(Node, Nodes[Node].Element->BaseState);
		}
		ApplyVisibility(Node);
		ChangeState(Node, Nodes[Node].Element->DefaultState);
		if (Nodes[Node].Element->Type == TypeMeter)
		{
			// Retail reads the frame-meter switch and the direction once, after the default state.
			const FUiLayoutProperty* Frame = FindProperty(Nodes[Node], PropertyFrameMeter);
			const FUiLayoutProperty* Direction = FindProperty(Nodes[Node], PropertyMeterDirection);
			Nodes[Node].bMeterClipsFill = !(Frame && Frame->Word);
			Nodes[Node].MeterDirection = Direction ? Direction->Word : 1;
		}
		// UIElement::Initialize sets the default state through Button::SetState, which makes the ghosted attribute
		// follow whether that state is 0x0D, over any ghosted property the descriptor inherited. A button then rests
		// in its normal state (6 when highlighted, 0x0D when ghosted) when its descriptor has that state.
		if (IsButton(Node))
		{
			const bool bDefaultGhosted = Nodes[Node].Element->DefaultState == PropertyGhosted;
			if (IsGhostedByAttribute(Node) != bDefaultGhosted)
			{
				Nodes[Node].GhostAttribute = bDefaultGhosted;
			}
			UpdateButton(Node);
		}
	}

	size_t FUiPanel::FindChild(size_t Node, uint32_t ElementId) const
	{
		for (size_t Child : Nodes[Node].Children)
		{
			if (Nodes[Child].Element->Id == ElementId)
			{
				return Child;
			}
		}
		return Unplaceable;
	}

	void FUiPanel::MoveTo(size_t Node, int32_t X, int32_t Y)
	{
		FBox& Box = Nodes[Node].Box;
		Box = {X, Y, X + (Box.X1 - Box.X0), Y + (Box.Y1 - Box.Y0)};
	}

	// Retail's ResizeTo: the element keeps its corner, and its children re-anchor from their
	// original boxes against its original and new size.
	void FUiPanel::Resize(size_t Node, int32_t Width, int32_t Height)
	{
		FBox& Box = Nodes[Node].Box;
		Box.X1 = Box.X0 + Width - 1;
		Box.Y1 = Box.Y0 + Height - 1;
		const FBox Original = Nodes[Node].Original;
		for (size_t Child : Nodes[Node].Children)
		{
			const FBox& From = Nodes[Child].Original;
			const FBox& Current = Nodes[Child].Box;
			const std::optional<FAnchorBox> Anchored = Anchor({From.X0, From.Y0, From.X1, From.Y1},
				{Current.X0, Current.Y0, Current.X1, Current.Y1}, Original.X1 - Original.X0 + 1,
				Original.Y1 - Original.Y0 + 1, Width, Height, Nodes[Child].Element->Edges);
			if (Anchored)
			{
				Nodes[Child].Box = {Anchored->X0, Anchored->Y0, Anchored->X0, Anchored->Y0};
				Resize(Child, Anchored->X1 - Anchored->X0 + 1, Anchored->Y1 - Anchored->Y0 + 1);
			}
		}
	}

	bool FUiPanel::ResizeElement(uint32_t ElementId, int32_t Width, int32_t Height)
	{
		FNode* Found = FindNode(ElementId);
		if (!Found || Width <= 0 || Height <= 0 || Width > MaximumPlacement || Height > MaximumPlacement)
		{
			return false;
		}
		const FUiLayoutElement& Element = *Found->Element;
		Resize(static_cast<size_t>(Found - Nodes.data()), ClampSize(Element, Width, PropertyMaxWidth, PropertyMinWidth),
			ClampSize(Element, Height, PropertyMaxHeight, PropertyMinHeight));
		return true;
	}

	// UIElementManager::CreateChildElement, then MoveTo and ResizeTo: the template's descriptor is placed at the box
	// (its children re-anchored to the new size), so the child stands as a layout element authored there would.
	bool FUiPanel::AddTemplateChild(uint32_t ParentId, const FUiLayoutElement& ResolvedTemplate, uint32_t ElementId,
		int32_t X, int32_t Y, int32_t Width, int32_t Height)
	{
		const auto IsPlacement = [](int64_t Value) { return Value >= -MaximumPlacement && Value <= MaximumPlacement; };
		FNode* Found = FindNode(ParentId);
		if (!Found || FindNode(ElementId) || Width <= 0 || Height <= 0 || !IsPlacement(X) || !IsPlacement(Y)
			|| Width > MaximumPlacement || Height > MaximumPlacement || !HasSanePlacement(ResolvedTemplate))
		{
			return false;
		}
		const size_t Parent = static_cast<size_t>(Found - Nodes.data());
		std::unique_ptr<FUiLayoutElement> Template = std::make_unique<FUiLayoutElement>(ResolvedTemplate);
		const FAnchorBox Authored = GetOriginalBox(*Template);
		Template->Id = ElementId;
		Template->X = X;
		Template->Y = Y;
		Template->Width = Width;
		Template->Height = Height;
		for (FUiLayoutElement& Child : Template->Children)
		{
			if (!ReanchorDescriptor(Child, Authored.X1 - Authored.X0 + 1, Authored.Y1 - Authored.Y0 + 1, Width, Height))
			{
				return false;
			}
		}
		// Creating nodes moves the node array, so the parent is addressed by index from here.
		const size_t Before = Nodes.size();
		const FBox ParentOriginal = Nodes[Parent].Original;
		const FBox ParentCurrent = Nodes[Parent].Box;
		SlotTemplates.push_back(std::move(Template));
		const size_t Child = Create(*SlotTemplates.back(), ParentOriginal, ParentCurrent);
		if (Child == Unplaceable)
		{
			Nodes.erase(Nodes.begin() + static_cast<std::ptrdiff_t>(Before), Nodes.end());
			SlotTemplates.pop_back();
			return false;
		}
		Nodes[Child].Parent = Parent;
		Nodes[Parent].Children.push_back(Child);
		SortChildren(Parent);
		return true;
	}

	bool FUiPanel::CenterElementAt(uint32_t ElementId, int32_t X, int32_t Y)
	{
		FNode* Found = FindNode(ElementId);
		if (!Found)
		{
			return false;
		}
		const FBox& Box = Found->Box;
		MoveTo(static_cast<size_t>(Found - Nodes.data()), X - (Box.X1 - Box.X0 + 1) / 2, Y - (Box.Y1 - Box.Y0 + 1) / 2);
		return true;
	}

	bool FUiPanel::ResizeRoot(int32_t Width, int32_t Height)
	{
		if (Nodes.empty() || Width <= 0 || Height <= 0 || Width > MaximumPlacement || Height > MaximumPlacement)
		{
			return false;
		}
		struct FLogResize
		{
			size_t Node;
			FBox PreviousBox;
			bool bPinned;
		};
		std::vector<FLogResize> Logs;
		for (size_t Index = 0; Index < Nodes.size(); ++Index)
		{
			const FNode& Text = Nodes[Index];
			if (Text.bHasLog)
			{
				Logs.push_back({Index, Text.Box, Text.bIsStreamingLog && IsLogAtEnd(Index)});
			}
		}
		const FUiLayoutElement& Element = *Nodes.front().Element;
		Resize(0, ClampSize(Element, Width, PropertyMaxWidth, PropertyMinWidth),
			ClampSize(Element, Height, PropertyMaxHeight, PropertyMinHeight));
		// Text reflows against the new width. Update its scrollbar after all siblings have been resized.
		for (const FLogResize& Log : Logs)
		{
			const FNode& Text = Nodes[Log.Node];
			if (Text.Box.X1 - Text.Box.X0 != Log.PreviousBox.X1 - Log.PreviousBox.X0)
			{
				WrapLog(Log.Node);
			}
			if (Log.bPinned)
			{
				PinLog(Log.Node);
			}
			else
			{
				SetClampedLogScroll(Log.Node, Text.ScrollOffset);
			}
		}
		return true;
	}

	bool FUiPanel::SetScrollRange(uint32_t ElementId, int32_t View, int32_t Content, float Position)
	{
		FNode* Found = FindNode(ElementId, TypeScrollbar);
		if (!Found)
		{
			return FindNode(ElementId) != nullptr;
		}
		SetNodeScrollRange(static_cast<size_t>(Found - Nodes.data()), View, Content, Position);
		return true;
	}

	void FUiPanel::SetNodeScrollRange(size_t Node, int32_t View, int32_t Content, float Position)
	{
		// The owning list's UpdateScrollbarSize: a view that holds all the content disables the bar.
		const bool bDisabled = Content <= View;
		const int64_t Extent = bDisabled ? View : Content;
		const float VisibleFraction = Extent == 0 ? 1.0f
			: std::min(static_cast<float>(static_cast<double>(View) / static_cast<double>(Extent)), 1.0f);
		const float Scrolled = bDisabled ? 0.0f : Position;
		const auto Word = [&](uint32_t Name)
		{
			const FUiLayoutProperty* Property = FindProperty(Nodes[Node], Name);
			return Property ? Property->Word : 0u;
		};
		const bool bHorizontal = Word(PropertyHorizontal) != 0;
		const int32_t Width = Nodes[Node].Box.X1 - Nodes[Node].Box.X0 + 1;
		const int32_t Height = Nodes[Node].Box.Y1 - Nodes[Node].Box.Y0 + 1;
		int32_t Left = 0;
		int32_t Top = 0;
		int32_t Right = Width;
		int32_t Bottom = Height;
		const size_t Increment = FindChild(Node, Word(PropertyIncrementButton));
		if (Increment != Unplaceable)
		{
			const FBox& Arrow = Nodes[Increment].Box;
			Top += Arrow.Y1 - Arrow.Y0 + 1;
			Left += Arrow.X1 - Arrow.X0 + 1;
			MoveTo(Increment, 0, 0);
		}
		const size_t Decrement = FindChild(Node, Word(PropertyDecrementButton));
		if (Decrement != Unplaceable)
		{
			const FBox& Arrow = Nodes[Decrement].Box;
			Right -= Arrow.X1 - Arrow.X0 + 1;
			Bottom -= Arrow.Y1 - Arrow.Y0 + 1;
			MoveTo(Decrement, Right, Bottom);
		}
		const size_t Thumb = FindChild(Node, ScrollbarThumbElementId);
		if (Thumb != Unplaceable)
		{
			const int32_t Track = bHorizontal ? Right - Left : Bottom - Top;
			const FBox Box = Nodes[Thumb].Box;
			int32_t Length = bHorizontal ? Box.X1 - Box.X0 + 1 : Box.Y1 - Box.Y0 + 1;
			if (Word(PropertyProportional))
			{
				Length = std::max<int32_t>(Truncate(Track * static_cast<double>(VisibleFraction) + 0.5),
					static_cast<int32_t>(std::min<int64_t>(Word(PropertyMinimumThumb), MaximumPlacement)));
				if (bHorizontal)
				{
					Resize(Thumb, Length, Box.Y1 - Box.Y0 + 1);
				}
				else
				{
					Resize(Thumb, Box.X1 - Box.X0 + 1, Length);
				}
			}
			const int32_t Offset = Truncate(static_cast<double>(Track - Length) * Scrolled);
			if (bHorizontal)
			{
				MoveTo(Thumb, Left + Offset, 0);
			}
			else
			{
				MoveTo(Thumb, 0, Top + Offset);
			}
			// The fill parts either side of the thumb's centre (ids 4 and 6 across, 5 and 7 down), shown while the
			// bar is enabled: a slider's track reads as filled up to the thumb.
			const FBox& Placed = Nodes[Thumb].Box;
			const int32_t SplitX = Placed.X0 + (Placed.X1 - Placed.X0 + 1) / 2;
			const int32_t SplitY = Placed.Y0 + (Placed.Y1 - Placed.Y0 + 1) / 2;
			const auto PlacePart = [&](uint32_t PartId, int32_t X, int32_t Y, int32_t PartWidth, int32_t PartHeight)
			{
				const size_t Part = FindChild(Node, PartId);
				if (Part == Unplaceable)
				{
					return;
				}
				Nodes[Part].bVisible = !bDisabled;
				MoveTo(Part, X, Y);
				Resize(Part, PartWidth, PartHeight);
			};
			PlacePart(ScrollbarLeadingFillElementId, 0, 0, SplitX, Height);
			PlacePart(ScrollbarTrailingFillElementId, SplitX, 0, Width - SplitX, Height);
			PlacePart(ScrollbarUpperFillElementId, 0, 0, Width, SplitY);
			PlacePart(ScrollbarLowerFillElementId, 0, SplitY, Width, Height - SplitY);
		}
		// Retail sets the bar's visibility outright here, replacing what the hidden property set.
		Nodes[Node].bVisible = !(bDisabled && Word(PropertyHideWhenDisabled));
	}

	size_t FUiPanel::FindDescendant(size_t Node, uint32_t ElementId) const
	{
		for (size_t Child : Nodes[Node].Children)
		{
			if (Nodes[Child].Element->Id == ElementId)
			{
				return Child;
			}
			const size_t Found = FindDescendant(Child, ElementId);
			if (Found != Unplaceable)
			{
				return Found;
			}
		}
		return Unplaceable;
	}

	void FUiPanel::ChangeState(size_t Node, uint32_t State)
	{
		const FUiLayoutState* Named = FindState(*Nodes[Node].Element, State);
		if (!Named)
		{
			State = 0;
		}
		if (State == Nodes[Node].State)
		{
			return;
		}
		// UIElement::SetState applies only the properties whose values differ between the old state's collection and
		// the new one's (each the base's under the state's own): a hidden property the two share leaves the element as
		// code last showed it (the map's house marker, hidden by its base and shown by code, stays shown when hovered).
		const FUiLayoutProperty* HiddenBefore = FindProperty(Nodes[Node], PropertyHidden);
		Nodes[Node].State = State;
		const FUiLayoutState& Source = Named ? *Named : Nodes[Node].Element->BaseState;
		if (Source.bPassToChildren)
		{
			const std::vector<size_t> Children = Nodes[Node].Children;
			for (size_t Child : Children)
			{
				ChangeState(Child, State);
			}
		}
		const FUiLayoutProperty* HiddenAfter = FindProperty(Nodes[Node], PropertyHidden);
		if (HiddenAfter && (!HiddenBefore || HiddenBefore->Word != HiddenAfter->Word))
		{
			Nodes[Node].bVisible = HiddenAfter->Word == 0;
		}
		// The media machine restarts only for a state with media; otherwise the running sequence carries on.
		if (CountMedia(Source) != 0)
		{
			RunMedia(Node, Source);
		}
	}

	// Retail's base attribute handler shows or hides an element for the hidden property.
	void FUiPanel::ApplyVisibility(size_t Node)
	{
		if (const FUiLayoutProperty* Hidden = FindProperty(Nodes[Node], PropertyHidden))
		{
			Nodes[Node].bVisible = Hidden->Word == 0;
		}
	}

	const FUiLayoutProperty* FUiPanel::FindProperty(const FNode& Node, uint32_t Name) const
	{
		if (const FUiLayoutState* Named = FindState(*Node.Element, Node.State))
		{
			if (const FUiLayoutProperty* Property = FindIn(*Named, Name))
			{
				return Property;
			}
		}
		return FindIn(Node.Element->BaseState, Name);
	}

	FUiPanel::FNode* FUiPanel::FindNode(uint32_t ElementId, uint32_t ElementType)
	{
		for (FNode& Node : Nodes)
		{
			if (Node.Element->Id == ElementId && (ElementType == 0 || Node.Element->Type == ElementType))
			{
				return &Node;
			}
		}
		return nullptr;
	}

	FUiRect FUiPanel::GetScreenRect() const
	{
		if (Nodes.empty())
		{
			return {};
		}
		const FBox& Box = Nodes.front().Box;
		return {Box.X0, Box.Y0, Box.X1 + 1, Box.Y1 + 1};
	}

	bool FUiPanel::MoveElementTo(uint32_t ElementId, int32_t X, int32_t Y)
	{
		FNode* Node = FindNode(ElementId);
		if (!Node)
		{
			return false;
		}
		MoveTo(static_cast<size_t>(Node - Nodes.data()), X, Y);
		return true;
	}

	bool FUiPanel::SetState(uint32_t ElementId, uint32_t State)
	{
		FNode* Node = FindNode(ElementId);
		if (Node)
		{
			const size_t Index = static_cast<size_t>(Node - Nodes.data());
			if (IsIndicatorButton(Index))
			{
				Node->IndicatorState = State;
				// Status media may change while held; keep the pressed child overlay on top.
				ChangeState(Index, State);
				UpdateButton(Index);
			}
			else
			{
				ChangeState(Index, State);
			}
		}
		return Node != nullptr;
	}

	std::vector<FUiPanel::FChild> FUiPanel::GetChildren(uint32_t ElementId) const
	{
		std::vector<FChild> Children;
		for (const FNode& Node : Nodes)
		{
			if (Node.Element->Id != ElementId)
			{
				continue;
			}
			for (size_t Child : Node.Children)
			{
				const FBox& Box = Nodes[Child].Box;
				Children.push_back({Nodes[Child].Element->Id, {Box.X0, Box.Y0, Box.X1 + 1, Box.Y1 + 1},
					Nodes[Child].bVisible});
			}
			break;
		}
		return Children;
	}

	std::optional<uint32_t> FUiPanel::FindElementWord(uint32_t ElementId, uint32_t Property) const
	{
		for (const FNode& Node : Nodes)
		{
			if (Node.Element->Id == ElementId)
			{
				const FUiLayoutProperty* Found = FindProperty(Node, Property);
				return Found ? std::optional<uint32_t>(Found->Word) : std::nullopt;
			}
		}
		return std::nullopt;
	}

	bool FUiPanel::SetVisible(uint32_t ElementId, bool bVisible)
	{
		FNode* Node = FindNode(ElementId);
		if (Node)
		{
			Node->bVisible = bVisible;
		}
		return Node != nullptr;
	}

	bool FUiPanel::SetChildZLevel(uint32_t ParentId, uint32_t ChildId, int32_t ZLevel)
	{
		const FNode* Parent = FindNode(ParentId);
		const size_t Child = Parent ? FindChild(static_cast<size_t>(Parent - Nodes.data()), ChildId) : Unplaceable;
		if (Child == Unplaceable)
		{
			return false;
		}
		Nodes[Child].ZLevel = ZLevel;
		SortChildren(Nodes[Child].Parent);
		return true;
	}

	bool FUiPanel::SetChildVisible(uint32_t ParentId, uint32_t ChildId, bool bVisible)
	{
		const FNode* Parent = FindNode(ParentId);
		const size_t Child = Parent ? FindChild(static_cast<size_t>(Parent - Nodes.data()), ChildId) : Unplaceable;
		if (Child == Unplaceable)
		{
			return false;
		}
		Nodes[Child].bVisible = bVisible;
		return true;
	}

	bool FUiPanel::SetChildState(uint32_t ParentId, uint32_t ChildId, uint32_t State)
	{
		const FNode* Parent = FindNode(ParentId);
		const size_t Child = Parent ? FindChild(static_cast<size_t>(Parent - Nodes.data()), ChildId) : Unplaceable;
		if (Child == Unplaceable)
		{
			return false;
		}
		if (IsIndicatorButton(Child))
		{
			Nodes[Child].IndicatorState = State;
			ChangeState(Child, State);
			UpdateButton(Child);
		}
		else
		{
			ChangeState(Child, State);
		}
		return true;
	}

	bool FUiPanel::SetMeterValue(uint32_t ElementId, float Value)
	{
		FNode* Node = FindNode(ElementId, TypeMeter);
		if (Node)
		{
			Node->bHasMeterValue = true;
			Node->MeterValue = Value;
		}
		return Node != nullptr;
	}

	bool FUiPanel::SetChildText(uint32_t ParentId, uint32_t ChildId, const std::u16string& Text)
	{
		const FNode* Parent = FindNode(ParentId);
		if (!Parent)
		{
			return false;
		}
		const size_t ParentIndex = static_cast<size_t>(Parent - Nodes.data());
		size_t Child = FindChild(ParentIndex, ChildId);
		if (Child == Unplaceable)
		{
			Child = FindDescendant(ParentIndex, ChildId);
		}
		if (Child == Unplaceable)
		{
			return false;
		}
		Nodes[Child].Text = Text;
		Nodes[Child].bHasText = true;
		return true;
	}

	bool FUiPanel::SetChildTextColors(uint32_t ParentId, uint32_t ChildId,
		const std::vector<FUiTextColorRange>& Colors)
	{
		const FNode* Parent = FindNode(ParentId);
		const size_t Child = Parent ? FindChild(static_cast<size_t>(Parent - Nodes.data()), ChildId) : Unplaceable;
		if (Child == Unplaceable)
		{
			return false;
		}
		Nodes[Child].TextColors = Colors;
		return true;
	}

	bool FUiPanel::SetImageOverride(uint32_t ElementId, const FUiSurface* Image, std::optional<EUiBlitMode> Mode)
	{
		FNode* Node = FindNode(ElementId);
		if (Node)
		{
			Node->ImageOverride = Image;
			Node->ImageOverrideMode = Image ? Mode : std::nullopt;
		}
		return Node != nullptr;
	}

	// ---- Drawing ---------------------------------------------------------------------------

	static FUiRect Intersect(const FUiRect& Left, const FUiRect& Right)
	{
		return {std::max(Left.Left, Right.Left), std::max(Left.Top, Right.Top), std::min(Left.Right, Right.Right),
			std::min(Left.Bottom, Right.Bottom)};
	}

	static bool IsEmpty(const FUiRect& Rect)
	{
		return Rect.Left >= Rect.Right || Rect.Top >= Rect.Bottom;
	}

	// The part of a meter's fill child its value shows, from the child's full box.
	static FUiRect ClipMeterFill(const FUiRect& Fill, uint32_t Direction, float Value)
	{
		const int32_t Width = Fill.Right - Fill.Left;
		const int32_t Height = Fill.Bottom - Fill.Top;
		const double Shown = Value;
		const double Hidden = 1.0 - Shown;
		FUiRect Rect = Fill;
		switch (Direction)
		{
		case 1:
			Rect.Right = Fill.Left + Truncate(Width * Shown);
			break;
		case 2:
			Rect.Bottom = Fill.Top + Truncate(Height * Shown);
			break;
		case 3:
			Rect.Left = Fill.Left + Truncate(Width * Hidden);
			Rect.Right = Rect.Left + Truncate(Width * Shown);
			break;
		case 4:
			Rect.Top = Fill.Top + Truncate(Height * Hidden);
			Rect.Bottom = Rect.Top + Truncate(Height * Shown);
			break;
		default:
			break;
		}
		return Rect;
	}

	bool FUiPanel::DrawsOnOwnSurface(const FNode& Node) const
	{
		const FUiLayoutProperty* Mode = FindProperty(Node, PropertyObjectMode);
		return Mode && Mode->Word == ObjectModeRegionSurface;
	}

	void FUiPanel::Draw(FUiCanvas& Canvas, int32_t X, int32_t Y, const FUiPanelResources& Resources,
		const FUiPanelTextLayer& TextLayer, FUiCanvas* OutCovered) const
	{
		if (Nodes.empty() || uint64_t{Canvas.Width} * Canvas.Height != Canvas.Pixels.size())
		{
			return;
		}
		if (OutCovered)
		{
			OutCovered->Width = Canvas.Width;
			OutCovered->Height = Canvas.Height;
			OutCovered->Pixels.assign(Canvas.Pixels.size(), 0);
		}
		const FBox& RootBox = Nodes.front().Box;
		const FUiRect Whole{0, 0, static_cast<int32_t>(Canvas.Width), static_cast<int32_t>(Canvas.Height)};
		const int32_t OriginX = X - RootBox.X0;
		const int32_t OriginY = Y - RootBox.Y0;
		DrawNode(Canvas, 0, OriginX, OriginY, Whole, Resources, TextLayer, OutCovered);

		// UIElementManager::DrawRegion links each owned surface in tree order, after its parent's surface.
		// For the chat log, this puts the text over the maximize button on the root's surface.
		VisitShownFrom(0, OriginX, OriginY, Whole, [&](size_t Index, const FUiRect& Box, const FUiRect& Clip)
		{
			const FNode& Node = Nodes[Index];
			if (Index == 0 || !DrawsOnOwnSurface(Node))
			{
				return;
			}
			const int32_t Width = Clip.Right - Clip.Left;
			const int32_t Height = Clip.Bottom - Clip.Top;
			FUiCanvas Surface{static_cast<uint32_t>(Width), static_cast<uint32_t>(Height), {}};
			Surface.Pixels.resize(size_t{Surface.Width} * Surface.Height);
			DrawNode(Surface, Index, Box.Left - Clip.Left - Node.Box.X0, Box.Top - Clip.Top - Node.Box.Y0,
				{0, 0, Width, Height}, Resources, TextLayer);

			FUiSurface Image;
			Image.Width = Surface.Width;
			Image.Height = Surface.Height;
			Image.Pixels = std::move(Surface.Pixels);
			DrawUiImage(Canvas, Clip, Clip, Image, 0, 0, EUiBlitMode::BlendAll, 0xFF);
		});
		if (OutCovered)
		{
			for (size_t Pixel = 0; Pixel < Canvas.Pixels.size(); ++Pixel)
			{
				if ((Canvas.Pixels[Pixel] >> 24) != 0)
				{
					OutCovered->Pixels[Pixel] = 0xFF000000u;
				}
			}
		}
	}

	void FUiPanel::DrawNode(FUiCanvas& Canvas, size_t Index, int32_t OriginX, int32_t OriginY, const FUiRect& Clip,
		const FUiPanelResources& Resources, const FUiPanelTextLayer& TextLayer, FUiCanvas* Copied) const
	{
		const FNode& Node = Nodes[Index];
		const FUiRect Box{OriginX + Node.Box.X0, OriginY + Node.Box.Y0, OriginX + Node.Box.X1 + 1,
			OriginY + Node.Box.Y1 + 1};
		const FUiRect Here = Intersect(Clip, Box);
		if (!Node.bVisible || IsEmpty(Box) || IsEmpty(Here))
		{
			return;
		}
		// A copied image replaces every pixel it is drawn across, a transparent one too: retail draws a panels page into
		// its frame's surface, so such an image there shows what lies behind the window (#7410).
		const auto MarkCopied = [&]()
		{
			if (!Copied)
			{
				return;
			}
			const FUiRect Shown = Intersect(Here, FUiRect{0, 0, static_cast<int32_t>(Copied->Width),
				static_cast<int32_t>(Copied->Height)});
			for (int32_t Y = Shown.Top; Y < Shown.Bottom; ++Y)
			{
				std::fill_n(Copied->Pixels.begin() + (static_cast<size_t>(Y) * Copied->Width + Shown.Left),
					Shown.Right - Shown.Left, 0xFF000000u);
			}
		};
		const auto DrawSelf = [&]()
		{
			if (!TextLayer.bDrawForeground && Node.Surface)
			{
				DrawUiImage(Canvas, Box, Here, *Node.Surface, 0, 0, EUiBlitMode::Normal, 0xFF);
				MarkCopied();
			}
			else if (!TextLayer.bDrawForeground && (Node.bHasImage || Node.ImageOverride))
			{
				static const FUiSurface Placeholder = MakeUiPlaceholderImage();
				const FUiSurface* Image = Node.ImageOverride;
				if (!Image && Resources.FindImage)
				{
					Image = Resources.FindImage(Node.Image.File);
				}
				// The image tiles from its offset into the element (ImageTileOffset_X / _Y; the input strip starts its
				// image under the entry it frames).
				const FUiLayoutProperty* OffsetX = FindProperty(Node, PropertyImageTileOffsetX);
				const FUiLayoutProperty* OffsetY = FindProperty(Node, PropertyImageTileOffsetY);
				const EUiBlitMode Mode = Node.ImageOverrideMode.value_or(GetUiImageBlitMode(Node.Image.DrawMode));
				DrawUiImage(Canvas, Box, Here, Image ? *Image : Placeholder, OffsetX ? static_cast<int32_t>(OffsetX->Word) : 0,
					OffsetY ? static_cast<int32_t>(OffsetY->Word) : 0, Mode, 0xFF);
				if (Mode == EUiBlitMode::Normal)
				{
					MarkCopied();
				}
			}
			// Buttons and keyboard-mapping rows draw their own text alongside their other content.
			if ((Node.Element->Type == TypeText || Node.Element->Type == TypeActionKeyMapping || IsButton(Index)) &&
				TextLayer.bDrawForeground == IsForegroundText(Index, TextLayer))
			{
				DrawText(Canvas, Node, Box, Here, Resources);
			}
		};
		const auto DrawChildren = [&]()
		{
			const FUiLayoutProperty* Slide = Node.bMeterClipsFill ? FindProperty(Node, PropertySlideMeter) : nullptr;
			const bool bClipFill = Node.bMeterClipsFill && !(Slide && Slide->Word);
			const FUiLayoutProperty* StoredValue = bClipFill ? FindProperty(Node, PropertyMeterValue) : nullptr;
			for (size_t Child : Node.Children)
			{
				const FNode& ChildNode = Nodes[Child];
				if (DrawsOnOwnSurface(ChildNode))
				{
					continue;
				}
				FUiRect ChildClip = Here;
				if (bClipFill && ChildNode.Element->Id == MeterFillElementId && (Node.bHasMeterValue || StoredValue))
				{
					const FUiRect Fill{Box.Left + ChildNode.Box.X0, Box.Top + ChildNode.Box.Y0,
						Box.Left + ChildNode.Box.X1 + 1, Box.Top + ChildNode.Box.Y1 + 1};
					const float Value = Node.bHasMeterValue ? Node.MeterValue : StoredValue->Float;
					ChildClip = Intersect(ChildClip, ClipMeterFill(Fill, Node.MeterDirection, Value));
				}
				DrawNode(Canvas, Child, Box.Left, Box.Top, ChildClip, Resources, TextLayer, Copied);
			}
		};
		// UICore_Element_DrawAfterChildren (property 0x53): the element's own image and text go over its children
		// (UIRegion::DrawHere), as a button's label over the pieces of its frame.
		const FUiLayoutProperty* After = FindProperty(Node, PropertyDrawAfterChildren);
		if (After && After->Word)
		{
			DrawChildren();
			DrawSelf();
		}
		else
		{
			DrawSelf();
			DrawChildren();
		}
		// A radar's blips and the player's mark go over its children (gmRadarUI::DrawChildren).
		if (!TextLayer.bDrawForeground && Node.bHasRadar)
		{
			DrawRadar(Canvas, Node, Box, Here);
		}
	}

	void FUiPanel::VisitShown(const FShownVisitor& Visitor) const
	{
		if (!Nodes.empty())
		{
			const FBox& RootBox = Nodes.front().Box;
			VisitShownFrom(0, -RootBox.X0, -RootBox.Y0, FUiRect{INT32_MIN, INT32_MIN, INT32_MAX, INT32_MAX}, Visitor);
		}
	}

	void FUiPanel::VisitShownFrom(size_t Index, int32_t OriginX, int32_t OriginY, const FUiRect& Clip,
		const FShownVisitor& Visitor) const
	{
		const FNode& Node = Nodes[Index];
		const FUiRect Box{OriginX + Node.Box.X0, OriginY + Node.Box.Y0, OriginX + Node.Box.X1 + 1,
			OriginY + Node.Box.Y1 + 1};
		const FUiRect Here = Intersect(Clip, Box);
		if (!Node.bVisible || IsEmpty(Box) || IsEmpty(Here))
		{
			return;
		}
		Visitor(Index, Box, Here);
		for (size_t Child : Node.Children)
		{
			VisitShownFrom(Child, Box.Left, Box.Top, Here, Visitor);
		}
	}

	bool FUiPanel::FindItemSlotAt(int32_t X, int32_t Y, uint32_t& OutListId, size_t& OutIndex) const
	{
		bool bFound = false;
		if (Nodes.empty())
		{
			return false;
		}
		const auto Inside = [&](const FUiRect& Rect)
		{
			return X >= Rect.Left && X < Rect.Right && Y >= Rect.Top && Y < Rect.Bottom;
		};
		// The last slot drawn under the point is the one on top.
		auto Visitor = [&](size_t Index, const FUiRect& Box, const FUiRect& Here)
		{
			const std::vector<size_t>& Owned = Nodes[Index].Slots;
			if (Owned.empty() || !Inside(Here))
			{
				return;
			}
			// #7039: a retail item list answers for the pixel one up and left of the point, with the list's own first
			// row and column folded into its first slot, so each slot takes (left, right] x (top, bottom] of its drawn
			// box. Stock, clicking or dropping on the first pixel column or row of a grid cell lands on the cell before.
			const int32_t ProbeX = std::max(X - 1, Box.Left);
			const int32_t ProbeY = std::max(Y - 1, Box.Top);
			for (size_t Position = 0; Position < Owned.size(); ++Position)
			{
				const FBox& Slot = Nodes[Owned[Position]].Box;
				const FUiRect Rect{Box.Left + Slot.X0, Box.Top + Slot.Y0, Box.Left + Slot.X1 + 1, Box.Top + Slot.Y1 + 1};
				const FUiRect Shown = Intersect(Here, Rect);
				if (ProbeX >= Shown.Left && ProbeX < Shown.Right && ProbeY >= Shown.Top && ProbeY < Shown.Bottom)
				{
					OutListId = Nodes[Index].Element->Id;
					OutIndex = Position;
					bFound = true;
				}
			}
		};
		VisitShown(Visitor);
		return bFound;
	}

	bool FUiPanel::FindElementRect(uint32_t ElementId, FUiRect& OutRect) const
	{
		bool bFound = false;
		auto Visitor = [&](size_t Index, const FUiRect& Box, const FUiRect&)
		{
			if (!bFound && Nodes[Index].Element->Id == ElementId)
			{
				OutRect = Box;
				bFound = true;
			}
		};
		VisitShown(Visitor);
		return bFound;
	}

	void FUiPanel::ClearElement(FUiCanvas& Canvas, uint32_t ElementId, int32_t OffsetX, int32_t OffsetY,
		const FUiCanvas* Over) const
	{
		FUiRect Box;
		if (!FindElementRect(ElementId, Box))
		{
			return;
		}
		const int64_t CornerX = int64_t{Box.Left} + OffsetX;
		const int64_t CornerY = int64_t{Box.Top} + OffsetY;
		const int64_t Left = std::clamp<int64_t>(CornerX, 0, Canvas.Width);
		const int64_t Right = std::clamp<int64_t>(int64_t{Box.Right} + OffsetX, Left, Canvas.Width);
		const int64_t Top = std::clamp<int64_t>(CornerY, 0, Canvas.Height);
		const int64_t Bottom = std::clamp<int64_t>(int64_t{Box.Bottom} + OffsetY, Top, Canvas.Height);
		for (int64_t Y = Top; Y < Bottom; ++Y)
		{
			for (int64_t X = Left; X < Right; ++X)
			{
				const int64_t OverX = X - CornerX;
				const int64_t OverY = Y - CornerY;
				const bool bCovered = !Over || (OverX < Over->Width && OverY < Over->Height &&
					(Over->Pixels[static_cast<size_t>(OverY * Over->Width + OverX)] >> 24) != 0);
				if (bCovered)
				{
					Canvas.Pixels[static_cast<size_t>(Y * Canvas.Width + X)] = 0;
				}
			}
		}
	}

	bool FUiPanel::FindListRowFieldRect(uint32_t ListId, size_t RowIndex, uint32_t FieldId, FUiRect& OutRect) const
	{
		size_t Field = Unplaceable;
		bool bFound = false;
		VisitShown([&](size_t Index, const FUiRect&, const FUiRect& Clipped)
		{
			const FNode& Node = Nodes[Index];
			if (Field == Unplaceable && Node.Element->Id == ListId && RowIndex < Node.Slots.size())
			{
				Field = FindRowField(Node.Slots[RowIndex], FieldId);
			}
			if (Index == Field)
			{
				OutRect = Clipped;
				bFound = true;
			}
		});
		return bFound;
	}

}
