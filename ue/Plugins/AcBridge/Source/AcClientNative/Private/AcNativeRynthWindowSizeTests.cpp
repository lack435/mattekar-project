#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcRynthLink.h"
#include "AcNativeRynthLink.h"
#include "AcNativeRynthTestHost.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "SocketSubsystem.h"

#include <atomic>
#include <vector>

namespace
{
struct FRynthSizeTestBytes
{
	FRynthSizeTestBytes& U8(uint8 Value) { Bytes.push_back(Value); return *this; }
	FRynthSizeTestBytes& U16(uint16 Value) { Bytes.push_back(Value & 0xFF); Bytes.push_back(Value >> 8); return *this; }
	FRynthSizeTestBytes& U32(uint32 Value)
	{
		for (int Shift = 0; Shift < 32; Shift += 8) { Bytes.push_back(static_cast<uint8>(Value >> Shift)); }
		return *this;
	}
	FRynthSizeTestBytes& U64(uint64 Value)
	{
		for (int Shift = 0; Shift < 64; Shift += 8) { Bytes.push_back(static_cast<uint8>(Value >> Shift)); }
		return *this;
	}
	FRynthSizeTestBytes& F32(float Value)
	{
		uint32 Bits = 0;
		FMemory::Memcpy(&Bits, &Value, sizeof(Bits));
		return U32(Bits);
	}
	std::vector<uint8_t> Bytes;
};

static std::vector<uint8_t> MakeWindowSizeUiFrame(uint32 Sequence, uint8 Flags)
{
	FRynthSizeTestBytes Body;
	Body.U32(Sequence).U8(Flags).U32(1).U32(4).U32(6).U32(1);
	const float Corners[4][2] = {{10.0f, 20.0f}, {110.0f, 20.0f}, {110.0f, 70.0f}, {10.0f, 70.0f}};
	for (const auto& Corner : Corners)
	{
		Body.F32(Corner[0]).F32(Corner[1]).F32(0.5f).F32(0.25f).U8(255).U8(128).U8(0).U8(200);
	}
	const uint16 Indices[] = {0, 1, 2, 0, 2, 3};
	for (const uint16 Index : Indices) { Body.U16(Index); }
	Body.F32(0.0f).F32(0.0f).F32(640.0f).F32(480.0f).U64(RynthFrames::Ui::FontAtlas).U32(0).U32(0).U32(6);
	return Body.Bytes;
}

static std::vector<uint8_t> MakeFontAtlasBody(uint16 Width, uint16 Height)
{
	FRynthSizeTestBytes Body;
	Body.U64(RynthFrames::Ui::FontAtlas).U8(1).U16(Width).U16(Height);
	Body.Bytes.resize(Body.Bytes.size() + static_cast<size_t>(Width) * Height * 4);
	return Body.Bytes;
}

static bool ConnectAndShowView(FFakeRynth& Rynth, FAcNativeRynthLink& Link, double Now,
	const FAcNativeRynthUiView& View, FAcRynthLinkRequests& Requests, float (&OutView)[3])
{
	RynthFrames::FFrame Frame;
	if (!Rynth.Accept(Link, Now, Requests) || Rynth.ReadType(Link, Now, Requests, Frame) != RynthFrames::Hello)
	{
		return false;
	}
	Rynth.SendText(RynthFrames::HelloAck, TEXT("{\"protocol\":1,\"commandPrefixes\":[],\"features\":[]}"));
	const double Deadline = FPlatformTime::Seconds() + 3.0;
	while (!Link.IsReady() && FPlatformTime::Seconds() < Deadline)
	{
		Link.Pump(Now, Requests);
		FPlatformProcess::Sleep(0.005f);
	}
	if (!Link.IsReady()) { return false; }
	Link.SendUiView(View);
	if (Rynth.ReadType(Link, Now, Requests, Frame) != RynthFrames::UiView || Frame.Body.size() != 13)
	{
		return false;
	}
	FMemory::Memcpy(OutView, Frame.Body.data(), sizeof(OutView));
	return true;
}

static bool DropAndNotice(FFakeRynth& Rynth, FAcNativeRynthLink& Link, double Now, FAcRynthLinkRequests& Requests)
{
	Rynth.Drop();
	const double Deadline = FPlatformTime::Seconds() + 3.0;
	while (Link.IsConnected() && FPlatformTime::Seconds() < Deadline)
	{
		Link.Pump(Now, Requests);
		FPlatformProcess::Sleep(0.005f);
	}
	return !Link.IsConnected();
}

class FFontAtlasLogCounter final : public FOutputDevice
{
public:
	bool CanBeUsedOnAnyThread() const override { return true; }
	bool CanBeUsedOnMultipleThreads() const override { return true; }
	void Serialize(const TCHAR* Message, ELogVerbosity::Type, const FName&) override
	{
		if (Message && FCString::Strstr(Message, TEXT("RynthLink: Rynth's fonts are ")) != nullptr)
		{
			++Count;
		}
	}
	std::atomic<int32> Count{0};
};
}

using FAcNativeRynthWindowSizeAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeRynthWindowSizeAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeRynthWindowSizeAccessTag>
{
	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000, TEXT("fixture"), Password, FString());
		Worker->PlayerId = 0x50001234;
		Worker->GameplayCommands.Open();
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		return Worker;
	}

	static FAcNativeRynthLink& AttachRynth(FAcNativeSessionWorker& Worker, ISocketSubsystem& Sockets, const FString& DiscoveryPath)
	{
		Worker.RynthLink = MakeUnique<FAcNativeRynthLink>(Sockets, FAcRynthLinkHello{}, DiscoveryPath);
		return *Worker.RynthLink;
	}

	static void Select(FAcNativeSessionWorker& Worker, uint32 ObjectId)
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		Worker.SelectedObjectId = ObjectId;
	}

	static void PumpRynth(FAcNativeSessionWorker& Worker, double Now) { Worker.PumpRynthLink(Now); }
};

// #10611: connection scale stays within [0.5, 4.0] and atlas limits; mid-connection size changes magnify at once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthWindowSizeTest,
	"Mattekar.NativeCore.RynthLink.WindowSize", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRynthWindowSizeTest::RunTest(const FString&)
{
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FAcRynthLinkRequests Requests;
	RynthFrames::FFrame Frame;
	double Now = 200.0;

	// 1. Small window at 50% (720p curve 0.666 * 0.50 = 0.333): sent scale clamps up to 0.5, then raising to 200%
	//    holds the connection scale and magnifies frames, pointers and logical area consistently.
	{
		FFakeRynth Rynth(Sockets);
		FAcNativeRynthLink Link(Sockets, FAcRynthLinkHello{}, Rynth.DiscoveryPath);
		FAcNativeRynthUiView View{1280.0f, 720.0f, 0.333f, true};
		float Sent[3] = {};
		if (!TestTrue(TEXT("low-scale connection"), Rynth.IsListening() && ConnectAndShowView(Rynth, Link, Now, View, Requests, Sent)))
		{
			return false;
		}
		const float SmallMag = 0.333f / FAcNativeRynthLink::SmallestRynthUiScale;
		TestEqual(TEXT("scale clamps up to 0.5"), Sent[2], FAcNativeRynthLink::SmallestRynthUiScale, 0.001f);
		TestEqual(TEXT("area width expands"), Sent[0], 1280.0f / SmallMag, 0.1f);
		TestEqual(TEXT("area height expands"), Sent[1], 720.0f / SmallMag, 0.1f);

		View.Scale = 0.666f * 2.0f;
		Link.SendUiView(View);
		if (!TestTrue(TEXT("resized view arrives"), Rynth.ReadType(Link, Now, Requests, Frame) == RynthFrames::UiView && Frame.Body.size() == 13))
		{
			return false;
		}
		FMemory::Memcpy(Sent, Frame.Body.data(), sizeof(Sent));
		const float BigMag = View.Scale / FAcNativeRynthLink::SmallestRynthUiScale;
		TestEqual(TEXT("connection scale holds"), Sent[2], FAcNativeRynthLink::SmallestRynthUiScale, 0.001f);
		TestEqual(TEXT("small window area W"), Sent[0], 1280.0f / BigMag, 0.1f);
		TestEqual(TEXT("small window area H"), Sent[1], 720.0f / BigMag, 0.1f);

		Requests = {};
		TestTrue(TEXT("panel frame sent"), Rynth.SendLarge(Link, Now, Requests, RynthFrames::UiFrame, MakeWindowSizeUiFrame(5, 0)));
		const double Deadline = FPlatformTime::Seconds() + 3.0;
		while (!Requests.UiFrame && FPlatformTime::Seconds() < Deadline) { Link.Pump(Now, Requests); FPlatformProcess::Sleep(0.005f); }
		if (TestTrue(TEXT("panel frame received"), Requests.UiFrame.IsValid()))
		{
			const RynthFrames::FUiDrawList& List = Requests.UiFrame->Lists[0];
			TestEqual(TEXT("vertex X magnified"), List.Vertices[2].X, 110.0f * BigMag, 0.05f);
			TestEqual(TEXT("vertex Y magnified"), List.Vertices[2].Y, 70.0f * BigMag, 0.05f);
			TestEqual(TEXT("clip X1 magnified"), List.Commands[0].ClipX1, 640.0f * BigMag, 0.05f);
		}
		std::vector<uint8_t> Events;
		RynthFrames::AppendUiMousePosition(Events, 110.0f * BigMag, 70.0f * BigMag);
		Link.SendUiInput(Events);
		float Pointer[2] = {};
		if (TestTrue(TEXT("pointer input sent"), Rynth.ReadType(Link, Now, Requests, Frame) == RynthFrames::UiInput && Frame.Body.size() == 9))
		{
			FMemory::Memcpy(Pointer, Frame.Body.data() + 1, sizeof(Pointer));
			TestEqual(TEXT("pointer X maps back"), Pointer[0], 110.0f, 0.05f);
			TestEqual(TEXT("pointer Y maps back"), Pointer[1], 70.0f, 0.05f);
		}
	}

	// 2. High-scale cap: SetLargestUiScale and sent connection scale stay within LargestRynthUiScale (4.0).
	{
		FFakeRynth Rynth(Sockets);
		FAcNativeRynthLink Link(Sockets, FAcRynthLinkHello{}, Rynth.DiscoveryPath);
		Link.SetLargestUiScale(10.0f);
		TestEqual(TEXT("SetLargestUiScale clamps to 4.0"), Link.GetLargestUiScale(), FAcNativeRynthLink::LargestRynthUiScale, 0.001f);
		const FAcNativeRynthUiView View{3840.0f, 2160.0f, 6.0f, true};
		float Sent[3] = {};
		if (!TestTrue(TEXT("high-scale connection"), Rynth.IsListening() && ConnectAndShowView(Rynth, Link, Now, View, Requests, Sent)))
		{
			return false;
		}
		const float HighMag = 6.0f / FAcNativeRynthLink::LargestRynthUiScale;
		TestEqual(TEXT("scale clamps to 4.0"), Sent[2], FAcNativeRynthLink::LargestRynthUiScale, 0.001f);
		TestEqual(TEXT("4K area W"), Sent[0], 3840.0f / HighMag, 0.1f);
		TestEqual(TEXT("4K area H"), Sent[1], 2160.0f / HighMag, 0.1f);
	}

	// 3. Session worker resends CAMERA with updated area when UiView scale changes while the camera stands still.
	{
		using Access = FAcNativeRynthWindowSizeAccess;
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
		FFakeRynth Rynth(Sockets);
		FAcNativeRynthLink& Link = Access::AttachRynth(*Worker, Sockets, Rynth.DiscoveryPath);
		if (!TestTrue(TEXT("session connects"), Rynth.IsListening() && Rynth.Accept(Link, Now, Requests))) { return false; }
		Rynth.SendText(RynthFrames::HelloAck, TEXT("{\"protocol\":1,\"commandPrefixes\":[],\"features\":[]}"));
		FAcNativeRynthUiView View{1920.0f, 1080.0f, 1.0f, true};
		Worker->SetRynthUiView(View);
		FAcNativeRynthCamera Camera{0xA9B40000, {}, 1920.0f, 1080.0f};
		Worker->SetRynthCamera(Camera);
		const double Deadline = FPlatformTime::Seconds() + 3.0;
		while (!Worker->IsRynthUiReady() && FPlatformTime::Seconds() < Deadline) { Access::PumpRynth(*Worker, Now); FPlatformProcess::Sleep(0.005f); }
		Access::PumpRynth(*Worker, Now);
		View.Scale = 2.0f;
		Worker->SetRynthUiView(View);
		Access::PumpRynth(*Worker, Now);
		Access::Select(*Worker, 0x80000022u);
		Access::PumpRynth(*Worker, Now);
		float LastCamera[2] = {};
		int32 CameraCount = 0;
		while (Rynth.Read(Link, Now, Requests, Frame))
		{
			if (Frame.Type == RynthFrames::Camera && Frame.Body.size() == 76) { FMemory::Memcpy(LastCamera, Frame.Body.data() + 68, sizeof(LastCamera)); ++CameraCount; }
			if (Frame.Type == RynthFrames::Selection && Frame.Body == RynthTestWords({0x80000022u})) { break; }
		}
		TestTrue(TEXT("camera resent on scale change"), CameraCount >= 2);
		TestEqual(TEXT("resent camera W"), LastCamera[0], 960.0f, 0.1f);
		TestEqual(TEXT("resent camera H"), LastCamera[1], 540.0f, 0.1f);
	}
	return true;
}

// #10611: a multi-frame drag (press, moves over several frames, release) at 200% magnification maps every
// pointer event to Rynth's space across the loopback link while keeping button transitions intact.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthDragAt200PercentTest,
	"Mattekar.NativeCore.RynthLink.DragAt200Percent", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRynthDragAt200PercentTest::RunTest(const FString&)
{
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FFakeRynth Rynth(Sockets);
	FAcNativeRynthLink Link(Sockets, FAcRynthLinkHello{}, Rynth.DiscoveryPath);
	FAcRynthLinkRequests Requests;
	RynthFrames::FFrame Frame;
	double Now = 250.0;

	FAcNativeRynthUiView View{1920.0f, 1080.0f, 1.0f, true};
	float Sent[3] = {};
	if (!TestTrue(TEXT("drag test connects"), Rynth.IsListening() && ConnectAndShowView(Rynth, Link, Now, View, Requests, Sent)))
	{
		return false;
	}
	// Raise Rynth Window Size to 200% mid-connection -> UiMagnification == 2.0.
	View.Scale = 2.0f;
	Link.SendUiView(View);
	if (!TestTrue(TEXT("200% view sent"), Rynth.ReadType(Link, Now, Requests, Frame) == RynthFrames::UiView && Frame.Body.size() == 13))
	{
		return false;
	}

	// Frame 1: press at (260, 180) -> Rynth receives (130, 90) + left button down.
	{
		std::vector<uint8_t> Events;
		RynthFrames::AppendUiMousePosition(Events, 260.0f, 180.0f);
		RynthFrames::AppendUiMouseButton(Events, 0, true);
		Link.SendUiInput(Events);
		if (!TestTrue(TEXT("press frame arrives"), Rynth.ReadType(Link, Now, Requests, Frame) == RynthFrames::UiInput && Frame.Body.size() == 12))
		{
			return false;
		}
		float Pos[2] = {};
		FMemory::Memcpy(Pos, Frame.Body.data() + 1, sizeof(Pos));
		TestEqual(TEXT("press X halved"), Pos[0], 130.0f, 0.01f);
		TestEqual(TEXT("press Y halved"), Pos[1], 90.0f, 0.01f);
		TestEqual(TEXT("press button kind"), Frame.Body[9], RynthFrames::Ui::MouseButton);
		TestEqual(TEXT("press button down"), Frame.Body[11], static_cast<uint8_t>(1));
	}

	// Frames 2-4: move across three frames, interleaved with Rynth redraws.
	const float DragPath[3][2] = {{340.0f, 220.0f}, {500.0f, 320.0f}, {760.0f, 500.0f}};
	for (uint32 Step = 0; Step < 3; ++Step)
	{
		std::vector<uint8_t> Events;
		RynthFrames::AppendUiMousePosition(Events, DragPath[Step][0], DragPath[Step][1]);
		Link.SendUiInput(Events);
		if (!TestTrue(TEXT("move frame arrives"), Rynth.ReadType(Link, Now, Requests, Frame) == RynthFrames::UiInput && Frame.Body.size() == 9))
		{
			return false;
		}
		float Pos[2] = {};
		FMemory::Memcpy(Pos, Frame.Body.data() + 1, sizeof(Pos));
		TestEqual(FString::Printf(TEXT("drag move %u X halved"), Step + 1), Pos[0], DragPath[Step][0] * 0.5f, 0.01f);
		TestEqual(FString::Printf(TEXT("drag move %u Y halved"), Step + 1), Pos[1], DragPath[Step][1] * 0.5f, 0.01f);

		Requests = {};
		TestTrue(TEXT("redraw sent during drag"), Rynth.SendLarge(Link, Now, Requests, RynthFrames::UiFrame, MakeWindowSizeUiFrame(10 + Step, 0)));
		const double Deadline = FPlatformTime::Seconds() + 3.0;
		while (!Requests.UiFrame && FPlatformTime::Seconds() < Deadline) { Link.Pump(Now, Requests); FPlatformProcess::Sleep(0.005f); }
		if (TestTrue(TEXT("redraw received magnified"), Requests.UiFrame.IsValid()))
		{
			TestEqual(TEXT("redraw vertex X magnified 2x"), Requests.UiFrame->Lists[0].Vertices[2].X, 220.0f, 0.05f);
		}
	}

	// Frame 5: release at (800, 520) -> Rynth receives (400, 260) + left button up.
	{
		std::vector<uint8_t> Events;
		RynthFrames::AppendUiMousePosition(Events, 800.0f, 520.0f);
		RynthFrames::AppendUiMouseButton(Events, 0, false);
		Link.SendUiInput(Events);
		if (!TestTrue(TEXT("release frame arrives"), Rynth.ReadType(Link, Now, Requests, Frame) == RynthFrames::UiInput && Frame.Body.size() == 12))
		{
			return false;
		}
		float Pos[2] = {};
		FMemory::Memcpy(Pos, Frame.Body.data() + 1, sizeof(Pos));
		TestEqual(TEXT("release X halved"), Pos[0], 400.0f, 0.01f);
		TestEqual(TEXT("release Y halved"), Pos[1], 260.0f, 0.01f);
		TestEqual(TEXT("release button kind"), Frame.Body[9], RynthFrames::Ui::MouseButton);
		TestEqual(TEXT("release button up"), Frame.Body[11], static_cast<uint8_t>(0));
	}
	return true;
}

// #10611: repeated same-size font atlas uploads do not repeat the measurement log line; a changed size or new
// connection at a different scale logs once again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthFontAtlasLogDedupTest,
	"Mattekar.NativeCore.RynthLink.FontAtlasLogDedup", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRynthFontAtlasLogDedupTest::RunTest(const FString&)
{
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FFakeRynth Rynth(Sockets);
	FAcNativeRynthLink Link(Sockets, FAcRynthLinkHello{}, Rynth.DiscoveryPath);
	FAcRynthLinkRequests Requests;
	double Now = 300.0;

	FFontAtlasLogCounter LogCounter;
	GLog->AddOutputDevice(&LogCounter);
	ON_SCOPE_EXIT { GLog->RemoveOutputDevice(&LogCounter); };

	const auto SendAtlasAndWait = [&](uint16 Width, uint16 Height, uint32 Seq)
	{
		Requests = {};
		if (!Rynth.SendLarge(Link, Now, Requests, RynthFrames::UiTexture, MakeFontAtlasBody(Width, Height))
			|| !Rynth.SendLarge(Link, Now, Requests, RynthFrames::UiFrame, MakeWindowSizeUiFrame(Seq, 0)))
		{
			return false;
		}
		const double Deadline = FPlatformTime::Seconds() + 3.0;
		while (!Requests.UiFrame && FPlatformTime::Seconds() < Deadline) { Link.Pump(Now, Requests); FPlatformProcess::Sleep(0.005f); }
		return Requests.UiFrame.IsValid();
	};

	FAcNativeRynthUiView View{1920.0f, 1080.0f, 1.0f, true};
	float Sent[3] = {};
	if (!TestTrue(TEXT("font log test connects"), Rynth.IsListening() && ConnectAndShowView(Rynth, Link, Now, View, Requests, Sent)))
	{
		return false;
	}

	TestTrue(TEXT("first atlas received"), SendAtlasAndWait(1024, 256, 1));
	TestEqual(TEXT("first atlas logs once"), LogCounter.Count.load(), 1);
	TestTrue(TEXT("second identical atlas received"), SendAtlasAndWait(1024, 256, 2));
	TestTrue(TEXT("third identical atlas received"), SendAtlasAndWait(1024, 256, 3));
	TestEqual(TEXT("repeated identical atlases do not log again"), LogCounter.Count.load(), 1);

	const float BeforeResizeCap = Link.GetLargestUiScale();
	TestTrue(TEXT("larger atlas received"), SendAtlasAndWait(2048, 512, 4));
	TestEqual(TEXT("resized atlas logs once more"), LogCounter.Count.load(), 2);
	TestTrue(TEXT("larger atlas lowers scale cap"), Link.GetLargestUiScale() < BeforeResizeCap);

	TestTrue(TEXT("drop noticed"), DropAndNotice(Rynth, Link, Now, Requests));
	Now += 60.0;
	View.Scale = 1.5f;
	if (!TestTrue(TEXT("reconnects at new scale"), ConnectAndShowView(Rynth, Link, Now, View, Requests, Sent)))
	{
		return false;
	}
	TestTrue(TEXT("atlas after reconnect received"), SendAtlasAndWait(2048, 512, 5));
	TestEqual(TEXT("new connection logs again"), LogCounter.Count.load(), 3);
	return true;
}

#endif
