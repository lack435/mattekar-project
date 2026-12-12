#include "AcExcavatedPassageMesh.h"

#include "AcWorldStreamerTypes.h"
#include "Misc/AutomationTest.h"
#include "ProceduralMeshComponent.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExcavatedChamberFootingTest, "Mattekar.WorldStream.EarthTunnel.Chamber.Footing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExcavatedChamberFootingTest::RunTest(const FString&)
{
	FAcEnvCell Cell;
	FAcEnvCellPatch& Bank = Cell.Patches.AddDefaulted_GetRef();
	Bank.Normal = FVector(3., 0., 5.).GetSafeNormal();
	Bank.Distance = 0.f;
	Bank.Outline = {{-3., .5}, {3., .5}, {3., 5.83}, {-3., 5.83}};
	const FTransform ChamberFrame(FVector(0., 1200., 0.));
	for (const FProcMeshSection& Level : AcExcavatedPassageMesh::BuildChamber(Cell, ChamberFrame))
	{
		double MaxDeviation = 0.;
		for (const FProcMeshVertex& Vertex : Level.ProcVertexBuffer)
		{
			MaxDeviation = FMath::Max(MaxDeviation, FMath::Abs(FVector::DotProduct(Vertex.Position, Bank.Normal)));
		}
		TestTrue(TEXT("The bank is rendered"), Level.ProcVertexBuffer.Num() > 4);
		TestTrue(TEXT("The visible bank sits on the native collision plane"), MaxDeviation < .01);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExcavatedChamberMouthTest, "Mattekar.WorldStream.EarthTunnel.Chamber.Mouth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExcavatedChamberMouthTest::RunTest(const FString&)
{
	FAcEnvCell Cell;
	FAcEnvCellPatch& Head = Cell.Patches.AddDefaulted_GetRef();
	Head.Normal = -FVector::XAxisVector;
	Head.Distance = -5.f;
	Head.Outline = {{-2.3, 3.75}, {2.3, 3.75}, {2.3, 5.15}, {-2.3, 5.15}};
	const FTransform ChamberFrame(FVector(2000., 1000., 0.));
	for (const FProcMeshSection& Level : AcExcavatedPassageMesh::BuildChamber(Cell, ChamberFrame))
	{
		int32 SocketSamples = 0;
		double Deepest = 500.;
		for (const FProcMeshVertex& Vertex : Level.ProcVertexBuffer)
		{
			Deepest = FMath::Max(Deepest, Vertex.Position.X);
			if (FMath::IsNearlyEqual(Vertex.Position.Z, 375., .01))
			{
				++SocketSamples;
				TestTrue(TEXT("The tunnel socket stays on the native plane"), FMath::IsNearlyEqual(Vertex.Position.X, 500., .01));
			}
		}
		TestTrue(TEXT("The socket is sampled along its width"), SocketSamples > 4);
		TestTrue(TEXT("The face above the socket has a recessed bed"), Deepest > 555.);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExcavatedMouthChartTest, "Mattekar.WorldStream.EarthTunnel.Chamber.SharedSocket",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExcavatedMouthChartTest::RunTest(const FString&)
{
	const FTransform Socket = AcExcavatedPassageMesh::ChamberMouthFrame();
	const FTransform Chamber(FRotator(0., 180., 0.), FVector(2000., 1000., 0.));
	const FTransform Tunnel(FRotator(0., 90., 0.), FVector(3000., 1000., 0.));
	const FVector Edge(2500., 1127., 375.);
	TArray<FProcMeshSection> A, B;
	A.SetNum(1);
	B.SetNum(1);
	A[0].ProcVertexBuffer.AddDefaulted_GetRef().Position = Chamber.InverseTransformPosition(Edge);
	B[0].ProcVertexBuffer.AddDefaulted_GetRef().Position = Tunnel.InverseTransformPosition(Edge);
	AcExcavatedPassageMesh::ApplyMouthChart(A, Chamber * Socket);
	AcExcavatedPassageMesh::ApplyMouthChart(B, Tunnel * Socket);
	const FProcMeshVertex& Left = A[0].ProcVertexBuffer[0];
	const FProcMeshVertex& Right = B[0].ProcVertexBuffer[0];
	TestTrue(TEXT("Both fits use identical sill coordinates"), Left.UV2.Equals(Right.UV2, .001) &&
		Left.UV3.Equals(Right.UV3, .001));
	TestTrue(TEXT("The shared chart is centred at the native socket"), Left.UV2.Equals(FVector2D(-1.27, 0.), .001) &&
		Left.UV3.Equals(FVector2D(3.75, 1.), .001));
	TestTrue(TEXT("Colour transition leaves the opening fixed"), Chamber.TransformPosition(Left.Position).Equals(Edge, .001) &&
		Tunnel.TransformPosition(Right.Position).Equals(Edge, .001));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExcavatedChamberRootsTest, "Mattekar.WorldStream.EarthTunnel.Chamber.Roots",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExcavatedChamberRootsTest::RunTest(const FString&)
{
	FAcEnvCell Cell;
	FAcEnvCellPatch& Ceiling = Cell.Patches.AddDefaulted_GetRef();
	Ceiling.Normal = -FVector::UpVector;
	Ceiling.Distance = -3.f;
	Ceiling.Outline = {{-5., -5.}, {5., -5.}, {5., 5.}, {-5., 5.}};
	TArray<AcExcavatedPassageMesh::FRoofTile> Tiles;
	for (int32 Y = 0; Y < 3; ++Y)
	{
		for (int32 X = 0; X < 3; ++X)
		{
			Tiles.Add({&Cell, FTransform(FVector(X * 1000., Y * 1000., 600.))});
		}
	}
	const FTransform Frame(FVector(1000., 1000., 600.));
	for (const FProcMeshSection& Section : AcExcavatedPassageMesh::BuildChamberRoots(Tiles, Frame))
	{
		double Exposed = 0.;
		bool bBuried = false;
		for (const FProcMeshVertex& V : Section.ProcVertexBuffer)
		{
			const FVector P = Frame.TransformPosition(V.Position);
			const double Depth = AcExcavatedPassageMesh::ChamberRoofHeight(FVector(P.X, P.Y, 900.)) - P.Z;
			Exposed = FMath::Max(Exposed, Depth);
			bBuried |= Depth < -2.;
		}
		TestTrue(TEXT("The vault owns visible roots at this distance"), !Section.ProcIndexBuffer.IsEmpty());
		TestTrue(TEXT("A root emerges then returns into the vault"), bBuried && Exposed > 3. && Exposed < 18.);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExcavatedPassageMeshTest, "Mattekar.WorldStream.EarthTunnel.Junction.Opening",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExcavatedPassageMeshTest::RunTest(const FString&)
{
	// The ceiling lifts behind the mouth. Its opening edge must still land on
	// the neighbour's native roof, even when the two use different mesh levels.
	FAcEnvCell Cell;
	FAcEnvCellPatch& Ceiling = Cell.Patches.AddDefaulted_GetRef();
	Ceiling.Normal = -FVector::UpVector;
	Ceiling.Distance = -3.75f;
	Ceiling.Outline = {{0, -1.45}, {5, -1.45}, {5, 1.45}, {0, 1.45}};
	const TArray<FProcMeshSection> Levels = AcExcavatedPassageMesh::Build(Cell, false);
	TArray<double> ReferenceEdge;
	for (int32 Level = 0; Level < Levels.Num(); ++Level)
	{
		TArray<double> Edge;
		double Highest = 0.;
		for (const FProcMeshVertex& Vertex : Levels[Level].ProcVertexBuffer)
		{
			Highest = FMath::Max(Highest, Vertex.Position.Z);
			if (FMath::IsNearlyEqual(Vertex.Position.X, 500., .01))
			{
				TestTrue(TEXT("Socket stays at native height"), FMath::IsNearlyEqual(Vertex.Position.Z, 375., .01));
				Edge.Add(Vertex.Position.Y);
			}
		}
		Edge.Sort();
		TestTrue(TEXT("Opening sampled across its width"), Edge.Num() > 2);
		TestTrue(TEXT("Vault has relief inside socket"), Highest > 395.);
		if (Level == 0)
		{
			ReferenceEdge = Edge;
		}
		else
		{
			TestTrue(TEXT("Independent levels meet at the same samples"), Edge == ReferenceEdge);
		}
	}
	TestTrue(TEXT("Distance levels produced"), Levels.Num() > 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExcavatedShoulderTest, "Mattekar.WorldStream.EarthTunnel.Junction.Shoulder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExcavatedShoulderTest::RunTest(const FString&)
{
	// The two charts share the corner at AC (0, 1.45, 3.75), on the bank opposite the stem.
	FAcEnvCell Cell;
	FAcEnvCellPatch& Roof = Cell.Patches.AddDefaulted_GetRef();
	Roof.Normal = -FVector::UpVector;
	Roof.Distance = -3.75f;
	Roof.Outline = {{0, -1.45}, {2, -1.45}, {2, 0}, {0, 0}};
	FAcEnvCellPatch& Bank = Cell.Patches.AddDefaulted_GetRef();
	const FVector Rim(0., 1.45, 3.75), Heel(0., 2.3029, 3.1);
	Bank.Normal = FVector::CrossProduct(FVector::XAxisVector, Rim - Heel).GetSafeNormal();
	Bank.Distance = FVector::DotProduct(Bank.Normal, Rim);
	const FVector Up = FVector::CrossProduct(Bank.Normal, FVector::XAxisVector);
	const double Top = FVector::DotProduct(Up, Rim), Bottom = FVector::DotProduct(Up, Heel);
	Bank.Outline = {{0, Top}, {2, Top}, {2, Bottom}, {0, Bottom}};

	for (const FProcMeshSection& Level : AcExcavatedPassageMesh::Build(Cell, false))
	{
		TArray<FProcMeshVertex> Shared;
		for (const FProcMeshVertex& Vertex : Level.ProcVertexBuffer)
		{
			if (Vertex.UV0.Equals(FVector2D(-1.45, 0.), .001))
			{
				Shared.Add(Vertex);
			}
		}
		if (!TestEqual(TEXT("Both charts reach the shoulder"), Shared.Num(), 2)) { return false; }
		TestTrue(TEXT("Shoulder is rounded in geometry"), Shared[0].Position.Y > -144.);
		TestTrue(TEXT("Charts meet"), Shared[0].Position.Equals(Shared[1].Position, .01));
		TestTrue(TEXT("Light and projected grain cross the join"), Shared[0].Normal.Equals(Shared[1].Normal, .001));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExcavatedWallFootTest, "Mattekar.WorldStream.EarthTunnel.Junction.WallFoot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExcavatedWallFootTest::RunTest(const FString&)
{
	FAcEnvCell Cell;
	FAcEnvCellPatch& Floor = Cell.Patches.AddDefaulted_GetRef();
	Floor.Normal = FVector::UpVector;
	Floor.Distance = 0.f;
	Floor.Outline = {{0, 0}, {2, 0}, {2, 2.3}, {0, 2.3}};
	FAcEnvCellPatch& Wall = Cell.Patches.AddDefaulted_GetRef();
	const FVector Foot(0., 2.3, 0.), Top(0., 2.66667, 2.1);
	Wall.Normal = FVector::CrossProduct(FVector::XAxisVector, Top - Foot).GetSafeNormal();
	Wall.Distance = FVector::DotProduct(Wall.Normal, Foot);
	const FVector Up = FVector::CrossProduct(Wall.Normal, FVector::XAxisVector);
	const double A = FVector::DotProduct(Up, Foot), B = FVector::DotProduct(Up, Top);
	Wall.Outline = {{0, A}, {2, A}, {2, B}, {0, B}};
	for (const FProcMeshSection& Level : AcExcavatedPassageMesh::Build(Cell, false))
	{
		TArray<FProcMeshVertex> Toe;
		bool bHasStones = false;
		for (const FProcMeshVertex& Vertex : Level.ProcVertexBuffer)
		{
			if (Vertex.UV0.X > 20.)
			{
				bHasStones = true;
				TestTrue(TEXT("Loose stone stays at the bank"), Vertex.Position.Y < -165.);
			}
			else if (Vertex.UV0.Equals(FVector2D(-2.3, 0.), .001)) { Toe.Add(Vertex); }
			else if (Vertex.Position.Y > -120.) { TestTrue(TEXT("Traffic floor stays flat"), FMath::Abs(Vertex.Position.Z) < .01); }
		}
		TestTrue(TEXT("Wall foot carries loose rock"), bHasStones);
		if (!TestEqual(TEXT("Both courses touch the toe"), Toe.Num(), 2)) { return false; }
		TestTrue(TEXT("Bank rises from the lane"), Toe[0].Position.Z > 2.);
		TestTrue(TEXT("No crack under the sediment"), Toe[0].Position.Equals(Toe[1].Position, .01));
		TestTrue(TEXT("Ground finish crosses the toe"), Toe[0].Color.G == Toe[1].Color.G);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExcavatedDescentTest, "Mattekar.WorldStream.EarthTunnel.Junction.Descent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExcavatedDescentTest::RunTest(const FString&)
{
	FAcEnvCell Cell;
	FAcEnvCellPatch& Floor = Cell.Patches.AddDefaulted_GetRef();
	Floor.Normal = FVector(0., -.6, 1.).GetSafeNormal();
	Floor.Distance = -3. * Floor.Normal.Z;
	const FVector Up = FVector::CrossProduct(Floor.Normal, FVector::XAxisVector);
	for (const FVector& P : {FVector(-1., 5., 0.), FVector(1., 5., 0.), FVector(1., -5., -6.), FVector(-1., -5., -6.)})
	{
		Floor.Outline.Emplace(P.X, FVector::DotProduct(P, Up));
	}
	const FTransform Frame(FRotator(0., -90., 0.), FVector(1000., 0., 0.));
	for (const FProcMeshSection& Level : AcExcavatedPassageMesh::Build(Cell, false, &Frame, true))
	{
		TestTrue(TEXT("Upper and lower landings keep their elevations"),
			FMath::IsNearlyEqual(Level.SectionLocalBox.Min.Z, -600., .02) && FMath::Abs(Level.SectionLocalBox.Max.Z) < .02);
		for (const FProcMeshVertex& V : Level.ProcVertexBuffer)
		{
			if (!TestTrue(TEXT("Traffic lane follows the playable grade"),
				FMath::Abs(V.Position.Z + .6 * (V.Position.Y + 500.)) < .02 && V.Color.G == 255 && V.Color.B == 255)) { return false; }
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExcavatedStraightTest, "Mattekar.WorldStream.EarthTunnel.Junction.Straight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExcavatedStraightTest::RunTest(const FString&)
{
	FAcEnvCell Hall;
	for (const double Height : {0., 3.75})
	{
		FAcEnvCellPatch& Plane = Hall.Patches.AddDefaulted_GetRef();
		Plane.Normal = Height == 0. ? FVector::UpVector : -FVector::UpVector;
		Plane.Distance = -Height;
		Plane.Outline = {{-1., -5.}, {1., -5.}, {1., 5.}, {-1., 5.}};
	}
	for (const FProcMeshSection& Level : AcExcavatedPassageMesh::Build(Hall, false, nullptr, false, AcExcavatedPassageMesh::ELowerFit::Straight))
	{
		int32 Ends = 0;
		bool bRaised = false;
		for (const FProcMeshVertex& Vertex : Level.ProcVertexBuffer)
		{
			const bool bFloor = Vertex.Normal.Z > 0.;
			if (bFloor) { TestTrue(TEXT("The walking lane stays level"), FMath::Abs(Vertex.Position.Z) < .02); }
			if (FMath::IsNearlyEqual(FMath::Abs(Vertex.UV0.X), 5., .001))
			{
				++Ends;
				TestTrue(TEXT("Both end rings keep the original section"),
					Vertex.Position.Equals(FVector(-100. * Vertex.UV0.Y, 100. * Vertex.UV0.X, bFloor ? 0. : 375.), .02));
			}
			bRaised |= !bFloor && Vertex.Position.Z > 395.;
		}
		TestTrue(TEXT("Both ends have rim samples"), Ends > 4);
		TestTrue(TEXT("The vault rises between ends"), bRaised);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExcavatedGrayElbowTest, "Mattekar.WorldStream.EarthTunnel.Junction.GrayElbow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExcavatedGrayElbowTest::RunTest(const FString&)
{
	using AcExcavatedPassageMesh::ELowerFit;
	// Two level roof panels meet on the inner west socket; a previously extended
	// three-way connector ends here at native height instead.
	const auto RoofStrip = [](double Start, double End)
	{
		FAcEnvCell Cell;
		FAcEnvCellPatch& Roof = Cell.Patches.AddDefaulted_GetRef();
		Roof.Normal = -FVector::UpVector;
		Roof.Distance = -3.75f;
		Roof.Outline = {{Start, -1.45}, {End, -1.45}, {End, 1.45}, {Start, 1.45}};
		return Cell;
	};
	const FAcEnvCell Turn = RoofStrip(-3.02, -1.20), Mouth = RoofStrip(-5., -3.02);
	TArray<FVector> Rim;
	const TArray<FProcMeshSection> TurnLevels = AcExcavatedPassageMesh::Build(Turn, false, nullptr, false, ELowerFit::Elbow);
	for (const FProcMeshVertex& Vertex : TurnLevels[0].ProcVertexBuffer)
	{
		if (FMath::IsNearlyEqual(Vertex.UV0.Y, 3.02, .001)) { Rim.Add(Vertex.Position); }
	}
	if (!TestTrue(TEXT("The bend vault rises over the inner socket"), Rim.ContainsByPredicate(
		[](const FVector& Point) { return Point.Z > 400.; }))) { return false; }
	for (const FProcMeshSection& Level : AcExcavatedPassageMesh::Build(Mouth, false, nullptr, false, ELowerFit::Elbow))
	{
		int32 Count = 0;
		for (const FProcMeshVertex& Vertex : Level.ProcVertexBuffer)
		{
			if (FMath::IsNearlyEqual(Vertex.UV0.Y, 5., .001))
			{
				TestTrue(TEXT("Native outer mouth stays pinned"), FMath::IsNearlyEqual(Vertex.Position.Z, 375., .02));
			}
			if (FMath::IsNearlyEqual(Vertex.UV0.Y, 3.02, .001))
			{
				++Count;
				TestTrue(TEXT("Full bend socket survives a change of detail"), Rim.ContainsByPredicate(
					[&](const FVector& Point) { return Point.Equals(Vertex.Position, .02); }));
			}
		}
		TestEqual(TEXT("All inner socket samples meet"), Count, Rim.Num());
	}
	const TArray<FProcMeshSection> Joined = AcExcavatedPassageMesh::Build(Turn, false, nullptr, false, ELowerFit::ElbowToConnector);
	for (const FProcMeshVertex& Vertex : Joined[0].ProcVertexBuffer)
	{
		if (FMath::IsNearlyEqual(Vertex.UV0.Y, 3.02, .001))
		{
			TestTrue(TEXT("Existing three-way connector meets the bend"), FMath::IsNearlyEqual(Vertex.Position.Z, 375., .02));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExcavatedLandingTest, "Mattekar.WorldStream.EarthTunnel.Junction.Landing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExcavatedLandingTest::RunTest(const FString&)
{
	using AcExcavatedPassageMesh::ELowerFit;
	FAcEnvCell Ramp, Entry;
	FAcEnvCellPatch& Roof = Ramp.Patches.AddDefaulted_GetRef();
	Roof.Normal = FVector(0., .6, -1.).GetSafeNormal();
	Roof.Distance = FVector::DotProduct(Roof.Normal, FVector(0., -5., -2.25));
	const FVector Across = -FVector::XAxisVector, Up = FVector::CrossProduct(Roof.Normal, Across);
	for (const FVector& P : {FVector(-1.45, -5., -2.25), FVector(1.45, -5., -2.25),
		FVector(1.45, -2.5, -.75), FVector(-1.45, -2.5, -.75)})
	{
		Roof.Outline.Emplace(FVector::DotProduct(P, Across), FVector::DotProduct(P, Up));
	}
	FAcEnvCellPatch& LevelRoof = Entry.Patches.AddDefaulted_GetRef();
	LevelRoof.Normal = -FVector::UpVector;
	LevelRoof.Distance = -3.75f;
	LevelRoof.Outline = {{4.335, -1.45}, {5., -1.45}, {5., 1.45}, {4.335, 1.45}};
	const FTransform RampFrame(FRotator(0., -90., 0.), FVector(1000., 0., 0.));
	const FTransform LandingFrame(FRotator(0., 180., 0.), FVector(2000., 0., -600.));
	TArray<FVector> Ring;
	// A standalone crossing can meet native geometry on its +X side at any detail level.
	for (const FProcMeshSection& Level : AcExcavatedPassageMesh::Build(Entry, false, nullptr, false, ELowerFit::Crossing))
	{
		int32 RimSamples = 0;
		for (const FProcMeshVertex& V : Level.ProcVertexBuffer)
		{
			if (FMath::IsNearlyEqual(V.UV0.Y, -5., .001))
			{
				++RimSamples;
				TestTrue(TEXT("Standalone mouth keeps the native roof"), FMath::IsNearlyEqual(V.Position.Z, 375., .02));
			}
		}
		TestTrue(TEXT("The standalone mouth has a full rim"), RimSamples > 2);
	}
	const auto LandingLevels = AcExcavatedPassageMesh::Build(Entry, false, nullptr, false, ELowerFit::Landing);
	for (const FProcMeshVertex& V : LandingLevels[0].ProcVertexBuffer)
	{
		if (FMath::IsNearlyEqual(V.UV0.Y, -5., .001)) { Ring.Add(LandingFrame.TransformPosition(V.Position)); }
	}
	if (!TestTrue(TEXT("Lower ring has a sculpted vault"), Ring.Num() > 2 && Ring[0].Z > -225.)) { return false; }
	for (const FProcMeshSection& Level : AcExcavatedPassageMesh::Build(Ramp, false, &RampFrame, true, ELowerFit::Ramp))
	{
		int32 Matched = 0;
		for (const FProcMeshVertex& V : Level.ProcVertexBuffer)
		{
			if (!FMath::IsNearlyEqual(V.UV0.Y, -15., .001)) { continue; }
			if (!TestTrue(TEXT("Each ramp level meets the landing"), Ring.ContainsByPredicate([&](const FVector& P)
				{ return P.Equals(RampFrame.TransformPosition(V.Position), .03); }))) { return false; }
			++Matched;
		}
		TestEqual(TEXT("The full socket is shared"), Matched, Ring.Num());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExcavatedConnectorTest, "Mattekar.WorldStream.EarthTunnel.Junction.Connector",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExcavatedConnectorTest::RunTest(const FString&)
{
	FAcEnvCell Connector;
	FAcEnvCellPatch& Roof = Connector.Patches.AddDefaulted_GetRef();
	Roof.Normal = -FVector::UpVector;
	Roof.Distance = -3.75f;
	Roof.Outline = {{-5., -1.45}, {-3.0199, -1.45}, {-3.0199, 1.45}, {-5., 1.45}};
	for (const double Yaw : {0., 90., 180.})
	{
		const FQuat Turn = FRotator(0., Yaw, 0.).Quaternion();
		const FVector Axis = Turn.RotateVector(FVector::XAxisVector);
		const FTransform Frame(Turn, Axis * 1000.);
		FAcEnvCell Mouth;
		FAcEnvCellPatch& Near = Mouth.Patches.AddDefaulted_GetRef();
		Near.Normal = Roof.Normal;
		Near.Distance = Roof.Distance;
		for (const FVector& Corner : {FVector(4.335, -1.45, 0.), FVector(5., -1.45, 0.),
			FVector(5., 1.45, 0.), FVector(4.335, 1.45, 0.)})
		{
			Near.Outline.Add(FVector2D(Turn.RotateVector(Corner)));
		}
		const auto MouthLevels = AcExcavatedPassageMesh::Build(Mouth, false, &FTransform::Identity);
		const auto ConnectorLevels = AcExcavatedPassageMesh::Build(Connector, false, &Frame);
		const auto Station = [&Axis](const FProcMeshVertex& V) { return 100. * (Axis.Y * V.UV0.X - Axis.X * V.UV0.Y); };
		TArray<FProcMeshVertex> Rim;
		for (const FProcMeshVertex& V : MouthLevels[0].ProcVertexBuffer)
		{
			if (FMath::IsNearlyEqual(Station(V), 500., .01)) { Rim.Add(V); }
		}
		if (!TestTrue(TEXT("Rounded roof crosses the old socket"), Rim.Num() > 2 && Rim[0].Position.Z > 375.)) { return false; }
		for (const FProcMeshSection& Level : ConnectorLevels)
		{
			int32 Matched = 0;
			for (const FProcMeshVertex& V : Level.ProcVertexBuffer)
			{
				if (FMath::IsNearlyEqual(Station(V), 698., .01))
				{
					TestTrue(TEXT("Retail end stays seated"), FMath::IsNearlyEqual(V.Position.Z, 375., .01));
				}
				if (!FMath::IsNearlyEqual(Station(V), 500., .01)) { continue; }
				TestTrue(TEXT("Shared sample and shading survive rotation"), Rim.ContainsByPredicate([&](const FProcMeshVertex& Other)
				{
					return Other.Position.Equals(Frame.TransformPosition(V.Position), .01) &&
						Other.Normal.Equals(Frame.TransformVectorNoScale(V.Normal), .001) && Other.Color == V.Color;
				}));
				++Matched;
			}
			TestEqual(TEXT("Cross-level socket count"), Matched, Rim.Num());
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
