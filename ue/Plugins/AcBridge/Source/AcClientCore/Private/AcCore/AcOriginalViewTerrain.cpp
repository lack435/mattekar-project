#include "AcCore/AcOriginalViewTerrain.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcDatContainer.h"
#include "AcDatReader.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace AcCore
{
	static constexpr uint32_t RegionId = 0x13000000u;
	static constexpr uint32_t RoadType = 0x20u;
	static constexpr uint32_t FormatA8R8G8B8 = 21;
	static constexpr uint32_t FormatA8 = 28;
	static constexpr uint32_t FormatLandscapeAlpha = 244;

	static void ReadAlphaMaps(FDatReader& Reader, std::vector<FDatTerrainAlphaMap>& OutMaps)
	{
		OutMaps.resize(Reader.Count(8));
		for (FDatTerrainAlphaMap& Map : OutMaps)
		{
			Map.Code = Reader.U32();
			Map.TexGid = Reader.U32();
		}
	}

	bool DecodeDatTexMerge(const uint8_t* Bytes, size_t Size, FDatTexMerge& OutMerge)
	{
		OutMerge = {};
		FDatReader Reader(Bytes, Size);
		std::array<float, 256> Heights{};
		if (!ReadDatRegionHeights(Reader, Heights))
		{
			return false;
		}
		SkipDatRegionGameTime(Reader);
		const uint32_t Parts = Reader.U32();
		if (Parts & 0x10u)
		{
			SkipDatRegionSky(Reader);
		}
		if (Parts & 0x01u)
		{
			for (size_t Tables = Reader.Count(8); Tables && Reader.IsValid(); --Tables)
			{
				Reader.Skip(4);
				Reader.Skip(Reader.Count(20) * 20);
			}
		}
		if (Parts & 0x02u)
		{
			for (size_t SceneTypes = Reader.Count(8); SceneTypes && Reader.IsValid(); --SceneTypes)
			{
				Reader.Skip(4);
				Reader.Skip(Reader.Count(4) * 4);
			}
		}
		for (size_t TerrainTypes = Reader.Count(12); TerrainTypes && Reader.IsValid(); --TerrainTypes)
		{
			Reader.SkipPackedString();
			Reader.Skip(4);
			Reader.Skip(Reader.Count(4) * 4);
		}
		if (Reader.U32() != 0) // A palette-shift land surface; no DAT has one.
		{
			return false;
		}
		FDatTexMerge Merge;
		Merge.BaseTexSize = Reader.U32();
		ReadAlphaMaps(Reader, Merge.CornerMaps);
		ReadAlphaMaps(Reader, Merge.SideMaps);
		ReadAlphaMaps(Reader, Merge.RoadMaps);
		Merge.Textures.resize(Reader.Count(44));
		for (FDatTerrainTexture& Texture : Merge.Textures)
		{
			Texture.Type = Reader.U32();
			Texture.TexGid = Reader.U32();
			Texture.Tiling = Reader.U32();
			Reader.Skip(24); // Vertex brightness, saturation and hue ranges.
			Texture.DetailTiling = Reader.U32();
			Texture.DetailTexGid = Reader.U32();
		}
		if (!Reader.IsValid() || !Merge.BaseTexSize)
		{
			return false;
		}
		OutMerge = std::move(Merge);
		return true;
	}

	bool LoadDatTexMerge(const FDatContainer& Portal, FDatTexMerge& OutMerge)
	{
		std::vector<uint8_t> Bytes;
		if (!Portal.ReadBytes(RegionId, Bytes))
		{
			OutMerge = {};
			return false;
		}
		return DecodeDatTexMerge(Bytes.data(), Bytes.size(), OutMerge);
	}

	// ---- decoded images ----

	// A 0x05 ImgTex's first image present in the portal DAT (an alpha ImgTex can list a dangling
	// stub first), decoded as a terrain colour texture or mask.
	static bool ReadTerrainImage(const FDatContainer& Portal, uint32_t TexGid, bool bMask, FTerrainImage& OutImage,
		bool bKeepAlpha = false)
	{
		std::vector<uint8_t> Bytes;
		if ((TexGid >> 24) != 0x05 || !Portal.ReadBytes(TexGid, Bytes))
		{
			return false;
		}
		FByteReader ImgTex(Bytes.data(), Bytes.size());
		uint32_t Ignored = 0;
		uint8_t TextureType = 0;
		int32_t Count = 0;
		ImgTex.ReadU32(Ignored);
		ImgTex.ReadU32(Ignored);
		ImgTex.ReadU8(TextureType);
		ImgTex.ReadI32(Count);
		std::vector<uint8_t> Surface;
		for (int32_t Index = 0; Index < Count && !ImgTex.HasFailed(); ++Index)
		{
			uint32_t Image = 0;
			if (ImgTex.ReadU32(Image) && Image && Portal.ReadBytes(Image, Surface))
			{
				break;
			}
			Surface.clear();
		}
		if (Surface.empty())
		{
			return false;
		}
		FByteReader Reader(Surface.data(), Surface.size());
		int32_t Width = 0;
		int32_t Height = 0;
		uint32_t Format = 0;
		int32_t DataSize = 0;
		const uint8_t* Data = nullptr;
		Reader.ReadU32(Ignored);
		Reader.ReadU32(Ignored);
		Reader.ReadI32(Width);
		Reader.ReadI32(Height);
		Reader.ReadU32(Format);
		Reader.ReadI32(DataSize);
		if (Reader.HasFailed() || Width <= 0 || Height <= 0 || DataSize < 0 ||
			!Reader.ReadBytes(static_cast<size_t>(DataSize), Data))
		{
			return false;
		}
		const size_t Pixels = static_cast<size_t>(Width) * static_cast<size_t>(Height);
		FTerrainImage Image;
		Image.Width = Width;
		Image.Height = Height;
		if (bMask)
		{
			if ((Format != FormatLandscapeAlpha && Format != FormatA8) || static_cast<size_t>(DataSize) < Pixels)
			{
				return false;
			}
			Image.Bytes.assign(Data, Data + Pixels);
		}
		else
		{
			if (Format != FormatA8R8G8B8 || static_cast<size_t>(DataSize) < Pixels * 4)
			{
				return false;
			}
			if (bKeepAlpha)
			{
				Image.Bytes.assign(Data, Data + Pixels * 4);
			}
			else
			{
				Image.Bytes.resize(Pixels * 3);
				for (size_t Pixel = 0; Pixel < Pixels; ++Pixel)
				{
					// A little-endian A8R8G8B8 word: blue, green, red, alpha.
					Image.Bytes[Pixel * 3] = Data[Pixel * 4 + 2];
					Image.Bytes[Pixel * 3 + 1] = Data[Pixel * 4 + 1];
					Image.Bytes[Pixel * 3 + 2] = Data[Pixel * 4];
				}
			}
		}
		OutImage = std::move(Image);
		return true;
	}

	void FTerrainTextures::AddColor(uint32_t TexGid, FTerrainImage Image)
	{
		std::lock_guard<std::mutex> Lock(Mutex);
		Colors[TexGid] = std::move(Image);
	}

	void FTerrainTextures::AddMask(uint32_t TexGid, FTerrainImage Image)
	{
		std::lock_guard<std::mutex> Lock(Mutex);
		Masks[TexGid] = std::move(Image);
	}

	const FTerrainImage* FTerrainTextures::FindColor(uint32_t TexGid)
	{
		return Find(TexGid, false);
	}

	const FTerrainImage* FTerrainTextures::FindMask(uint32_t TexGid)
	{
		return Find(TexGid, true);
	}

	const FTerrainImage* FTerrainTextures::Find(uint32_t TexGid, bool bMask)
	{
		std::unordered_map<uint32_t, FTerrainImage>& Images = bMask ? Masks : Colors;
		std::unordered_map<uint32_t, bool>& Missing = bMask ? MissingMasks : MissingColors;
		{
			std::lock_guard<std::mutex> Lock(Mutex);
			if (const auto Found = Images.find(TexGid); Found != Images.end())
			{
				return &Found->second;
			}
			if (!Portal || Missing.count(TexGid))
			{
				return nullptr;
			}
		}
		FTerrainImage Image;
		const bool bRead = ReadTerrainImage(*Portal, TexGid, bMask, Image);
		std::lock_guard<std::mutex> Lock(Mutex);
		if (!bRead)
		{
			Missing[TexGid] = true;
			return nullptr;
		}
		// An unordered_map keeps element addresses across inserts, so returned pointers stay valid.
		return &Images.try_emplace(TexGid, std::move(Image)).first->second;
	}

	// ---- the cell's merge selection (TexMerge::FillTempTexBuffer) ----

	struct FMergeLayer
	{
		uint32_t TexGid = 0;
		uint32_t Tiling = 1;
		uint32_t AlphaGid = 0;
		int32_t Rotation = 0;
	};

	struct FCellMerge
	{
		uint32_t BaseTexGid = 0;
		uint32_t BaseTiling = 1;
		std::vector<FMergeLayer> Overlays;
	};

	// GetTerrainTex: the first description of the type, else the first description.
	static const FDatTerrainTexture* FindTerrainTexture(const FDatTexMerge& Merge, uint32_t Type)
	{
		for (const FDatTerrainTexture& Texture : Merge.Textures)
		{
			if (Texture.Type == Type)
			{
				return &Texture;
			}
		}
		return Merge.Textures.empty() ? nullptr : &Merge.Textures.front();
	}

	// GetTerrain: the base type and the (corner code, type) overlays merged over it.
	static uint32_t SelectTerrain(uint32_t Code, std::vector<std::pair<uint32_t, uint32_t>>& OutLayers)
	{
		const uint32_t Corner[4] = {(Code >> 15) & 0x1F, (Code >> 10) & 0x1F, (Code >> 5) & 0x1F, Code & 0x1F};
		int32_t Repeated = -1;
		for (int32_t First = 0; First < 3 && Repeated < 0; ++First)
		{
			for (int32_t Second = First + 1; Second < 4; ++Second)
			{
				if (Corner[First] == Corner[Second])
				{
					Repeated = First;
					break;
				}
			}
		}
		if (Repeated < 0)
		{
			OutLayers.push_back({2, Corner[1]});
			OutLayers.push_back({4, Corner[2]});
			OutLayers.push_back({8, Corner[3]});
			return Corner[0];
		}
		const uint32_t BaseType = Corner[Repeated];
		uint32_t OpenCode = 0;
		uint32_t OpenType = 0;
		for (uint32_t Index = 0; Index < 4; ++Index)
		{
			const uint32_t Type = Corner[Index];
			if (Type == BaseType)
			{
				continue;
			}
			const uint32_t CornerCode = 1u << Index;
			if (!OpenCode)
			{
				OpenCode = CornerCode;
				OpenType = Type;
				continue;
			}
			if (Type == OpenType && OpenCode == CornerCode >> 1)
			{
				OutLayers.push_back({OpenCode + CornerCode, OpenType});
				return BaseType;
			}
			OutLayers.push_back({OpenCode, OpenType});
			OutLayers.push_back({CornerCode, Type});
			return BaseType;
		}
		if (OpenCode)
		{
			OutLayers.push_back({OpenCode, OpenType});
		}
		return BaseType;
	}

	// The road classifier: true for an all-road cell; three-corner masks split in two.
	static bool RoadCodes(uint32_t Code, uint32_t& OutFirst, uint32_t& OutSecond)
	{
		const uint32_t Mask = ((Code & 0x0C000000u) ? 1u : 0u) | ((Code & 0x03000000u) ? 2u : 0u) |
			((Code & 0x00C00000u) ? 4u : 0u) | ((Code & 0x00300000u) ? 8u : 0u);
		switch (Mask)
		{
		case 7: OutFirst = 3; OutSecond = 6; break;
		case 11: OutFirst = 9; OutSecond = 3; break;
		case 13: OutFirst = 9; OutSecond = 12; break;
		case 14: OutFirst = 6; OutSecond = 12; break;
		case 15: OutFirst = 0; OutSecond = 0; break;
		default: OutFirst = Mask; OutSecond = 0; break;
		}
		return Mask == 15;
	}

	// The surface code's map draw: a wrapping 32-bit hash mapped to [0, 1), scaled and floored.
	static uint32_t MapIndex(uint32_t Code, double Count)
	{
		const uint32_t Hash = Code * 0x523AA99Eu - 0x51C9E74Au;
		return static_cast<uint32_t>(static_cast<int64_t>(std::floor(Hash * (1.0 / 4294967296.0) * Count)));
	}

	static uint32_t RotateCode(uint32_t Code)
	{
		Code *= 2;
		return Code > 0xF ? Code - 0xF : Code;
	}

	// FindTerrainAlpha: only the drawn map (from a float-rounded count) is tried.
	static bool FindTerrainAlpha(const FDatTexMerge& Merge, uint32_t CornerCode, uint32_t SurfaceCode, FMergeLayer& OutLayer)
	{
		const bool bCorner = CornerCode == 1 || CornerCode == 2 || CornerCode == 4 || CornerCode == 8;
		const std::vector<FDatTerrainAlphaMap>& Maps = bCorner ? Merge.CornerMaps : Merge.SideMaps;
		if (Maps.empty())
		{
			return false;
		}
		const uint32_t Index = MapIndex(SurfaceCode, static_cast<double>(static_cast<float>(Maps.size())));
		const FDatTerrainAlphaMap& Map = Maps[Index < Maps.size() ? Index : 0];
		uint32_t MapCode = Map.Code;
		int32_t Rotation = 0;
		while (MapCode != CornerCode)
		{
			MapCode = RotateCode(MapCode);
			if (++Rotation > 3)
			{
				return false;
			}
		}
		OutLayer.AlphaGid = Map.TexGid;
		OutLayer.Rotation = Rotation;
		return true;
	}

	// FindRoadAlpha: from the drawn start, the first road map whose code reaches the wanted one.
	static bool FindRoadAlpha(const FDatTexMerge& Merge, uint32_t RoadCode, uint32_t SurfaceCode, FMergeLayer& OutLayer)
	{
		const size_t Count = Merge.RoadMaps.size();
		const uint32_t Start = MapIndex(SurfaceCode, static_cast<double>(static_cast<uint32_t>(Count)));
		for (size_t Step = 0; Step < Count; ++Step)
		{
			const FDatTerrainAlphaMap& Map = Merge.RoadMaps[(Step + Start) % Count];
			uint32_t MapCode = Map.Code;
			for (int32_t Turns = 0; Turns < 4; ++Turns)
			{
				if (MapCode == RoadCode)
				{
					OutLayer.AlphaGid = Map.TexGid;
					OutLayer.Rotation = Turns;
					return true;
				}
				MapCode = RotateCode(MapCode);
			}
		}
		return false;
	}

	static bool BuildMerge(const FDatTexMerge& Merge, uint32_t SurfaceCode, FCellMerge& OutMerge)
	{
		OutMerge = {};
		std::vector<std::pair<uint32_t, uint32_t>> TerrainLayers;
		uint32_t BaseType = SelectTerrain(SurfaceCode, TerrainLayers);
		uint32_t FirstRoad = 0;
		uint32_t SecondRoad = 0;
		const bool bAllRoad = RoadCodes(SurfaceCode, FirstRoad, SecondRoad);
		const FDatTerrainTexture* Road = FindTerrainTexture(Merge, RoadType);
		if (bAllRoad && Road)
		{
			BaseType = RoadType;
		}
		const FDatTerrainTexture* Base = BaseType == RoadType ? Road : FindTerrainTexture(Merge, BaseType);
		OutMerge.BaseTexGid = Base ? Base->TexGid : 0;
		OutMerge.BaseTiling = Base ? Base->Tiling : 1;
		if (bAllRoad)
		{
			return true;
		}
		for (const auto& [CornerCode, Type] : TerrainLayers)
		{
			FMergeLayer Layer;
			if (!FindTerrainAlpha(Merge, CornerCode, SurfaceCode, Layer))
			{
				return false; // A terrain mask failure fails the whole fill.
			}
			const FDatTerrainTexture* Texture = FindTerrainTexture(Merge, Type);
			Layer.TexGid = Texture ? Texture->TexGid : 0;
			Layer.Tiling = Texture ? Texture->Tiling : 1;
			OutMerge.Overlays.push_back(Layer);
		}
		if (!Road)
		{
			return true;
		}
		for (const uint32_t RoadCode : {FirstRoad, SecondRoad})
		{
			if (!RoadCode)
			{
				break;
			}
			FMergeLayer Layer;
			if (!FindRoadAlpha(Merge, RoadCode, SurfaceCode, Layer))
			{
				continue; // A road mask failure skips that road.
			}
			Layer.TexGid = Road->TexGid;
			Layer.Tiling = Road->Tiling;
			OutMerge.Overlays.push_back(Layer);
		}
		return true;
	}

	// ImgTex::MergeTexture's byte mix: alpha 0 takes the overlay, 255 keeps the layer below.
	static uint8_t MergeChannel(uint8_t Overlay, uint8_t Previous, int32_t Alpha)
	{
		const int32_t Weight = Alpha > 128 ? Alpha + 1 : Alpha;
		return static_cast<uint8_t>((Overlay * (256 - Weight) + Previous * Weight) >> 8);
	}

	// ---- full-detail tiles: each layer sampled at the texel centre ----

	static void SampleTiled(const FTerrainImage& Texture, double U, double V, uint32_t Tiling, uint8_t OutRgb[3])
	{
		const double Repeats = std::max(1u, Tiling);
		const double Column = U * Repeats;
		const double Row = (1.0 - V) * Repeats;
		const int32_t X = std::clamp(static_cast<int32_t>((Column - std::floor(Column)) * Texture.Width), 0, Texture.Width - 1);
		const int32_t Y = std::clamp(static_cast<int32_t>((Row - std::floor(Row)) * Texture.Height), 0, Texture.Height - 1);
		const size_t Offset = (static_cast<size_t>(Y) * Texture.Width + X) * 3;
		OutRgb[0] = Texture.Bytes[Offset];
		OutRgb[1] = Texture.Bytes[Offset + 1];
		OutRgb[2] = Texture.Bytes[Offset + 2];
	}

	static int32_t SampleAlpha(const FTerrainImage& Mask, double U, double V, int32_t Rotation)
	{
		double Column = U;
		double Row = 1.0 - V;
		switch (Rotation)
		{
		case 1: Column = V; Row = U; break;
		case 2: Column = 1.0 - U; Row = V; break;
		case 3: Column = 1.0 - V; Row = 1.0 - U; break;
		default: break;
		}
		const int32_t X = std::clamp(static_cast<int32_t>(Column * Mask.Width), 0, Mask.Width - 1);
		const int32_t Y = std::clamp(static_cast<int32_t>(Row * Mask.Height), 0, Mask.Height - 1);
		return Mask.Bytes[static_cast<size_t>(Y) * Mask.Width + X];
	}

	static bool ComposeFull(const FCellMerge& Merge, FTerrainTextures& Textures, int32_t Size, std::vector<uint8_t>& OutRgba)
	{
		const FTerrainImage* Base = Textures.FindColor(Merge.BaseTexGid);
		if (!Base)
		{
			return false;
		}
		struct FLayer
		{
			const FTerrainImage* Texture;
			const FTerrainImage* Mask;
			uint32_t Tiling;
			int32_t Rotation;
		};
		std::vector<FLayer> Layers;
		for (const FMergeLayer& Overlay : Merge.Overlays)
		{
			const FTerrainImage* Texture = Textures.FindColor(Overlay.TexGid);
			const FTerrainImage* Mask = Textures.FindMask(Overlay.AlphaGid);
			if (!Mask)
			{
				return false; // The bake reads masks strictly.
			}
			if (Texture)
			{
				Layers.push_back({Texture, Mask, Overlay.Tiling, Overlay.Rotation});
			}
		}
		OutRgba.assign(static_cast<size_t>(Size) * Size * 4, 0);
		for (int32_t PixelY = 0; PixelY < Size; ++PixelY)
		{
			for (int32_t PixelX = 0; PixelX < Size; ++PixelX)
			{
				const double U = (PixelX + 0.5) / Size;
				const double V = (PixelY + 0.5) / Size;
				uint8_t Rgb[3];
				SampleTiled(*Base, U, V, Merge.BaseTiling, Rgb);
				for (const FLayer& Layer : Layers)
				{
					const int32_t Alpha = SampleAlpha(*Layer.Mask, U, V, Layer.Rotation);
					if (Alpha >= 255)
					{
						continue;
					}
					uint8_t Over[3];
					SampleTiled(*Layer.Texture, U, V, Layer.Tiling, Over);
					for (int32_t Channel = 0; Channel < 3; ++Channel)
					{
						Rgb[Channel] = MergeChannel(Over[Channel], Rgb[Channel], Alpha);
					}
				}
				uint8_t* Pixel = &OutRgba[(static_cast<size_t>(PixelY) * Size + PixelX) * 4];
				Pixel[0] = Rgb[0];
				Pixel[1] = Rgb[1];
				Pixel[2] = Rgb[2];
				Pixel[3] = 255;
			}
		}
		return true;
	}

	// ---- coarse tiles: the base copied at source size, overlays by nearest mask texel ----

	static void ApplyCoarseOverlay(std::vector<uint8_t>& Rgba, int32_t Size, const FTerrainImage& Source,
		const FTerrainImage& Mask, int32_t Rotation)
	{
		const int32_t Repeat = std::max(1, Size / Mask.Width);
		const int32_t Step = std::max(1, Mask.Width / Size);
		const bool bWrap = Repeat > 1;
		const size_t SourceBytes = Source.Bytes.size();
		for (int32_t Y = 0; Y < Size; ++Y)
		{
			for (int32_t X = 0; X < Size; ++X)
			{
				const int32_t Column = X / Repeat * Step;
				const int32_t Row = Y / Repeat * Step;
				int32_t MaskX = Column;
				int32_t MaskY = Row;
				switch (Rotation)
				{
				case 1: MaskX = Mask.Width - 1 - Row; MaskY = Column; break;
				case 2: MaskX = Mask.Width - 1 - Column; MaskY = Mask.Height - 1 - Row; break;
				case 3: MaskX = Row; MaskY = Mask.Height - 1 - Column; break;
				default: break;
				}
				const int32_t Alpha = Mask.Bytes[static_cast<size_t>(std::clamp(MaskY, 0, Mask.Height - 1)) * Mask.Width +
					std::clamp(MaskX, 0, Mask.Width - 1)];
				if (Alpha == 255)
				{
					continue;
				}
				const int32_t SourceX = bWrap ? X % Source.Width : X;
				const int32_t SourceY = bWrap ? Y % Source.Height : Y;
				const int64_t Input = (static_cast<int64_t>(SourceY) * Source.Width + SourceX) * 3;
				if (Input >= static_cast<int64_t>(SourceBytes) - 2)
				{
					continue;
				}
				uint8_t* Pixel = &Rgba[(static_cast<size_t>(Y) * Size + X) * 4];
				for (int32_t Channel = 0; Channel < 3; ++Channel)
				{
					Pixel[Channel] = MergeChannel(Source.Bytes[static_cast<size_t>(Input) + Channel], Pixel[Channel], Alpha);
				}
			}
		}
	}

	static bool ComposeCoarse(const FCellMerge& Merge, FTerrainTextures& Textures, int32_t Size, std::vector<uint8_t>& OutRgba)
	{
		const FTerrainImage* Source = Textures.FindColor(Merge.BaseTexGid);
		if (!Source)
		{
			return false;
		}
		const int64_t PixelCount = static_cast<int64_t>(Size) * Size;
		OutRgba.assign(static_cast<size_t>(PixelCount) * 4, 0);
		const int32_t Tiling = static_cast<int32_t>(std::max(1u, Merge.BaseTiling));
		// Retail copies at source dimensions into the destination pitch, bounded by the upload.
		for (int32_t TileX = 0; TileX < Tiling; ++TileX)
		{
			for (int32_t TileY = 0; TileY < Tiling; ++TileY)
			{
				for (int32_t Y = 0; Y < Source->Height; ++Y)
				{
					const int64_t Destination = (static_cast<int64_t>(TileY) * Source->Height + Y) * Size +
						static_cast<int64_t>(TileX) * Source->Width;
					if (Destination >= PixelCount)
					{
						break;
					}
					const int64_t Length = std::min<int64_t>(Source->Width, PixelCount - Destination);
					for (int64_t X = 0; X < Length; ++X)
					{
						const size_t Input = (static_cast<size_t>(Y) * Source->Width + static_cast<size_t>(X)) * 3;
						uint8_t* Pixel = &OutRgba[static_cast<size_t>(Destination + X) * 4];
						Pixel[0] = Source->Bytes[Input];
						Pixel[1] = Source->Bytes[Input + 1];
						Pixel[2] = Source->Bytes[Input + 2];
						Pixel[3] = 255;
					}
				}
			}
		}
		for (const FMergeLayer& Overlay : Merge.Overlays)
		{
			const FTerrainImage* Texture = Textures.FindColor(Overlay.TexGid);
			const FTerrainImage* Mask = Textures.FindMask(Overlay.AlphaGid);
			if (!Mask)
			{
				return false;
			}
			if (Texture)
			{
				ApplyCoarseOverlay(OutRgba, Size, *Texture, *Mask, Overlay.Rotation);
			}
		}
		return true;
	}

	// ---- the mip chain the bake stores ----

	// BGRA levels to 1x1. Each smaller level is the 2x2 average of the one above, written into the leading
	// part of the same buffer; half-integer ties round down except just below 16, 32, ... 112, as the
	// reference GPU's generated mips do.
	static void AppendTerrainMipChain(std::vector<uint8_t>& Pixels, int32_t Size, bool bFlipRows,
		std::vector<uint8_t>& OutLevels)
	{
		OutLevels.clear();
		for (int32_t Side = Size; Side > 0; Side /= 2)
		{
			const size_t Stride = static_cast<size_t>(Side) * 4;
			for (int32_t Row = 0; Row < Side; ++Row)
			{
				const size_t Source = static_cast<size_t>(bFlipRows ? Side - 1 - Row : Row) * Stride;
				OutLevels.insert(OutLevels.end(), Pixels.begin() + Source, Pixels.begin() + Source + Stride);
			}
			for (int32_t Row = 0; Row < Side / 2; ++Row)
			{
				for (int32_t Column = 0; Column < Side / 2; ++Column)
				{
					const size_t Source = 2 * static_cast<size_t>(Row) * Stride + 8 * static_cast<size_t>(Column);
					const size_t Destination = (static_cast<size_t>(Row) * (Side / 2) + Column) * 4;
					for (size_t Channel = 0; Channel < 4; ++Channel)
					{
						const size_t First = Source + Channel;
						const int32_t Sum = Pixels[First] + Pixels[First + 4] + Pixels[First + Stride] + Pixels[First + Stride + 4];
						const int32_t Rounding = Sum < 510 && (Sum & 63) == 62 ? 2 : 1;
						Pixels[Destination + Channel] = static_cast<uint8_t>((Sum + Rounding) / 4);
					}
				}
			}
		}
	}

	bool LoadDatTerrainDetailTexture(const FDatContainer& Portal, uint32_t TexGid, int32_t& OutSize,
		std::vector<uint8_t>& OutLevels)
	{
		OutSize = 0;
		OutLevels.clear();
		FTerrainImage Image;
		if (!ReadTerrainImage(Portal, TexGid, false, Image, true) || Image.Width != Image.Height ||
			(Image.Width & (Image.Width - 1)) != 0)
		{
			return false;
		}
		OutSize = Image.Width;
		AppendTerrainMipChain(Image.Bytes, Image.Width, false, OutLevels);
		return true;
	}

	int32_t OriginalViewTerrainTileSize(const FDatTexMerge& Merge, int32_t DetailPreference, uint32_t SurfaceCode)
	{
		// Very High and High both use the unshifted merge size.
		static constexpr int32_t Shifts[] = {0, 0, 1, 2, 4};
		const int32_t Shift = Shifts[std::clamp(DetailPreference, 0, 4)];
		const int32_t Size = std::max(8, static_cast<int32_t>(Merge.BaseTexSize >> Shift));
		const int32_t Divisor = std::max(1, static_cast<int32_t>(SurfaceCode >> 28));
		return std::max(8, Size / Divisor);
	}

	bool ComposeOriginalViewTerrainTile(const FDatTexMerge& Merge, FTerrainTextures& Textures,
		uint32_t SurfaceCode, int32_t TileSize, std::vector<uint8_t>& OutLevels)
	{
		OutLevels.clear();
		FCellMerge Cell;
		if (TileSize < 1 || TileSize > 4096 || !BuildMerge(Merge, SurfaceCode, Cell))
		{
			return false;
		}
		const bool bCoarse = (SurfaceCode >> 28) != 1;
		std::vector<uint8_t> Rgba;
		if (!(bCoarse ? ComposeCoarse(Cell, Textures, TileSize, Rgba) : ComposeFull(Cell, Textures, TileSize, Rgba)))
		{
			return false;
		}
		for (size_t Index = 0; Index < Rgba.size(); Index += 4)
		{
			std::swap(Rgba[Index], Rgba[Index + 2]);
		}
		AppendTerrainMipChain(Rgba, TileSize, /*bFlipRows=*/!bCoarse, OutLevels);
		return true;
	}
}
