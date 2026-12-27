#include "AcWindowsApplication.h"

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericApplication.h"
#include "GenericPlatform/ICursor.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Windows/WindowsApplication.h"

// Pixel Streaming 2 puts its own GenericApplication in front of the native one while a viewer's pointer is over the
// stream. Downcasting Slate's platform application then called into that wrapper as an FWindowsApplication and crashed
// PIE; the message-handler registrations must still reach the native application.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWindowsApplicationOverrideTest,
	"Mattekar.Input.WindowsApplicationUnderOverride",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
	class FAcTestCursor final : public ICursor
	{
	public:
		virtual FVector2D GetPosition() const override { return FVector2D::ZeroVector; }
		virtual void SetPosition(const int32 X, const int32 Y) override {}
		virtual void SetType(const EMouseCursor::Type InNewCursor) override {}
		virtual EMouseCursor::Type GetType() const override { return EMouseCursor::Default; }
		virtual void GetSize(int32& Width, int32& Height) const override {}
		virtual void Show(bool bShow) override {}
		virtual void Lock(const RECT* const Bounds) override {}
		virtual void SetTypeShape(EMouseCursor::Type InCursorType, void* CursorHandle) override {}
	};

	class FAcTestApplication final : public GenericApplication
	{
	public:
		FAcTestApplication() : GenericApplication(MakeShared<FAcTestCursor>()) {}
	};
}

bool FAcWindowsApplicationOverrideTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("no Slate application; nothing to test"));
		return true;
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("RenderOffScreen")))
	{
		AddWarning(TEXT("SKIPPED: offscreen run uses NullApplication; no WindowsApplication at startup"));
		return true;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	// Not necessarily the native one: a live stream's wrapper may be in front of it right now.
	const TSharedPtr<GenericApplication> Starting = Slate.GetPlatformApplication();
	const TSharedPtr<FWindowsApplication> Before = AcWindowsApplication::Find();
	if (!TestTrue(TEXT("the native application was captured at startup"), Before.IsValid()))
	{
		return false;
	}

	Slate.OverridePlatformApplication(MakeShared<FAcTestApplication>());
	const TSharedPtr<FWindowsApplication> During = AcWindowsApplication::Find();
	const bool bOverridden = AcWindowsApplication::IsOverridden();
	Slate.OverridePlatformApplication(Starting);

	TestTrue(TEXT("an override does not hide the native application"), During == Before);
	TestTrue(TEXT("and is reported as one"), bOverridden);
	Slate.OverridePlatformApplication(StaticCastSharedPtr<GenericApplication>(Before));
	TestFalse(TEXT("the native application in front is not an override"), AcWindowsApplication::IsOverridden());
	Slate.OverridePlatformApplication(Starting);
	return true;
}

#endif
