#include "AcFeedback.h"

#include "Algo/Reverse.h"
#include "Dom/JsonObject.h"
#include "ImageUtils.h"
#include "Internationalization/Regex.h"
#include "Misc/Char.h"
#include "Misc/DateTime.h"
#include "Misc/Guid.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

bool AcFeedback::ParseDsn(const FString& Text, FDsn& OutDsn)
{
	FDsn Dsn;
	FString Rest = Text.TrimStartAndEnd();
	int32 SchemeEnd = INDEX_NONE;
	if (!Rest.FindChar(TEXT(':'), SchemeEnd) || !Rest.Mid(SchemeEnd, 3).Equals(TEXT("://")))
	{
		return false;
	}
	Dsn.Scheme = Rest.Left(SchemeEnd).ToLower();
	if (Dsn.Scheme != TEXT("https") && Dsn.Scheme != TEXT("http"))
	{
		return false;
	}
	Rest.RightChopInline(SchemeEnd + 3);
	int32 At = INDEX_NONE;
	if (!Rest.FindChar(TEXT('@'), At))
	{
		return false;
	}
	// A legacy DSN carries key:secret; only the public key is used.
	Dsn.PublicKey = Rest.Left(At);
	int32 Colon = INDEX_NONE;
	if (Dsn.PublicKey.FindChar(TEXT(':'), Colon))
	{
		Dsn.PublicKey.LeftInline(Colon);
	}
	Rest.RightChopInline(At + 1);
	int32 Slash = INDEX_NONE;
	if (!Rest.FindLastChar(TEXT('/'), Slash))
	{
		return false;
	}
	Dsn.ProjectId = Rest.Mid(Slash + 1);
	FString Authority = Rest.Left(Slash);
	// A DSN may carry a path before the project id (a Sentry behind a sub-path); this one never does.
	if (Authority.Contains(TEXT("/")))
	{
		return false;
	}
	if (Authority.FindChar(TEXT(':'), Colon))
	{
		const FString PortText = Authority.Mid(Colon + 1);
		if (PortText.IsEmpty() || !PortText.IsNumeric())
		{
			return false;
		}
		Dsn.Port = FCString::Atoi(*PortText);
		Authority.LeftInline(Colon);
	}
	Dsn.Host = Authority;
	auto IsPlain = [](const FString& Value, auto IsAllowed)
	{
		if (Value.IsEmpty())
		{
			return false;
		}
		for (const TCHAR Character : Value)
		{
			if (!IsAllowed(Character))
			{
				return false;
			}
		}
		return true;
	};
	if (!IsPlain(Dsn.PublicKey, [](TCHAR Character) { return FChar::IsAlnum(Character); }) ||
		!IsPlain(Dsn.ProjectId, [](TCHAR Character) { return FChar::IsDigit(Character); }) ||
		!IsPlain(Dsn.Host, [](TCHAR Character) { return FChar::IsAlnum(Character) || Character == TEXT('.') || Character == TEXT('-'); }) ||
		Dsn.Port < 0 || Dsn.Port > 65535)
	{
		return false;
	}
	OutDsn = MoveTemp(Dsn);
	return true;
}

FString AcFeedback::FDsn::EnvelopeUrl() const
{
	const FString PortText = Port > 0 ? FString::Printf(TEXT(":%d"), Port) : FString();
	return FString::Printf(TEXT("%s://%s%s/api/%s/envelope/"), *Scheme, *Host, *PortText, *ProjectId);
}

FString AcFeedback::FDsn::AuthHeader() const
{
	return FString::Printf(TEXT("Sentry sentry_version=7, sentry_client=mattekar-feedback/1, sentry_key=%s"), *PublicKey);
}

FText AcFeedback::ValidateMessage(const FString& Message)
{
	const int32 Length = Message.TrimStartAndEnd().Len();
	if (Length < MinimumMessageLength)
	{
		return FText::Format(NSLOCTEXT("MattekarFeedback", "TooShort", "Please write at least {0} characters."),
			FText::AsNumber(MinimumMessageLength));
	}
	if (Length > MaximumMessageLength)
	{
		return FText::Format(NSLOCTEXT("MattekarFeedback", "TooLong", "Please keep it under {0} characters."),
			FText::AsNumber(MaximumMessageLength));
	}
	return FText::GetEmpty();
}

void AcFeedback::FRedactor::Add(const FString& Value, const FString& Placeholder)
{
	// Any length counts: a two-letter Windows user is replaced too, as a whole word only.
	FString Trimmed = Value.TrimStartAndEnd();
	// A folder is matched with either slash and without its trailing one.
	while (Trimmed.EndsWith(TEXT("/")) || Trimmed.EndsWith(TEXT("\\")))
	{
		Trimmed.LeftChopInline(1);
	}
	TArray<FString> Forms{Trimmed};
	if (Trimmed.Contains(TEXT("/")) || Trimmed.Contains(TEXT("\\")))
	{
		Forms.AddUnique(Trimmed.Replace(TEXT("/"), TEXT("\\")));
		Forms.AddUnique(Trimmed.Replace(TEXT("\\"), TEXT("/")));
	}
	if (Trimmed.IsEmpty())
	{
		return;
	}
	for (FString& Form : Forms)
	{
		const bool bKnown = Values.ContainsByPredicate([&Form](const TPair<FString, FString>& Entry)
		{
			return Entry.Key.Equals(Form, ESearchCase::IgnoreCase);
		});
		if (!bKnown)
		{
			Values.Emplace(MoveTemp(Form), Placeholder);
		}
	}
	Values.StableSort([](const TPair<FString, FString>& Left, const TPair<FString, FString>& Right)
	{
		return Left.Key.Len() > Right.Key.Len();
	});
}

static bool IsWordCharacter(const TCHAR Character)
{
	return FChar::IsAlnum(Character) || Character == TEXT('_');
}

// Replaces Value (any case) where it is not part of a longer word.
static void ReplaceWholeWord(FString& Text, const FString& Value, const FString& Placeholder)
{
	int32 From = 0;
	while (From < Text.Len())
	{
		const int32 Found = Text.Find(Value, ESearchCase::IgnoreCase, ESearchDir::FromStart, From);
		if (Found == INDEX_NONE)
		{
			return;
		}
		const int32 End = Found + Value.Len();
		const bool bStartsWord = Found == 0 || !IsWordCharacter(Text[Found - 1]) || !IsWordCharacter(Value[0]);
		const bool bEndsWord = End >= Text.Len() || !IsWordCharacter(Text[End]) || !IsWordCharacter(Value[Value.Len() - 1]);
		if (bStartsWord && bEndsWord)
		{
			Text = Text.Left(Found) + Placeholder + Text.Mid(End);
			From = Found + Placeholder.Len();
		}
		else
		{
			From = Found + 1;
		}
	}
}

// Replaces every match of Pattern with what Replace returns for it (the match itself keeps it).
template <typename ReplaceType>
static FString ReplaceMatches(const FString& Text, const FRegexPattern& Pattern, ReplaceType Replace)
{
	FRegexMatcher Matcher(Pattern, Text);
	FString Out;
	int32 Copied = 0;
	while (Matcher.FindNext())
	{
		const int32 Begin = Matcher.GetMatchBeginning();
		const int32 End = Matcher.GetMatchEnding();
		Out += Text.Mid(Copied, Begin - Copied);
		Out += Replace(Matcher, Text.Mid(Begin, End - Begin));
		Copied = End;
	}
	if (Copied == 0)
	{
		return Text;
	}
	Out += Text.Mid(Copied);
	return Out;
}

// A valid IPv6 address, not a clock time (12:34:56) or a C++ scope (Type::Name): eight groups, or one "::" standing
// for the groups left out (fewer than eight then), each group one to four hex digits.
static bool LooksLikeIpv6(const FString& Match)
{
	const int32 Gap = Match.Find(TEXT("::"));
	const bool bCompressed = Gap != INDEX_NONE;
	if (bCompressed && Match.Find(TEXT("::"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Gap + 1) != INDEX_NONE)
	{
		return false;
	}
	TArray<FString> Groups;
	Match.ParseIntoArray(Groups, TEXT(":"), true);
	for (const FString& Group : Groups)
	{
		if (Group.Len() > 4)
		{
			return false;
		}
	}
	if (bCompressed)
	{
		// "::" alone is an address too (the unspecified one).
		return Groups.Num() < 8;
	}
	// Uncompressed: no empty group, so the match has exactly eight.
	int32 Colons = 0;
	for (const TCHAR Character : Match)
	{
		Colons += Character == TEXT(':') ? 1 : 0;
	}
	return Colons == 7 && Groups.Num() == 8;
}

FString AcFeedback::FRedactor::Redact(const FString& Text) const
{
	FString Out = Text;
	for (const TPair<FString, FString>& Entry : Values)
	{
		ReplaceWholeWord(Out, Entry.Key, Entry.Value);
	}
	// Any profile folder the values missed: another user's, or one written with a different drive letter.
	static const FRegexPattern UserFolder(TEXT("([A-Za-z]:[\\\\/](?:Users|Documents and Settings)[\\\\/])[^\\\\/\\r\\n\"'<>|]+"),
		ERegexPatternFlags::CaseInsensitive);
	Out = ReplaceMatches(Out, UserFolder, [](FRegexMatcher& Matcher, const FString& Match)
	{
		return Match.Left(Matcher.GetCaptureGroupEnding(1) - Matcher.GetMatchBeginning()) + TEXT("<user>");
	});
	static const FRegexPattern Email(TEXT("[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\\.[A-Za-z]{2,}"));
	Out = ReplaceMatches(Out, Email, [](FRegexMatcher&, const FString&) { return FString(TEXT("<email>")); });
	static const FRegexPattern Ipv4(TEXT("(?<![0-9.])(?:[0-9]{1,3}\\.){3}[0-9]{1,3}(?![0-9.])"));
	Out = ReplaceMatches(Out, Ipv4, [](FRegexMatcher&, const FString&) { return FString(TEXT("<ip>")); });
	static const FRegexPattern Ipv6(TEXT("(?<![0-9A-Za-z:])[0-9A-Fa-f]{0,4}(?::[0-9A-Fa-f]{0,4}){2,7}(?![0-9A-Za-z:])"));
	Out = ReplaceMatches(Out, Ipv6, [](FRegexMatcher&, const FString& Match)
	{
		return LooksLikeIpv6(Match) ? FString(TEXT("<ip>")) : Match;
	});
	return Out;
}

bool AcFeedback::FRedactor::ShouldDropLine(const FString& Line)
{
	// Lines that can carry a credential (the bug snapshot's own rule, AcBugSnapshot::TailLogLines).
	static const TCHAR* const PrivateWords[] = {TEXT("Command Line"), TEXT("password"), TEXT("token"), TEXT("credential")};
	for (const TCHAR* Word : PrivateWords)
	{
		if (Line.Contains(Word, ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	if (Line.Contains(TEXT(" -v "), ESearchCase::CaseSensitive))
	{
		return true;
	}
	// Chat (a Decal plugin's lines), character creation (the name typed), console commands and ac.Native.Say's
	// own result line, which both carry what a player said.
	static const TCHAR* const PrivateCategories[] = {TEXT("LogAcNativeDecal:"), TEXT("LogAcDecalHost:"),
		TEXT("LogAcNativeCreation:"), TEXT("LogAcNativeCharacterErrors:"), TEXT("Cmd:"), TEXT("ac.Native.Say")};
	for (const TCHAR* Category : PrivateCategories)
	{
		if (Line.Contains(Category, ESearchCase::CaseSensitive))
		{
			return true;
		}
	}
	return false;
}

TArray<FString> AcFeedback::FRedactor::RedactLog(const FString& LogText) const
{
	TArray<FString> Lines;
	LogText.ParseIntoArrayLines(Lines, true);
	TArray<FString> Kept;
	int32 Characters = 0;
	for (int32 Index = Lines.Num() - 1; Index >= 0 && Kept.Num() < MaximumLogLines; --Index)
	{
		const FString& Line = Lines[Index];
		if (ShouldDropLine(Line))
		{
			continue;
		}
		// Cut before redacting so a long line costs no more than a short one; redaction only shortens a
		// value or keeps its length within a few characters.
		FString Redacted = Redact(Line.Left(MaximumLogLineCharacters));
		if (Characters + Redacted.Len() + 1 > MaximumLogCharacters)
		{
			break;
		}
		Characters += Redacted.Len() + 1;
		Kept.Add(MoveTemp(Redacted));
	}
	Algo::Reverse(Kept);
	return Kept;
}

int64 AcFeedback::LocalUtcOffsetSeconds()
{
	// Rounded to the minute: the two clock reads are a moment apart.
	const double Seconds = (FDateTime::Now() - FDateTime::UtcNow()).GetTotalSeconds();
	return FMath::RoundToInt64(Seconds / 60.0) * 60;
}

int64 AcFeedback::LocalDayIndex(const int64 NowUnix, const int64 UtcOffsetSeconds)
{
	return FMath::FloorToInt64(static_cast<double>(NowUnix + UtcOffsetSeconds) / 86400.0);
}

int64 AcFeedback::SecondsUntilAllowed(const FSendHistory& History, const int64 NowUnix, const int64 UtcOffsetSeconds, bool& bOutDailyLimit)
{
	const int64 Today = LocalDayIndex(NowUnix, UtcOffsetSeconds);
	bOutDailyLimit = History.DayIndex == Today && History.SendsToday >= MaximumSendsPerDay;
	if (bOutDailyLimit)
	{
		// Until the player's next local midnight.
		return (Today + 1) * 86400 - UtcOffsetSeconds - NowUnix;
	}
	// A clock set back before the last send never makes the player wait longer than the minimum.
	if (History.LastSendUnix <= 0 || NowUnix < History.LastSendUnix)
	{
		return 0;
	}
	return FMath::Max<int64>(0, MinimumSecondsBetweenSends - (NowUnix - History.LastSendUnix));
}

void AcFeedback::RecordSend(FSendHistory& History, const int64 NowUnix, const int64 UtcOffsetSeconds)
{
	const int64 Today = LocalDayIndex(NowUnix, UtcOffsetSeconds);
	if (History.DayIndex != Today)
	{
		History.DayIndex = Today;
		History.SendsToday = 0;
	}
	++History.SendsToday;
	History.LastSendUnix = NowUnix;
}

bool AcFeedback::EncodeScreenshot(const TArray<FColor>& Pixels, const FIntPoint Size, FScreenshot& OutScreenshot)
{
	if (Size.X <= 0 || Size.Y <= 0 || Pixels.Num() < Size.X * Size.Y)
	{
		return false;
	}
	FScreenshot Shot;
	// Smaller and softer until it fits: a busy 1080p frame is about 400 KB at quality 85.
	static const TPair<int32, int32> Steps[] = {{MaximumScreenshotWidth, 85}, {MaximumScreenshotWidth, 70}, {1280, 70}, {960, 60}};
	for (const TPair<int32, int32>& Step : Steps)
	{
		const int32 Width = FMath::Min(Size.X, Step.Key);
		const int32 Height = FMath::Max(1, FMath::RoundToInt32(static_cast<double>(Size.Y) * Width / Size.X));
		if (Width == Size.X)
		{
			Shot.Pixels = Pixels;
			Shot.Pixels.SetNum(Size.X * Size.Y);
		}
		else
		{
			FImageUtils::ImageResize(Size.X, Size.Y, Pixels, Width, Height, Shot.Pixels, false);
		}
		Shot.Size = FIntPoint(Width, Height);
		TArray64<uint8> Jpeg;
		if (!FImageUtils::CompressImage(Jpeg, TEXT("jpg"), FImageView(Shot.Pixels.GetData(), Width, Height), Step.Value))
		{
			return false;
		}
		if (Jpeg.Num() <= MaximumScreenshotBytes)
		{
			Shot.Jpeg = TArray<uint8>(Jpeg.GetData(), static_cast<int32>(Jpeg.Num()));
			OutScreenshot = MoveTemp(Shot);
			return true;
		}
	}
	return false;
}

FString AcFeedback::NewEventId()
{
	return FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
}

static FString JsonText(const TSharedRef<FJsonObject>& Object)
{
	FString Text;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
	FJsonSerializer::Serialize(Object, Writer);
	return Text;
}

static void AppendUtf8(TArray<uint8>& Out, const FString& Text)
{
	const FTCHARToUTF8 Utf8(*Text, Text.Len());
	Out.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
}

static void AppendItem(TArray<uint8>& Out, const TSharedRef<FJsonObject>& Header, TConstArrayView<uint8> Payload)
{
	Header->SetNumberField(TEXT("length"), Payload.Num());
	AppendUtf8(Out, JsonText(Header));
	Out.Add('\n');
	Out.Append(Payload.GetData(), Payload.Num());
	Out.Add('\n');
}

TArray<uint8> AcFeedback::BuildEnvelope(const FReport& Report, const FString& EventId, const int64 NowUnix)
{
	const FString SentAt = FDateTime::FromUnixTimestamp(NowUnix).ToIso8601();
	const TSharedRef<FJsonObject> EnvelopeHeader = MakeShared<FJsonObject>();
	EnvelopeHeader->SetStringField(TEXT("event_id"), EventId);
	EnvelopeHeader->SetStringField(TEXT("sent_at"), SentAt);

	const TSharedRef<FJsonObject> Event = MakeShared<FJsonObject>();
	Event->SetStringField(TEXT("event_id"), EventId);
	Event->SetNumberField(TEXT("timestamp"), static_cast<double>(NowUnix));
	// "native" never makes Sentry fill the sender's address in as the user's (it does for javascript).
	Event->SetStringField(TEXT("platform"), TEXT("native"));
	Event->SetStringField(TEXT("level"), TEXT("info"));
	if (!Report.Release.IsEmpty())
	{
		Event->SetStringField(TEXT("release"), Report.Release);
	}
	Event->SetStringField(TEXT("environment"), Report.Environment.IsEmpty() ? TEXT("development") : *Report.Environment);
	const TSharedRef<FJsonObject> Tags = MakeShared<FJsonObject>();
	Tags->SetStringField(TEXT("feedback_kind"), Report.Kind == EAcFeedbackKind::Bug ? TEXT("bug") : TEXT("feedback"));
	for (const TPair<FString, FString>& Tag : Report.Tags)
	{
		Tags->SetStringField(Tag.Key, Tag.Value);
	}
	Event->SetObjectField(TEXT("tags"), Tags);
	const TSharedRef<FJsonObject> Contexts = MakeShared<FJsonObject>();
	const TSharedRef<FJsonObject> Feedback = MakeShared<FJsonObject>();
	Feedback->SetStringField(TEXT("message"), Report.Message.TrimStartAndEnd().Left(MaximumMessageLength));
	Feedback->SetStringField(TEXT("source"), TEXT("mattekar-game"));
	Contexts->SetObjectField(TEXT("feedback"), Feedback);
	if (!Report.OsVersion.IsEmpty())
	{
		const TSharedRef<FJsonObject> Os = MakeShared<FJsonObject>();
		Os->SetStringField(TEXT("name"), TEXT("Windows"));
		Os->SetStringField(TEXT("version"), Report.OsVersion);
		Contexts->SetObjectField(TEXT("os"), Os);
	}
	if (!Report.GpuName.IsEmpty())
	{
		const TSharedRef<FJsonObject> Gpu = MakeShared<FJsonObject>();
		Gpu->SetStringField(TEXT("name"), Report.GpuName);
		Contexts->SetObjectField(TEXT("gpu"), Gpu);
	}
	Event->SetObjectField(TEXT("contexts"), Contexts);

	TArray<uint8> Out;
	AppendUtf8(Out, JsonText(EnvelopeHeader));
	Out.Add('\n');
	TArray<uint8> EventBytes;
	AppendUtf8(EventBytes, JsonText(Event));
	const TSharedRef<FJsonObject> EventHeader = MakeShared<FJsonObject>();
	EventHeader->SetStringField(TEXT("type"), TEXT("feedback"));
	EventHeader->SetStringField(TEXT("content_type"), TEXT("application/json"));
	AppendItem(Out, EventHeader, EventBytes);
	for (const FAttachment& Attachment : Report.Attachments)
	{
		const TSharedRef<FJsonObject> Header = MakeShared<FJsonObject>();
		Header->SetStringField(TEXT("type"), TEXT("attachment"));
		Header->SetStringField(TEXT("filename"), Attachment.FileName);
		Header->SetStringField(TEXT("content_type"), Attachment.ContentType);
		AppendItem(Out, Header, Attachment.Bytes);
	}
	return Out;
}
