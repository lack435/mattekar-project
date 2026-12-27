#include "AcNativeSessionWorker.h"

#include "AcCore/AcDatContainer.h"
#include "AcNativeSession.h"
#include "Misc/ScopeLock.h"

static uint32 BarberBodyKey(const std::map<uint32_t, int32_t>& Properties, uint32 Key)
{
	const auto Found = Properties.find(Key);
	return Found != Properties.end() && Found->second > 0 ? static_cast<uint32>(Found->second) : 0u;
}

void FAcNativeSessionWorker::ObserveBarber(const uint8* Data, size_t Size)
{
	AcCore::FStartBarberEvent Event;
	if (!AcCore::DecodeStartBarber(Data, Size, Event) || Event.Envelope.ObjectId != PlayerId)
	{
		return;
	}
	const uint32 PreviousSequence = Barber.Session.seq;
	const uint32 Generation = AcBridge_CraftingSeqNext(Barber.Session.session_generation);
	Barber = {};
	Barber.Session.seq = PreviousSequence;
	Barber.Session.schema = AC_BARBER_SCHEMA;
	Barber.Session.flags = AC_BARBER_SESSION_VALID | AC_BARBER_SESSION_OPEN;
	Barber.Session.session_generation = Generation;
	BarberServerAppearance = Event.Appearance;
	BarberAppearance = Event.Appearance;
	BarberPreservedFields = 0u;
	if (const auto& Qualities = WorldState.GetQualities())
	{
		const auto& Integers = Qualities->Properties.Integers.Entries;
		Barber.Session.heritage_key = BarberBodyKey(Integers, 188u);
		Barber.Session.gender_key = BarberBodyKey(Integers, 113u);
	}
	if (!BarberPortal)
	{
		TUniquePtr<AcCore::FDatContainer> Portal = MakeUnique<AcCore::FDatContainer>();
		if (Portal->Open(std::filesystem::path(*DatDirectory) / L"client_portal.dat"))
		{
			BarberPortal = MoveTemp(Portal);
		}
	}
	if (BarberPortal && BarberCatalog.Load(*BarberPortal, Barber.Session.heritage_key, Barber.Session.gender_key))
	{
		Barber.Choices = BarberCatalog.GetCounts();
		Barber.Session.option_mask = BarberCatalog.HasBodyOption() ? 1u : 0u;
		uint32 UnmatchedFields = 0u;
		const AcCore::FBarberLook InitialLook = BarberCatalog.Resolve(Event.Appearance, &UnmatchedFields);
		Barber.bReady = BuildBarberLook(InitialLook, UnmatchedFields);
	}
	if (!Barber.bReady)
	{
		PostGameplayNotice(TEXT("The barber's appearance choices are unavailable."));
	}
	PublishBarber();
}

bool FAcNativeSessionWorker::BuildBarberLook(const AcCore::FBarberLook& Look, uint32 PreservedFields)
{
	AcCore::FBarberAppearance NextAppearance;
	AcCore::FBarberPreview NextPreview;
	if (!BarberPortal || !BarberCatalog.Build(Look, NextAppearance, NextPreview, &BarberServerAppearance, PreservedFields))
	{
		return false;
	}
	BarberCatalog.ComposePalette(*BarberPortal, NextPreview);
	BarberAppearance = NextAppearance;
	BarberPreservedFields = PreservedFields;
	Barber.Look = Look;
	Barber.Preview = MoveTemp(NextPreview);
	Barber.SetupId = NextAppearance.SetupId;
	Barber.Session.option_state = Look.bBodyOption ? 1u : 0u;
	return true;
}

static uint32* BarberChoice(AcCore::FBarberLook& Look, uint32 Target)
{
	switch (Target)
	{
	case AC_PREWORLD_CREATION_OPTION_HAIR_STYLE: return &Look.HairStyle;
	case AC_PREWORLD_CREATION_OPTION_EYES: return &Look.Eyes;
	case AC_PREWORLD_CREATION_OPTION_NOSE: return &Look.Nose;
	case AC_PREWORLD_CREATION_OPTION_MOUTH: return &Look.Mouth;
	case AC_PREWORLD_CREATION_OPTION_HAIR_COLOR: return &Look.HairColor;
	case AC_PREWORLD_CREATION_OPTION_EYE_COLOR: return &Look.EyeColor;
	default: return nullptr;
	}
}

static bool EditBarberLook(AcCore::FBarberLook& Look, const AcBarberRequest& Request)
{
	switch (Request.operation)
	{
	case AC_BARBER_OP_CHOOSE:
		if (uint32* Choice = BarberChoice(Look, Request.target); Choice && Request.value >= 0)
		{
			*Choice = static_cast<uint32>(Request.value);
			return true;
		}
		return false;
	case AC_BARBER_OP_SHADE:
		if (Request.target == AC_BARBER_SHADE_SKIN || Request.target == AC_BARBER_SHADE_HAIR)
		{
			double& Shade = Request.target == AC_BARBER_SHADE_SKIN ? Look.SkinShade : Look.HairShade;
			Shade = Request.shade;
			return true;
		}
		return false;
	case AC_BARBER_OP_OPTION:
		if (Request.target == 0u && (Request.value == 0 || Request.value == 1))
		{
			Look.bBodyOption = Request.value != 0;
			return true;
		}
		return false;
	default:
		return false;
	}
}

static uint32 BarberEditedFieldMask(const AcBarberRequest& Request)
{
	switch (Request.operation)
	{
	case AC_BARBER_OP_CHOOSE:
		switch (Request.target)
		{
		case AC_PREWORLD_CREATION_OPTION_HAIR_STYLE: return AcCore::BarberField::HairStyle;
		case AC_PREWORLD_CREATION_OPTION_EYES: return AcCore::BarberField::Eyes;
		case AC_PREWORLD_CREATION_OPTION_NOSE: return AcCore::BarberField::Nose;
		case AC_PREWORLD_CREATION_OPTION_MOUTH: return AcCore::BarberField::Mouth;
		case AC_PREWORLD_CREATION_OPTION_HAIR_COLOR: return AcCore::BarberField::HairPalette;
		case AC_PREWORLD_CREATION_OPTION_EYE_COLOR: return AcCore::BarberField::EyePalette;
		default: return AcCore::BarberField::None;
		}
	case AC_BARBER_OP_SHADE:
		return Request.target == AC_BARBER_SHADE_SKIN ? AcCore::BarberField::SkinPalette
			: Request.target == AC_BARBER_SHADE_HAIR ? AcCore::BarberField::HairPalette
			: AcCore::BarberField::None;
	default:
		return AcCore::BarberField::None;
	}
}

void FAcNativeSessionWorker::ApplyBarberRequest(const AcBarberRequest& Request)
{
	if (Request.session_generation != Barber.Session.session_generation || !(Barber.Session.flags & AC_BARBER_SESSION_OPEN))
	{
		return;
	}
	bool bApplied = false;
	if (Request.operation == AC_BARBER_OP_CANCEL)
	{
		Barber.Session.flags &= ~AC_BARBER_SESSION_OPEN;
		bApplied = true;
	}
	else if (Barber.bReady && Request.operation == AC_BARBER_OP_APPLY)
	{
		const uint32 Sequence = LastActionSequence.load() + 1u;
		bApplied = SendGameAction(Sequence, AcCore::EncodeFinishBarber(Sequence, BarberAppearance));
		if (bApplied)
		{
			Barber.Session.flags &= ~AC_BARBER_SESSION_OPEN;
		}
	}
	else if (Barber.bReady)
	{
		AcCore::FBarberLook Next = Barber.Look;
		const bool bOptionOffered = Request.operation != AC_BARBER_OP_OPTION || Barber.Session.option_mask;
		const uint32 NextPreserved = BarberPreservedFields & ~BarberEditedFieldMask(Request);
		bApplied = bOptionOffered && EditBarberLook(Next, Request) && BuildBarberLook(Next, NextPreserved);
	}
	Barber.Session.last_request_seq = Request.publish_seq;
	Barber.Session.last_result = bApplied ? AC_BARBER_RESULT_APPLIED : AC_BARBER_RESULT_REFUSED;
	PublishBarber();
}

void FAcNativeSessionWorker::PublishBarber()
{
	Barber.Session.seq = AcBridge_CraftingSeqNext(Barber.Session.seq);
	FScopeLock Lock(&UpdateMutex);
	BarberSnapshot = Barber;
}

bool FAcNativeSessionWorker::CopyBarber(uint32& InOutRevision, FAcNativeBarberState& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	if (!BarberSnapshot.Session.seq || BarberSnapshot.Session.seq == InOutRevision)
	{
		return false;
	}
	Out = BarberSnapshot;
	InOutRevision = Out.Session.seq;
	return true;
}

bool FAcNativeSessionWorker::RequestBarber(AcBarberRequest Request, uint32& OutSequence)
{
	FScopeLock Lock(&UpdateMutex);
	OutSequence = 0u;
	const AcBarberSession& Session = BarberSnapshot.Session;
	if (Request.session_generation != Session.session_generation || !(Session.flags & AC_BARBER_SESSION_OPEN))
	{
		return false;
	}
	Request.publish_seq = AcBridge_CraftingSeqNext(BarberRequestSequence);
	if (GameplayCommands.Enqueue(Request) != EAcNativeGameplayResult::Queued)
	{
		return false;
	}
	BarberRequestSequence = Request.publish_seq;
	OutSequence = Request.publish_seq;
	return true;
}

bool FAcNativeSession::CopyBarber(uint32& InOutRevision, FAcNativeBarberState& Out) const
{
	return Worker && Worker->CopyBarber(InOutRevision, Out);
}

bool FAcNativeSession::RequestBarber(const AcBarberRequest& Request, uint32& OutSequence)
{
	OutSequence = 0u;
	return Worker && Worker->RequestBarber(Request, OutSequence);
}
