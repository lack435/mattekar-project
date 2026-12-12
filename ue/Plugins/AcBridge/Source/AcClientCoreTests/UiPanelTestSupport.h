#pragma once

// Fixtures shared by ui_panel_test.cpp and its scenario headers.

#include "AcCore/AcUiArt.h"
#include "AcCore/AcUiCanvas.h"
#include "AcCore/AcUiLayoutDat.h"
#include "AcCore/AcUiPanel.h"

#include <cassert>
#include <cstdint>
#include <limits>
#include <map>
#include <vector>


using AcCore::EUiPropertyType;
using AcCore::EUiSurfaceKind;
using AcCore::FUiCanvas;
using AcCore::FUiFont;
using AcCore::FUiFontAtlases;
using AcCore::FUiLayoutDat;
using AcCore::FUiLayoutElement;
using AcCore::FUiLayoutImage;
using AcCore::FUiLayoutLookup;
using AcCore::FUiLayoutProperty;
using AcCore::FUiLayoutState;
using AcCore::FUiPanel;
using AcCore::FUiPanelResources;
using AcCore::FUiRect;
using AcCore::FUiSurface;

inline constexpr uint32_t Red = 0xFFFF0000u;
inline constexpr uint32_t Green = 0xFF00FF00u;
inline constexpr uint32_t Blue = 0xFF0000FFu;
inline constexpr uint32_t White = 0xFFFFFFFFu;

inline FUiLayoutElement MakeElement(uint32_t Key, uint32_t Type, int32_t X, int32_t Y, int32_t Width, int32_t Height)
{
	FUiLayoutElement Element;
	Element.Key = Key;
	Element.Id = Key;
	Element.Type = Type;
	Element.X = X;
	Element.Y = Y;
	Element.Width = Width;
	Element.Height = Height;
	Element.BaseState.IncorporationFlags = 0x1E;
	Element.Edges = {1, 1, 1, 1};
	return Element;
}

inline FUiSurface Solid(uint32_t Color, uint32_t Width = 1, uint32_t Height = 1)
{
	FUiSurface Surface;
	Surface.Width = Width;
	Surface.Height = Height;
	Surface.Format = 21;
	Surface.Pixels.assign(size_t{Width} * Height, Color);
	return Surface;
}

inline FUiLayoutProperty Word(uint32_t Name, uint32_t Value)
{
	FUiLayoutProperty Property;
	Property.Name = Name;
	Property.Type = EUiPropertyType::Integer;
	Property.Word = Value;
	return Property;
}

struct FResources
{
	std::map<uint32_t, FUiSurface> Images{{0x06000001u, Solid(Red)}, {0x06000002u, Solid(Green)},
		{0x06000003u, Solid(Blue)}};
	FUiFont Font;
	FUiSurface Atlas;
	FUiPanelResources Get() const
	{
		FUiPanelResources Resources;
		Resources.FindImage = [this](uint32_t Id) -> const FUiSurface*
		{
			const auto Found = Images.find(Id);
			return Found == Images.end() ? nullptr : &Found->second;
		};
		Resources.FindFont = [this](uint32_t Id) -> const FUiFont*
		{
			return Id == 0x40000002u && !Font.GetGlyphs().empty() ? &Font : nullptr;
		};
		Resources.FindAtlases = [this](const FUiFont&) { return FUiFontAtlases{&Atlas, nullptr}; };
		return Resources;
	}
};

inline FUiCanvas Canvas(uint32_t Width, uint32_t Height)
{
	FUiCanvas Result;
	Result.Width = Width;
	Result.Height = Height;
	Result.Pixels.assign(size_t{Width} * Height, 0);
	return Result;
}

inline uint32_t At(const FUiCanvas& Target, uint32_t X, uint32_t Y)
{
	return Target.Pixels[size_t{Y} * Target.Width + X];
}
