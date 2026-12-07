#include "AcCore/AcUiPanel.h"

#include <algorithm>

// A floating window's own controls (re/wire/ui-layout-state.md, "Window controls"): the drag bars that move it, the
// resize bars that move its edges, and the locked frame the UI lock shows in their place.
namespace AcCore
{
	static constexpr uint32_t TypeDragBar = 0x02;
	static constexpr uint32_t TypeResizeBar = 0x09;
	static constexpr uint32_t TypeField = 0x03;
	static constexpr uint32_t PropertyHiddenByDefault = 0x3B;
	// A resize bar's Bool properties: the edges it moves.
	static constexpr uint32_t PropertyResizeBottom = 0x2A;
	static constexpr uint32_t PropertyResizeLeft = 0x2B;
	static constexpr uint32_t PropertyResizeRight = 0x2C;
	static constexpr uint32_t PropertyResizeTop = 0x2D;
	static constexpr int32_t SnapStep = 10;
	// A window's size limits (Int properties).
	static constexpr uint32_t PropertyLimitMinWidth = 0x3F;
	static constexpr uint32_t PropertyLimitMaxWidth = 0x3D;
	static constexpr uint32_t PropertyLimitMinHeight = 0x3E;
	static constexpr uint32_t PropertyLimitMaxHeight = 0x3C;

	static int32_t RoundToSnapStep(int32_t Value)
	{
		// idiv's remainder takes the dividend's sign: rounds toward zero.
		return Value - Value % SnapStep;
	}

	FUiWindowCorner DragUiWindow(const FUiWindowCorner& Start, int32_t TravelX, int32_t TravelY, int32_t Width,
		int32_t Height, int32_t ParentWidth, int32_t ParentHeight, bool bShift)
	{
		int32_t X = Start.X + TravelX;
		int32_t Y = Start.Y + TravelY;
		const int32_t RoomX = ParentWidth - Width;
		const int32_t RoomY = ParentHeight - Height;
		if (bShift)
		{
			X = RoundToSnapStep(X);
			if (Y < RoomY)
			{
				Y = RoundToSnapStep(Y);
			}
		}
		X = X < 0 ? 0 : X;
		X = X > RoomX ? RoomX : X;
		Y = Y < 0 ? 0 : Y;
		Y = Y > RoomY ? RoomY : Y;
		return {X, Y};
	}

	// Holds the moving edge so the span from the fixed edge keeps within the limits (the minimum first, then the
	// maximum, as MouseResizeElement checks them).
	static void HoldNear(int32_t& Near, int32_t Far, const std::optional<int32_t>& Minimum,
		const std::optional<int32_t>& Maximum)
	{
		if (Minimum && Far - Near < *Minimum)
		{
			Near = Far - *Minimum;
		}
		if (Maximum && Far - Near > *Maximum)
		{
			Near = Far - *Maximum;
		}
	}

	static void HoldFar(int32_t Near, int32_t& Far, const std::optional<int32_t>& Minimum,
		const std::optional<int32_t>& Maximum)
	{
		if (Minimum && Far - Near < *Minimum)
		{
			Far = Near + *Minimum;
		}
		if (Maximum && Far - Near > *Maximum)
		{
			Far = Near + *Maximum;
		}
	}

	FUiRect ResizeUiWindow(const FUiRect& Start, EUiWindowEdge Edge, int32_t TravelX, int32_t TravelY,
		const FUiWindowLimits& Limits, int32_t ParentWidth, int32_t ParentHeight, bool bShift)
	{
		if (Edge == EUiWindowEdge::Move)
		{
			return Start;
		}
		FUiRect Box = Start;
		const bool bLeft = Edge == EUiWindowEdge::TopLeft || Edge == EUiWindowEdge::Left ||
			Edge == EUiWindowEdge::BottomLeft;
		const bool bRight = Edge == EUiWindowEdge::TopRight || Edge == EUiWindowEdge::Right ||
			Edge == EUiWindowEdge::BottomRight;
		const bool bTop = Edge == EUiWindowEdge::TopLeft || Edge == EUiWindowEdge::Top || Edge == EUiWindowEdge::TopRight;
		const bool bBottom = Edge == EUiWindowEdge::BottomLeft || Edge == EUiWindowEdge::Bottom ||
			Edge == EUiWindowEdge::BottomRight;
		if (bLeft)
		{
			Box.Left += TravelX;
			HoldNear(Box.Left, Box.Right, Limits.MinWidth, Limits.MaxWidth);
		}
		if (bRight)
		{
			Box.Right += TravelX;
			HoldFar(Box.Left, Box.Right, Limits.MinWidth, Limits.MaxWidth);
		}
		if (bTop)
		{
			Box.Top += TravelY;
			HoldNear(Box.Top, Box.Bottom, Limits.MinHeight, Limits.MaxHeight);
		}
		if (bBottom)
		{
			Box.Bottom += TravelY;
			HoldFar(Box.Top, Box.Bottom, Limits.MinHeight, Limits.MaxHeight);
		}
		if (bShift)
		{
			Box.Left = RoundToSnapStep(Box.Left);
			Box.Top = RoundToSnapStep(Box.Top);
			Box.Right = RoundToSnapStep(Box.Right);
			Box.Bottom = RoundToSnapStep(Box.Bottom);
		}
		Box.Left = Box.Left < 0 ? 0 : Box.Left;
		Box.Top = Box.Top < 0 ? 0 : Box.Top;
		Box.Right = Box.Right > ParentWidth ? ParentWidth : Box.Right;
		Box.Bottom = Box.Bottom > ParentHeight ? ParentHeight : Box.Bottom;
		return Box;
	}

	FUiWindowLimits FUiPanel::GetWindowLimits(uint32_t ElementId) const
	{
		FUiWindowLimits Limits;
		const auto Node = ElementId == 0 ? Nodes.begin() : std::find_if(Nodes.begin(), Nodes.end(),
			[ElementId](const FNode& Candidate) { return Candidate.Element->Id == ElementId; });
		if (Node == Nodes.end())
		{
			return Limits;
		}
		const auto Read = [this, &Node](uint32_t Property)
		{
			const FUiLayoutProperty* Found = FindProperty(*Node, Property);
			return Found ? std::optional<int32_t>(static_cast<int32_t>(Found->Word)) : std::nullopt;
		};
		Limits.MinWidth = Read(PropertyLimitMinWidth);
		Limits.MaxWidth = Read(PropertyLimitMaxWidth);
		Limits.MinHeight = Read(PropertyLimitMinHeight);
		Limits.MaxHeight = Read(PropertyLimitMaxHeight);
		return Limits;
	}

	static EUiWindowEdge MakeEdge(bool bLeft, bool bRight, bool bTop, bool bBottom)
	{
		// UIElement_ResizeBar's press: right first, then left, then neither, each split by top and bottom.
		if (bRight)
		{
			return bTop ? EUiWindowEdge::TopRight : bBottom ? EUiWindowEdge::BottomRight : EUiWindowEdge::Right;
		}
		if (bLeft)
		{
			return bTop ? EUiWindowEdge::TopLeft : bBottom ? EUiWindowEdge::BottomLeft : EUiWindowEdge::Left;
		}
		return bTop ? EUiWindowEdge::Top : bBottom ? EUiWindowEdge::Bottom : EUiWindowEdge::Move;
	}

	std::vector<FUiWindowBar> FUiPanel::GetWindowBars() const
	{
		std::vector<FUiWindowBar> Bars;
		if (Nodes.empty())
		{
			return Bars;
		}
		for (size_t Child : Nodes.front().Children)
		{
			const FNode& Node = Nodes[Child];
			const uint32_t Type = Node.Element->Type;
			if (Type != TypeDragBar && Type != TypeResizeBar)
			{
				continue;
			}
			EUiWindowEdge Edge = EUiWindowEdge::Move;
			if (Type == TypeResizeBar)
			{
				const auto IsSet = [this, &Node](uint32_t Property)
				{
					const FUiLayoutProperty* Found = FindProperty(Node, Property);
					return Found && Found->Word != 0;
				};
				Edge = MakeEdge(IsSet(PropertyResizeLeft), IsSet(PropertyResizeRight), IsSet(PropertyResizeTop),
					IsSet(PropertyResizeBottom));
				if (Edge == EUiWindowEdge::Move)
				{
					continue;
				}
			}
			Bars.push_back({Node.Element->Id, {Node.Box.X0, Node.Box.Y0, Node.Box.X1 + 1, Node.Box.Y1 + 1}, Edge,
				Node.bVisible});
		}
		return Bars;
	}

	bool FUiPanel::SetWindowLocked(bool bLocked)
	{
		if (Nodes.empty())
		{
			return false;
		}
		const std::vector<size_t>& Children = Nodes.front().Children;
		const auto IsBar = [this](size_t Child)
		{
			const uint32_t Type = Nodes[Child].Element->Type;
			return Type == TypeDragBar || Type == TypeResizeBar;
		};
		bool bChanged = false;
		const auto Show = [this, &bChanged](size_t Child, bool bShown)
		{
			bChanged |= Nodes[Child].bVisible != bShown;
			Nodes[Child].bVisible = bShown;
		};
		for (size_t Child : Children)
		{
			if (IsBar(Child))
			{
				Show(Child, !bLocked);
				continue;
			}
			// A piece of the locked frame: an image the layout hides, lying on one of the bars.
			const FNode& Node = Nodes[Child];
			const FUiLayoutProperty* Hidden = FindProperty(Node, PropertyHiddenByDefault);
			if (Node.Element->Type != TypeField || !Hidden || Hidden->Word == 0)
			{
				continue;
			}
			for (size_t Bar : Children)
			{
				const FBox& Box = Nodes[Bar].Original;
				if (IsBar(Bar) && Box.X0 == Node.Original.X0 && Box.Y0 == Node.Original.Y0 &&
					Box.X1 == Node.Original.X1 && Box.Y1 == Node.Original.Y1)
				{
					Show(Child, bLocked);
					break;
				}
			}
		}
		return bChanged;
	}
}
