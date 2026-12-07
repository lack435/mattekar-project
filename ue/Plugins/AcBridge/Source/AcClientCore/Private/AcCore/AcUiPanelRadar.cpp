#include "AcCore/AcUiPanel.h"

#include <algorithm>
#include <cmath>

// The radar (gmRadarUI; re/wire/ui-radar.md): heading-up blips over the window's own elements, the player's mark at
// the centre, and the compass tokens on a circle that turns with the heading.
namespace AcCore
{
	static constexpr uint32_t PropertyRadarRadius = 0x1000002D;
	static constexpr uint32_t PropertyRadarCenter = 0x1000002E;
	static constexpr uint32_t PropertyRadarCenterX = 0x1000002F;
	static constexpr uint32_t PropertyRadarCenterY = 0x10000030;
	static constexpr uint32_t PropertyNorthToken = 0x10000031;
	static constexpr uint32_t PropertySouthToken = 0x10000032;
	static constexpr uint32_t PropertyEastToken = 0x10000033;
	static constexpr uint32_t PropertyWestToken = 0x10000034;
	static constexpr uint32_t RadarPlayerColor = 0xFF00FF00u;
	// Contacts this far above or below the player draw darker.
	static constexpr float RadarDimHeight = 5.0f;
	static constexpr float RadarDimFactor = 0.65f;
	static constexpr int32_t RadarHoverReachSquared = 36;

	enum ERadarShape : uint32_t
	{
		RadarCircle = 1,
		RadarBox = 2,
		RadarX = 3,
		RadarPlus = 4,
		RadarTriangle = 5,
		RadarInvertedTriangle = 6,
		RadarXBox = 7,
	};

	// RGBAColor::GetColor32: each channel truncated from its 0 to 1 value times 255.
	static uint32_t RadarChannel(float Value)
	{
		return static_cast<uint32_t>(std::clamp(static_cast<int32_t>(static_cast<double>(Value) * 255.0), 0, 255));
	}

	bool FUiPanel::SetRadarView(uint32_t ElementId, const FUiRadarView& View)
	{
		FNode* Found = FindNode(ElementId);
		const FUiLayoutProperty* Radius = Found ? FindProperty(*Found, PropertyRadarRadius) : nullptr;
		const FUiLayoutProperty* Center = Found ? FindProperty(*Found, PropertyRadarCenter) : nullptr;
		if (!Radius || !Center || !(View.RangeMeters > 1.0f))
		{
			return false;
		}
		const size_t Node = static_cast<size_t>(Found - Nodes.data());
		FNode& Radar = Nodes[Node];
		Radar.bHasRadar = true;
		for (const std::pair<uint32_t, uint32_t>& Member : Center->Members)
		{
			if (Member.first == PropertyRadarCenterX)
			{
				Radar.RadarCenterX = static_cast<int32_t>(Member.second);
			}
			else if (Member.first == PropertyRadarCenterY)
			{
				Radar.RadarCenterY = static_cast<int32_t>(Member.second);
			}
		}
		// The tokens move only when the heading changes (the cache starts at 0).
		if (View.HeadingDegrees != Radar.RadarHeading)
		{
			Radar.RadarHeading = View.HeadingDegrees;
			PlaceRadarTokens(Node, View.HeadingDegrees);
		}
		FNode& Placed = Nodes[Node];
		Placed.bRadarBlank = View.bBlank;
		Placed.RadarBlips.clear();
		// DrawObjects: inside a metre of the range only, heading-up at Radius / Range pixels a metre, truncated.
		const double CenterX = Placed.RadarCenterX;
		const double CenterY = Placed.RadarCenterY;
		const int32_t PixelRadius = static_cast<int32_t>(Radius->Word);
		const float Scale = static_cast<float>(PixelRadius) / View.RangeMeters;
		const double Reach = static_cast<double>(View.RangeMeters) - 1.0;
		for (size_t Index = 0; Index < View.Contacts.size(); ++Index)
		{
			const FUiRadarContact& Contact = View.Contacts[Index];
			const double X = Contact.X;
			const double Y = Contact.Y;
			if (!std::isfinite(X) || !std::isfinite(Y) || X * X + Y * Y >= Reach * Reach)
			{
				continue;
			}
			const int32_t PixelX = static_cast<int32_t>(X * Scale + CenterX);
			const int32_t PixelY = static_cast<int32_t>(CenterY - Y * Scale);
			if (PixelX < Placed.RadarCenterX - PixelRadius || PixelX > Placed.RadarCenterX + PixelRadius ||
				PixelY < Placed.RadarCenterY - PixelRadius || PixelY > Placed.RadarCenterY + PixelRadius)
			{
				continue;
			}
			const float Dim = std::fabs(Contact.Z) >= RadarDimHeight ? RadarDimFactor : 1.0f;
			const uint32_t Color = 0xFF000000u | (RadarChannel(Contact.Red * Dim) << 16) |
				(RadarChannel(Contact.Green * Dim) << 8) | RadarChannel(Contact.Blue * Dim);
			Placed.RadarBlips.push_back({PixelX, PixelY, Contact.Shape, Color, Contact.bSelected, Index});
		}
		return true;
	}

	// UpdateCompassTokens: each token on a circle about the centre, as far out as its layout box's centre was, at the
	// heading plus its own quarter (north a half turn, east a quarter, south none, west three quarters).
	void FUiPanel::PlaceRadarTokens(size_t Node, float HeadingDegrees)
	{
		struct FToken
		{
			uint32_t Property;
			double Offset;
		};
		static constexpr FToken Tokens[] = {
			{PropertyNorthToken, 3.141592653589793},
			{PropertyEastToken, static_cast<double>(1.5707964f)},
			{PropertySouthToken, 0.0},
			{PropertyWestToken, static_cast<double>(4.712389f)},
		};
		const float Angle = HeadingDegrees * 0.017453292f;
		const float CenterX = static_cast<float>(Nodes[Node].RadarCenterX);
		const float CenterY = static_cast<float>(Nodes[Node].RadarCenterY);
		for (const FToken& Token : Tokens)
		{
			const FUiLayoutProperty* Property = FindProperty(Nodes[Node], Token.Property);
			const size_t Child = Property ? FindDescendant(Node, Property->Word) : static_cast<size_t>(-1);
			if (Child == static_cast<size_t>(-1))
			{
				continue;
			}
			const FBox& Layout = Nodes[Child].Original;
			const float Width = static_cast<float>(Layout.X1 - Layout.X0 + 1);
			const float Height = static_cast<float>(Layout.Y1 - Layout.Y0 + 1);
			const float BoxX = static_cast<float>(Layout.X0 + Layout.X1) / 2.0f - CenterX;
			const float BoxY = static_cast<float>(Layout.Y0 + Layout.Y1) / 2.0f - CenterY;
			const float Magnitude = std::sqrt(BoxX * BoxX + BoxY * BoxY);
			const double Turn = static_cast<double>(Angle) + Token.Offset;
			const float OffsetX = static_cast<float>(std::sin(Turn) * Magnitude);
			const float PlaceY = static_cast<float>(std::cos(Turn) * Magnitude + CenterY);
			const int32_t Top = static_cast<int32_t>(PlaceY - Height * 0.5f);
			const int32_t Left = static_cast<int32_t>(static_cast<float>(OffsetX + CenterX) - Width * 0.5f);
			MoveTo(Child, Left, Top);
		}
	}

	bool FUiPanel::FindRadarContactAt(int32_t X, int32_t Y, size_t& OutIndex) const
	{
		bool bFound = false;
		int32_t Best = RadarHoverReachSquared + 1;
		VisitShown([&](size_t Node, const FUiRect& Box, const FUiRect&)
		{
			const FNode& Radar = Nodes[Node];
			if (!Radar.bHasRadar || Radar.bRadarBlank)
			{
				return;
			}
			for (const FRadarBlip& Blip : Radar.RadarBlips)
			{
				const int32_t DeltaX = X - Box.Left - Blip.X;
				const int32_t DeltaY = Y - Box.Top - Blip.Y;
				const int32_t Distance = DeltaX * DeltaX + DeltaY * DeltaY;
				if (Distance <= RadarHoverReachSquared && Distance < Best)
				{
					Best = Distance;
					OutIndex = Blip.Contact;
					bFound = true;
				}
			}
		});
		return bFound;
	}

	// Every mark is single pixels written as they are (SurfaceWindow::FillArea), clipped to the radar.
	void FUiPanel::DrawRadar(FUiCanvas& Canvas, const FNode& Node, const FUiRect& Box, const FUiRect& Clip) const
	{
		const auto Put = [&](int32_t X, int32_t Y, uint32_t Color)
		{
			const int32_t CanvasX = Box.Left + X;
			const int32_t CanvasY = Box.Top + Y;
			if (CanvasX >= Clip.Left && CanvasX < Clip.Right && CanvasY >= Clip.Top && CanvasY < Clip.Bottom &&
				CanvasX >= 0 && CanvasY >= 0 && CanvasX < static_cast<int32_t>(Canvas.Width) &&
				CanvasY < static_cast<int32_t>(Canvas.Height))
			{
				Canvas.Pixels[static_cast<size_t>(CanvasY) * Canvas.Width + static_cast<size_t>(CanvasX)] = Color;
			}
		};
		const auto Edges = [&](int32_t X, int32_t Y, uint32_t Color)
		{
			Put(X, Y - 1, Color);
			Put(X, Y + 1, Color);
			Put(X - 1, Y, Color);
			Put(X + 1, Y, Color);
		};
		const auto Corners = [&](int32_t X, int32_t Y, uint32_t Color)
		{
			Put(X + 1, Y + 1, Color);
			Put(X - 1, Y - 1, Color);
			Put(X - 1, Y + 1, Color);
			Put(X + 1, Y - 1, Color);
		};
		// An admin's black fog blanks the blips; the player's mark still draws.
		const std::vector<FRadarBlip> NoBlips;
		for (const FRadarBlip& Blip : Node.bRadarBlank ? NoBlips : Node.RadarBlips)
		{
			const int32_t X = Blip.X;
			const int32_t Y = Blip.Y;
			const uint32_t Color = Blip.Color;
			switch (Blip.Shape)
			{
			case RadarCircle:
				Put(X, Y, Color);
				break;
			case RadarBox:
				Edges(X, Y, Color);
				Corners(X, Y, Color);
				break;
			case RadarX:
				Put(X, Y, Color);
				Corners(X, Y, Color);
				break;
			case RadarTriangle:
				Put(X, Y, Color);
				Put(X - 1, Y + 1, Color);
				Put(X, Y + 1, Color);
				Put(X + 1, Y + 1, Color);
				break;
			case RadarInvertedTriangle:
				Put(X, Y, Color);
				Put(X - 1, Y - 1, Color);
				Put(X, Y - 1, Color);
				Put(X + 1, Y - 1, Color);
				break;
			case RadarXBox:
				Edges(X, Y, Color);
				Corners(X, Y, Color);
				Put(X - 2, Y - 2, Color);
				Put(X + 2, Y - 2, Color);
				Put(X - 2, Y + 2, Color);
				Put(X + 2, Y + 2, Color);
				break;
			case RadarPlus:
			default:
				// Retail only hands out shapes 1 to 7; any other value draws as the default plus.
				Put(X, Y, Color);
				Edges(X, Y, Color);
				break;
			}
			if (Blip.bSelected)
			{
				// DrawSelected: a 7 x 7 square outline without its corners, in the blip's colour.
				for (int32_t Step = -2; Step <= 2; ++Step)
				{
					Put(X + Step, Y + 3, Color);
					Put(X + 3, Y + Step, Color);
					Put(X + Step, Y - 3, Color);
					Put(X - 3, Y + Step, Color);
				}
			}
		}
		// The player: a green plus five pixels across at the centre, drawn last and never dimmed.
		const int32_t CenterX = Node.RadarCenterX;
		const int32_t CenterY = Node.RadarCenterY;
		Put(CenterX, CenterY, RadarPlayerColor);
		Edges(CenterX, CenterY, RadarPlayerColor);
		Put(CenterX - 2, CenterY, RadarPlayerColor);
		Put(CenterX + 2, CenterY, RadarPlayerColor);
		Put(CenterX, CenterY - 2, RadarPlayerColor);
		Put(CenterX, CenterY + 2, RadarPlayerColor);
	}
}
