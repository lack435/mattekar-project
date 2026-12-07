#include "AcOriginalViewPicking.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcOriginalViewEntities.h"
#include "Math/PerspectiveMatrix.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewPickingTest, "AcBridge.OriginalView.Picking.FrameAdmission",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewPickingTest::RunTest(const FString&)
{
	constexpr uint32 TargetId = 0x80000100;
	constexpr uint32 Model = 0x01000001;
	AcOriginalView::FPicking Picking;
	TUniquePtr<AcCore::FDatGfxObjDrawing> Drawing = MakeUnique<AcCore::FDatGfxObjDrawing>();
	Drawing->DrawingSphere = AcCore::FDatSphere{{}, 0.5f};
	Picking.Geometry.Add(Model, MoveTemp(Drawing));
	AcOriginalViewEntityPart AnonymousPart{};
	AcOriginalViewEntityPart TargetPart{};
	TargetPart.object_id = TargetId;
	AcOriginalView::FEntityDraw Tree{};
	Tree.Part = &AnonymousPart;
	Tree.Mesh = Model;
	Tree.Transform.SetLocation(FVector(200, 0, 0));
	AcOriginalView::FEntityDraw Target = Tree;
	Target.Part = &TargetPart;
	Target.Transform.SetLocation(FVector(500, 0, 0));

	const FIntPoint Size(1024, 768);
	const FMatrix CameraToView(FPlane(0, 0, 1, 0), FPlane(1, 0, 0, 0),
		FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
	const FMatrix44f Projection(CameraToView * FReversedZPerspectiveMatrix(UE_DOUBLE_PI / 4,
		static_cast<double>(Size.X), static_cast<double>(Size.Y), 1.0));
	Picking.BeginFrame();
	Picking.RecordAdmittedPart(Tree, true);
	Picking.RecordAdmittedPart(Target, true);
	Picking.PublishFrame(FVector::ZeroVector, Projection, Size);
	const auto Accept = [](uint32) { return true; };
	TestEqual(TEXT("the selected object comes from the admitted part behind anonymous scenery"),
		Picking.Pick(FVector2D(0.5, 0.5), Accept), TargetId);
	TestTrue(TEXT("a submitted part makes its object visible"), Picking.WasObjectDrawn(TargetId));
	TestFalse(TEXT("the right edge cannot reset world visibility"), Picking.CanPickAt(FVector2D(1, 0.5)));
	TestEqual(TEXT("the viewport's right edge is excluded"), Picking.Pick(FVector2D(1, 0.5), Accept), 0u);
	TestEqual(TEXT("a ray away from the target misses"), Picking.Pick(FVector2D(0.9, 0.5), Accept), 0u);
	TestEqual(TEXT("a caller can restrict the admitted objects"),
		Picking.Pick(FVector2D(0.5, 0.5), [](uint32) { return false; }), 0u);

	// #7145: the frame shows in the 3D view's box, the left half of the viewport. Its centre is the viewport's (0.25, 0.5).
	Picking.BeginFrame();
	Picking.RecordAdmittedPart(Target, true);
	Picking.PublishFrame(FVector::ZeroVector, Projection, Size, FBox2D(FVector2D(0, 0), FVector2D(0.5, 1)));
	TestEqual(TEXT("the box's centre picks the target"), Picking.Pick(FVector2D(0.25, 0.5), Accept), TargetId);
	TestEqual(TEXT("the viewport's centre is off the target in the box"), Picking.Pick(FVector2D(0.5, 0.5), Accept), 0u);
	TestFalse(TEXT("nothing picks outside the box"), Picking.CanPickAt(FVector2D(0.75, 0.5)));
	Picking.BeginFrame();
	Picking.RecordAdmittedPart(Target, true);
	Picking.PublishFrame(FVector::ZeroVector, Projection, Size);

	Picking.BeginFrame();
	Picking.RecordAdmittedPart(Tree, true);
	TestEqual(TEXT("a frame in progress keeps the previous camera and candidates"),
		Picking.Pick(FVector2D(0.5, 0.5), Accept), TargetId);
	Picking.PublishFrame(FVector::ZeroVector, Projection, Size);
	TestEqual(TEXT("the next completed frame removes the unadmitted target"),
		Picking.Pick(FVector2D(0.5, 0.5), Accept), 0u);
	TestFalse(TEXT("the previous frame's parts cannot assert visibility"), Picking.WasObjectDrawn(TargetId));

	AcOriginalViewEntityPart HiddenPart{};
	HiddenPart.object_id = TargetId + 1;
	AcOriginalView::FEntityDraw Hidden = Tree;
	Hidden.Part = &HiddenPart;
	Hidden.bRejectWorldPick = true;
	Picking.BeginFrame();
	Picking.RecordAdmittedPart(Target, false);
	Picking.RecordAdmittedPart(Hidden, true);
	Picking.PublishFrame(FVector::ZeroVector, Projection, Size);
	TestEqual(TEXT("a UI-hidden winner is rejected after scoring without picking through to the target"),
		Picking.Pick(FVector2D(0.5, 0.5), Accept), 0u);
	TestFalse(TEXT("admission without a draw cannot assert visibility"), Picking.WasObjectDrawn(TargetId));
	return true;
}

#endif
