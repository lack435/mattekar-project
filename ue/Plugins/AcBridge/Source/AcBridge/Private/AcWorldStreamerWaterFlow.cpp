#include "AcWorldStreamerWaterFlow.h"

#include "Math/UnrealMathUtility.h"

namespace
{
	constexpr uint8 TerrainWaterRunning = 0x10;
	constexpr uint8 TerrainWaterStandingFresh = 0x11;
	constexpr uint8 TerrainWaterSeaFirst = 0x12;
	constexpr uint8 TerrainWaterSeaLast = 0x14;
	constexpr uint8 TerrainFauxWaterRunning = 0x16;

	constexpr int32 CardinalDirs[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };

	struct FRiverNode
	{
		int32 Gx = 0;
		int32 Gy = 0;
		float HeightM = 0.0f;
		bool bTouchesSea = false;
		bool bTouchesStill = false;
		bool bTouchesLand = false;
		float SeaDirX = 0.0f;
		float SeaDirY = 0.0f;
		bool bIsOutlet = false;
		int32 Neighbors[4] = { INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE };
		int32 NeighborCount = 0;
	};
}

static bool IsRunningWaterType(uint8 Type)
{
	return Type == TerrainWaterRunning || Type == TerrainFauxWaterRunning;
}

static bool IsSeaWaterType(uint8 Type)
{
	return Type >= TerrainWaterSeaFirst && Type <= TerrainWaterSeaLast;
}

static bool IsAnyWaterType(uint8 Type)
{
	return IsRunningWaterType(Type) || IsSeaWaterType(Type) || Type == TerrainWaterStandingFresh;
}

static float DecodeHeightMeters(const TArray<float>& HeightTable, uint8 HeightIndex)
{
	return HeightTable.IsValidIndex(HeightIndex) ? HeightTable[HeightIndex] : static_cast<float>(HeightIndex);
}

static bool SampleGlobalTerrainType(
	const TMap<uint32, FAcLandblockTerrain>& WorldTerrain,
	int32 VertexDim,
	int32 Cells,
	int32 Gx,
	int32 Gy,
	uint8& OutType)
{
	if (Gx < 0 || Gy < 0)
	{
		return false;
	}
	const int32 LbX = Gx / Cells;
	const int32 Vx = Gx % Cells;
	const int32 LbY = Gy / Cells;
	const int32 Vy = Gy % Cells;
	auto TryBlock = [&](int32 TestLbX, int32 TestLbY, int32 TestVx, int32 TestVy) -> bool
	{
		if (TestLbX < 0 || TestLbX > 0xFF || TestLbY < 0 || TestLbY > 0xFF ||
			TestVx < 0 || TestVx >= VertexDim || TestVy < 0 || TestVy >= VertexDim)
		{
			return false;
		}
		const uint32 Word = (static_cast<uint32>(TestLbX) << 8) | static_cast<uint32>(TestLbY);
		const FAcLandblockTerrain* Terrain = WorldTerrain.Find(Word);
		if (!Terrain || Terrain->Terrain.Num() < VertexDim * VertexDim)
		{
			return false;
		}
		OutType = static_cast<uint8>((Terrain->Terrain[TestVx * VertexDim + TestVy] >> 2) & 0x1Fu);
		return true;
	};
	if (TryBlock(LbX, LbY, Vx, Vy))
	{
		return true;
	}
	if (Vx == 0 && TryBlock(LbX - 1, LbY, Cells, Vy))
	{
		return true;
	}
	if (Vy == 0 && TryBlock(LbX, LbY - 1, Vx, Cells))
	{
		return true;
	}
	if (Vx == 0 && Vy == 0 && TryBlock(LbX - 1, LbY - 1, Cells, Cells))
	{
		return true;
	}
	return false;
}

static void CollectRiverNodes(
	const TMap<uint32, FAcLandblockTerrain>& WorldTerrain,
	const TArray<float>& HeightTable,
	int32 VertexDim,
	int32 Cells,
	TArray<FRiverNode>& OutNodes,
	TMap<uint32, int32>& OutKeyToNode)
{
	const int32 ExpectedCount = VertexDim * VertexDim;
	OutNodes.Reserve(8192);
	OutKeyToNode.Reserve(8192);

	TArray<uint32> SortedBlocks;
	WorldTerrain.GetKeys(SortedBlocks);
	SortedBlocks.Sort();

	for (const uint32 Word : SortedBlocks)
	{
		const FAcLandblockTerrain* Block = WorldTerrain.Find(Word);
		if (!Block || Block->Terrain.Num() < ExpectedCount)
		{
			continue;
		}
		const int32 LbX = static_cast<int32>((Word >> 8) & 0xFFu);
		const int32 LbY = static_cast<int32>(Word & 0xFFu);
		const bool bHasHeight = Block->Height.Num() >= ExpectedCount;
		for (int32 Vx = 0; Vx < VertexDim; ++Vx)
		{
			const int32 Gx = LbX * Cells + Vx;
			for (int32 Vy = 0; Vy < VertexDim; ++Vy)
			{
				const int32 Index = Vx * VertexDim + Vy;
				const uint8 Type = static_cast<uint8>((Block->Terrain[Index] >> 2) & 0x1Fu);
				if (!IsRunningWaterType(Type))
				{
					continue;
				}
				const int32 Gy = LbY * Cells + Vy;
				const uint32 Key = AcWorldStreamerWaterFlow::PackGlobalVertexKey(Gx, Gy);
				if (OutKeyToNode.Contains(Key))
				{
					continue;
				}
				const int32 NodeIdx = OutNodes.Num();
				FRiverNode& Node = OutNodes.AddDefaulted_GetRef();
				Node.Gx = Gx;
				Node.Gy = Gy;
				Node.HeightM = bHasHeight ? DecodeHeightMeters(HeightTable, Block->Height[Index]) : 0.0f;
				OutKeyToNode.Add(Key, NodeIdx);
			}
		}
	}

	const int32 NodeCount = OutNodes.Num();
	for (int32 NodeIdx = 0; NodeIdx < NodeCount; ++NodeIdx)
	{
		FRiverNode& Node = OutNodes[NodeIdx];
		for (int32 DirIdx = 0; DirIdx < 4; ++DirIdx)
		{
			const int32 Nx = Node.Gx + CardinalDirs[DirIdx][0];
			const int32 Ny = Node.Gy + CardinalDirs[DirIdx][1];
			if (const int32* NbIdx = OutKeyToNode.Find(AcWorldStreamerWaterFlow::PackGlobalVertexKey(Nx, Ny)))
			{
				Node.Neighbors[Node.NeighborCount++] = *NbIdx;
				continue;
			}
			uint8 NbType = 0;
			if (SampleGlobalTerrainType(WorldTerrain, VertexDim, Cells, Nx, Ny, NbType))
			{
				if (IsSeaWaterType(NbType))
				{
					Node.bTouchesSea = true;
					Node.SeaDirX += static_cast<float>(CardinalDirs[DirIdx][0]);
					Node.SeaDirY += static_cast<float>(CardinalDirs[DirIdx][1]);
				}
				else if (NbType == TerrainWaterStandingFresh)
				{
					Node.bTouchesStill = true;
				}
				else if (!IsAnyWaterType(NbType))
				{
					Node.bTouchesLand = true;
				}
			}
		}
	}
}

static void SolveRiverPoissonPotentials(TArray<FRiverNode>& Nodes, TArray<double>& OutPhi)
{
	const int32 NodeCount = Nodes.Num();
	TArray<uint8> Visited;
	Visited.Init(0, NodeCount);
	OutPhi.Init(0.0, NodeCount);
	TArray<int32> Dist;
	Dist.Init(INDEX_NONE, NodeCount);
	TArray<int32> Queue;
	Queue.Reserve(NodeCount);
	TArray<int32> Members;
	TArray<int32> Outlets;
	TArray<int32> Interior;

	for (int32 StartIdx = 0; StartIdx < NodeCount; ++StartIdx)
	{
		if (Visited[StartIdx])
		{
			continue;
		}
		Members.Reset();
		Outlets.Reset();
		Interior.Reset();
		Queue.Reset();
		Queue.Add(StartIdx);
		Visited[StartIdx] = 1;
		float MinHeightM = Nodes[StartIdx].HeightM;
		float MaxHeightM = Nodes[StartIdx].HeightM;

		for (int32 Head = 0; Head < Queue.Num(); ++Head)
		{
			const int32 U = Queue[Head];
			Members.Add(U);
			const FRiverNode& Node = Nodes[U];
			MinHeightM = FMath::Min(MinHeightM, Node.HeightM);
			MaxHeightM = FMath::Max(MaxHeightM, Node.HeightM);
			if (Node.bTouchesSea)
			{
				Outlets.Add(U);
			}
			for (int32 K = 0; K < Node.NeighborCount; ++K)
			{
				const int32 V = Node.Neighbors[K];
				if (!Visited[V])
				{
					Visited[V] = 1;
					Queue.Add(V);
				}
			}
		}

		if (Outlets.IsEmpty())
		{
			if (MaxHeightM > MinHeightM + 0.05f)
			{
				for (const int32 U : Members)
				{
					if (Nodes[U].HeightM <= MinHeightM + 0.05f)
					{
						Outlets.Add(U);
					}
				}
			}
			else
			{
				for (const int32 U : Members)
				{
					if (Nodes[U].bTouchesStill)
					{
						Outlets.Add(U);
					}
				}
			}
			if (Outlets.IsEmpty())
			{
				int32 BestOutlet = Members[0];
				for (const int32 U : Members)
				{
					if (Nodes[U].Gy < Nodes[BestOutlet].Gy ||
						(Nodes[U].Gy == Nodes[BestOutlet].Gy && Nodes[U].Gx < Nodes[BestOutlet].Gx))
					{
						BestOutlet = U;
					}
				}
				Outlets.Add(BestOutlet);
			}
		}

		Queue.Reset();
		for (const int32 U : Outlets)
		{
			Nodes[U].bIsOutlet = true;
			Dist[U] = 0;
			OutPhi[U] = 0.0;
			Queue.Add(U);
		}
		int32 MaxDist = 0;
		for (int32 Head = 0; Head < Queue.Num(); ++Head)
		{
			const int32 U = Queue[Head];
			const int32 Du = Dist[U];
			MaxDist = FMath::Max(MaxDist, Du);
			const FRiverNode& Node = Nodes[U];
			for (int32 K = 0; K < Node.NeighborCount; ++K)
			{
				const int32 V = Node.Neighbors[K];
				if (Dist[V] == INDEX_NONE)
				{
					Dist[V] = Du + 1;
					Queue.Add(V);
				}
			}
		}
		const double MaxDistD = static_cast<double>(FMath::Max(1, MaxDist));
		for (const int32 U : Members)
		{
			if (!Nodes[U].bIsOutlet)
			{
				const double D = static_cast<double>(FMath::Max(0, Dist[U]));
				OutPhi[U] = D * (MaxDistD - 0.5 * D);
				if (Nodes[U].NeighborCount > 0)
				{
					Interior.Add(U);
				}
			}
		}

		constexpr double Omega = 1.75;
		constexpr int32 MaxIterations = 400;
		constexpr double Tolerance = 1e-4;
		for (int32 Iter = 0; Iter < MaxIterations; ++Iter)
		{
			double MaxDelta = 0.0;
			for (const int32 U : Interior)
			{
				const FRiverNode& Node = Nodes[U];
				double Sum = 0.0;
				for (int32 K = 0; K < Node.NeighborCount; ++K)
				{
					Sum += OutPhi[Node.Neighbors[K]];
				}
				const double Target = (Sum + 1.0) / static_cast<double>(Node.NeighborCount);
				const double Next = OutPhi[U] + Omega * (Target - OutPhi[U]);
				const double Delta = FMath::Abs(Next - OutPhi[U]);
				if (Delta > MaxDelta)
				{
					MaxDelta = Delta;
				}
				OutPhi[U] = Next;
			}
			if (MaxDelta < Tolerance)
			{
				break;
			}
		}
	}
}

static void ComputeRiverBankDistances(const TArray<FRiverNode>& Nodes, TArray<int32>& OutBankDist)
{
	const int32 NodeCount = Nodes.Num();
	OutBankDist.Init(INDEX_NONE, NodeCount);
	TArray<int32> Queue;
	Queue.Reserve(NodeCount);
	for (int32 U = 0; U < NodeCount; ++U)
	{
		if (Nodes[U].bTouchesLand)
		{
			OutBankDist[U] = 0;
			Queue.Add(U);
		}
	}
	for (int32 Head = 0; Head < Queue.Num(); ++Head)
	{
		const int32 U = Queue[Head];
		const int32 Du = OutBankDist[U];
		if (Du >= 3)
		{
			continue;
		}
		for (int32 K = 0; K < Nodes[U].NeighborCount; ++K)
		{
			const int32 V = Nodes[U].Neighbors[K];
			if (OutBankDist[V] == INDEX_NONE)
			{
				OutBankDist[V] = Du + 1;
				Queue.Add(V);
			}
		}
	}
}

static void ComputeAndSmoothFlowVectors(
	const TMap<uint32, FAcLandblockTerrain>& WorldTerrain,
	int32 VertexDim,
	int32 Cells,
	const TArray<FRiverNode>& Nodes,
	const TMap<uint32, int32>& KeyToNode,
	const TArray<double>& Phi,
	const TArray<int32>& BankDist,
	TMap<uint32, FVector3f>& OutFlowByVertex)
{
	const int32 NodeCount = Nodes.Num();
	TArray<FVector2f> AcDir;
	AcDir.Init(FVector2f::ZeroVector, NodeCount);
	TArray<float> Speed01;
	Speed01.Init(0.0f, NodeCount);

	for (int32 U = 0; U < NodeCount; ++U)
	{
		const FRiverNode& Node = Nodes[U];
		const double P0 = Phi[U];
		double GxSum = 0.0;
		double GxW = 0.0;
		double GySum = 0.0;
		double GyW = 0.0;
		float DownhillX = 0.0f;
		float DownhillY = 0.0f;
		float MaxDownhillM = 0.0f;

		for (int32 DirIdx = 0; DirIdx < 4; ++DirIdx)
		{
			const int32 Dx = CardinalDirs[DirIdx][0];
			const int32 Dy = CardinalDirs[DirIdx][1];
			const int32 Nx = Node.Gx + Dx;
			const int32 Ny = Node.Gy + Dy;
			if (const int32* NbPtr = KeyToNode.Find(AcWorldStreamerWaterFlow::PackGlobalVertexKey(Nx, Ny)))
			{
				const int32 Nb = *NbPtr;
				const double Diff = P0 - Phi[Nb];
				if (Dx != 0)
				{
					GxSum += static_cast<double>(Dx) * Diff;
					GxW += 1.0;
				}
				else
				{
					GySum += static_cast<double>(Dy) * Diff;
					GyW += 1.0;
				}
				const float Dh = Node.HeightM - Nodes[Nb].HeightM;
				if (Dh > 0.05f)
				{
					DownhillX += static_cast<float>(Dx) * Dh;
					DownhillY += static_cast<float>(Dy) * Dh;
					MaxDownhillM = FMath::Max(MaxDownhillM, Dh);
				}
			}
			else if (Node.bTouchesSea)
			{
				uint8 NbType = 0;
				if (SampleGlobalTerrainType(WorldTerrain, VertexDim, Cells, Nx, Ny, NbType) &&
					IsSeaWaterType(NbType))
				{
					if (Dx != 0)
					{
						GxSum += static_cast<double>(Dx) * P0;
						GxW += 1.0;
					}
					else
					{
						GySum += static_cast<double>(Dy) * P0;
						GyW += 1.0;
					}
				}
			}
		}

		FVector2f Dir(
			GxW > 0.0 ? static_cast<float>(GxSum / GxW) : 0.0f,
			GyW > 0.0 ? static_cast<float>(GySum / GyW) : 0.0f);
		const float DirLen = Dir.Size();
		if (DirLen > 1e-6f)
		{
			Dir /= DirLen;
		}
		else if (Node.bTouchesSea)
		{
			const FVector2f SeaDir(Node.SeaDirX, Node.SeaDirY);
			const float SeaLen = SeaDir.Size();
			if (SeaLen > 1e-6f)
			{
				Dir = SeaDir / SeaLen;
			}
		}

		const FVector2f Downhill(DownhillX, DownhillY);
		const float DownhillLen = Downhill.Size();
		if (DownhillLen > 1e-4f)
		{
			const FVector2f DownhillUnit = Downhill / DownhillLen;
			Dir = (Dir.SizeSquared() > 1e-6f)
				? (Dir * 0.40f + DownhillUnit * 0.60f).GetSafeNormal()
				: DownhillUnit;
		}
		AcDir[U] = Dir;

		const float BankAlpha = (BankDist[U] == INDEX_NONE)
			? 1.0f
			: FMath::Clamp(static_cast<float>(BankDist[U]) / 2.0f, 0.0f, 1.0f);
		const float BaseSpeed = FMath::Lerp(0.46f, 0.72f, BankAlpha);
		const float RapidsBoost = FMath::Clamp(MaxDownhillM / 4.0f, 0.0f, 0.28f);
		Speed01[U] = FMath::Clamp(BaseSpeed + RapidsBoost, 0.0f, 1.0f);
	}

	TArray<FVector2f> NextDir;
	NextDir.SetNumUninitialized(NodeCount);
	for (int32 Pass = 0; Pass < 4; ++Pass)
	{
		for (int32 U = 0; U < NodeCount; ++U)
		{
			const float SelfWeight = (Pass == 0 && AcDir[U].SizeSquared() < 1e-6f) ? 0.0f : 2.0f;
			FVector2f Sum = AcDir[U] * SelfWeight;
			for (int32 K = 0; K < Nodes[U].NeighborCount; ++K)
			{
				Sum += AcDir[Nodes[U].Neighbors[K]];
			}
			const float Len = Sum.Size();
			NextDir[U] = (Len > 1e-6f) ? (Sum / Len) : AcDir[U];
		}
		Swap(AcDir, NextDir);
	}

	OutFlowByVertex.Reserve(NodeCount);
	for (int32 U = 0; U < NodeCount; ++U)
	{
		if (AcDir[U].SizeSquared() < 1e-6f)
		{
			continue;
		}
		const uint32 Key = AcWorldStreamerWaterFlow::PackGlobalVertexKey(Nodes[U].Gx, Nodes[U].Gy);
		// UE_X = +AC_X, UE_Y = -AC_Y (matches ComputeWaterOwnershipUv).
		OutFlowByVertex.Add(Key, FVector3f(AcDir[U].X, -AcDir[U].Y, Speed01[U]));
	}
}

void AcWorldStreamerWaterFlow::BuildRiverFlowField(
	const TMap<uint32, FAcLandblockTerrain>& WorldTerrain,
	const TArray<float>& HeightTable,
	int32 VertexDim,
	TMap<uint32, FVector3f>& OutFlowByVertex)
{
	OutFlowByVertex.Reset();
	if (VertexDim <= 1 || WorldTerrain.IsEmpty())
	{
		return;
	}
	const int32 Cells = VertexDim - 1;
	TArray<FRiverNode> Nodes;
	TMap<uint32, int32> KeyToNode;
	CollectRiverNodes(WorldTerrain, HeightTable, VertexDim, Cells, Nodes, KeyToNode);
	if (Nodes.IsEmpty())
	{
		return;
	}
	TArray<double> Phi;
	SolveRiverPoissonPotentials(Nodes, Phi);
	TArray<int32> BankDist;
	ComputeRiverBankDistances(Nodes, BankDist);
	ComputeAndSmoothFlowVectors(WorldTerrain, VertexDim, Cells, Nodes, KeyToNode, Phi, BankDist, OutFlowByVertex);
}

void AcWorldStreamerWaterFlow::SampleFlowPlanes(
	const FAcWaterTerrainOwnershipBindingV1& Binding,
	int32 PaddedSide,
	int32 VertexDim,
	float CellCm,
	int32 GutterTexels,
	const TMap<uint32, FVector3f>& FlowByVertex,
	TArray<uint8>& OutDirX,
	TArray<uint8>& OutDirY,
	TArray<uint8>& OutSpeed)
{
	const int64 TexelCount = static_cast<int64>(PaddedSide) * PaddedSide;
	OutDirX.Init(128, TexelCount);
	OutDirY.Init(128, TexelCount);
	OutSpeed.Init(0, TexelCount);
	if (PaddedSide <= 0 || VertexDim <= 1 || CellCm <= 0.0f || FlowByVertex.IsEmpty())
	{
		return;
	}

	const int32 Cells = VertexDim - 1;
	const int32 LatticeSide = 3 * Cells + 1;
	const int32 LatticeCount = LatticeSide * LatticeSide;
	const int32 LbX = static_cast<int32>((Binding.BoundLandblock >> 8) & 0xFFu);
	const int32 LbY = static_cast<int32>(Binding.BoundLandblock & 0xFFu);
	const int32 BaseGx = (LbX - 1) * Cells;
	const int32 BaseGy = (LbY - 1) * Cells;

	TArray<FVector2f> LatDir;
	TArray<float> LatSpeed;
	TArray<uint8> LatValid;
	LatDir.Init(FVector2f::ZeroVector, LatticeCount);
	LatSpeed.Init(0.0f, LatticeCount);
	LatValid.Init(0, LatticeCount);

	bool bAnyFlow = false;
	for (int32 Ly = 0; Ly < LatticeSide; ++Ly)
	{
		const int32 Gy = BaseGy + Ly;
		if (Gy < 0)
		{
			continue;
		}
		for (int32 Lx = 0; Lx < LatticeSide; ++Lx)
		{
			const int32 Gx = BaseGx + Lx;
			if (Gx < 0)
			{
				continue;
			}
			if (const FVector3f* Entry = FlowByVertex.Find(PackGlobalVertexKey(Gx, Gy)))
			{
				const int32 Idx = Ly * LatticeSide + Lx;
				LatDir[Idx] = FVector2f(Entry->X, Entry->Y);
				LatSpeed[Idx] = Entry->Z;
				LatValid[Idx] = 1;
				bAnyFlow = true;
			}
		}
	}
	if (!bAnyFlow)
	{
		return;
	}

	TArray<FVector2f> NextDir = LatDir;
	TArray<float> NextSpeed = LatSpeed;
	TArray<uint8> NextValid = LatValid;
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		for (int32 Ly = 0; Ly < LatticeSide; ++Ly)
		{
			for (int32 Lx = 0; Lx < LatticeSide; ++Lx)
			{
				const int32 Idx = Ly * LatticeSide + Lx;
				if (LatValid[Idx])
				{
					continue;
				}
				FVector2f DirSum = FVector2f::ZeroVector;
				float SpeedSum = 0.0f;
				int32 Count = 0;
				auto Accum = [&](int32 Nx, int32 Ny)
				{
					if (Nx >= 0 && Nx < LatticeSide && Ny >= 0 && Ny < LatticeSide)
					{
						const int32 NbIdx = Ny * LatticeSide + Nx;
						if (LatValid[NbIdx])
						{
							DirSum += LatDir[NbIdx];
							SpeedSum += LatSpeed[NbIdx];
							++Count;
						}
					}
				};
				Accum(Lx - 1, Ly);
				Accum(Lx + 1, Ly);
				Accum(Lx, Ly - 1);
				Accum(Lx, Ly + 1);
				if (Count > 0)
				{
					const float Len = DirSum.Size();
					if (Len > 1e-5f)
					{
						NextDir[Idx] = DirSum / Len;
						NextSpeed[Idx] = (SpeedSum / static_cast<float>(Count)) * 0.85f;
						NextValid[Idx] = 1;
					}
				}
			}
		}
		LatDir = NextDir;
		LatSpeed = NextSpeed;
		LatValid = NextValid;
	}

	const float Width = FMath::Max(1.0f, static_cast<float>(Binding.MaximumXcm - Binding.MinimumXcm));
	const float Height = FMath::Max(1.0f, static_cast<float>(Binding.MaximumYcm - Binding.MinimumYcm));
	const float BlockCm = static_cast<float>(Cells) * CellCm;
	const int32 N = static_cast<int32>(FMath::Max<uint32>(1u, Binding.GridSide));
	const float BlockOriginXcm = static_cast<float>(LbX) * BlockCm;
	const float BlockOriginYcm = static_cast<float>(LbY) * BlockCm;

	for (int32 Row = 0; Row < PaddedSide; ++Row)
	{
		const float Ycm = static_cast<float>(Binding.MinimumYcm) +
			(static_cast<float>(Row) + 0.5f - GutterTexels) / N * Height;
		const float V = FMath::Clamp((Ycm - BlockOriginYcm) / CellCm + Cells, 0.0f, LatticeSide - 1.0f);
		const int32 V0 = FMath::Min(FMath::FloorToInt(V), LatticeSide - 2);
		const float Fv = V - V0;
		for (int32 Col = 0; Col < PaddedSide; ++Col)
		{
			const float Xcm = static_cast<float>(Binding.MinimumXcm) +
				(static_cast<float>(Col) + 0.5f - GutterTexels) / N * Width;
			const float U = FMath::Clamp((Xcm - BlockOriginXcm) / CellCm + Cells, 0.0f, LatticeSide - 1.0f);
			const int32 U0 = FMath::Min(FMath::FloorToInt(U), LatticeSide - 2);
			const float Fu = U - U0;
			const int32 I00 = V0 * LatticeSide + U0;
			const int32 I10 = V0 * LatticeSide + U0 + 1;
			const int32 I01 = (V0 + 1) * LatticeSide + U0;
			const int32 I11 = (V0 + 1) * LatticeSide + U0 + 1;
			const FVector2f Dir = FMath::Lerp(
				FMath::Lerp(LatDir[I00], LatDir[I10], Fu),
				FMath::Lerp(LatDir[I01], LatDir[I11], Fu),
				Fv);
			const float Spd = FMath::Lerp(
				FMath::Lerp(LatSpeed[I00], LatSpeed[I10], Fu),
				FMath::Lerp(LatSpeed[I01], LatSpeed[I11], Fu),
				Fv);
			const int64 OutIdx = static_cast<int64>(Row) * PaddedSide + Col;
			if (Spd > 1e-4f && Dir.SizeSquared() > 1e-6f)
			{
				const FVector2f UnitDir = Dir.GetSafeNormal();
				OutDirX[OutIdx] = static_cast<uint8>(
					FMath::RoundToInt(FMath::Clamp(UnitDir.X * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f));
				OutDirY[OutIdx] = static_cast<uint8>(
					FMath::RoundToInt(FMath::Clamp(UnitDir.Y * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f));
				OutSpeed[OutIdx] = static_cast<uint8>(
					FMath::RoundToInt(FMath::Clamp(Spd, 0.0f, 1.0f) * 255.0f));
			}
		}
	}
}

bool AcWorldStreamerWaterFlow::IsWholeLandblockImpassableWater(
	const FAcLandblockTerrain* Terrain,
	int32 VertexDim)
{
	if (!Terrain || VertexDim < 2)
	{
		return false;
	}
	const int32 ExpectedCount = VertexDim * VertexDim;
	if (Terrain->Terrain.Num() < ExpectedCount)
	{
		return false;
	}
	for (int32 Index = 0; Index < ExpectedCount; ++Index)
	{
		const uint8 Type = static_cast<uint8>((Terrain->Terrain[Index] >> 2) & 0x1Fu);
		if (Type < TerrainWaterRunning || Type > TerrainWaterSeaLast)
		{
			return false;
		}
	}
	return true;
}

void AcWorldStreamerWaterFlow::SampleImpassableWaterDropOffPlane(
	const FAcWaterTerrainOwnershipBindingV1& Binding,
	int32 PaddedSide,
	int32 VertexDim,
	float CellCm,
	int32 GutterTexels,
	const TMap<uint32, FAcLandblockTerrain>& WorldTerrain,
	TArray<uint8>& OutDropOff)
{
	const int64 Count = static_cast<int64>(PaddedSide) * PaddedSide;
	OutDropOff.Init(0, Count);
	if (PaddedSide <= 0 || VertexDim < 2 || CellCm <= 0.0f || WorldTerrain.IsEmpty())
	{
		return;
	}
	const double Width = static_cast<double>(Binding.MaximumXcm - Binding.MinimumXcm);
	const double Height = static_cast<double>(Binding.MaximumYcm - Binding.MinimumYcm);
	if (Width <= 0.0 || Height <= 0.0)
	{
		return;
	}

	const int32 Cells = VertexDim - 1;
	const double BlockCm = static_cast<double>(Cells) * static_cast<double>(CellCm);
	const double GridN = static_cast<double>(FMath::Max<uint32>(1u, Binding.GridSide));
	constexpr double RampHalfWidthCm = 900.0;

	// Cache impassable state across the 5x5 landblocks surrounding the bound landblock so inner
	// texel loops do zero map lookups while covering both the tile and its padded gutter.
	const int32 CenterLbX = static_cast<int32>((Binding.BoundLandblock >> 8) & 0xFFu);
	const int32 CenterLbY = static_cast<int32>(Binding.BoundLandblock & 0xFFu);
	bool bCache[5][5]{};
	for (int32 Dy = -2; Dy <= 2; ++Dy)
	{
		for (int32 Dx = -2; Dx <= 2; ++Dx)
		{
			const int32 Lx = CenterLbX + Dx;
			const int32 Ly = CenterLbY + Dy;
			bool bImpassable = false;
			if (Lx < 0 || Lx > 0xFE || Ly < 0 || Ly > 0xFE)
			{
				bImpassable = true;
			}
			else
			{
				const uint32 Word = (static_cast<uint32>(Lx) << 8) | static_cast<uint32>(Ly);
				bImpassable = IsWholeLandblockImpassableWater(WorldTerrain.Find(Word), VertexDim);
			}
			bCache[Dy + 2][Dx + 2] = bImpassable;
		}
	}

	auto IsImpassableBlock = [&](int32 Lx, int32 Ly) -> bool
	{
		const int32 RelX = Lx - CenterLbX + 2;
		const int32 RelY = Ly - CenterLbY + 2;
		if (RelX >= 0 && RelX < 5 && RelY >= 0 && RelY < 5)
		{
			return bCache[RelY][RelX];
		}
		if (Lx < 0 || Lx > 0xFE || Ly < 0 || Ly > 0xFE)
		{
			return true;
		}
		const uint32 Word = (static_cast<uint32>(Lx) << 8) | static_cast<uint32>(Ly);
		return IsWholeLandblockImpassableWater(WorldTerrain.Find(Word), VertexDim);
	};

	for (int32 Row = 0; Row < PaddedSide; ++Row)
	{
		const double Ycm = static_cast<double>(Binding.MinimumYcm) +
			(static_cast<double>(Row) + 0.5 - static_cast<double>(GutterTexels)) / GridN * Height;
		const int32 SampleLbY = FMath::FloorToInt(Ycm / BlockCm);
		for (int32 Col = 0; Col < PaddedSide; ++Col)
		{
			const double Xcm = static_cast<double>(Binding.MinimumXcm) +
				(static_cast<double>(Col) + 0.5 - static_cast<double>(GutterTexels)) / GridN * Width;
			const int32 SampleLbX = FMath::FloorToInt(Xcm / BlockCm);
			const bool bHereImpassable = IsImpassableBlock(SampleLbX, SampleLbY);

			double MinDistSq = RampHalfWidthCm * RampHalfWidthCm * 4.0;
			for (int32 Ndy = -1; Ndy <= 1; ++Ndy)
			{
				const int32 Ny = SampleLbY + Ndy;
				const double MinY = static_cast<double>(Ny) * BlockCm;
				const double MaxY = MinY + BlockCm;
				const double Dy = FMath::Max(0.0, FMath::Max(MinY - Ycm, Ycm - MaxY));
				for (int32 Ndx = -1; Ndx <= 1; ++Ndx)
				{
					if (Ndx == 0 && Ndy == 0)
					{
						continue;
					}
					const int32 Nx = SampleLbX + Ndx;
					if (IsImpassableBlock(Nx, Ny) == bHereImpassable)
					{
						continue;
					}
					const double MinX = static_cast<double>(Nx) * BlockCm;
					const double MaxX = MinX + BlockCm;
					const double Dx = FMath::Max(0.0, FMath::Max(MinX - Xcm, Xcm - MaxX));
					const double DistSq = Dx * Dx + Dy * Dy;
					if (DistSq < MinDistSq)
					{
						MinDistSq = DistSq;
					}
				}
			}

			const double DistCm = FMath::Sqrt(MinDistSq);
			const double SignedCm = bHereImpassable ? DistCm : -DistCm;
			const double Norm01 = FMath::Clamp(
				(SignedCm + RampHalfWidthCm) / (2.0 * RampHalfWidthCm), 0.0, 1.0);
			OutDropOff[static_cast<int64>(Row) * PaddedSide + Col] =
				static_cast<uint8>(FMath::RoundToInt(Norm01 * 255.0));
		}
	}
}
