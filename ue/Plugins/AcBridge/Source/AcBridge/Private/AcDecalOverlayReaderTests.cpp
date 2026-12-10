#include "AcDecalOverlayReader.h"

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

#include "AcBridgeReaderTypes.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "ac_decal_overlay.h"

#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

// Plays the session (owns the section) and the sidecar (writes frames) around one reader.
class FAcDecalOverlayTestSection
{
public:
	explicit FAcDecalOverlayTestSection(const FString& Name)
	{
		Mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
			static_cast<DWORD>(AcDecal::OverlaySectionBytes >> 32), static_cast<DWORD>(AcDecal::OverlaySectionBytes), *Name);
		Header = Mapping ? static_cast<AcDecal::FOverlayHeader*>(MapViewOfFile(Mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0)) : nullptr;
		if (Header)
		{
			Header->Control.Version = AcDecal::OverlayVersion;
			Pixels = reinterpret_cast<uint8*>(Header + 1);
		}
	}
	~FAcDecalOverlayTestSection()
	{
		if (Header)
		{
			UnmapViewOfFile(Header);
		}
		if (Mapping)
		{
			CloseHandle(Mapping);
		}
	}

	bool IsValid() const { return Header != nullptr; }

	// Attach as this process (alive) or as a process ID nothing runs under (dead).
	void Attach(bool bAlive)
	{
		FILETIME Created{}, Exited{}, Kernel{}, User{};
		GetProcessTimes(GetCurrentProcess(), &Created, &Exited, &Kernel, &User);
		Header->Producer.ProcessId = bAlive ? FPlatformProcess::GetCurrentProcessId() : 0xFFFFFFF0u;
		Header->Producer.ProcessCreationTime = (static_cast<uint64>(Created.dwHighDateTime) << 32) | Created.dwLowDateTime;
		Header->Producer.InputWindow = 0x1234;
		++Header->Producer.Generation;
	}

	// Fills Rect with Color and publishes it as the frame's dirty rectangle.
	void Publish(uint32 Width, uint32 Height, const FIntRect& Rect, uint32 Color)
	{
		++Header->Frame.Sequence;
		for (int32 Row = Rect.Min.Y; Row < Rect.Max.Y; ++Row)
		{
			for (int32 Column = Rect.Min.X; Column < Rect.Max.X; ++Column)
			{
				FMemory::Memcpy(Pixels + (static_cast<int64>(Row) * Width + Column) * 4, &Color, 4);
			}
		}
		AcDecal::FOverlayFrame& Frame = Header->Frame;
		Frame.Generation = Header->Producer.Generation;
		Frame.Width = Width;
		Frame.Height = Height;
		Frame.Pitch = Width * 4;
		Frame.Format = AcDecal::OverlayFormatA8R8G8B8;
		Frame.Flags = AcDecal::OverlayFramePresent | AcDecal::OverlayFramePremultiplied;
		Frame.DirtyLeft = Rect.Min.X;
		Frame.DirtyTop = Rect.Min.Y;
		Frame.DirtyRight = Rect.Max.X;
		Frame.DirtyBottom = Rect.Max.Y;
		++Header->Frame.Sequence;
	}

	AcDecal::FOverlayHeader* Header = nullptr;
	uint8* Pixels = nullptr;

private:
	HANDLE Mapping = nullptr;
};

static uint32 OverlayTestPixel(const FAcOverlayFrame& Frame, int32 X, int32 Y)
{
	uint32 Value = 0;
	FMemory::Memcpy(&Value, Frame.Pixels.GetData() + static_cast<int64>(Y) * Frame.Pitch + X * 4, 4);
	return Value;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDecalOverlayReaderTest,
	"Mattekar.NativeCore.DecalOverlay.Reader",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDecalOverlayReaderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Endpoint = FString(TEXT("test.")) + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Name = FString(AcDecal::OverlayPrefix) + Endpoint;
	FAcDecalOverlayTestSection Section(Name);
	if (!TestTrue(TEXT("section created"), Section.IsValid()))
	{
		return false;
	}
	FAcDecalOverlayReader::PrimeRequestedSize(Endpoint, 3840, 2160);
	TestEqual(TEXT("the startup width is available before the compositor opens"), Section.Header->Control.RequestedWidth, 3840u);
	TestEqual(TEXT("the startup height is available before the compositor opens"), Section.Header->Control.RequestedHeight, 2160u);

	FAcDecalOverlayReader Reader;
	if (!TestTrue(TEXT("reader maps the section"), Reader.OpenSection(Name)))
	{
		return false;
	}
	FAcOverlayFrame Frame;
	FIntRect Dirty;

	Reader.SetRequestedSize(5000, 300);
	TestEqual(TEXT("an oversized width is clamped"), Section.Header->Control.RequestedWidth, AcDecal::OverlayMaxWidth);
	TestEqual(TEXT("the height keeps the aspect"), Section.Header->Control.RequestedHeight, 230u);
	Reader.SetRequestedSize(2560, 1440);
	TestEqual(TEXT("a size within the limit passes"), Section.Header->Control.RequestedHeight, 1440u);
	TestTrue(TEXT("nothing before a producer"), Reader.Read(Frame, Dirty) == EAcDecalOverlayRead::Unchanged);

	Section.Attach(true);
	Section.Publish(64, 32, FIntRect(0, 0, 64, 32), 0x80400000u);
	TestTrue(TEXT("first frame"), Reader.Read(Frame, Dirty) == EAcDecalOverlayRead::Updated);
	TestTrue(TEXT("the first read copies the whole frame"), Dirty == FIntRect(0, 0, 64, 32));
	TestEqual(TEXT("frame width"), Frame.Width, 64u);
	TestEqual(TEXT("premultiplied flags carry over"), Frame.Flags, static_cast<uint32>(AC_OVERLAY_PRESENT | AC_OVERLAY_PREMULTIPLIED));
	TestEqual(TEXT("first frame pixel"), OverlayTestPixel(Frame, 10, 10), 0x80400000u);
	TestEqual(TEXT("live producer's input window"), Reader.GetInputWindow(), static_cast<uint64>(0x1234));
	TestTrue(TEXT("an unchanged sequence is not read again"), Reader.Read(Frame, Dirty) == EAcDecalOverlayRead::Unchanged);

	TArray<AcDecal::FPostedKey> Keys;
	bool bReset = false;
	Reader.ReadKeys(Keys, bReset);
	TestTrue(TEXT("a new producer releases the previous input source"), bReset);
	auto PostKey = [&Section](uint32 Message, uint32 Key)
	{
		AcDecal::FPostedKeyboard& Keyboard = Section.Header->Keyboard;
		++Keyboard.Sequence;
		Keyboard.Keys[Keyboard.Published++ % AcDecal::PostedKeyCapacity] = {Message, Key, 1};
		++Keyboard.Sequence;
	};
	PostKey(0x100, 0x25);
	PostKey(0x101, 0x25);
	Reader.ReadKeys(Keys, bReset);
	TestFalse(TEXT("unchanged generation retains input source"), bReset);
	if (TestEqual(TEXT("short press/release survive without a pixel update"), Keys.Num(), 2))
	{
		TestEqual(TEXT("press precedes release"), Keys[0].Message, 0x100u);
		TestEqual(TEXT("release follows press"), Keys[1].Message, 0x101u);
	}
	Reader.ReadKeys(Keys, bReset);
	TestTrue(TEXT("input is consumed only once"), Keys.IsEmpty());
	++Section.Header->Keyboard.Sequence;
	Reader.ReadKeys(Keys, bReset);
	TestTrue(TEXT("a key publication in progress is skipped"), Keys.IsEmpty() && !bReset);
	++Section.Header->Keyboard.Sequence;
	for (uint32 Index = 0; Index <= AcDecal::PostedKeyCapacity; ++Index)
	{
		PostKey(0x100, 0x26);
	}
	Reader.ReadKeys(Keys, bReset);
	TestTrue(TEXT("overflow releases rather than replaying a missing key-up"), Keys.IsEmpty() && bReset);

	Section.Publish(64, 32, FIntRect(4, 5, 8, 9), 0xFF00FF00u);
	TestTrue(TEXT("next frame"), Reader.Read(Frame, Dirty) == EAcDecalOverlayRead::Updated);
	TestTrue(TEXT("the next read copies only the dirty rectangle"), Dirty == FIntRect(4, 5, 8, 9));
	TestEqual(TEXT("dirty pixel"), OverlayTestPixel(Frame, 5, 6), 0xFF00FF00u);
	TestEqual(TEXT("pixel outside the dirty rectangle"), OverlayTestPixel(Frame, 20, 20), 0x80400000u);

	// Two publications between reads: the first one's change would be lost from a dirty copy.
	Section.Publish(64, 32, FIntRect(30, 2, 31, 3), 0xFF0000FFu);
	Section.Publish(64, 32, FIntRect(40, 2, 41, 3), 0xFF0000FFu);
	TestTrue(TEXT("skipped publication"), Reader.Read(Frame, Dirty) == EAcDecalOverlayRead::Updated);
	TestTrue(TEXT("a skipped publication copies the whole frame"), Dirty == FIntRect(0, 0, 64, 32));
	TestEqual(TEXT("the skipped change arrives"), OverlayTestPixel(Frame, 30, 2), 0xFF0000FFu);

	++Section.Header->Frame.Sequence; // the sidecar is mid-write
	TestTrue(TEXT("a frame being written is not read"), Reader.Read(Frame, Dirty) == EAcDecalOverlayRead::Unchanged);
	++Section.Header->Frame.Sequence;

	Section.Header->Producer.ProcessId = 0xFFFFFFF0u; // the sidecar exited without withdrawing
	FPlatformProcess::Sleep(0.3f);                   // past the liveness cache
	TestTrue(TEXT("a dead producer's frame is withdrawn"), Reader.Read(Frame, Dirty) == EAcDecalOverlayRead::Withdrawn);
	TestEqual(TEXT("withdrawn frame has no size"), Frame.Width, 0u);
	TestEqual(TEXT("a dead producer has no input window"), Reader.GetInputWindow(), static_cast<uint64>(0));
	Reader.ReadKeys(Keys, bReset);
	TestTrue(TEXT("a dead producer releases input"), Keys.IsEmpty() && bReset);

	Section.Attach(true); // a restarted sidecar, new generation
	Section.Header->Keyboard.Published = 0;
	PostKey(0x100, 0x27);
	Reader.ReadKeys(Keys, bReset);
	TestTrue(TEXT("a restarted host resets and delivers its first key"), bReset && Keys.Num() == 1 && Keys[0].VirtualKey == 0x27);
	TestTrue(TEXT("no frame from the new producer yet"), Reader.Read(Frame, Dirty) != EAcDecalOverlayRead::Updated);
	Section.Publish(64, 32, FIntRect(1, 1, 2, 2), 0xFFFFFFFFu);
	TestTrue(TEXT("the restarted producer's frame"), Reader.Read(Frame, Dirty) == EAcDecalOverlayRead::Updated);
	TestTrue(TEXT("a new generation copies the whole frame"), Dirty == FIntRect(0, 0, 64, 32));

	Reader.SetRequestedSize(4096u, 2304u);
	AcDecal::FOverlayUiElements Elements;
	Elements.Visible = 1;
	Elements.Rectangles[0] = {64, 2048, 1024, 2304};
	Reader.PublishUiGeometry(Elements, FIntPoint(4096, 2304));
	const AcDecal::FOverlayUiGeometry& Geometry = Section.Header->UiGeometry;
	const AcDecal::FOverlayUiRect& Chat = Geometry.Elements.Rectangles[0];
	TestTrue(TEXT("geometry uses the capped sidecar viewport"),
		Geometry.Elements.Visible == 1 && Chat.Left == 60 && Chat.Top == 1920 && Chat.Right == 960 && Chat.Bottom == 2160);
	const uint32 Published = Geometry.Sequence;
	Reader.PublishUiGeometry(Elements, FIntPoint(4096, 2304));
	TestEqual(TEXT("unchanged geometry does not republish"), Geometry.Sequence, Published);

	Elements = {};
	Elements.LayoutReady = 1;
	Reader.PublishUiGeometry(Elements, FIntPoint(4096, 2304));
	TestTrue(TEXT("the layout is ready even if every panel is hidden"),
		Geometry.Elements.LayoutReady && !Geometry.Elements.Visible && Geometry.Sequence != Published);

	AcDecal::FOverlayUiEdits& LayoutEdits = Section.Header->UiEdits;
	const uint32 Producer = Section.Header->Producer.Generation;
	const uint32 FloatingChat = 0x10000505u;
	LayoutEdits.Entries[0] = {Producer - 1, FloatingChat, AcDecal::EOverlayUiEdit::Move, 900, 900, 1024, 768};
	LayoutEdits.Entries[1] = {Producer, FloatingChat, AcDecal::EOverlayUiEdit::Resize, 250, 104, 1024, 768};
	LayoutEdits.Entries[2] = {Producer, FloatingChat, AcDecal::EOverlayUiEdit::Move, 40, 80, 1024, 768};
	LayoutEdits.Published = 3;
	TArray<AcDecal::FOverlayUiEdit> Edits;
	Reader.ReadUiEdits(Edits);
	if (TestEqual(TEXT("stale producer's edits are skipped"), Edits.Num(), 2))
	{
		TestTrue(TEXT("resize precedes move"), Edits[0].Kind == AcDecal::EOverlayUiEdit::Resize &&
			Edits[1].Kind == AcDecal::EOverlayUiEdit::Move);
		TestEqual(TEXT("move carries the producer's coordinates"), Edits[1].Horizontal, 40);
	}
	TestEqual(TEXT("all published entries were consumed"), LayoutEdits.Consumed, 3u);
	Reader.ReadUiEdits(Edits);
	TestTrue(TEXT("layout edits are consumed once"), Edits.IsEmpty());

	Reader.Close();
	TestEqual(TEXT("closing releases the size request"), Section.Header->Control.RequestedWidth, 0u);
	TestEqual(TEXT("closing withdraws the window rectangles"), Geometry.Elements.Visible, 0u);
	TestEqual(TEXT("closing withdraws layout readiness"), Geometry.Elements.LayoutReady, 0u);
	return true;
}

#endif
