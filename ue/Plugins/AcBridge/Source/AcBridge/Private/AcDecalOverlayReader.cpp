#include "AcDecalOverlayReader.h"

#include "AcBridgeReaderTypes.h"
#include "HAL/PlatformTime.h"
#include "ac_bridge_protocol.h"
#include "ac_decal_overlay.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

static_assert(AcDecal::OverlayFramePresent == AC_OVERLAY_PRESENT, "the composite reads one flag set");
static_assert(AcDecal::OverlayFramePremultiplied == AC_OVERLAY_PREMULTIPLIED, "the composite reads one flag set");

// A dead sidecar is found within this many seconds; checking costs a process handle.
static constexpr double LivenessCheckSeconds = 0.25;

FAcDecalOverlayReader::~FAcDecalOverlayReader()
{
	Close();
}

bool FAcDecalOverlayReader::Open(const FString& InEndpoint)
{
	if (!OpenSection(FString(AcDecal::OverlayPrefix) + InEndpoint))
	{
		return false;
	}
	Endpoint = InEndpoint;
	return true;
}

bool FAcDecalOverlayReader::OpenSection(const FString& SectionName)
{
	Close();
#if PLATFORM_WINDOWS
	HANDLE NewMapping = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, false, *SectionName);
	if (!NewMapping)
	{
		return false;
	}
	void* View = MapViewOfFile(NewMapping, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0,
		static_cast<SIZE_T>(AcDecal::OverlaySectionBytes));
	if (!View)
	{
		CloseHandle(NewMapping);
		return false;
	}
	Mapping = NewMapping;
	Header = static_cast<AcDecal::FOverlayHeader*>(View);
	Pixels = reinterpret_cast<const uint8*>(Header + 1);
	if (Header->Control.Version != AcDecal::OverlayVersion)
	{
		Close();
		return false;
	}
	return true;
#else
	return false;
#endif
}

void FAcDecalOverlayReader::Close()
{
#if PLATFORM_WINDOWS
	if (Header)
	{
		PublishUiGeometry({}, FIntPoint::ZeroValue);
		Header->Control.RequestedWidth = 0;
		Header->Control.RequestedHeight = 0;
		FPlatformMisc::MemoryBarrier();
		static_cast<volatile uint32&>(Header->UiEdits.Consumed) =
			static_cast<const volatile uint32&>(Header->UiEdits.Published);
		UnmapViewOfFile(Header);
	}
	if (Mapping)
	{
		CloseHandle(Mapping);
	}
#endif
	Header = nullptr;
	Pixels = nullptr;
	Mapping = nullptr;
	Endpoint.Reset();
	LastSequence = 0;
	LastGeneration = 0;
	KeyGeneration = 0;
	KeyCursor = 0;
	CheckedProcessId = 0;
	CheckedCreationTime = 0;
	NextLivenessCheck = 0.0;
	bProducerAlive = false;
	bPresent = false;
}

static void SetOverlayRequestedSize(AcDecal::FOverlayControl& Control, uint32 Width, uint32 Height)
{
	// One scale for both sides: the composite scales the frame to fit, so a squeezed aspect
	// would misplace Decal's windows against the scene.
	if (Width && Height)
	{
		const double Scale = FMath::Min3(1.0, static_cast<double>(AcDecal::OverlayMaxWidth) / Width,
			static_cast<double>(AcDecal::OverlayMaxHeight) / Height);
		Width = FMath::Clamp(static_cast<uint32>(Width * Scale + 0.5), 1u, AcDecal::OverlayMaxWidth);
		Height = FMath::Clamp(static_cast<uint32>(Height * Scale + 0.5), 1u, AcDecal::OverlayMaxHeight);
	}
	Control.RequestedWidth = Width;
	Control.RequestedHeight = Height;
}

void FAcDecalOverlayReader::PrimeRequestedSize(const FString& Endpoint, uint32 Width, uint32 Height)
{
#if PLATFORM_WINDOWS
	const FString Name = FString(AcDecal::OverlayPrefix) + Endpoint;
	if (HANDLE Section = OpenFileMappingW(FILE_MAP_WRITE, false, *Name))
	{
		if (void* View = MapViewOfFile(Section, FILE_MAP_WRITE, 0, 0, sizeof(AcDecal::FOverlayHeader)))
		{
			AcDecal::FOverlayControl& Control = static_cast<AcDecal::FOverlayHeader*>(View)->Control;
			if (Control.Version == AcDecal::OverlayVersion)
			{
				SetOverlayRequestedSize(Control, Width, Height);
			}
			UnmapViewOfFile(View);
		}
		CloseHandle(Section);
	}
#endif
}

void FAcDecalOverlayReader::SetRequestedSize(uint32 Width, uint32 Height)
{
	if (Header)
	{
		SetOverlayRequestedSize(Header->Control, Width, Height);
	}
}

void FAcDecalOverlayReader::PublishUiGeometry(AcDecal::FOverlayUiElements Elements, FIntPoint ViewportSize)
{
	if (!Header)
	{
		return;
	}
	if (ViewportSize.X <= 0 || ViewportSize.Y <= 0 ||
		!Header->Control.RequestedWidth || !Header->Control.RequestedHeight)
	{
		Elements = {};
	}
	else if (Elements.Visible)
	{
		const double ScaleX = static_cast<double>(Header->Control.RequestedWidth) / ViewportSize.X;
		const double ScaleY = static_cast<double>(Header->Control.RequestedHeight) / ViewportSize.Y;
		for (uint32 Index = 0; Index < AcDecal::OverlayUiElementCount; ++Index)
		{
			AcDecal::FOverlayUiRect& Box = Elements.Rectangle(Index);
			Box = {FMath::RoundToInt32(Box.Left * ScaleX), FMath::RoundToInt32(Box.Top * ScaleY),
				FMath::RoundToInt32(Box.Right * ScaleX), FMath::RoundToInt32(Box.Bottom * ScaleY)};
			if (Box.Right <= Box.Left || Box.Bottom <= Box.Top)
			{
				Elements.Visible &= ~(1u << Index);
				Box = {};
			}
		}
	}
	AcDecal::FOverlayUiGeometry& Geometry = Header->UiGeometry;
	if (FMemory::Memcmp(&Geometry.Elements, &Elements, sizeof(Elements)) != 0)
	{
		volatile uint32& Sequence = Geometry.Sequence;
		const uint32 Previous = Sequence;
		Sequence = (Previous + 1u) | 1u;
		FPlatformMisc::MemoryBarrier();
		Geometry.Elements = Elements;
		FPlatformMisc::MemoryBarrier();
		Sequence = (Previous + 2u) & ~1u;
	}
}

bool FAcDecalOverlayReader::IsProducerAlive()
{
#if PLATFORM_WINDOWS
	const uint32 ProcessId = Header->Producer.ProcessId;
	const uint64 CreationTime = Header->Producer.ProcessCreationTime;
	const double Now = FPlatformTime::Seconds();
	if (ProcessId == CheckedProcessId && CreationTime == CheckedCreationTime && Now < NextLivenessCheck)
	{
		return bProducerAlive;
	}
	CheckedProcessId = ProcessId;
	CheckedCreationTime = CreationTime;
	NextLivenessCheck = Now + LivenessCheckSeconds;
	bProducerAlive = false;
	if (ProcessId)
	{
		// The creation time pins the process: Windows reuses process IDs.
		HANDLE Process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, false, ProcessId);
		if (Process)
		{
			FILETIME Created{}, Exited{}, Kernel{}, User{};
			DWORD ExitCode = 0;
			bProducerAlive = GetProcessTimes(Process, &Created, &Exited, &Kernel, &User)
				&& ((static_cast<uint64>(Created.dwHighDateTime) << 32) | Created.dwLowDateTime) == CreationTime
				&& GetExitCodeProcess(Process, &ExitCode) && ExitCode == STILL_ACTIVE;
			CloseHandle(Process);
		}
	}
	return bProducerAlive;
#else
	return false;
#endif
}

EAcDecalOverlayRead FAcDecalOverlayReader::Withdraw(FAcOverlayFrame& Out)
{
	if (!bPresent)
	{
		return EAcDecalOverlayRead::Unchanged;
	}
	bPresent = false;
	Out.Width = 0;
	Out.Height = 0;
	Out.Flags = 0;
	return EAcDecalOverlayRead::Withdrawn;
}

EAcDecalOverlayRead FAcDecalOverlayReader::Read(FAcOverlayFrame& Out, FIntRect& OutDirty)
{
	if (!Header)
	{
		return EAcDecalOverlayRead::Unchanged;
	}
	if (!IsProducerAlive())
	{
		return Withdraw(Out);
	}
	const volatile uint32* SequenceWord = &Header->Frame.Sequence;
	const uint32 Sequence = *SequenceWord;
	FPlatformMisc::MemoryBarrier();
	if (Sequence & 1u)
	{
		return EAcDecalOverlayRead::Unchanged; // the sidecar is writing
	}
	const AcDecal::FOverlayFrame Frame = Header->Frame;
	const uint32 ProducerGeneration = Header->Producer.Generation;
	if (Sequence == LastSequence && Frame.Generation == LastGeneration)
	{
		return EAcDecalOverlayRead::Unchanged;
	}
	const bool bValid = (Frame.Flags & AcDecal::OverlayFramePresent) != 0 && Frame.Generation == ProducerGeneration
		&& Frame.Width && Frame.Height && Frame.Width <= AcDecal::OverlayMaxWidth && Frame.Height <= AcDecal::OverlayMaxHeight
		&& Frame.Pitch == Frame.Width * 4u && Frame.Format == AcDecal::OverlayFormatA8R8G8B8
		&& Frame.DirtyLeft < Frame.DirtyRight && Frame.DirtyRight <= Frame.Width
		&& Frame.DirtyTop < Frame.DirtyBottom && Frame.DirtyBottom <= Frame.Height;
	if (!bValid)
	{
		LastSequence = Sequence;
		LastGeneration = Frame.Generation;
		return Withdraw(Out);
	}
	// The section keeps the whole frame. Copy all of it when this reader may have missed a
	// publication (a skipped sequence, a new producer, a new size); otherwise only the dirty part.
	const bool bWhole = !bPresent || Frame.Generation != LastGeneration || Sequence != LastSequence + 2u
		|| Out.Width != Frame.Width || Out.Height != Frame.Height;
	const FIntRect Region = bWhole
		? FIntRect(0, 0, static_cast<int32>(Frame.Width), static_cast<int32>(Frame.Height))
		: FIntRect(static_cast<int32>(Frame.DirtyLeft), static_cast<int32>(Frame.DirtyTop),
			static_cast<int32>(Frame.DirtyRight), static_cast<int32>(Frame.DirtyBottom));
	const int64 Bytes = static_cast<int64>(Frame.Pitch) * Frame.Height;
	if (Out.Pixels.Num() != Bytes)
	{
		Out.Pixels.SetNumZeroed(Bytes);
	}
	const int32 RowBytes = Region.Width() * 4;
	for (int32 Row = Region.Min.Y; Row < Region.Max.Y; ++Row)
	{
		const int64 Offset = static_cast<int64>(Row) * Frame.Pitch + static_cast<int64>(Region.Min.X) * 4;
		FMemory::Memcpy(Out.Pixels.GetData() + Offset, Pixels + Offset, RowBytes);
	}
	FPlatformMisc::MemoryBarrier();
	if (*SequenceWord != Sequence)
	{
		// The sidecar wrote during the copy. Forget the baseline so the next read copies it all.
		LastSequence = 0;
		LastGeneration = 0;
		bPresent = false;
		return EAcDecalOverlayRead::Unchanged;
	}
	LastSequence = Sequence;
	LastGeneration = Frame.Generation;
	bPresent = true;
	Out.Width = Frame.Width;
	Out.Height = Frame.Height;
	Out.Pitch = Frame.Pitch;
	Out.Format = Frame.Format;
	Out.Flags = Frame.Flags;
	OutDirty = Region;
	return EAcDecalOverlayRead::Updated;
}

uint64 FAcDecalOverlayReader::GetInputWindow()
{
	return Header && IsProducerAlive() ? Header->Producer.InputWindow : 0;
}

uint32 FAcDecalOverlayReader::GetProducerProcessId()
{
	return Header && IsProducerAlive() ? Header->Producer.ProcessId : 0;
}

void FAcDecalOverlayReader::ReadKeys(TArray<AcDecal::FPostedKey>& OutKeys, bool& bOutReset)
{
	OutKeys.Reset();
	bOutReset = false;
	if (!Header || !IsProducerAlive())
	{
		bOutReset = true;
		KeyGeneration = 0;
		KeyCursor = 0;
		return;
	}
	const volatile uint32* SequenceWord = &Header->Keyboard.Sequence;
	const uint32 Sequence = *SequenceWord;
	FPlatformMisc::MemoryBarrier();
	if (Sequence & 1u)
	{
		return;
	}
	const uint32 Generation = Header->Producer.Generation;
	AcDecal::FPostedKeyboard Copy{};
	FMemory::Memcpy(&Copy, &Header->Keyboard, sizeof(Copy));
	FPlatformMisc::MemoryBarrier();
	if (*SequenceWord != Sequence || Header->Producer.Generation != Generation)
	{
		return;
	}
	if (Generation != KeyGeneration)
	{
		bOutReset = true;
		KeyGeneration = Generation;
		KeyCursor = 0;
	}
	const uint32 Pending = Copy.Published - KeyCursor;
	if (Pending > AcDecal::PostedKeyCapacity)
	{
		// A missing up edge must never leave a held key behind. Resume at the next complete transition.
		bOutReset = true;
		KeyCursor = Copy.Published;
		return;
	}
	for (uint32 Index = 0; Index < Pending; ++Index)
	{
		OutKeys.Add(Copy.Keys[KeyCursor++ % AcDecal::PostedKeyCapacity]);
	}
}

void FAcDecalOverlayReader::ReadUiEdits(TArray<AcDecal::FOverlayUiEdit>& OutEdits)
{
	OutEdits.Reset();
	if (!Header)
	{
		return;
	}
	AcDecal::FOverlayUiEdits& Queue = Header->UiEdits;
	const uint32 Published = static_cast<const volatile uint32&>(Queue.Published);
	FPlatformMisc::MemoryBarrier();
	const uint32 Consumed = Queue.Consumed;
	if (Published == Consumed)
	{
		return;
	}
	const uint32 Generation = Header->Producer.Generation;
	if (IsProducerAlive() && Published - Consumed <= AcDecal::OverlayUiEditCapacity)
	{
		for (uint32 Cursor = Consumed; Cursor != Published; ++Cursor)
		{
			const AcDecal::FOverlayUiEdit& Edit = Queue.Entries[Cursor % AcDecal::OverlayUiEditCapacity];
			if (Edit.Generation == Generation)
			{
				OutEdits.Add(Edit);
			}
		}
		if (Header->Producer.Generation != Generation)
		{
			OutEdits.Reset();
		}
	}
	FPlatformMisc::MemoryBarrier();
	static_cast<volatile uint32&>(Queue.Consumed) = Published;
}
