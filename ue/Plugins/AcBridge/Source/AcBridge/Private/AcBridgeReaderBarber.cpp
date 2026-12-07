// v139 (#2903): the barber session, read for UE; requests go through FAcBridgeInputWriter::SubmitBarberRequest.

#include "AcBridgeReader.h"

#include "AcLobbyDomain.h"
#include "AcLobbyNativeBarber.h"
#include "AcNativeBarberState.h"
#include "HAL/PlatformMisc.h"

static void DecodeBarberSession(const AcBarberSession& Copy, uint32 BridgeEpoch, FAcBarberSessionState& Out)
{
	Out = {};
	Out.bValid = (Copy.flags & AC_BARBER_SESSION_VALID) != 0u;
	Out.bOpen = Out.bValid && (Copy.flags & AC_BARBER_SESSION_OPEN) != 0u;
	Out.BridgeEpoch = BridgeEpoch;
	Out.SessionGeneration = Copy.session_generation;
	Out.HeritageKey = Copy.heritage_key;
	Out.GenderKey = Copy.gender_key;
	const uint32 KnownOptions = (1u << AC_BARBER_OPTION_MAX) - 1u;
	Out.OptionMask = Copy.option_mask & KnownOptions;
	Out.OptionState = Copy.option_state & KnownOptions;
	Out.LastRequestSeq = Copy.last_request_seq;
	Out.LastResult = Copy.last_result;
}

bool FAcBridgeReader::ReadBarberSession(uint32& InOutSeq, FAcBarberSessionState& Out) const
{
	if (Shared == nullptr || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	const AcBarberSession& Session = Shared->barber.session;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq = Session.seq;
		if (Seq == 0u || (Seq & 1u) != 0u)
		{
			continue;
		}
		if (Seq == InOutSeq)
		{
			return false;
		}
		FPlatformMisc::MemoryBarrier();
		const AcBarberSession Copy = Session;
		FPlatformMisc::MemoryBarrier();
		if (Session.seq != Seq)
		{
			continue;
		}
		InOutSeq = Seq;
		if (Copy.schema != AC_BARBER_SCHEMA)
		{
			return false;
		}
		DecodeBarberSession(Copy, Copy.bridge_epoch, Out);
		return true;
	}
	return false;
}

static void ProjectBarberCatalog(const FAcNativeBarberState& Native, uint32 Epoch, FAcPreWorldCreationCatalogState& Out)
{
	Out.bValid = true;
	Out.bComplete = true;
	Out.bBarber = true;
	Out.Flags = AC_PREWORLD_CREATION_CATALOG_VALID | AC_PREWORLD_CREATION_CATALOG_COMPLETE |
		AC_PREWORLD_CREATION_CATALOG_BARBER;
	Out.BridgeEpoch = Epoch;
	Out.Generation = Native.Session.session_generation;
	const auto AddOptions = [&](uint32 Kind, uint32 Count)
	{
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			FAcPreWorldCreationOptionState& Option = Out.Options.AddDefaulted_GetRef();
			Option.Kind = Kind;
			Option.NativeIndex = Index;
			Option.HeritageKey = Native.Session.heritage_key;
			Option.GenderKey = Native.Session.gender_key;
		}
	};
	AddOptions(AC_PREWORLD_CREATION_OPTION_HAIR_STYLE, Native.Choices.HairStyle);
	AddOptions(AC_PREWORLD_CREATION_OPTION_EYES, Native.Choices.Eyes);
	AddOptions(AC_PREWORLD_CREATION_OPTION_NOSE, Native.Choices.Nose);
	AddOptions(AC_PREWORLD_CREATION_OPTION_MOUTH, Native.Choices.Mouth);
	AddOptions(AC_PREWORLD_CREATION_OPTION_HAIR_COLOR, Native.Choices.HairColor);
	AddOptions(AC_PREWORLD_CREATION_OPTION_EYE_COLOR, Native.Choices.EyeColor);
}

static void ProjectBarberPreview(const FAcNativeBarberState& Native, FAcPreWorldCreationStateState& Out)
{
	for (const AcCore::FAnimationPartChange& Part : Native.Preview.Parts.AnimationPartChanges)
	{
		Out.PartSwaps.Add({0, Part.PartIndex, Part.PartId, 0, 0, 0});
	}
	const std::vector<AcCore::FTextureMapChange>& Changes = Native.Preview.Parts.TextureChanges;
	Out.PartTextureChanges.Append(Changes.data(), static_cast<int32>(Changes.size()));
	const std::vector<uint32_t>& Colors = Native.Preview.PaletteColors;
	if (Colors.empty() || Colors.size() > AC_PALETTE_MAX_COLORS)
	{
		return;
	}
	AcPalette& Palette = Out.Palettes.AddDefaulted_GetRef();
	Palette = {};
	Palette.base_did = Native.Preview.Parts.PaletteId;
	Palette.num_colors = static_cast<uint32>(Colors.size());
	FMemory::Memcpy(Palette.colors, Colors.data(), Colors.size() * sizeof(uint32));
	for (const AcPartSwap& Part : Out.PartSwaps)
	{
		Out.PaletteShifts.Add({0, Part.part_index, 0});
	}
}

bool FAcBridgeReader::ReadNativeBarber(uint32& InOutSeq, FAcBarberSessionState& OutSession,
	FAcPreWorldCreationCatalogState& OutCatalog, FAcPreWorldCreationStateState& OutState) const
{
	FAcNativeBarberState Native;
	if (!NativeEpoch || !NativeLobby || !AcLobbyNativeBarber::CopyBarber(*NativeLobby, InOutSeq, Native))
	{
		return false;
	}
	DecodeBarberSession(Native.Session, NativeEpoch, OutSession);
	OutCatalog = {};
	OutState = {};
	if (!Native.bReady || !OutSession.bOpen)
	{
		return true;
	}
	ProjectBarberCatalog(Native, NativeEpoch, OutCatalog);
	OutState.bValid = true;
	OutState.bComplete = true;
	OutState.bBarber = true;
	OutState.bPreviewValid = Native.SetupId != 0u;
	OutState.Flags = AC_PREWORLD_CREATION_STATE_VALID | AC_PREWORLD_CREATION_STATE_COMPLETE |
		AC_PREWORLD_CREATION_STATE_BARBER;
	OutState.BridgeEpoch = NativeEpoch;
	OutState.CatalogGeneration = Native.Session.session_generation;
	OutState.StateGeneration = Native.Session.seq;
	OutState.PreviewSetupId = Native.SetupId;
	OutState.Echo.heritage_key = Native.Session.heritage_key;
	OutState.Echo.gender_key = Native.Session.gender_key;
	OutState.Echo.hair_style_index = static_cast<int32>(Native.Look.HairStyle);
	OutState.Echo.eyes_index = static_cast<int32>(Native.Look.Eyes);
	OutState.Echo.nose_index = static_cast<int32>(Native.Look.Nose);
	OutState.Echo.mouth_index = static_cast<int32>(Native.Look.Mouth);
	OutState.Echo.hair_color_index = static_cast<int32>(Native.Look.HairColor);
	OutState.Echo.eye_color_index = static_cast<int32>(Native.Look.EyeColor);
	OutState.Echo.skin_shade = static_cast<float>(Native.Look.SkinShade);
	OutState.Echo.hair_shade = static_cast<float>(Native.Look.HairShade);
	ProjectBarberPreview(Native, OutState);
	return true;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeBarberPartTexturesTest,
	"Mattekar.UI.Barber.NativePartTextures", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeBarberPartTexturesTest::RunTest(const FString&)
{
	FAcNativeBarberState Native;
	Native.Preview.Parts.TextureChanges = {{0, 0x05000001, 0x05000002}, {1, 0x05000001, 0x05000003}};
	FAcPreWorldCreationStateState Projected;
	ProjectBarberPreview(Native, Projected);
	if (!TestEqual(TEXT("both Barber remaps reach the preview"), Projected.PartTextureChanges.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("first part"), Projected.PartTextureChanges[0].PartIndex, uint8(0));
	TestEqual(TEXT("first part's replacement"), Projected.PartTextureChanges[0].NewTextureId, 0x05000002u);
	TestEqual(TEXT("second part"), Projected.PartTextureChanges[1].PartIndex, uint8(1));
	TestEqual(TEXT("second part's replacement"), Projected.PartTextureChanges[1].NewTextureId, 0x05000003u);
	return true;
}
#endif
