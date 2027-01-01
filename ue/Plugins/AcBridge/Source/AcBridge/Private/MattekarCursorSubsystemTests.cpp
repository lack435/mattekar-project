#include "MattekarCursorSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCreatureReviewSession.h"
#include "AcGamepadPointer.h"
#include "AcHudLayoutTestViewport.h"
#include "MattekarGameViewportClient.h"
#include "Engine/GameInstance.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "UObject/UObjectGlobals.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

// #10651: a portal behind another window had the controller's cursor shown and hidden again within a frame.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarCursorUnownedVisibilityTest,
	"Mattekar.UI.Cursor.UnownedVisibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarCursorUnownedVisibilityTest::RunTest(const FString& Parameters)
{
	FHudLayoutTestViewport Fixture(UMattekarGameViewportClient::StaticClass());
	FWorldContext& Context = GEngine->GetWorldContextFromWorldChecked(Fixture.World);
	FindFProperty<FObjectProperty>(UGameViewportClient::StaticClass(), TEXT("World"))->SetObjectPropertyValue_InContainer(
		Context.GameViewport, Fixture.World);
	APlayerController* Controller = Fixture.World->SpawnActor<APlayerController>();
	if (!TestNotNull(TEXT("a controller"), Controller))
	{
		return false;
	}
	Fixture.World->AddController(Controller);
	Controller->SetShowMouseCursor(false);
	UMattekarCursorSubsystem* Cursor = NewObject<UMattekarCursorSubsystem>(NewObject<UGameInstance>());
	Cursor->AttachedViewport = CastChecked<UMattekarGameViewportClient>(Context.GameViewport);

	// The pointer is elsewhere, or the game behind another window: what hovers changes nothing.
	Cursor->SetVisibilityLease(TEXT("hover"), true, 500);
	TestFalse(TEXT("a hover leaves the controller's cursor alone"), Controller->ShouldShowMouseCursor());
	TestFalse(TEXT("and has nothing to give back"), Cursor->bControllerVisibilityCaptured);
	Cursor->ClearVisibilityLease(TEXT("hover"));

	// The pointer comes in.
	Cursor->bPointerInside = true;
	Cursor->bApplicationActive = true;
	Cursor->ApplyResolvedVisibility();
	TestTrue(TEXT("over the game it shows"), Controller->ShouldShowMouseCursor());
	Cursor->bPointerInside = false;
	Cursor->bApplicationActive = false;
	Cursor->SetVisibilityLease(TEXT("input.mouselook"), false, 900);
	TestFalse(TEXT("a mouse-look hides it at once, wherever the pointer is"), Controller->ShouldShowMouseCursor());
	Cursor->ClearVisibilityLease(TEXT("input.mouselook"));
	Cursor->RestoreControllerVisibility();
	TestFalse(TEXT("its own value comes back"), Controller->ShouldShowMouseCursor());
	Cursor->AttachedViewport.Reset();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarCursorOriginalViewTest,
	"Mattekar.UI.Cursor.OriginalViewLeaseIsolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarCursorOriginalViewTest::RunTest(const FString& Parameters)
{
	// No attached viewport: exercise production arbitration without changing the OS cursor.
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarCursorSubsystem* Cursor = NewObject<UMattekarCursorSubsystem>(GameInstance);
	FAcCursorCommit Commit{};
	Commit.BridgeEpoch = 1;
	Commit.CommitSequence = 1;
	Commit.SourceDid = 0x06004D6Au;
	Commit.Role = AC_CURSOR_ROLE_ARROW;
	Commit.Mode = AC_CURSOR_MODE_COMBAT;
	Commit.Flags = AC_CURSOR_FLAG_VALID | AC_CURSOR_FLAG_VISIBLE;
	Commit.Classification = AC_CURSOR_CLASS_KNOWN;
	Cursor->UpdateClientCommit(Commit);
	Cursor->SetAccessibilityScalePercent(150);

	const FName HoverOwner(TEXT("cursor.item_slot.test"));
	const FName ShellOwner(TEXT("settings.shell"));
	Cursor->SetRoleLease(HoverOwner, AC_CURSOR_ROLE_ACTION, 500);
	Cursor->SetVisibilityLease(HoverOwner, true, 500);
	FMattekarCursorResourceKey Key{};
	bool bVisible = false;
	TestTrue(TEXT("Modern hover resolves"), Cursor->ResolveResourceKey(Key, bVisible));
	TestEqual(TEXT("Modern hover supplies the action role"), Key.Role, uint32(AC_CURSOR_ROLE_ACTION));
	TestEqual(TEXT("Modern hover uses accessibility scale"), Key.ScalePercent, uint16(150));

	// Entry is protected before the first Original View frame has settled.
	Cursor->SetOriginalViewActive(true);
	TestTrue(TEXT("Original entry resolves"), Cursor->ResolveResourceKey(Key, bVisible));
	TestEqual(TEXT("Original retains the client DID"), Key.SourceDid, Commit.SourceDid);
	TestEqual(TEXT("Original retains the client role"), Key.Role, Commit.Role);
	TestEqual(TEXT("Original retains the client mode"), Key.Mode, Commit.Mode);
	TestEqual(TEXT("Original uses native scale"), Key.ScalePercent, uint16(100));
	TestTrue(TEXT("Hidden Modern hover has no winning owner"), Cursor->FindWinningRoleLeaseOwner().IsNone());

	Cursor->SetOriginalViewActive(true, true);
	// A widget can publish again underneath the overlay; suppress it at resolution.
	Cursor->SetRoleLease(HoverOwner, AC_CURSOR_ROLE_TEXT, 1200);
	TestTrue(TEXT("Settled Original resolves"), Cursor->ResolveResourceKey(Key, bVisible));
	TestEqual(TEXT("New hidden-widget lease cannot replace retail role"), Key.Role, Commit.Role);

	Cursor->SetVisibilityLease(TEXT("input.mouselook"), false, 1300);
	TestTrue(TEXT("Modern capture cannot hide the retail cursor"), Cursor->ResolveResourceKey(Key, bVisible));
	TestTrue(TEXT("Retail visible flag wins over Modern capture"), bVisible);
	Cursor->ClearVisibilityLease(TEXT("input.mouselook"));
	Commit.Flags = AC_CURSOR_FLAG_VALID;
	++Commit.CommitSequence;
	Cursor->UpdateClientCommit(Commit);
	TestFalse(TEXT("Modern hover cannot show a hidden retail cursor"), Cursor->ResolveResourceKey(Key, bVisible));
	TestFalse(TEXT("Retail hidden flag is preserved"), bVisible);

	Cursor->SetRoleLease(ShellOwner, AC_CURSOR_ROLE_ARROW, 1000, true);
	Cursor->SetVisibilityLease(ShellOwner, true, 1000, true);
	TestTrue(TEXT("Shell shows its cursor over hidden retail cursor"), Cursor->ResolveResourceKey(Key, bVisible));
	TestEqual(TEXT("Shell wins despite higher hidden-widget priority"), Cursor->FindWinningRoleLeaseOwner(), ShellOwner);
	TestEqual(TEXT("Shell supplies its own role"), Key.Role, uint32(AC_CURSOR_ROLE_ARROW));
	TestEqual(TEXT("Shell uses neutral mode"), Key.Mode, uint32(AC_CURSOR_MODE_DEFAULT));
	TestEqual(TEXT("Shell retains accessibility scale over Original"), Key.ScalePercent, uint16(150));
	FAcGamepadPointer Pointer;
	Pointer.Follow(true, /*bPadHasCursor=*/true, Cursor);
	TestFalse(TEXT("A gamepad in use hides the pointer over a shell too"), Cursor->ResolveResourceKey(Key, bVisible) || bVisible);
	Pointer.Return(true);
	TestTrue(TEXT("And the mouse brings it back"), Cursor->ResolveResourceKey(Key, bVisible) && bVisible);
	Cursor->ClearRoleLease(ShellOwner);
	Cursor->ClearVisibilityLease(ShellOwner);
	TestFalse(TEXT("Closing shell restores retail hidden cursor"), Cursor->ResolveResourceKey(Key, bVisible));

	Commit.Flags = AC_CURSOR_FLAG_VALID | AC_CURSOR_FLAG_VISIBLE | AC_CURSOR_FLAG_BUSY;
	++Commit.CommitSequence;
	Cursor->UpdateClientCommit(Commit);
	TestTrue(TEXT("Retail busy cursor resolves"), Cursor->ResolveResourceKey(Key, bVisible));
	TestEqual(TEXT("Original busy retains applied client DID"), Key.SourceDid, Commit.SourceDid);
	TestEqual(TEXT("Original busy retains applied client role"), Key.Role, Commit.Role);
	TestEqual(TEXT("Original busy mode is retained"), Key.Mode, uint32(AC_CURSOR_MODE_BUSY));

	Commit.Flags = AC_CURSOR_FLAG_VALID | AC_CURSOR_FLAG_VISIBLE;
	++Commit.CommitSequence;
	Cursor->UpdateClientCommit(Commit);
	// Exercise the review overlay's production camera-look updates, which renew its lease.
	FAcCreatureReviewSession Review{};
	Review.CursorOwner = Cursor;
	Review.bSessionActive = true;
	Review.SetCameraLooking(true);
	TestFalse(TEXT("Shell camera look hides a visible retail cursor"), Cursor->ResolveResourceKey(Key, bVisible));
	Commit.Flags = AC_CURSOR_FLAG_VALID;
	++Commit.CommitSequence;
	Cursor->UpdateClientCommit(Commit);
	Review.SetCameraLooking(false);
	TestTrue(TEXT("Shell camera release shows a hidden retail cursor"), Cursor->ResolveResourceKey(Key, bVisible));
	Cursor->ClearVisibilityLease(TEXT("creature.review"));
	Review.bSessionActive = false;

	Cursor->SetOriginalViewActive(false);
	TestTrue(TEXT("Returning to Modern resolves"), Cursor->ResolveResourceKey(Key, bVisible));
	TestEqual(TEXT("Modern leases remain available after switching back"), Key.Role, uint32(AC_CURSOR_ROLE_TEXT));
	TestEqual(TEXT("Modern restores accessibility scale"), Key.ScalePercent, uint16(150));
	Cursor->SetVisibilityLease(TEXT("input.mouselook"), false, 1300);
	TestFalse(TEXT("Modern capture can hide its own cursor"), Cursor->ResolveResourceKey(Key, bVisible));

	Cursor->ClearVisibilityLease(TEXT("input.mouselook"));
	const FName WorldOwner(TEXT("cursor.world_hover"));
	const FName SlotOwner(TEXT("cursor.retail_item_slot"));
	const FName ResizeOwner(TEXT("cursor.retail_window"));
	Cursor->SetRoleLease(WorldOwner, AC_CURSOR_ROLE_ACTION, 400, EMattekarCursorLeaseScope::LocalGameplay);
	Cursor->SetRoleLease(SlotOwner, AC_CURSOR_ROLE_ACTION, 500, EMattekarCursorLeaseScope::NativeOriginal);
	Cursor->SetRoleLease(ResizeOwner, AC_CURSOR_ROLE_RESIZE_HORIZONTAL, 700, EMattekarCursorLeaseScope::NativeOriginal);
	Cursor->SetOriginalViewActive(true, true, TOptional<uint32>(AC_CURSOR_MODE_DEFAULT));
	TestTrue(TEXT("Native Original resolves the hovered window handle"), Cursor->ResolveResourceKey(Key, bVisible));
	TestEqual(TEXT("The resize role takes precedence over the occupied slot"), Key.Role,
		uint32(AC_CURSOR_ROLE_RESIZE_HORIZONTAL));
	TestEqual(TEXT("The hosted cursor keeps stock scale"), Key.ScalePercent, uint16(100));
	Cursor->SetNativeOriginalExaminePending(true);
	TestTrue(TEXT("A pending native Examine resolves a cursor"), Cursor->ResolveResourceKey(Key, bVisible));
	TestEqual(TEXT("The wait cursor takes precedence over hover"), Key.SourceDid, 0x06004D74u);
	TestEqual(TEXT("The native Examine uses the stock busy mode"), Key.Mode, uint32(AC_CURSOR_MODE_BUSY));
	Cursor->SetRoleLease(ShellOwner, AC_CURSOR_ROLE_ARROW, 1000, true);
	TestTrue(TEXT("The shell still resolves a cursor while Examine is pending"), Cursor->ResolveResourceKey(Key, bVisible));
	TestEqual(TEXT("The shell keeps its neutral mode"), Key.Mode, uint32(AC_CURSOR_MODE_DEFAULT));
	Cursor->ClearRoleLease(ShellOwner);
	Cursor->SetOriginalViewActive(false);
	TestTrue(TEXT("Remastered resolves during a pending Examine"), Cursor->ResolveResourceKey(Key, bVisible));
	TestFalse(TEXT("Remastered keeps its own cursor"), Key.Mode == AC_CURSOR_MODE_BUSY);
	Cursor->SetOriginalViewActive(true, true, TOptional<uint32>(AC_CURSOR_MODE_DEFAULT));
	TestTrue(TEXT("Returning to Native Original resolves the wait cursor"), Cursor->ResolveResourceKey(Key, bVisible));
	TestEqual(TEXT("The wait cursor remains while the reply is outstanding"), Key.SourceDid, 0x06004D74u);
	Cursor->SetNativeOriginalExaminePending(false);
	TestTrue(TEXT("The hovered cursor resolves after the reply"), Cursor->ResolveResourceKey(Key, bVisible));
	TestEqual(TEXT("Completion restores the original resize role"), Key.Role, uint32(AC_CURSOR_ROLE_RESIZE_HORIZONTAL));
	Cursor->ClearRoleLease(ResizeOwner);
	TestTrue(TEXT("The hosted item slot resolves"), Cursor->ResolveResourceKey(Key, bVisible));
	TestEqual(TEXT("An occupied hosted item slot shows Action"), Key.Role, uint32(AC_CURSOR_ROLE_ACTION));
	TestEqual(TEXT("The hosted slot takes precedence over the world"), Cursor->FindWinningRoleLeaseOwner(), SlotOwner);
	Cursor->ClearRoleLease(SlotOwner);
	TestTrue(TEXT("The native world pick resolves"), Cursor->ResolveResourceKey(Key, bVisible));
	TestEqual(TEXT("A native world object shows Action"), Key.Role, uint32(AC_CURSOR_ROLE_ACTION));
	TestEqual(TEXT("The native world now owns the cursor"), Cursor->FindWinningRoleLeaseOwner(), WorldOwner);
	Cursor->SetOriginalViewActive(true, true, TOptional<uint32>(AC_CURSOR_MODE_SPELL));
	TestTrue(TEXT("Stationary hover resolves after the native stance changes"), Cursor->ResolveResourceKey(Key, bVisible));
	TestEqual(TEXT("Native magic stance supplies the spell palette"), Key.Mode, uint32(AC_CURSOR_MODE_SPELL));
	Cursor->ClearRoleLease(WorldOwner);
	TestTrue(TEXT("Empty native terrain resolves"), Cursor->ResolveResourceKey(Key, bVisible));
	TestEqual(TEXT("Empty native terrain restores the current mode's arrow"), Key.SourceDid, 0x06004D6Cu);

	Cursor->SetRoleLease(ResizeOwner, AC_CURSOR_ROLE_RESIZE_HORIZONTAL, 700, EMattekarCursorLeaseScope::NativeOriginal);
	Cursor->SetOriginalViewActive(true, true);
	TestFalse(TEXT("The retail backend resumes its committed hidden state"), Cursor->ResolveResourceKey(Key, bVisible));
	Cursor->ClearRoleLease(HoverOwner);
	Cursor->SetOriginalViewActive(false);
	TestTrue(TEXT("Remastered resolves after the native hosted view exits"), Cursor->FindWinningRoleLeaseOwner().IsNone());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarCursorHotspotTest,
	"Mattekar.UI.Cursor.HotspotsWhereTheArtPoints",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarCursorHotspotTest::RunTest(const FString& Parameters)
{
	// Issue #2622: the target-mode crosshairs (a healing kit's, a cooking pot's) clicked at their
	// top-left corner. Build the real hardware cursors from the accepted Local corpus and read the
	// hotspot Windows registered for each. Creating a handle never installs it, so the OS cursor is
	// untouched.
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarCursorSubsystem* Cursor = NewObject<UMattekarCursorSubsystem>(GameInstance);
	if (!Cursor->LoadRuntimeCatalog())
	{
		AddInfo(TEXT("No accepted Local cursor corpus on this machine; hotspots are covered offline "
			"by tools/harness/test_cursor_hotspot_contract.py"));
		return true;
	}
	struct FExpectedHotspot
	{
		const TCHAR* Name = nullptr;
		uint32 SourceDid = 0u;
		uint32 Role = AC_CURSOR_ROLE_UNKNOWN;
		uint32 Mode = AC_CURSOR_MODE_UNKNOWN;
		FIntPoint Hotspot{0, 0};
	};
	const FExpectedHotspot Cases[] = {
		{TEXT("arrow tip"), 0x06004D68u, AC_CURSOR_ROLE_ARROW, AC_CURSOR_MODE_DEFAULT, {0, 0}},
		{TEXT("target, nothing under it"), 0x06004D73u, AC_CURSOR_ROLE_TARGET_NONE,
			AC_CURSOR_MODE_UNKNOWN, {14, 14}},
		{TEXT("target, compatible"), 0x06005E6Bu, AC_CURSOR_ROLE_TARGET_COMPATIBLE,
			AC_CURSOR_MODE_UNKNOWN, {16, 16}},
		{TEXT("target, unavailable"), 0x06005E6Au, AC_CURSOR_ROLE_TARGET_UNAVAILABLE,
			AC_CURSOR_MODE_UNKNOWN, {16, 16}},
		{TEXT("drag"), 0x06006119u, AC_CURSOR_ROLE_DRAG, AC_CURSOR_MODE_UNKNOWN, {16, 16}},
	};
	for (const FExpectedHotspot& Case : Cases)
	{
		FMattekarCursorResourceKey Key{};
		Key.SourceDid = Case.SourceDid;
		Key.Role = Case.Role;
		Key.Mode = Case.Mode;
		Key.Dpi = 96;
		Key.ScalePercent = 100;
		const UMattekarCursorSubsystem::FCatalogVariant* Variant = Cursor->FindCatalogVariant(Key);
		if (!TestNotNull(FString::Printf(TEXT("%s resolves a catalog variant"), Case.Name), Variant))
		{
			continue;
		}
		TestEqual(FString::Printf(TEXT("%s catalog hotspot"), Case.Name),
			FIntPoint(FMath::RoundToInt32(Variant->HotspotPixels.X),
				FMath::RoundToInt32(Variant->HotspotPixels.Y)), Case.Hotspot);
#if PLATFORM_WINDOWS
		void* Handle = Cursor->GetOrCreateHandle(Key);
		ICONINFO IconInfo{};
		if (Handle && ::GetIconInfo(reinterpret_cast<HICON>(Handle), &IconInfo))
		{
			TestEqual(FString::Printf(TEXT("%s registered Win32 hotspot"), Case.Name),
				FIntPoint(static_cast<int32>(IconInfo.xHotspot), static_cast<int32>(IconInfo.yHotspot)),
				Case.Hotspot);
			if (IconInfo.hbmColor)
			{
				::DeleteObject(IconInfo.hbmColor);
			}
			if (IconInfo.hbmMask)
			{
				::DeleteObject(IconInfo.hbmMask);
			}
		}
		else
		{
			AddInfo(FString::Printf(TEXT("%s: no hardware cursor in this session"), Case.Name));
		}
#endif
	}
	// #2655: a source-less role lease (Edit HUD's name bars and grips) resolves to the client's own move and resize
	// art, whatever mode the client commit carries, so its hotspot is that art's centre, never the arrow's tip.
	const TPair<uint32, uint32> LeasedArt[] = {
		{AC_CURSOR_ROLE_DRAG, 0x06006119u},
		{AC_CURSOR_ROLE_RESIZE_NWSE, 0x06006126u},
		{AC_CURSOR_ROLE_RESIZE_NESW, 0x06006127u},
	};
	for (const TPair<uint32, uint32>& Leased : LeasedArt)
	{
		FMattekarCursorResourceKey Lease{};
		Lease.SourceDid = 0u;
		Lease.Role = Leased.Key;
		Lease.Mode = AC_CURSOR_MODE_SPELL;
		Lease.Dpi = 96;
		Lease.ScalePercent = 100;
		FMattekarCursorResourceKey Art = Lease;
		Art.SourceDid = Leased.Value;
		Art.Mode = AC_CURSOR_MODE_UNKNOWN;
		const UMattekarCursorSubsystem::FCatalogVariant* Resolved = Cursor->FindCatalogVariant(Lease);
		TestTrue(FString::Printf(TEXT("role %u's lease resolves to 0x%08X's art"), Leased.Key, Leased.Value),
			Resolved != nullptr && Resolved == Cursor->FindCatalogVariant(Art));
	}
	Cursor->DestroyHandles();
	return true;
}

#endif
