#if WITH_DEV_AUTOMATION_TESTS

#include "AcOriginalViewTerrain.h"
#include "AcOriginalViewRaster.h"
#include "AcOriginalViewUiLayout.h"
#include "AcTerrainGroundCoverage.h"
#include "AcWorldStreamer.h"
#include "Async/ParallelFor.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "RHIGlobals.h"
#include "Serialization/MemoryWriter.h"
#include "TextureResource.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/StrongObjectPtrTemplates.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewLandscapeCoverageTest,
	"Mattekar.OriginalView.Terrain.Coverage", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewLandscapeCoverageTest::RunTest(const FString&)
{
	using AcOriginalView::FLandscapeCoverage;
	using AcOriginalView::SelectLandscapeCoverage;
	const FIntPoint Holtburg(169, 180);
	const FIntRect LocalBounds(166, 177, 173, 184);
	const FIntRect WideBounds(144, 155, 195, 206);
	const FLandscapeCoverage Clipped = SelectLandscapeCoverage(Holtburg, Holtburg, 25, LocalBounds);
	TestEqual(TEXT("Extreme remains the requested preference"), Clipped.RequestedRadius, 25);
	TestTrue(TEXT("the narrow archive clips Extreme"), Clipped.bClippedByArchive);
	TestTrue(TEXT("all of the narrow archive is available"), Clipped.Bounds == LocalBounds);
	TestFalse(TEXT("baked coverage is reported explicitly"), Clipped.bLegacyWindow);

	const FLandscapeCoverage Full = SelectLandscapeCoverage(Holtburg, Holtburg, 25, WideBounds);
	TestFalse(TEXT("the wide archive covers Extreme at its center"), Full.bClippedByArchive);
	TestTrue(TEXT("the centered window covers all four edges"), Full.Bounds == WideBounds);

	const FLandscapeCoverage Shifted = SelectLandscapeCoverage(Holtburg, FIntPoint(170, 180), 25, WideBounds);
	TestTrue(TEXT("a one-block player move clips the east edge"), Shifted.bClippedByArchive);
	TestTrue(TEXT("the effective window stays asymmetric around the player"),
		Shifted.Bounds == FIntRect(145, 155, 195, 206));

	const FIntRect WorldEdgeBounds(0, 229, 26, 255);
	const FLandscapeCoverage WorldEdge = SelectLandscapeCoverage(Holtburg, FIntPoint(0, 254), 25, WorldEdgeBounds);
	TestFalse(TEXT("world edges are outside the archive clipping calculation"), WorldEdge.bClippedByArchive);
	TestTrue(TEXT("the effective bounds fit inside the world"), WorldEdge.Bounds == WorldEdgeBounds);

	const FLandscapeCoverage Legacy = SelectLandscapeCoverage(Holtburg, FIntPoint(170, 180), 25,
		FIntRect(0, 0, 0, 0));
	TestTrue(TEXT("archives without baked bounds use the legacy window"), Legacy.bLegacyWindow);
	TestFalse(TEXT("legacy behavior is distinct from archive clipping"), Legacy.bClippedByArchive);
	TestTrue(TEXT("legacy coverage is centered on the camera"), Legacy.Bounds == FIntRect(167, 178, 172, 183));

	const FLandscapeCoverage Outside = SelectLandscapeCoverage(Holtburg, FIntPoint(100, 100), 25, WideBounds);
	TestTrue(TEXT("a disjoint archive clips the entire request"), Outside.bClippedByArchive);
	TestTrue(TEXT("a disjoint archive selects a canonical empty window"), Outside.Bounds == FIntRect(0, 0, 0, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewLandscapeDetailPixelsTest,
	"Mattekar.OriginalView.Terrain.LandscapeDetailPixels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewLandscapeDetailPixelsTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender() || GUsingNullRHI)
	{
		AddInfo(TEXT("Landscape detail pixel comparison requires a rendering RHI."));
		return true;
	}

	AcOriginalView::FFrame Frame;
	const FIntPoint Size(48, 16);
	Frame.Size = Size;
	// Unit projection scales with reversed Z: clip W is view depth, clip Z is the near plane.
	Frame.ViewProjection = FMatrix44f(FPlane4f(1, 0, 0, 0), FPlane4f(0, 1, 0, 0),
		FPlane4f(0, 0, 0, 1), FPlane4f(0, 0, 1, 0));
	Frame.TerrainAmbient = FVector3f::OneVector;
	const float Depths[] = {1000.0f, 3000.0f, 6000.0f};
	const FVector2f Corners[] = {{-0.25f, -0.5f}, {0.25f, -0.5f}, {0.0f, 0.5f}};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Depths); ++Index)
	{
		AcOriginalView::FDraw Base;
		Base.FirstVertex = static_cast<uint32>(Frame.Vertices.Num());
		Base.TriangleCount = 1;
		Base.Color = FVector3f(0, 0, 1);
		Base.bTerrain = true;
		const float Depth = Depths[Index];
		const float Center = (Index - 1) * (2.0f / 3.0f);
		for (const FVector2f& Corner : Corners)
		{
			AcOriginalView::FVertex& Vertex = Frame.Vertices.AddDefaulted_GetRef();
			Vertex.CameraRelativePosition = FVector3f((Center + Corner.X) * Depth, Corner.Y * Depth, Depth);
		}
		Frame.Draws.Add(Base);
		AcOriginalView::FDraw Detail = Base;
		Detail.Color = FVector3f(1, 0, 0);
		Detail.Blend = AcOriginalView::EBlend::LandscapeDetail;
		Frame.Draws.Add(Detail);
	}

	TStrongObjectPtr<UTextureRenderTarget2D> Target(NewObject<UTextureRenderTarget2D>());
	Target->bForceLinearGamma = true;
	Target->InitCustomFormat(Size.X, Size.Y, PF_B8G8R8A8, true);
	Target->UpdateResourceImmediate(false);
	FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource();
	if (!TestNotNull(TEXT("Landscape detail fixture has a render target"), Resource))
	{
		return false;
	}
	ENQUEUE_RENDER_COMMAND(AcLandscapeDetailPixels)(
		[Resource, Frame = MoveTemp(Frame)](FRHICommandListImmediate& Commands)
		{
			AcOriginalView::Draw(Commands, Resource->GetRenderTargetTexture(), Frame);
		});
	TArray<FColor> Pixels;
	FReadSurfaceDataFlags Flags(RCM_UNorm);
	Flags.SetLinearToGamma(false);
	if (!TestTrue(TEXT("Landscape detail fixture can be read back"),
		Resource->ReadPixels(Pixels, Flags) && Pixels.Num() == Size.X * Size.Y))
	{
		return false;
	}
	constexpr FColor Expected[] = {FColor(255, 0, 0), FColor(127, 0, 128), FColor(0, 0, 255)};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Expected); ++Index)
	{
		const FColor Pixel = Pixels[(Size.Y / 2) * Size.X + (Index * 16 + 8)];
		const FColor Reference = Expected[Index];
		const FString Description = FString::Printf(TEXT("Landscape at %.0f m: %s, expected %s"),
			Depths[Index] / 100.0f, *Pixel.ToString(), *Reference.ToString());
		AddInfo(Description);
		TestTrue(Description, FMath::Abs(Pixel.R - Reference.R) <= 1 &&
			Pixel.G == Reference.G && FMath::Abs(Pixel.B - Reference.B) <= 1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewTerrainCutTest,
	"Mattekar.OriginalView.Terrain.EntranceCut", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewTerrainCutTest::RunTest(const FString&)
{
	constexpr uint32 Block = 0xA9B4;
	UAcWorldStreamer* World = NewObject<UAcWorldStreamer>();
	World->WorldVertexDim = 9;
	FAcLandblockTerrain& Land = World->WorldTerrain.Add(Block);
	Land.Height.SetNumZeroed(81);
	Land.Terrain.Init(0, 81);
	for (int32 X = 0; X < 9; ++X)
	{
		World->WorldHeightTable.Add(static_cast<float>(X));
		for (int32 Y = 0; Y < 9; ++Y)
		{
			Land.Height[X * 9 + Y] = static_cast<uint8>(X);
		}
	}
	// Retain the east half of one cell and its whole east neighbour. The
	// descending entrance occupies the missing west half, like the statue ramp.
	const TArray<FVector2D> Retained = {
		FVector2D(1200, 0), FVector2D(2400, 0), FVector2D(2400, 2400),
		FVector2D(1200, 0), FVector2D(2400, 2400), FVector2D(1200, 2400),
		FVector2D(2400, 0), FVector2D(4800, 0), FVector2D(4800, 2400),
		FVector2D(2400, 0), FVector2D(4800, 2400), FVector2D(2400, 2400)};
	World->TerrainGroundCache.Add(Block, MakeShared<const FAcTerrainGroundCoverage>(Retained));
	AcOriginalView::FTerrain Terrain;
	// Only record submitted geometry. A ready resource placeholder keeps this
	// regression independent of an RHI upload (including under NullRHI).
	UTexture2D* Texture = NewObject<UTexture2D>();
	FTextureResource Resource;
	Texture->SetResource(&Resource);
	ON_SCOPE_EXIT { Texture->SetResource(nullptr); FlushRenderingCommands(); };
	Terrain.Resident.Emplace(World->GetOriginalViewSurfaceCode(Block, 0, 0, 1),
		AcOriginalView::FTerrain::FResidentTile{TStrongObjectPtr<UTexture2D>(Texture), 0, 0});
	const FVector Origin(100, 200, 300);
	AcOriginalView::FFrame Cut;
	TestTrue(TEXT("cut block submits"), Terrain.AppendBlock(*World, Block, FIntPoint::ZeroValue, Origin, nullptr, false, Cut));
	TestEqual(TEXT("only retained triangles are submitted"), Cut.Vertices.Num(), Retained.Num());
	TestEqual(TEXT("each source cell keeps its own tile coordinates"), Cut.Draws.Num(), 2);
	const int32 BaseDraws = Cut.Draws.Num();
	AcOriginalView::FFrame WithDetail;
	WithDetail.LandscapeDetail = {&Texture->TextureReference, 4.0f};
	TestTrue(TEXT("terrain with a landscape detail texture submits"),
		Terrain.AppendBlock(*World, Block, FIntPoint::ZeroValue, Origin, nullptr, false, WithDetail));
	if (TestEqual(TEXT("Each terrain tile adds its detail draw"), WithDetail.Draws.Num(), 2 * BaseDraws))
	{
		for (int32 Index = 0; Index < BaseDraws; ++Index)
		{
			const AcOriginalView::FDraw& Base = WithDetail.Draws[Index];
			const AcOriginalView::FDraw& Detail = WithDetail.Draws[Index + BaseDraws];
			TestTrue(TEXT("Detail repeats over the same cut geometry"), Detail.FirstVertex == Base.FirstVertex &&
				Detail.TriangleCount == Base.TriangleCount && Detail.Blend == AcOriginalView::EBlend::LandscapeDetail &&
				Detail.bTerrainWrap && Detail.TextureScale == FVector2f(4.0f, 4.0f));
		}
	}
	for (int32 Index = 0; Index < Cut.Vertices.Num() && Index < Retained.Num(); ++Index)
	{
		const AcOriginalView::FVertex& Vertex = Cut.Vertices[Index];
		const FVector2D& Point = Retained[Index];
		const float ExpectedHeight = static_cast<float>(Point.X / 24.0) + 299.0f;
		TestTrue(TEXT("cut vertices use source height and retail land lowering"),
			FMath::IsNearlyEqual(Vertex.CameraRelativePosition.Z, ExpectedHeight, 0.001f));
		TestTrue(TEXT("cut vertices retain the block-relative XY"),
			FMath::IsNearlyEqual(Vertex.CameraRelativePosition.X, static_cast<float>(Point.X + Origin.X), 0.001f) &&
			FMath::IsNearlyEqual(Vertex.CameraRelativePosition.Y, static_cast<float>(Origin.Y - Point.Y), 0.001f));
		TestTrue(TEXT("tile coordinates remain inside their source cell"),
			Vertex.TextureCoordinate.X >= 0 && Vertex.TextureCoordinate.X <= 1 &&
			Vertex.TextureCoordinate.Y >= 0 && Vertex.TextureCoordinate.Y <= 1);
	}
	if (Cut.Vertices.Num() >= 7)
	{
		TestEqual(TEXT("a fractional cut edge keeps its fractional U"), Cut.Vertices[0].TextureCoordinate.X, 0.5f);
		TestEqual(TEXT("the adjacent cell starts its own texture"), Cut.Vertices[6].TextureCoordinate.X, 0.0f);
	}
	World->TerrainGroundCache.Remove(Block);
	AcOriginalView::FFrame Uncut;
	TestTrue(TEXT("uncut block still submits"), Terrain.AppendBlock(*World, Block, FIntPoint::ZeroValue, Origin, nullptr, false, Uncut));
	TestEqual(TEXT("uncut landscape retains the full grid"), Uncut.Vertices.Num(), 8 * 8 * 6);

	// A single high north-east corner makes a non-planar cell. These adjacent
	// source cells use opposite diagonals: the off-diagonal point (U=.25,V=.5)
	// is 200 cm high in the first, but the high corner cannot affect the second.
	for (int32 CellX = 0; CellX < 2; ++CellX)
	{
		Land.Height.Init(0, 81);
		Land.Height[(CellX + 1) * 9 + 1] = 8;
		World->TerrainGroundCache.Remove(Block);
		AcOriginalView::FFrame Source;
		TestTrue(TEXT("non-planar source grid submits"),
			Terrain.AppendBlock(*World, Block, FIntPoint::ZeroValue, Origin, nullptr, false, Source));
		const TArray<FVector2D> InteriorTriangle = {
			FVector2D(CellX * 2400 + 600, 1200), FVector2D(CellX * 2400 + 300, 1200),
			FVector2D(CellX * 2400 + 600, 1800)};
		World->TerrainGroundCache.Add(Block, MakeShared<const FAcTerrainGroundCoverage>(InteriorTriangle));
		AcOriginalView::FFrame Interior;
		TestTrue(TEXT("non-planar cut submits"),
			Terrain.AppendBlock(*World, Block, FIntPoint::ZeroValue, Origin, nullptr, false, Interior));
		if (!TestEqual(TEXT("the interior triangle stays clipped"), Interior.Vertices.Num(), 3))
		{
			continue;
		}
		const float ExpectedHeight = CellX == 0 ? 499.0f : 299.0f;
		TestTrue(TEXT("height follows the source split, not bilinear or the other diagonal"),
			FMath::IsNearlyEqual(Interior.Vertices[0].CameraRelativePosition.Z, ExpectedHeight, 0.001f));
		const auto SourceNormal = [&](int32 X, int32 Y)
		{
			const AcOriginalView::FVertex* Corner = Source.Vertices.FindByPredicate([&](const AcOriginalView::FVertex& Vertex)
			{
				return FMath::IsNearlyEqual(Vertex.CameraRelativePosition.X, static_cast<float>(Origin.X + X * 2400)) &&
					FMath::IsNearlyEqual(Vertex.CameraRelativePosition.Y, static_cast<float>(Origin.Y - Y * 2400));
			});
			TestNotNull(TEXT("source corner normal exists"), Corner);
			return Corner ? Corner->Normal : FVector3f::ZeroVector;
		};
		// The interior point is one-quarter east and halfway north: its source
		// corner normals contribute 3/8, 1/8, 3/8 and 1/8, then normalize.
		const FVector3f ExpectedNormal = (0.375f * SourceNormal(CellX, 0) + 0.125f * SourceNormal(CellX + 1, 0) +
			0.375f * SourceNormal(CellX, 1) + 0.125f * SourceNormal(CellX + 1, 1)).GetSafeNormal();
		TestFalse(TEXT("the fixture normal is tilted"), ExpectedNormal.Equals(FVector3f::UpVector, 0.001f));
		TestTrue(TEXT("the cut reconstructs its source-grid normal"), Interior.Vertices[0].Normal.Equals(ExpectedNormal, 0.00001f));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewDeveloperTerrainFallbackTest,
	"Mattekar.OriginalView.Terrain.DeveloperFallback", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewDeveloperTerrainFallbackTest::RunTest(const FString&)
{
	const FString DatDirectory = FindOriginalViewDatDirectory(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
	const bool bHasDat = FPaths::FileExists(DatDirectory / TEXT("client_portal.dat"));
	const FString Path = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("OriginalViewTerrain"));
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*Path); };
	TArray<uint8> Bytes;
	{
		FMemoryWriter Writer(Bytes);
		char Magic[] = {'A', 'C', 'O', 'V'};
		uint32 Version = 4;
		int32 TileSize = 8;
		int32 TileCount = 1;
		uint32 Center = 0xA9B4;
		int32 Radius = 1;
		uint32 SurfaceCode = 0x10000000;
		uint8 Mips[(64 + 16 + 4 + 1) * 4]{};
		Writer.Serialize(Magic, sizeof(Magic));
		Writer << Version << TileSize << TileCount << Center << Radius << SurfaceCode;
		Writer.Serialize(Mips, sizeof(Mips));
	}
	if (!TestTrue(TEXT("write the developer bake"), FFileHelper::SaveArrayToFile(Bytes, *Path)))
	{
		return false;
	}
	AcOriginalView::FTerrain Terrain({DatDirectory, false});
	Terrain.Developer = MakeUnique<AcOriginalView::FDeveloperTerrainTiles>();
	if (!TestTrue(TEXT("open the developer bake"), Terrain.Developer->Open(Path)))
	{
		return false;
	}
	Terrain.bOpenAttempted = true;
	AcOriginalView::FLandscapeCoverage Coverage;
	const FIntPoint Center(169, 180);
	TestTrue(TEXT("entry inside the bake uses developer terrain"), Terrain.PrepareCoverage(Center, Center, 3, Coverage));
	TestFalse(TEXT("inside the bake, the terrain is not generated"), Terrain.IsGenerated());
	TestTrue(TEXT("developer bounds clip the view"), Coverage.Bounds == FIntRect(168, 179, 171, 182));

	const FIntPoint Outside(172, 180);
	if (!bHasDat)
	{
		AddExpectedMessage(TEXT("Original View terrain unavailable"), ELogVerbosity::Warning,
			EAutomationExpectedMessageFlags::Contains, 1);
	}
	TestEqual(TEXT("entry just outside uses the installed DAT when available"),
		Terrain.PrepareCoverage(Outside, Outside, 3, Coverage), bHasDat);
	TestFalse(TEXT("the stale developer bake is released even if there is no installed DAT"), Terrain.Developer.IsValid());
	if (bHasDat)
	{
		TestTrue(TEXT("installed terrain was opened"), Terrain.IsGenerated());
		TestFalse(TEXT("the stale bounds no longer clip the view"), Coverage.bClippedByArchive);
		TestTrue(TEXT("coverage extends around the player"), Coverage.Bounds == FIntRect(169, 177, 176, 184));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewGeneratedTerrainParityTest,
	"Mattekar.OriginalView.Terrain.GeneratedParity", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Every tile in a developer terrain.bin, composed from the installed portal DAT, matches it byte for byte.
bool FAcOriginalViewGeneratedTerrainParityTest::RunTest(const FString&)
{
	AcOriginalView::FDeveloperTerrainTiles Developer;
	if (!Developer.Open(AcOriginalView::FDeveloperTerrainTiles::DefaultPath()))
	{
		AddInfo(TEXT("No developer terrain.bin; nothing to compare."));
		return true;
	}
	AcOriginalView::FTerrainTileGenerator Generator;
	const FString Directory = FindOriginalViewDatDirectory(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
	if (!Generator.Open({Directory, false}))
	{
		AddInfo(FString::Printf(TEXT("No installed portal DAT in '%s'; nothing to compare."), *Directory));
		return true;
	}
	const TArray<uint32> Codes = Developer.GetCodes();
	const double Start = FPlatformTime::Seconds();
	int32 Mismatched = 0;
	// Batches bound the memory: a full tile with its mips is about 5.6 MB.
	constexpr int32 BatchSize = 16;
	for (int32 First = 0; First < Codes.Num(); First += BatchSize)
	{
		const int32 Count = FMath::Min(BatchSize, Codes.Num() - First);
		TArray<AcOriginalView::FTerrainTileLevels> Generated;
		Generated.SetNum(Count);
		TArray<bool> Composed;
		Composed.Init(false, Count);
		ParallelFor(Count, [&](int32 Index)
		{
			Composed[Index] = Generator.Compose(Codes[First + Index], AcOriginalView::TerrainDetailPreference,
				Generated[Index]);
		});
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const uint32 Code = Codes[First + Index];
			AcOriginalView::FTerrainTileLevels Expected;
			if (!TestTrue(FString::Printf(TEXT("terrain.bin reads code 0x%08X"), Code), Developer.Read(Code, Expected)))
			{
				++Mismatched;
				continue;
			}
			if (!Composed[Index])
			{
				AddError(FString::Printf(TEXT("Code 0x%08X: the generator cannot compose it."), Code));
				++Mismatched;
				continue;
			}
			const AcOriginalView::FTerrainTileLevels& Actual = Generated[Index];
			if (Actual.Size != Expected.Size || Actual.Bytes.Num() != Expected.Bytes.Num())
			{
				AddError(FString::Printf(TEXT("Code 0x%08X: generated %d px / %d bytes, terrain.bin %d px / %d bytes."),
					Code, Actual.Size, Actual.Bytes.Num(), Expected.Size, Expected.Bytes.Num()));
				++Mismatched;
				continue;
			}
			int32 DifferentBytes = 0;
			for (int32 Byte = 0; Byte < Actual.Bytes.Num(); ++Byte)
			{
				DifferentBytes += Actual.Bytes[Byte] != Expected.Bytes[Byte] ? 1 : 0;
			}
			if (DifferentBytes > 0)
			{
				AddError(FString::Printf(TEXT("Code 0x%08X: %d of %d bytes differ."), Code, DifferentBytes,
					Actual.Bytes.Num()));
				++Mismatched;
			}
		}
	}
	AddInfo(FString::Printf(TEXT("Compared %d tiles in %.1f s; %d differ."), Codes.Num(),
		FPlatformTime::Seconds() - Start, Mismatched));
	return Mismatched == 0;
}

#endif
