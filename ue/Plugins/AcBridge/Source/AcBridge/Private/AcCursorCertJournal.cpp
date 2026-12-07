#include "AcCursorCertJournal.h"

#include "AcBridgeLog.h"
#include "ac_bridge_protocol.h"
#include "ac_cursor_cert_producer.h"
#include "ac_cursor_fingerprint.h"
#include "Algo/AllOf.h"
#include "Algo/Count.h"
#include "Engine/Engine.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#ifndef AC_CURSOR_CERT_SOURCE_COMMIT
#define AC_CURSOR_CERT_SOURCE_COMMIT unknown
#endif
#define AC_CURSOR_CERT_STRINGIFY_INNER(Value) #Value
#define AC_CURSOR_CERT_STRINGIFY(Value) AC_CURSOR_CERT_STRINGIFY_INNER(Value)
extern "C" ACBRIDGE_API const char GAcCursorCertSourceCommit[] =
	AC_CURSOR_CERT_STRINGIFY(AC_CURSOR_CERT_SOURCE_COMMIT);
#undef AC_CURSOR_CERT_STRINGIFY
#undef AC_CURSOR_CERT_STRINGIFY_INNER

namespace
{
#if PLATFORM_WINDOWS
	// The mapping is opened once and held for the life of the process. UE's own
	// FPlatformMemory has no named-shared-memory primitive that can OPEN without
	// creating, and creating is exactly what a producer must never do: the runner
	// owns the mapping's existence, so a producer that created it would silently
	// manufacture a journal nobody is reading.
	HANDLE GMapping = nullptr;
	AcCursorCertJournal* GJournal = nullptr;
	bool GEnabled = false;
	bool GJoinAttempted = false;
	int64 GQpcFrequency = 0;
	AcCursorCertWriter GWriter;
	uint64 GResolutionCount = 0;
	FString GPackageControlDir;

	const TCHAR* BuildConfiguration()
	{
#if UE_BUILD_SHIPPING
		return TEXT("Shipping");
#elif UE_BUILD_TEST
		return TEXT("Test");
#elif UE_BUILD_DEVELOPMENT
		return TEXT("Development");
#elif UE_BUILD_DEBUG
		return TEXT("Debug");
#else
		return TEXT("Unknown");
#endif
	}

	void DumpBuildIdentity(const TArray<FString>& Args)
	{
		const FString Nonce = Args.IsEmpty() ? TEXT("missing") : Args[0];
		UE_LOG(LogAcCursor, Display,
			TEXT("AC_CURSOR_CERT_BUILD nonce=%s enabled=%d source_commit=%s "
				 "configuration=%s surface=%s"),
			*Nonce, GEnabled ? 1 : 0, ANSI_TO_TCHAR(GAcCursorCertSourceCommit),
			BuildConfiguration(), GIsEditor ? TEXT("editor") : TEXT("package"));
	}

	FAutoConsoleCommand GCursorCertBuildIdentityCmd(
		TEXT("ac.CursorCert.DumpBuildIdentity"),
		TEXT("Log the compiled source/package identity for ADR 0024 C3."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&DumpBuildIdentity));

	uint64 NowNs()
	{
		LARGE_INTEGER Now;
		if (GQpcFrequency == 0 || !QueryPerformanceCounter(&Now)) return 0u;
		// Scale to nanoseconds without overflow: (ticks / freq) * 1e9.
		const int64 Whole = Now.QuadPart / GQpcFrequency;
		const int64 Rem = Now.QuadPart % GQpcFrequency;
		return static_cast<uint64>(Whole) * 1000000000ull +
			static_cast<uint64>(Rem * 1000000000ll / GQpcFrequency);
	}

	// Brackets one per-frame journal region for cost telemetry (ADR 0024 C1d-A). Reads the QPC
	// clock at scope entry and folds the elapsed nanoseconds into GWriter's pending frame cost at
	// scope exit -- on EVERY path, including the several early returns in the observers, so the
	// measured region always includes whatever work (GDI fingerprinting included) ran before the
	// return. AddFrameCost is a no-op when the writer is not attached.
	struct FCostScope
	{
		uint64 StartNs;
		FCostScope() : StartNs(NowNs()) {}
		~FCostScope()
		{
			const uint64 End = NowNs();
			GWriter.AddFrameCost(End >= StartNs ? End - StartNs : 0u);
		}
	};

	// ---- WIN32-boundary observer state (ADR 0024 C1b-2) ----------------------
	//
	// A stable hash of one HCURSOR's artwork plus its hotspot. bOk is false when GDI
	// extraction failed and the fields are meaningless.
	struct FWin32Fingerprint
	{
		uint64 Hash = 0ull;
		int32 HotspotX = 0;
		int32 HotspotY = 0;
		bool bOk = false;
	};

	// The fingerprint cache entry for one HCURSOR. Successes settle immediately;
	// failures retry a bounded number of times before a negative sentinel settles
	// them (so a transient GDI failure cannot pin the run to status 2 forever, and a
	// persistent one cannot thrash GDI every frame).
	struct FWin32CacheEntry
	{
		FWin32Fingerprint Fp;
		bool bSettled = false;
		int32 FailCount = 0;
	};

	// The cheap change-gate key: every observed field the WIN32 event carries EXCEPT
	// the fingerprint/hotspot, which are a pure function of the (immutable) handle and
	// so are proxied by handle_id -- that is what lets the gate skip before any GDI.
	// Generation AND phase are part of the key. The ABI forbids coalescing across a
	// phase boundary, and lifecycle rows need an unchanged terminal handle observed
	// again in DWELL rather than a stale ACTION-only sample.
	struct FWin32CheapKey
	{
		bool bValid = false;
		uint32 Generation = 0;
		uint32 Phase = 0;
		uint32 Kind = 0;
		uint64 HandleId = 0ull;
		uint64 OwnerWindow = 0ull;
		uint32 ScalePercent = 0;
		uint32 Dpi = 0;
		uint32 BridgeEpoch = 0;
		uint32 CommitSeq = 0;
		uint32 NativeMessage = 0;
		bool bShowing = false;
		bool bShowingValid = false;
		// Part of the key so a RESOLVER-verified hidden NONE (resolver decided hidden)
		// is never coalesced with a differently-provenanced NONE that happens to share
		// the same null handle -- the two carry different event_flags and must each be
		// able to open their own run.
		bool bResolverHidden = false;

		bool Equals(const FWin32CheapKey& O) const
		{
			return bValid && O.bValid &&
				Generation == O.Generation && Phase == O.Phase && Kind == O.Kind &&
				HandleId == O.HandleId && OwnerWindow == O.OwnerWindow &&
				ScalePercent == O.ScalePercent && Dpi == O.Dpi &&
				BridgeEpoch == O.BridgeEpoch && CommitSeq == O.CommitSeq &&
				NativeMessage == O.NativeMessage &&
				bShowing == O.bShowing && bShowingValid == O.bShowingValid &&
				bResolverHidden == O.bResolverHidden;
		}
	};

	// Resolution decisions share the UE ring with WIN32 and OWNERSHIP observations.
	// Writer-level consecutive coalescing cannot absorb identical resolutions when
	// another boundary interleaves them, so retain the last accepted semantic decision
	// independently. Generation and phase remain part of the identity: lifecycle rows
	// require an unchanged terminal resolution to be published again in DWELL.
	struct FResolutionKey
	{
		bool bValid = false;
		uint32 Generation = 0;
		uint32 Phase = 0;
		uint32 SourceDid = 0;
		uint32 Role = 0;
		uint32 Mode = 0;
		uint32 Dpi = 0;
		uint32 ScalePercent = 0;
		uint32 Classification = 0;
		int32 HotspotX = 0;
		int32 HotspotY = 0;
		uint32 CursorType = 0;
		uint64 HandleId = 0ull;
		bool bVisible = false;
		uint32 BridgeEpoch = 0;
		uint32 CommitSeq = 0;

		bool Equals(const FResolutionKey& O) const
		{
			return bValid && O.bValid && Generation == O.Generation && Phase == O.Phase &&
				SourceDid == O.SourceDid && Role == O.Role && Mode == O.Mode && Dpi == O.Dpi &&
				ScalePercent == O.ScalePercent && Classification == O.Classification &&
				HotspotX == O.HotspotX && HotspotY == O.HotspotY &&
				CursorType == O.CursorType && HandleId == O.HandleId &&
				bVisible == O.bVisible && BridgeEpoch == O.BridgeEpoch &&
				CommitSeq == O.CommitSeq;
		}
	};

	constexpr int32 kWin32FingerprintMaxRetries = 3;

	TMap<void*, FWin32CacheEntry> GWin32Fingerprints;
	FResolutionKey GResolutionAcceptedKey;
	FWin32CheapKey GWin32AcceptedKey;
	uint32 GWin32Generation = 0u;
	bool GWin32HaveGeneration = false;
	// True once an owned CUSTOM cursor has been OBSERVED this generation -- set at
	// observation time, BEFORE fingerprint extraction or the emit, NOT on the accepted
	// commit. That distinction is load-bearing: a CUSTOM whose emit is deferred while
	// its fingerprint retries is still a custom install, so a foreign WINDOWS cursor
	// seen during that window is a genuine fallback, not a leading desktop baseline.
	// Keying baseline suppression on a "recorded" (committed) marker would drop that
	// fallback and pass a bad trace.
	bool GWin32CustomObservedThisGen = false;
	uint64 GWin32FingerprintExtractions = 0ull; // diagnostic: GDI extraction attempts

	// ---- OWNERSHIP-boundary change-gate state (ADR 0024 C1b-3) ----------------
	// The full observation + generation + phase; a per-frame emit is skipped when this
	// is unchanged since the last accepted publication.
	struct FOwnershipKey
	{
		bool bValid = false;
		uint32 Generation = 0u;
		uint32 Phase = 0u;
		uint64 OwnerWindow = 0ull;
		uint64 PointerWindow = 0ull;
		int32 PointerX = 0, PointerY = 0;
		int32 RectLeft = 0, RectTop = 0, RectRight = 0, RectBottom = 0;
		uint32 SlateHitPath = 0u;
		uint32 CaptureOwner = 0u;
		uint32 ViewportGeneration = 0u;
		bool bOriginalView = false;
		bool bOriginalViewSettled = false;
		bool bHiddenHit = false;
		bool bSampleValid = false;
		bool bCaptured = false;
		bool bNonClient = false;
		bool bInventoryDragActive = false;
		bool bExternalDragActive = false;
		bool bShortcutDragActive = false;
		bool bViewportAttached = false;
		bool bPointerInside = false;
		bool bApplicationActive = false;
		bool bCustomInstalled = false;
		bool bStandardShapesOverridden = false;
		bool bWindowsClassOverridden = false;
		bool bSoftwareCursorCaptured = false;
		bool bControllerVisibilityCaptured = false;
		bool bSettingsShellActive = false;
		bool bDragCursorLeaseWinning = false;
		uint32 BridgeEpoch = 0u;
		uint32 CommitSeq = 0u;

		bool Equals(const FOwnershipKey& O) const
		{
			return bValid && O.bValid &&
				Generation == O.Generation && Phase == O.Phase &&
				OwnerWindow == O.OwnerWindow && PointerWindow == O.PointerWindow &&
				PointerX == O.PointerX && PointerY == O.PointerY &&
				RectLeft == O.RectLeft && RectTop == O.RectTop &&
				RectRight == O.RectRight && RectBottom == O.RectBottom &&
				SlateHitPath == O.SlateHitPath && CaptureOwner == O.CaptureOwner &&
				ViewportGeneration == O.ViewportGeneration &&
				bOriginalView == O.bOriginalView &&
				bOriginalViewSettled == O.bOriginalViewSettled &&
				bHiddenHit == O.bHiddenHit && bSampleValid == O.bSampleValid &&
				bCaptured == O.bCaptured && bNonClient == O.bNonClient &&
				bInventoryDragActive == O.bInventoryDragActive &&
				bExternalDragActive == O.bExternalDragActive &&
				bShortcutDragActive == O.bShortcutDragActive &&
				bViewportAttached == O.bViewportAttached &&
				bPointerInside == O.bPointerInside &&
				bApplicationActive == O.bApplicationActive &&
				bCustomInstalled == O.bCustomInstalled &&
				bStandardShapesOverridden == O.bStandardShapesOverridden &&
				bWindowsClassOverridden == O.bWindowsClassOverridden &&
				bSoftwareCursorCaptured == O.bSoftwareCursorCaptured &&
				bControllerVisibilityCaptured == O.bControllerVisibilityCaptured &&
				bSettingsShellActive == O.bSettingsShellActive &&
				bDragCursorLeaseWinning == O.bDragCursorLeaseWinning &&
				BridgeEpoch == O.BridgeEpoch && CommitSeq == O.CommitSeq;
		}
	};
	FOwnershipKey GOwnershipAcceptedKey;
	// Counts coalescing RUNS OPENED (Commit==Opened), NOT published journal slots
	// (write_seq advances later, on the next break/flush/detach) and NOT hit-tests
	// (the locate runs every frame regardless). Its steady-state plateau means "no new
	// ownership runs opened", i.e. emission is change-gated.
	uint64 GOwnershipRunsOpened = 0ull;

	// Cleared on generation change AND on Init/Shutdown, so a recycled HCURSOR value
	// in a later scenario/run can never reuse stale artwork or a stale accepted key.
	void ResetWin32Caches()
	{
		GWin32Fingerprints.Reset();
		GResolutionAcceptedKey = FResolutionKey{};
		GWin32AcceptedKey = FWin32CheapKey{};
		GWin32CustomObservedThisGen = false;
		GOwnershipAcceptedKey = FOwnershipKey{};
	}

	// Read one HBITMAP's bits at a fixed bit depth into a top-down buffer, so the
	// bytes are deterministic across runs (GetDIBits row order and stride are pinned).
	bool ReadBitmapBits(HDC Dc, HBITMAP Bmp, WORD BitCount,
		TArray<uint8>& OutBits, uint32& OutWidth, uint32& OutHeight)
	{
		BITMAP Bm = {};
		if (Bmp == nullptr || GetObjectW(Bmp, sizeof(Bm), &Bm) == 0) return false;
		if (Bm.bmWidth <= 0 || Bm.bmHeight <= 0) return false;
		OutWidth = static_cast<uint32>(Bm.bmWidth);
		OutHeight = static_cast<uint32>(Bm.bmHeight);
		// Header plus room for a 2-entry color table (needed at 1bpp; harmless at 32).
		uint8 InfoBuf[sizeof(BITMAPINFOHEADER) + 2 * sizeof(RGBQUAD)] = {};
		BITMAPINFO* Info = reinterpret_cast<BITMAPINFO*>(InfoBuf);
		Info->bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
		Info->bmiHeader.biWidth = Bm.bmWidth;
		Info->bmiHeader.biHeight = -Bm.bmHeight; // negative == top-down, deterministic
		Info->bmiHeader.biPlanes = 1;
		Info->bmiHeader.biBitCount = BitCount;
		Info->bmiHeader.biCompression = BI_RGB;
		const uint32 Stride =
			(((static_cast<uint32>(Bm.bmWidth) * BitCount) + 31u) / 32u) * 4u;
		OutBits.SetNumZeroed(static_cast<int32>(Stride * static_cast<uint32>(Bm.bmHeight)));
		const int Lines = GetDIBits(Dc, Bmp, 0, static_cast<UINT>(Bm.bmHeight),
			OutBits.GetData(), Info, DIB_RGB_COLORS);
		return Lines == Bm.bmHeight;
	}

	// Extract a stable artwork fingerprint from an HCURSOR. GetIconInfo hands the
	// caller OWNED bitmap copies, so both are deleted on every exit path.
	FWin32Fingerprint FingerprintCursor(void* HandleVoid)
	{
		FWin32Fingerprint Fp;
		HCURSOR Cursor = reinterpret_cast<HCURSOR>(HandleVoid);
		if (Cursor == nullptr) return Fp;
		++GWin32FingerprintExtractions;
		ICONINFO IconInfo = {};
		if (!GetIconInfo(Cursor, &IconInfo)) return Fp;
		Fp.HotspotX = static_cast<int32>(IconInfo.xHotspot);
		Fp.HotspotY = static_cast<int32>(IconInfo.yHotspot);
		HDC Dc = GetDC(nullptr);
		if (Dc != nullptr)
		{
			TArray<uint8> MaskBits, ColorBits;
			uint32 MaskW = 0, MaskH = 0, ColorW = 0, ColorH = 0;
			const bool bHaveMask = ReadBitmapBits(Dc, IconInfo.hbmMask, 1, MaskBits, MaskW, MaskH);
			const bool bHasColorPlane = IconInfo.hbmColor != nullptr;
			bool bHaveColor = false;
			if (bHasColorPlane)
			{
				bHaveColor = ReadBitmapBits(Dc, IconInfo.hbmColor, 32, ColorBits, ColorW, ColorH);
			}
			if (bHaveMask && (!bHasColorPlane || bHaveColor))
			{
				Fp.Hash = AcCursorFingerprint_Hash(
					bHaveColor ? ColorW : 0u, bHaveColor ? ColorH : 0u, bHaveColor ? 32u : 0u,
					MaskW, MaskH,
					MaskBits.GetData(), static_cast<uint32>(MaskBits.Num()),
					bHaveColor ? ColorBits.GetData() : nullptr,
					bHaveColor ? static_cast<uint32>(ColorBits.Num()) : 0u);
				Fp.bOk = true;
			}
			ReleaseDC(nullptr, Dc);
		}
		if (IconInfo.hbmMask != nullptr) DeleteObject(IconInfo.hbmMask);
		if (IconInfo.hbmColor != nullptr) DeleteObject(IconInfo.hbmColor);
		return Fp;
	}

	bool Win32HandleSettled(void* Handle)
	{
		const FWin32CacheEntry* Entry = GWin32Fingerprints.Find(Handle);
		return Entry != nullptr && Entry->bSettled;
	}

	// Cached fingerprint for a handle: successes are cached for the handle's lifetime;
	// failures retry up to kWin32FingerprintMaxRetries, then a negative sentinel
	// settles the entry with bOk=false (the CUSTOM stays unverified -> status 2).
	FWin32Fingerprint GetOrExtractFingerprint(void* Handle)
	{
		FWin32CacheEntry& Entry = GWin32Fingerprints.FindOrAdd(Handle);
		if (Entry.bSettled) return Entry.Fp;
		Entry.Fp = FingerprintCursor(Handle);
		if (Entry.Fp.bOk)
		{
			Entry.bSettled = true;
		}
		else if (++Entry.FailCount >= kWin32FingerprintMaxRetries)
		{
			Entry.bSettled = true; // give up: negative sentinel, stop GDI thrash
		}
		return Entry.Fp;
	}
#endif
}

void AcCursorCertUe_Init()
{
#if PLATFORM_WINDOWS
	if (GEnabled) return;
	// One attempt per process. The token can only have arrived in the environment
	// this process was CREATED with, so a failed join can never succeed later, and
	// retrying every tick would mean an OpenFileMapping per frame forever.
	if (GJoinAttempted) return;
	GJoinAttempted = true;

	// Note the deliberate ANSI_TO_TCHAR rather than TEXT(): TEXT() pastes an L onto
	// its argument, which SUPPRESSES macro expansion, so TEXT(AC_CURSOR_CERT_TOKEN_ENV)
	// would compile to the identifier LAC_CURSOR_CERT_TOKEN_ENV.
	const FString Token = FPlatformMisc::GetEnvironmentVariable(
		ANSI_TO_TCHAR(AC_CURSOR_CERT_TOKEN_ENV));
	if (Token.IsEmpty()) return;  // not a certification run

	// Narrow the token by hand instead of through a UE string-conversion helper:
	// the hash is defined over ASCII bytes in the shared contract, the token is hex
	// by construction, and the helpers' return types have changed across engine
	// versions (ANSICHAR* vs UTF8CHAR*) in ways that would silently stop compiling
	// or, worse, hash different bytes than the bridge does.
	char TokenAscii[128] = {};
	const int32 Length = Token.Len();
	if (Length <= 0 || Length >= static_cast<int32>(sizeof(TokenAscii))) return;
	for (int32 Index = 0; Index < Length; ++Index)
	{
		const TCHAR Character = Token[Index];
		if (Character <= 0 || Character > 127) return;  // not our token
		TokenAscii[Index] = static_cast<char>(Character);
	}
	const uint32 Hash = AcCursorCert_TokenHash(TokenAscii);
	FMemory::Memset(TokenAscii, 0, sizeof(TokenAscii));  // do not retain it

	const FString Prefix = ANSI_TO_TCHAR(AC_CURSOR_CERT_SHMEM_PREFIX);
	const FString Name = FString::Printf(TEXT("%s%08x"), *Prefix, Hash);

	// `false`, not FALSE: HideWindowsPlatformTypes undefines the Windows TRUE/FALSE
	// macros, which is the point of the guard.
	HANDLE Mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, false, *Name);
	if (Mapping == nullptr)
	{
		// Not an error worth shouting about: the ordinary case is a certified
		// client run with no UE surface, where no mapping exists for us.
		UE_LOG(LogAcCursor, Verbose,
			TEXT("AC_CURSOR_CERT: no journal mapping to join"));
		return;
	}
	void* View = MapViewOfFile(Mapping, FILE_MAP_ALL_ACCESS, 0, 0,
		sizeof(AcCursorCertJournal));
	if (View == nullptr)
	{
		CloseHandle(Mapping);
		return;
	}

	AcCursorCertJournal* Journal = static_cast<AcCursorCertJournal*>(View);
	if (!AcCursorCert_ControlIsJoinable(&Journal->control, Hash))
	{
		// A foreign or stale mapping under our own token's name. Fail closed.
		UnmapViewOfFile(View);
		CloseHandle(Mapping);
		UE_LOG(LogAcCursor, Warning,
			TEXT("AC_CURSOR_CERT: journal mapping is not joinable (protocol, "
				 "layout, or token mismatch)"));
		return;
	}

	LARGE_INTEGER Frequency;
	GQpcFrequency = QueryPerformanceFrequency(&Frequency) ? Frequency.QuadPart : 0;

	// bridgeEpoch 0: the ABI defines epoch zero as the controller/UE lifetime
	// value. A UE event still records the CLIENT epoch it resolved from, in the
	// event's own bridge_epoch field, which is what joins it to the BRIDGE record.
	GWriter.Attach(Journal, AC_CURSOR_CERT_PRODUCER_UE, 0u, NowNs());
	if (!GWriter.Attached())
	{
		UnmapViewOfFile(View);
		CloseHandle(Mapping);
		UE_LOG(LogAcCursor, Warning,
			TEXT("AC_CURSOR_CERT: UE ring is not pristine for its one lifetime claim"));
		return;
	}
	GMapping = Mapping;
	GJournal = Journal;
	// Fresh WIN32-observer state for this run: no stale fingerprints, accepted key,
	// generation, or extraction count from a prior mapping.
	ResetWin32Caches();
	GWin32HaveGeneration = false;
	GWin32Generation = 0u;
	GWin32FingerprintExtractions = 0ull;
	GEnabled = true;
	GPackageControlDir = FPlatformMisc::GetEnvironmentVariable(
		ANSI_TO_TCHAR(AC_CURSOR_CERT_CONTROL_DIR_ENV));
	FPaths::NormalizeDirectoryName(GPackageControlDir);
	if (GPackageControlDir.IsEmpty() || FPaths::IsRelative(GPackageControlDir)
		|| !IFileManager::Get().DirectoryExists(*GPackageControlDir))
	{
		GPackageControlDir.Reset();
	}
	UE_LOG(LogAcCursor, Display,
		TEXT("AC_CURSOR_CERT: joined the journal as the UE producer"));
#endif
}

void AcCursorCertUe_Shutdown()
{
#if PLATFORM_WINDOWS
	GEnabled = false;
	GWriter.Detach();
	if (GJournal != nullptr) { UnmapViewOfFile(GJournal); GJournal = nullptr; }
	if (GMapping != nullptr) { CloseHandle(GMapping); GMapping = nullptr; }
	GJoinAttempted = false;
	GResolutionCount = 0;
	GPackageControlDir.Reset();
	// Diagnostic for the live record-tier check: in steady state this plateaus,
	// proving the cheap gate keeps GDI extraction off the per-frame path.
	UE_LOG(LogAcCursor, Display,
		TEXT("AC_CURSOR_CERT: WIN32 fingerprint extractions this run: %llu; "
			 "OWNERSHIP runs opened: %llu"),
		static_cast<unsigned long long>(GWin32FingerprintExtractions),
		static_cast<unsigned long long>(GOwnershipRunsOpened));
	ResetWin32Caches();
	GWin32HaveGeneration = false;
	GWin32Generation = 0u;
	GWin32FingerprintExtractions = 0ull;
	GOwnershipRunsOpened = 0ull;
#endif
}

bool AcCursorCertUe_Enabled()
{
#if PLATFORM_WINDOWS
	return GEnabled;
#else
	return false;
#endif
}

void AcCursorCertUe_PollPackageControl(UWorld* World)
{
#if PLATFORM_WINDOWS
	if (!GEnabled || GPackageControlDir.IsEmpty()) return;
	TArray<FString> Requests;
	IFileManager::Get().FindFiles(
		Requests, *FPaths::Combine(GPackageControlDir, TEXT("*.request")), true, false);
	if (Requests.IsEmpty()) return;
	Requests.Sort();

	const FString RequestName = Requests[0];
	FString Stem = RequestName;
	const bool bValidName = Stem.RemoveFromEnd(TEXT(".request")) &&
		Stem.Len() == 8 && Stem.IsNumeric();
	const FString RequestPath = FPaths::Combine(GPackageControlDir, RequestName);
	const FString ResponsePath = FPaths::Combine(
		GPackageControlDir, Stem + TEXT(".response"));
	const FString TemporaryPath = ResponsePath + TEXT(".tmp");
	FString Command;
	FString Nonce;
	bool bAccepted = false;
	if (bValidName)
	{
		if (!FFileHelper::LoadFileToString(Command, *RequestPath))
		{
			// The harness renames each request into place; Windows can briefly deny an
			// open of a just-renamed file, so retry next poll instead of rejecting it. A
			// request that never reads is removed by the harness at its deadline (#2519).
			return;
		}
		const bool bRawShape = !Command.Contains(TEXT("\r")) &&
			Algo::Count(Command, TEXT('\n')) == 1;
		FString Header;
		if (bRawShape && Command.Split(TEXT("\n"), &Header, &Command) &&
			Header.RemoveFromStart(TEXT("nonce=")) && Header.Len() == 32)
		{
			const bool bNonceIsHex = Algo::AllOf(Header, [](TCHAR Character)
			{
				return FChar::IsHexDigit(Character);
			});
			if (bNonceIsHex) Nonce = Header;
		}
		const bool bCommandIsPrintableAscii = Algo::AllOf(Command, [](TCHAR Character)
		{
			return static_cast<uint32>(Character) >= 0x20u &&
				static_cast<uint32>(Character) <= 0x7eu;
		});
		bAccepted = bRawShape && !Nonce.IsEmpty() && !Command.IsEmpty() &&
			bCommandIsPrintableAscii &&
			Command.Len() <= 4096 &&
			!Command.Contains(TEXT("\r")) && !Command.Contains(TEXT("\n")) &&
			GEngine != nullptr && GEngine->Exec(World, *Command);
	}
	const FString Response = FString::Printf(
		TEXT("accepted=%d nonce=%s"), bAccepted ? 1 : 0, *Nonce);
	if (FFileHelper::SaveStringToFile(Response, *TemporaryPath,
		FFileHelper::EEncodingOptions::ForceAnsi))
	{
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		PlatformFile.DeleteFile(*ResponsePath);
		PlatformFile.MoveFile(*ResponsePath, *TemporaryPath);
	}
	IFileManager::Get().Delete(*RequestPath, false, true, true);
#else
	(void)World;
#endif
}

void AcCursorCertUe_Tick()
{
#if PLATFORM_WINDOWS
	if (!GEnabled) return;
	const uint64 Start = NowNs();
	GWriter.Flush(Start);
	const uint64 End = NowNs();
	GWriter.AddFrameCost(End >= Start ? End - Start : 0u);
	// Tick is the once-per-frame upkeep call, so it is the frame boundary for cost telemetry:
	// fold this frame's accumulated journal cost (this Flush plus every EmitResolution/
	// ObserveWin32/ObserveOwnership that ran this frame) into the per-generation cost stats.
	GWriter.CommitFrameCost();
#endif
}

void AcCursorCertUe_EmitResolution(const FAcCursorCertResolution& Resolution)
{
#if PLATFORM_WINDOWS
	if (!GEnabled) return;
	FCostScope CostScope;
	uint32 Gen = 0u;
	uint32 Phase = 0u;
	if (!GWriter.CurrentGenerationAndPhase(Gen, Phase)) return;
	FResolutionKey Key;
	Key.bValid = true;
	Key.Generation = Gen;
	Key.Phase = Phase;
	Key.SourceDid = Resolution.SourceDid;
	Key.Role = Resolution.Role;
	Key.Mode = Resolution.Mode;
	Key.Dpi = Resolution.Dpi;
	Key.ScalePercent = Resolution.ScalePercent;
	Key.Classification = Resolution.Classification;
	Key.HotspotX = Resolution.HotspotX;
	Key.HotspotY = Resolution.HotspotY;
	Key.CursorType = Resolution.CursorType;
	Key.HandleId = Resolution.HandleId;
	Key.bVisible = Resolution.bVisible;
	Key.BridgeEpoch = Resolution.ClientBridgeEpoch;
	Key.CommitSeq = Resolution.ClientCommitSeq;
	if (Key.Equals(GResolutionAcceptedKey)) return;
	const uint64 Now = NowNs();
	AcCursorCertEvent* Event = GWriter.Begin(AC_CURSOR_CERT_BOUNDARY_UE, Now);
	if (Event == nullptr) return;
	Event->source_did = Resolution.SourceDid;
	Event->role = Resolution.Role;
	Event->mode = Resolution.Mode;
	Event->dpi = Resolution.Dpi;
	Event->scale_percent = Resolution.ScalePercent;
	Event->classification = Resolution.Classification;
	Event->hotspot_x = Resolution.HotspotX;
	Event->hotspot_y = Resolution.HotspotY;
	Event->cursor_type = Resolution.CursorType;
	Event->handle_id = Resolution.HandleId;
	if (Resolution.bVisible) Event->event_flags |= AC_CURSOR_CERT_EVENT_VISIBLE;
	// The join to the BRIDGE boundary. The writer stamped this ring's own epoch
	// (zero for UE); overwrite it with the CLIENT epoch the resolution consumed, so
	// (bridge_epoch, commit_seq) identifies the publication this decision answers.
	Event->bridge_epoch = Resolution.ClientBridgeEpoch;
	Event->commit_seq = Resolution.ClientCommitSeq;
	if (GWriter.Commit(Now) != AC_CURSOR_CERT_COMMIT_DROPPED)
	{
		GResolutionAcceptedKey = Key;
		++GResolutionCount;
	}
#else
	(void)Resolution;
#endif
}


void AcCursorCertUe_EmitSettingsAction(bool bOpen, bool bAccepted)
{
#if PLATFORM_WINDOWS
	if (!GEnabled) return;
	FCostScope CostScope;
	const uint64 Now = NowNs();
	AcCursorCertEvent* Event = GWriter.Begin(AC_CURSOR_CERT_BOUNDARY_INPUT, Now);
	if (Event == nullptr) return;
	Event->event_flags |= AC_CURSOR_CERT_EVENT_SYNTHETIC |
		(bOpen ? AC_CURSOR_CERT_EVENT_SETTINGS_SHELL_OPEN :
			AC_CURSOR_CERT_EVENT_SETTINGS_SHELL_CLOSE);
	if (bAccepted) Event->event_flags |= AC_CURSOR_CERT_EVENT_SETTINGS_SHELL_ACCEPTED;
	GWriter.Commit(Now);
#else
	(void)bOpen;
	(void)bAccepted;
#endif
}

void AcCursorCertUe_EmitCursorSizeAction(
	EAcCursorCertCursorSizeAction Action, uint32 ScalePercent, bool bAccepted,
	uint32 ActionNonce)
{
#if PLATFORM_WINDOWS
	if (!GEnabled) return;
	FCostScope CostScope;
	const uint64 Now = NowNs();
	AcCursorCertEvent* Event = GWriter.Begin(AC_CURSOR_CERT_BOUNDARY_INPUT, Now);
	if (Event == nullptr) return;
	Event->event_flags |= AC_CURSOR_CERT_EVENT_SYNTHETIC;
	switch (Action)
	{
	case EAcCursorCertCursorSizeAction::Preview:
		Event->event_flags |= AC_CURSOR_CERT_EVENT_SETTINGS_CURSOR_SIZE_PREVIEW;
		break;
	case EAcCursorCertCursorSizeAction::Apply:
		Event->event_flags |= AC_CURSOR_CERT_EVENT_SETTINGS_CURSOR_SIZE_APPLY;
		break;
	case EAcCursorCertCursorSizeAction::Cancel:
		Event->event_flags |= AC_CURSOR_CERT_EVENT_SETTINGS_CURSOR_SIZE_CANCEL;
		break;
	default:
		return;
	}
	if (bAccepted)
	{
		Event->event_flags |= AC_CURSOR_CERT_EVENT_SETTINGS_CURSOR_SIZE_ACCEPTED;
	}
	Event->scale_percent = ScalePercent;
	Event->native_message = ActionNonce;
	GWriter.Commit(Now);
#else
	(void)Action;
	(void)ScalePercent;
	(void)bAccepted;
	(void)ActionNonce;
#endif
}

void AcCursorCertUe_EmitOriginalViewAction(bool bEnter, bool bAccepted, uint32 ActionNonce)
{
#if PLATFORM_WINDOWS
	if (!GEnabled) return;
	FCostScope CostScope;
	const uint64 Now = NowNs();
	AcCursorCertEvent* Event = GWriter.Begin(AC_CURSOR_CERT_BOUNDARY_INPUT, Now);
	if (Event == nullptr) return;
	Event->event_flags |= AC_CURSOR_CERT_EVENT_SYNTHETIC |
		(bEnter ? AC_CURSOR_CERT_EVENT_ORIGINAL_VIEW_ENTER_REQUEST :
			AC_CURSOR_CERT_EVENT_ORIGINAL_VIEW_EXIT_REQUEST);
	if (bAccepted)
	{
		Event->event_flags |= AC_CURSOR_CERT_EVENT_ORIGINAL_VIEW_REQUEST_ACCEPTED;
	}
	Event->native_message = ActionNonce;
	GWriter.Commit(Now);
#else
	(void)bEnter;
	(void)bAccepted;
	(void)ActionNonce;
#endif
}

void AcCursorCertUe_EmitSemanticAction(
	uint32 ExpectedMode, bool bAccepted, uint32 ActionNonce)
{
#if PLATFORM_WINDOWS
	if (!GEnabled ||
		(ExpectedMode != AC_CURSOR_MODE_COMBAT && ExpectedMode != AC_CURSOR_MODE_SPELL))
	{
		return;
	}
	FCostScope CostScope;
	const uint64 Now = NowNs();
	AcCursorCertEvent* Event = GWriter.Begin(AC_CURSOR_CERT_BOUNDARY_INPUT, Now);
	if (Event == nullptr) return;
	Event->event_flags |= AC_CURSOR_CERT_EVENT_SYNTHETIC |
		(ExpectedMode == AC_CURSOR_MODE_COMBAT
			? AC_CURSOR_CERT_EVENT_SEMANTIC_COMBAT_REQUEST
			: AC_CURSOR_CERT_EVENT_SEMANTIC_SPELL_REQUEST);
	if (bAccepted)
	{
		Event->event_flags |= AC_CURSOR_CERT_EVENT_SEMANTIC_REQUEST_ACCEPTED;
	}
	Event->mode = ExpectedMode;
	Event->native_message = ActionNonce;
	GWriter.Commit(Now);
#else
	(void)ExpectedMode;
	(void)bAccepted;
	(void)ActionNonce;
#endif
}

void AcCursorCertUe_EmitDpiMonitorAction(
	uint32 ExpectedDpi, const FIntRect& TargetWorkArea, bool bAccepted, uint32 ActionNonce)
{
#if PLATFORM_WINDOWS
	if (!GEnabled || ExpectedDpi == 0u || ActionNonce == 0u ||
		TargetWorkArea.Width() <= 0 || TargetWorkArea.Height() <= 0)
	{
		return;
	}
	FCostScope CostScope;
	const uint64 Now = NowNs();
	AcCursorCertEvent* Event = GWriter.Begin(AC_CURSOR_CERT_BOUNDARY_INPUT, Now);
	if (Event == nullptr) return;
	Event->event_flags |= AC_CURSOR_CERT_EVENT_SYNTHETIC |
		AC_CURSOR_CERT_EVENT_DPI_MONITOR_MOVE_REQUEST;
	if (bAccepted)
	{
		Event->event_flags |= AC_CURSOR_CERT_EVENT_DPI_MONITOR_MOVE_ACCEPTED;
	}
	Event->dpi = ExpectedDpi;
	Event->rect_left = TargetWorkArea.Min.X;
	Event->rect_top = TargetWorkArea.Min.Y;
	Event->rect_right = TargetWorkArea.Max.X;
	Event->rect_bottom = TargetWorkArea.Max.Y;
	Event->native_message = ActionNonce;
	GWriter.Commit(Now);
#else
	(void)ExpectedDpi;
	(void)TargetWorkArea;
	(void)bAccepted;
	(void)ActionNonce;
#endif
}


void AcCursorCertUe_ObserveWin32(const FAcCursorCertWin32Obs& Observation)
{
#if PLATFORM_WINDOWS
	if (!GEnabled) return;
	FCostScope CostScope;

	// Step 1: generation reset. On an unreadable control record, skip rather than
	// reset ambiguously -- a torn seqlock read must not clear the change-gate.
	uint32 Gen = 0u, Phase = 0u;
	if (!GWriter.CurrentGenerationAndPhase(Gen, Phase)) return;
	if (!GWin32HaveGeneration || Gen != GWin32Generation)
	{
		ResetWin32Caches();
		GWin32Generation = Gen;
		GWin32HaveGeneration = true;
	}

	// GetCursorInfo corroboration only -- a failed/RDP-suppressed call NEVER changes
	// the kind (which is intent/ownership-classified by the caller), it just leaves
	// the showing bits untrustworthy.
	bool bShowing = false;
	bool bShowingValid = false;
	{
		CURSORINFO Ci = {};
		Ci.cbSize = sizeof(Ci);
		if (GetCursorInfo(&Ci))
		{
			bShowingValid = true;
			bShowing = (Ci.flags & CURSOR_SHOWING) != 0;
		}
	}

	// Step 2 (part): the cheap key -- every observed field except the handle-derived
	// fingerprint/hotspot.
	FWin32CheapKey Key;
	Key.bValid = true;
	Key.Generation = Gen;
	Key.Phase = Phase;
	Key.Kind = Observation.Kind;
	Key.HandleId = reinterpret_cast<uint64>(Observation.Handle);
	Key.OwnerWindow = reinterpret_cast<uint64>(Observation.OwnerWindow);
	Key.ScalePercent = Observation.ScalePercent;
	Key.Dpi = Observation.Dpi;
	Key.BridgeEpoch = Observation.ClientBridgeEpoch;
	Key.CommitSeq = Observation.ClientCommitSeq;
	Key.NativeMessage = Observation.NativeMessage;
	Key.bShowing = bShowing;
	Key.bShowingValid = bShowingValid;
	Key.bResolverHidden = Observation.bResolverHidden;

	// Mark that an owned CUSTOM was OBSERVED this generation, at observation time --
	// before the gate, the fingerprint, or the emit. This is what the baseline guard
	// keys on, so a fallback seen while a CUSTOM's emit is deferred (fingerprint
	// retrying) is still treated as a fallback.
	if (Observation.Kind == AC_CURSOR_CERT_WIN32_KIND_CUSTOM)
	{
		GWin32CustomObservedThisGen = true;
	}

	// Step 3: baseline vs fallback. A WINDOWS observation before any CUSTOM has been
	// OBSERVED this generation is a leading desktop baseline, not a fallback -- drop
	// it, or the evaluator's "non-terminal WINDOWS" rule would flag the initial cursor.
	if (Observation.Kind == AC_CURSOR_CERT_WIN32_KIND_WINDOWS &&
		!GWin32CustomObservedThisGen)
	{
		return;
	}
	// Step 2 (gate): skip only when the observation is unchanged AND the handle's
	// fingerprint has settled -- a retry-pending handle must fall through so its
	// extraction is retried rather than pinned unverified forever.
	// A WM_SETCURSOR observation is a decision seam, not a periodic state sample.
	// Record every such dispatch even when the resolved state is unchanged; otherwise
	// coalescing can erase the only proof that the native handler ran.
	if (Observation.NativeMessage == 0u &&
		Key.Equals(GWin32AcceptedKey) && Win32HandleSettled(Observation.Handle))
	{
		return;
	}

	// Step 4: fingerprint (GDI only on a cache miss / retry).
	const FWin32Fingerprint Fp = GetOrExtractFingerprint(Observation.Handle);

	// A CUSTOM whose fingerprint extraction failed but has retries remaining must NOT
	// be emitted yet: a coalesced invalid CUSTOM would linger in the ring and the
	// evaluator would reject the whole run (status 2) even after a later retry
	// succeeds. Defer until the handle settles -- a success emits the verified event,
	// exhaustion emits one honest unverified event (a persistent GDI failure IS a
	// status-2 run). A WINDOWS/NONE frame is emitted regardless: its fingerprint is
	// not graded, and a transient fallback must be recorded promptly.
	if (Observation.Kind == AC_CURSOR_CERT_WIN32_KIND_CUSTOM && !Fp.bOk &&
		!Win32HandleSettled(Observation.Handle))
	{
		return;
	}

	// Step 5: emit.
	const uint64 Now = NowNs();
	AcCursorCertEvent* Event = GWriter.Begin(AC_CURSOR_CERT_BOUNDARY_WIN32, Now);
	if (Event == nullptr) return;
	Event->cursor_type = Observation.Kind;
	Event->handle_id = reinterpret_cast<uint64>(Observation.Handle);
	Event->fingerprint = Fp.Hash;
	Event->hotspot_x = Fp.HotspotX;
	Event->hotspot_y = Fp.HotspotY;
	Event->owner_window = reinterpret_cast<uint64>(Observation.OwnerWindow);
	Event->scale_percent = Observation.ScalePercent;
	Event->dpi = Observation.Dpi;
	Event->native_message = Observation.NativeMessage;
	// The same (bridge_epoch, commit_seq) client join the UE resolution carries.
	Event->bridge_epoch = Observation.ClientBridgeEpoch;
	Event->commit_seq = Observation.ClientCommitSeq;
	if (bShowingValid)
	{
		Event->event_flags |= AC_CURSOR_CERT_EVENT_WIN32_SHOWING_VALID;
		if (bShowing) Event->event_flags |= AC_CURSOR_CERT_EVENT_VISIBLE;
	}
	if (Fp.bOk) Event->event_flags |= AC_CURSOR_CERT_EVENT_WIN32_FINGERPRINT_VALID;
	// A resolver-verified NONE sentinel: the resolver decided hidden. This bit keeps it
	// from being read as OS-verified-hidden (which SetShowMouseCursor does not guarantee).
	if (Observation.bResolverHidden)
	{
		Event->event_flags |= AC_CURSOR_CERT_EVENT_WIN32_RESOLVER_HIDDEN;
	}

	// Step 6: commit; update the accepted key only when the observation was actually
	// recorded (opened or coalesced), never on a drop. The CUSTOM-observed marker is
	// set earlier at observation time, so it is not touched here.
	if (GWriter.Commit(Now) != AC_CURSOR_CERT_COMMIT_DROPPED)
	{
		GWin32AcceptedKey = Key;
	}
#else
	(void)Observation;
#endif
}

void AcCursorCertUe_ObserveOwnership(const FAcCursorCertOwnershipObs& Observation)
{
#if PLATFORM_WINDOWS
	if (!GEnabled) return;
	FCostScope CostScope;

	// Step 1: ONE atomic gen+phase snapshot for the skip decision (never mixes a
	// generation and a phase read from two different control records).
	uint32 Gen = 0u, Phase = 0u;
	if (!GWriter.CurrentGenerationAndPhase(Gen, Phase)) return;

	// Candidate key: the full observation + generation + phase.
	FOwnershipKey Key;
	Key.bValid = true;
	Key.Generation = Gen;
	Key.Phase = Phase;
	Key.OwnerWindow = Observation.OwnerWindow;
	Key.PointerWindow = Observation.PointerWindow;
	Key.PointerX = Observation.PointerX;
	Key.PointerY = Observation.PointerY;
	Key.RectLeft = Observation.RectLeft;
	Key.RectTop = Observation.RectTop;
	Key.RectRight = Observation.RectRight;
	Key.RectBottom = Observation.RectBottom;
	Key.SlateHitPath = Observation.SlateHitPath;
	Key.CaptureOwner = Observation.CaptureOwner;
	Key.ViewportGeneration = Observation.ViewportGeneration;
	Key.bOriginalView = Observation.bOriginalView;
	Key.bOriginalViewSettled = Observation.bOriginalViewSettled;
	Key.bHiddenHit = Observation.bHiddenHit;
	Key.bSampleValid = Observation.bSampleValid;
	Key.bCaptured = Observation.bCaptured;
	Key.bNonClient = Observation.bNonClient;
	Key.bInventoryDragActive = Observation.bInventoryDragActive;
	Key.bExternalDragActive = Observation.bExternalDragActive;
	Key.bShortcutDragActive = Observation.bShortcutDragActive;
	Key.bViewportAttached = Observation.bViewportAttached;
	Key.bPointerInside = Observation.bPointerInside;
	Key.bApplicationActive = Observation.bApplicationActive;
	Key.bCustomInstalled = Observation.bCustomInstalled;
	Key.bStandardShapesOverridden = Observation.bStandardShapesOverridden;
	Key.bWindowsClassOverridden = Observation.bWindowsClassOverridden;
	Key.bSoftwareCursorCaptured = Observation.bSoftwareCursorCaptured;
	Key.bControllerVisibilityCaptured = Observation.bControllerVisibilityCaptured;
	Key.bSettingsShellActive = Observation.bSettingsShellActive;
	Key.bDragCursorLeaseWinning = Observation.bDragCursorLeaseWinning;
	Key.BridgeEpoch = Observation.ClientBridgeEpoch;
	Key.CommitSeq = Observation.ClientCommitSeq;

	// Step 2: change-gate. Silent in steady state.
	if (Key.Equals(GOwnershipAcceptedKey)) return;

	// Step 3: Begin -- its own single ReadControl stamps the AUTHORITATIVE
	// scenario_generation/phase/scenario_id on the scratch event.
	const uint64 Now = NowNs();
	AcCursorCertEvent* Event = GWriter.Begin(AC_CURSOR_CERT_BOUNDARY_OWNERSHIP, Now);
	if (Event == nullptr) return;
	Event->owner_window = Observation.OwnerWindow;
	Event->pointer_window = Observation.PointerWindow;
	Event->hotspot_x = Observation.PointerX;
	Event->hotspot_y = Observation.PointerY;
	Event->rect_left = Observation.RectLeft;
	Event->rect_top = Observation.RectTop;
	Event->rect_right = Observation.RectRight;
	Event->rect_bottom = Observation.RectBottom;
	Event->slate_hit_path = Observation.SlateHitPath;
	Event->capture_owner = Observation.CaptureOwner;
	Event->viewport_generation = Observation.ViewportGeneration;
	Event->bridge_epoch = Observation.ClientBridgeEpoch;
	Event->commit_seq = Observation.ClientCommitSeq;
	if (Observation.bOriginalView) Event->ownership_flags |= AC_CURSOR_CERT_OWNERSHIP_ORIGINAL_VIEW;
	if (Observation.bOriginalViewSettled) Event->ownership_flags |= AC_CURSOR_CERT_OWNERSHIP_ORIGINAL_VIEW_SETTLED;
	if (Observation.bSampleValid) Event->ownership_flags |= AC_CURSOR_CERT_OWNERSHIP_SAMPLE_VALID;
	if (Observation.bHiddenHit) Event->event_flags |= AC_CURSOR_CERT_EVENT_HIDDEN_HIT;
	if (Observation.bCaptured) Event->event_flags |= AC_CURSOR_CERT_EVENT_CAPTURED;
	if (Observation.bNonClient) Event->event_flags |= AC_CURSOR_CERT_EVENT_NONCLIENT;
	if (Observation.bInventoryDragActive)
	{
		Event->ownership_flags |= AC_CURSOR_CERT_OWNERSHIP_INVENTORY_DRAG_ACTIVE;
	}
	if (Observation.bExternalDragActive)
	{
		Event->ownership_flags |= AC_CURSOR_CERT_OWNERSHIP_EXTERNAL_DRAG_ACTIVE;
	}
	if (Observation.bShortcutDragActive)
	{
		Event->ownership_flags |= AC_CURSOR_CERT_OWNERSHIP_SHORTCUT_DRAG_ACTIVE;
	}
	Event->ownership_flags |= AC_CURSOR_CERT_OWNERSHIP_LIFECYCLE_STATE_VALID;
	if (Observation.bViewportAttached)
	{
		Event->ownership_flags |= AC_CURSOR_CERT_OWNERSHIP_VIEWPORT_ATTACHED;
	}
	if (Observation.bPointerInside)
	{
		Event->ownership_flags |= AC_CURSOR_CERT_OWNERSHIP_POINTER_INSIDE;
	}
	if (Observation.bApplicationActive)
	{
		Event->ownership_flags |= AC_CURSOR_CERT_OWNERSHIP_APPLICATION_ACTIVE;
	}
	if (Observation.bCustomInstalled)
	{
		Event->ownership_flags |= AC_CURSOR_CERT_OWNERSHIP_CUSTOM_INSTALLED;
	}
	if (Observation.bStandardShapesOverridden)
	{
		Event->ownership_flags |= AC_CURSOR_CERT_OWNERSHIP_STANDARD_SHAPES_OVERRIDDEN;
	}
	if (Observation.bWindowsClassOverridden)
	{
		Event->ownership_flags |= AC_CURSOR_CERT_OWNERSHIP_WINDOWS_CLASS_OVERRIDDEN;
	}
	if (Observation.bSoftwareCursorCaptured)
	{
		Event->ownership_flags |= AC_CURSOR_CERT_OWNERSHIP_SOFTWARE_CURSOR_CAPTURED;
	}
	if (Observation.bControllerVisibilityCaptured)
	{
		Event->ownership_flags |=
			AC_CURSOR_CERT_OWNERSHIP_CONTROLLER_VISIBILITY_CAPTURED;
	}
	if (Observation.bSettingsShellActive)
	{
		Event->ownership_flags |= AC_CURSOR_CERT_OWNERSHIP_SETTINGS_SHELL_ACTIVE;
	}
	if (Observation.bDragCursorLeaseWinning)
	{
		Event->ownership_flags |= AC_CURSOR_CERT_OWNERSHIP_DRAG_CURSOR_LEASE;
	}

	// Step 4: commit; on accept, store the accepted key from the SCRATCH EVENT's
	// stamped gen/phase (Begin's authoritative snapshot) -- so a phase/generation
	// transition that raced between step 1 and Begin is revalidated next frame.
	const AcCursorCertCommit Result = GWriter.Commit(Now);
	if (Result != AC_CURSOR_CERT_COMMIT_DROPPED)
	{
		Key.Generation = Event->scenario_generation;
		Key.Phase = Event->phase;
		GOwnershipAcceptedKey = Key;
		if (Result == AC_CURSOR_CERT_COMMIT_OPENED) ++GOwnershipRunsOpened;
	}
#else
	(void)Observation;
#endif
}
