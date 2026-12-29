#include "AcCore/AcPhysicsDat.h"

#include "AcDatReader.h"
#include "AcTransitionGeometry.h"
#include <utility>

namespace AcCore
{
	enum class EBspTree { Drawing, Physics, Cell };

	static constexpr uint32_t MakeTag(char A, char B, char C, char D)
	{
		return (static_cast<uint32_t>(A) << 24) | (static_cast<uint32_t>(B) << 16) |
			(static_cast<uint32_t>(C) << 8) | static_cast<uint32_t>(D);
	}

	static bool ReadVertices(FDatReader& Reader, std::map<uint16_t, FDatVector>& OutVertices,
		FDatCellDrawing* Drawing = nullptr)
	{
		const uint32_t Type = Reader.U32();
		const size_t Count = Reader.Count(28);
		if (Type != 1 && Count)
		{
			return false;
		}
		for (size_t Index = 0; Index < Count && Reader.IsValid(); ++Index)
		{
			const uint16_t Id = Reader.U16();
			const size_t TextureCount = Reader.U16();
			OutVertices[Id] = Reader.Vector();
			if (Drawing)
			{
				FDatVertexDrawing& Vertex = Drawing->Vertices[Id];
				Vertex.Normal = Reader.Vector();
				Vertex.Uvs.resize(Reader.Count(static_cast<uint32_t>(TextureCount), 8));
				for (std::array<float, 2>& Uv : Vertex.Uvs)
				{
					Uv = {Reader.Float(), Reader.Float()};
				}
			}
			else
			{
				Reader.Skip(12 + TextureCount * 8);
			}
		}
		return Reader.IsValid();
	}

	static void ReadU16List(FDatReader& Reader, size_t Count, std::vector<uint16_t>& OutValues)
	{
		OutValues.resize(Count);
		for (uint16_t& Value : OutValues)
		{
			Value = Reader.U16();
		}
	}

	static void ReadUvIndices(FDatReader& Reader, size_t Count, std::vector<uint8_t>* OutValues)
	{
		if (!OutValues)
		{
			Reader.Skip(Count);
			return;
		}
		OutValues->resize(Count);
		for (uint8_t& Value : *OutValues)
		{
			Value = Reader.U8();
		}
	}

	static void ReadPolygons(FDatReader& Reader, uint32_t StoredCount,
		std::map<uint16_t, FDatPolygon>* OutPolygons, std::vector<uint16_t>* OutPolygonOrder = nullptr,
		FDatCellDrawing* Drawing = nullptr)
	{
		const size_t Count = Reader.Count(StoredCount, 12);
		for (size_t Index = 0; Index < Count && Reader.IsValid(); ++Index)
		{
			const uint16_t Id = Reader.U16();
			const size_t PointCount = Reader.U8();
			FDatPolygon Polygon{};
			Polygon.Stippling = Reader.U8();
			Polygon.Sides = Reader.U32();
			Polygon.PositiveSurface = Reader.I16();
			Polygon.NegativeSurface = Reader.I16();
			if (OutPolygons)
			{
				Polygon.VertexIds.resize(PointCount);
				for (int16_t& VertexId : Polygon.VertexIds)
				{
					VertexId = Reader.I16();
				}
				if (Polygon.Sides == 1)
				{
					Polygon.NegativeSurface = Polygon.PositiveSurface;
				}
			}
			else
			{
				Reader.Skip(PointCount * 2);
			}
			FDatPolygonUvs* Uvs = Drawing ? &Drawing->Polygons[Id] : nullptr;
			if (!(Polygon.Stippling & 4))
			{
				ReadUvIndices(Reader, PointCount, Uvs ? &Uvs->Positive : nullptr);
			}
			if (Polygon.Sides == 2 && !(Polygon.Stippling & 8))
			{
				ReadUvIndices(Reader, PointCount, Uvs ? &Uvs->Negative : nullptr);
			}
			if (OutPolygons)
			{
				(*OutPolygons)[Id] = std::move(Polygon);
			}
			if (OutPolygonOrder)
			{
				OutPolygonOrder->push_back(Id);
			}
		}
	}

	static bool ReadBsp(FDatReader& Reader, EBspTree Tree, std::unique_ptr<FDatBspNode>* OutNode,
		unsigned Depth = 0, std::vector<FDatDrawingPortal>* OutPortals = nullptr,
		std::optional<FDatSphere>* OutDrawingSphere = nullptr)
	{
		if (Depth > 256)
		{
			return false;
		}
		FDatBspNode Node{};
		Node.Tag = Reader.U32();
		const bool bPortal = Node.Tag == MakeTag('P', 'O', 'R', 'T');
		if (Node.Tag == MakeTag('L', 'E', 'A', 'F'))
		{
			if (Tree == EBspTree::Cell)
			{
				return false; // This layout is unknown and does not occur in the retail DATs.
			}
			Node.LeafIndex = Reader.I32();
			if (Tree == EBspTree::Physics)
			{
				Node.bSolid = Reader.U32() != 0;
				Node.Sphere = Reader.Sphere();
				ReadU16List(Reader, Reader.LimitedCount(2, MaximumShortIds), Node.PolygonIds);
			}
		}
		else
		{
			Node.SplittingPlane = {Reader.Vector(), Reader.Float()};
			bool bPositive = false;
			bool bNegative = false;
			switch (Node.Tag)
			{
			case MakeTag('P', 'O', 'R', 'T'):
			case MakeTag('B', 'P', 'n', 'N'):
			case MakeTag('B', 'P', 'I', 'N'):
				bPositive = true;
				bNegative = true;
				break;
			case MakeTag('B', 'P', 'n', 'n'):
			case MakeTag('B', 'P', 'I', 'n'):
				bPositive = true;
				break;
			case MakeTag('B', 'p', 'I', 'N'):
				bNegative = true;
				break;
			case MakeTag('B', 'p', 'I', 'n'):
			case MakeTag('B', 'P', 'O', 'L'):
			case MakeTag('B', 'P', 'F', 'L'):
				break;
			default:
				return false;
			}
			if ((bPositive && !ReadBsp(Reader, Tree, OutNode ? &Node.Positive : nullptr, Depth + 1, OutPortals)) ||
				(bNegative && !ReadBsp(Reader, Tree, OutNode ? &Node.Negative : nullptr, Depth + 1, OutPortals)))
			{
				return false;
			}
			if (Tree == EBspTree::Drawing)
			{
				const FDatSphere Sphere = Reader.Sphere();
				if (OutDrawingSphere)
				{
					*OutDrawingSphere = Sphere;
				}
				const size_t PolygonCount = Reader.Count(2);
				const size_t PortalCount = bPortal ? Reader.LimitedCount(4, MaximumShortIds) : 0;
				Reader.Skip(PolygonCount * 2);
				if (OutPortals)
				{
					for (size_t Index = 0; Index < PortalCount && Reader.IsValid(); ++Index)
					{
						OutPortals->push_back({Reader.U16(), Reader.I16()});
					}
				}
				else
				{
					Reader.Skip(PortalCount * 4);
				}
			}
			else if (Tree == EBspTree::Physics && !bPortal)
			{
				Node.Sphere = Reader.Sphere();
			}
		}
		if (!Reader.IsValid())
		{
			return false;
		}
		if (OutNode)
		{
			*OutNode = std::make_unique<FDatBspNode>(std::move(Node));
		}
		return true;
	}

	static bool ReadGfxObj(const uint8_t* Bytes, size_t Size, FDatGfxObj& OutRecord,
		FDatGfxObjDrawing* Drawing, FDatGfxObjSurfaceData* SurfaceData = nullptr)
	{
		OutRecord = {};
		FDatReader Reader(Bytes, Size);
		FDatGfxObj Record{};
		Record.Id = Reader.U32();
		Record.Flags = Reader.U32();
		const size_t SurfaceCount = Reader.Count(Reader.PackedCount(), 4);
		if (SurfaceData)
		{
			SurfaceData->Surfaces.resize(SurfaceCount);
			for (uint32_t& Surface : SurfaceData->Surfaces)
			{
				Surface = Reader.U32();
			}
		}
		else
		{
			Reader.Skip(SurfaceCount * 4);
		}
		FDatCellDrawing* SurfaceDrawing = SurfaceData ? &SurfaceData->Drawing : nullptr;
		if (Record.Id >> 24 != 1 || !ReadVertices(Reader, Record.Vertices, SurfaceDrawing))
		{
			return false;
		}
		if (Record.Flags & 1)
		{
			ReadPolygons(Reader, Reader.PackedCount(), &Record.PhysicsPolygons);
			if (!ReadBsp(Reader, EBspTree::Physics, &Record.PhysicsBsp))
			{
				return false;
			}
		}
		Reader.Skip(12); // Sort center.
		if (Record.Flags & 2)
		{
			ReadPolygons(Reader, Reader.PackedCount(), Drawing ? &Drawing->Polygons : nullptr,
				Drawing ? &Drawing->PolygonOrder : nullptr, SurfaceDrawing);
			if (!ReadBsp(Reader, EBspTree::Drawing, nullptr, 0, Drawing ? &Drawing->Portals : nullptr,
				Drawing ? &Drawing->DrawingSphere : nullptr))
			{
				return false;
			}
		}
		if (Record.Flags & 8)
		{
			Reader.Skip(4); // Degrade table id.
		}
		if (!Reader.IsComplete())
		{
			return false;
		}
		OutRecord = std::move(Record);
		return true;
	}

	bool DecodeDatGfxObj(const uint8_t* Bytes, size_t Size, FDatGfxObj& OutRecord)
	{
		return ReadGfxObj(Bytes, Size, OutRecord, nullptr);
	}

	bool DecodeDatGfxObjDrawing(const uint8_t* Bytes, size_t Size, FDatGfxObjDrawing& OutDrawing,
		FDatGfxObjSurfaceData* OutSurfaceData)
	{
		OutDrawing = {};
		if (OutSurfaceData)
		{
			*OutSurfaceData = {};
		}
		FDatGfxObjDrawing Drawing{};
		FDatGfxObj Record{};
		FDatGfxObjSurfaceData SurfaceData{};
		if (!ReadGfxObj(Bytes, Size, Record, &Drawing, OutSurfaceData ? &SurfaceData : nullptr))
		{
			return false;
		}
		Drawing.Id = Record.Id;
		Drawing.Vertices = std::move(Record.Vertices);
		OutDrawing = std::move(Drawing);
		if (OutSurfaceData)
		{
			*OutSurfaceData = std::move(SurfaceData);
		}
		return true;
	}

	bool DoesDatCellContainPoint(const FDatCellStruct& Cell, FDatVector Point)
	{
		return Cell.CellBsp && TransitionGeometry::ContainsPoint(Cell.CellBsp.get(), Point);
	}

	static bool ReadCellStruct(FDatReader& Reader, FDatCellStruct& OutCell, bool bIncludeDrawing)
	{
		const uint32_t PolygonCount = Reader.U32();
		const uint32_t PhysicsCount = Reader.U32();
		const uint32_t PortalCount = Reader.U32();
		if (bIncludeDrawing)
		{
			OutCell.Drawing = std::make_unique<FDatCellDrawing>();
		}
		if (!ReadVertices(Reader, OutCell.Vertices, OutCell.Drawing.get()))
		{
			return false;
		}
		ReadPolygons(Reader, PolygonCount, &OutCell.Polygons, nullptr, OutCell.Drawing.get());
		ReadU16List(Reader, Reader.Count(PortalCount, 2), OutCell.Portals);
		Reader.Align();
		if (!ReadBsp(Reader, EBspTree::Cell, &OutCell.CellBsp))
		{
			return false;
		}
		ReadPolygons(Reader, PhysicsCount, &OutCell.PhysicsPolygons);
		if (!ReadBsp(Reader, EBspTree::Physics, &OutCell.PhysicsBsp))
		{
			return false;
		}
		if (Reader.U32() && !ReadBsp(Reader, EBspTree::Drawing, nullptr))
		{
			return false;
		}
		Reader.Align();
		return Reader.IsValid();
	}

	static bool ReadEnvironment(const uint8_t* Bytes, size_t Size, FDatEnvironment& OutRecord, bool bIncludeDrawing)
	{
		OutRecord = {};
		FDatReader Reader(Bytes, Size);
		FDatEnvironment Record{};
		Record.Id = Reader.U32();
		if (Record.Id >> 24 != 0x0D)
		{
			return false;
		}
		const size_t Count = Reader.LimitedCount(16, MaximumShortIds);
		for (size_t Index = 0; Index < Count; ++Index)
		{
			const uint32_t CellId = Reader.U32();
			FDatCellStruct Cell{};
			if (!ReadCellStruct(Reader, Cell, bIncludeDrawing))
			{
				return false;
			}
			Record.Cells[CellId] = std::move(Cell);
		}
		if (!Reader.IsComplete())
		{
			return false;
		}
		OutRecord = std::move(Record);
		return true;
	}

	bool DecodeDatEnvironment(const uint8_t* Bytes, size_t Size, FDatEnvironment& OutRecord)
	{
		return ReadEnvironment(Bytes, Size, OutRecord, false);
	}

	bool DecodeDatEnvironmentDrawing(const uint8_t* Bytes, size_t Size, FDatEnvironment& OutRecord)
	{
		return ReadEnvironment(Bytes, Size, OutRecord, true);
	}
}
