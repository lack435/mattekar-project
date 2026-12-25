#include "AcNativeSpeakerMarker.h"

#include "AcCore/AcPlayerDescription.h"

namespace AcNativeSpeakerMarker
{
	bool IsOlthoi(const std::optional<AcCore::FPlayerDescriptionQualities>& Qualities)
	{
		if (!Qualities)
		{
			return false;
		}
		constexpr uint32 HeritageProperty = 188;
		constexpr int32 OlthoiHeritage = 12;
		constexpr int32 OlthoiAcidHeritage = 13;
		const std::map<uint32_t, int32_t>& Integers = Qualities->Properties.Integers.Entries;
		const auto Heritage = Integers.find(HeritageProperty);
		return Heritage != Integers.end() &&
			(Heritage->second == OlthoiHeritage || Heritage->second == OlthoiAcidHeritage);
	}

	EAcNativeSpeakerMarker Take(FString& InOutName)
	{
		const EAcNativeSpeakerMarker Marker = InOutName.Contains(TEXT("^")) ? EAcNativeSpeakerMarker::Understood :
			InOutName.Contains(TEXT("&")) ? EAcNativeSpeakerMarker::Olthoi : EAcNativeSpeakerMarker::None;
		const TCHAR Mark = Marker == EAcNativeSpeakerMarker::Understood ? TEXT('^') : TEXT('&');
		while (!InOutName.IsEmpty() && InOutName[InOutName.Len() - 1] == Mark)
		{
			InOutName.LeftChopInline(1, EAllowShrinking::No);
		}
		return Marker;
	}

	bool IsGarbled(EAcNativeSpeakerMarker Marker, const std::optional<AcCore::FPlayerDescriptionQualities>& Listener)
	{
		if (Marker == EAcNativeSpeakerMarker::Understood ||
			(Marker == EAcNativeSpeakerMarker::Olthoi) == IsOlthoi(Listener))
		{
			return false;
		}
		if (!Listener)
		{
			return true;
		}
		constexpr uint32 SuppressGarbleProperty = 0x81u;
		const std::map<uint32_t, int32_t>& Flags = Listener->Properties.WireBooleans.Entries;
		const auto SuppressGarble = Flags.find(SuppressGarbleProperty);
		return SuppressGarble == Flags.end() || SuppressGarble->second == 0;
	}

	const TCHAR* GetGesture(bool bOlthoiSpeaker, uint32 Choice)
	{
		static const TCHAR* const OlthoiGestures[GestureCount] = {
			TEXT("glares menacingly."),
			TEXT("clicks its pincers together in anticipation of destruction."),
			TEXT("screeches in a horrible fashion."),
			TEXT("lets out a maddening series of clicks and hisses."),
			TEXT("surveys the area as acid drips from its mandibles."),
			TEXT("hisses some kind of threat."),
			TEXT("calls out searching for other Olthoi."),
			TEXT("cries out to indicate to its kin that prey is near."),
			TEXT("casts about looking for victims."),
			TEXT("prepares to hunt enemies of the queen."),
		};
		static const TCHAR* const HumanGestures[GestureCount] = {
			TEXT("cowers in fear."),
			TEXT("calls out for help and prepares to fight you."),
			TEXT("seems startled to see Olthoi."),
			TEXT("cries out to warn others that Olthoi are present."),
			TEXT("surveys the area with weapons at the ready."),
			TEXT("regards you warily."),
			TEXT("lets out a battle cry as a challenge."),
			TEXT("goes into a defensive posture at the sight of you."),
			TEXT("seems to be looking for an escape route."),
			TEXT("gestures a challenge to you."),
		};
		return (bOlthoiSpeaker ? OlthoiGestures : HumanGestures)[Choice % GestureCount];
	}

	void Garble(FAcNativeGameplayText& InOutText, uint32 Choice)
	{
		InOutText.Text = InOutText.SpeakerName + TEXT(" ") +
			GetGesture(InOutText.SpeakerMarker == EAcNativeSpeakerMarker::Olthoi, Choice);
		InOutText.SpeakerStart = InOutText.SpeakerName.IsEmpty() ? INDEX_NONE : 0;
		InOutText.bSpeech = false;
		InOutText.bDirect = false;
		InOutText.bRangedSpeech = false;
		InOutText.Emote = EAcNativeEmote::None;
	}
}
