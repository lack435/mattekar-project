#include "AcFeedback.h"

#include "MattekarRenditionSubsystem.h"

#include "Algo/Reverse.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "DynamicRHI.h"
#include "ImageUtils.h"
#include "Internationalization/Regex.h"
#include "Misc/Char.h"
#include "Misc/DateTime.h"
#include "Misc/Guid.h"
#include "RHI.h"
#include "Policies/CondensedJsonPrintPolicy.h"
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

FString AcFeedback::NormalizeContact(const FString& Contact)
{
	// One line: a pasted line break would only split what Sentry shows.
	FString Line = Contact.Replace(TEXT("\r"), TEXT(" ")).Replace(TEXT("\n"), TEXT(" "));
	return Line.TrimStartAndEnd().Left(MaximumContactLength).TrimEnd();
}

bool AcFeedback::IsEmailAddress(const FString& Contact)
{
	static const FRegexPattern Email(TEXT("^[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(\\.[A-Za-z0-9-]+)*\\.[A-Za-z]{2,}$"));
	FRegexMatcher Matcher(Email, Contact.TrimStartAndEnd());
	return Matcher.FindNext();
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

static const FRegexPattern& DecalStartupDiagnostic()
{
	static const FRegexPattern Pattern(TEXT("(?:Decal host missing bundled assembly MattekarPluginsManaged\\.dll|")
		TEXT("Decal host could not bind assembly Decal\\.(?:Adapter|FileService|Interop\\.")
		TEXT("(?:Controls|Core|D3DService|Dat|DHS|Filters|Inject|Input|Net|Render|SpellFilter)) ")
		TEXT("[0-9]{1,5}\\.[0-9]{1,5}\\.[0-9]{1,5}\\.[0-9]{1,5}|The x86 Decal installation is not registered\\.)$"));
	return Pattern;
}

FString AcFeedback::FRedactor::Redact(const FString& Text) const
{
	// A known startup diagnostic contains only a fixed assembly name and its version, which looks like an IPv4 address.
	static const FRegexPattern DecalLogHead(TEXT("^(?:\\[[0-9]{4}\\.[0-9]{2}\\.[0-9]{2}-[0-9]{2}\\.[0-9]{2}\\.[0-9]{2}:[0-9]{1,3}\\]")
		TEXT("(?:\\[[ 0-9]{1,6}\\])?)?LogAcDecalHost: (?:(?:Warning|Error|Display): )?$"));
	FRegexMatcher StartupMatcher(DecalStartupDiagnostic(), Text);
	if (StartupMatcher.FindNext() && FRegexMatcher(DecalLogHead, Text.Left(StartupMatcher.GetMatchBeginning())).FindNext())
	{
		return Text;
	}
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
	// Character creation (the name typed), console commands and ac.Native.Say's own result line, which both carry
	// what a player said. LogAcNativeDecal never prints a chat line's text (only its length), so it stays.
	static const TCHAR* const PrivateCategories[] = {TEXT("LogAcNativeCreation:"), TEXT("LogAcNativeCharacterErrors:"),
		TEXT("Cmd:"), TEXT("ac.Native.Say")};
	for (const TCHAR* Category : PrivateCategories)
	{
		if (Line.Contains(Category, ESearchCase::CaseSensitive))
		{
			return true;
		}
	}
	return false;
}

// An exception's type at the start of Text (with a COM exception's HRESULT) and, for an assembly that would not load,
// which one and its version: the parts of an exception a report uses. Its message, which the plugin wrote, never goes.
static FString SummarizeException(const FString& Text)
{
	static const FRegexPattern Type(
		TEXT("^\\s*([A-Za-z_][A-Za-z0-9_.`+]{0,120}(?:Exception|Error))(?: \\((0x[0-9A-Fa-f]{8})\\))?(?=:|$| )"));
	FRegexMatcher TypeMatcher(Type, Text);
	if (!TypeMatcher.FindNext())
	{
		return FString();
	}
	FString Summary = TypeMatcher.GetCaptureGroup(1);
	const FString HResult = TypeMatcher.GetCaptureGroup(2);
	if (!HResult.IsEmpty())
	{
		Summary += TEXT(" (") + HResult + TEXT(")");
	}
	// Only .NET's own load-failure message, word for word, right after a load-failure type: an assembly's dotted name,
	// four-part version, culture and key token. A message the plugin wrote that merely mentions one does not match.
	static const FRegexPattern Missing(TEXT("^: Could not load file or assembly '([A-Za-z][A-Za-z0-9_]{0,40}(?:\\.[A-Za-z0-9_]{1,40}){0,8}), ")
		TEXT("Version=([0-9]{1,5}\\.[0-9]{1,5}\\.[0-9]{1,5}\\.[0-9]{1,5}), Culture=(?:neutral|[a-z]{2}(?:-[A-Z]{2})?), ")
		TEXT("PublicKeyToken=(?:[0-9a-f]{16}|null)' or one of its dependencies\\."));
	const FString ExceptionType = TypeMatcher.GetCaptureGroup(1);
	const bool bLoadFailure = ExceptionType == TEXT("System.IO.FileNotFoundException") ||
		ExceptionType == TEXT("System.IO.FileLoadException") || ExceptionType == TEXT("System.BadImageFormatException");
	FRegexMatcher MissingMatcher(Missing, Text.Mid(TypeMatcher.GetMatchEnding()));
	if (bLoadFailure && MissingMatcher.FindNext())
	{
		Summary += FString::Printf(TEXT(", missing %s %s"), *MissingMatcher.GetCaptureGroup(1), *MissingMatcher.GetCaptureGroup(2));
	}
	return Summary;
}

bool AcFeedback::FRedactor::SummarizeDecalHostLine(const FString& Line, FString& OutSummary)
{
	static const FString Category(TEXT("LogAcDecalHost: "));
	const int32 At = Line.Find(Category, ESearchCase::CaseSensitive);
	check(At != INDEX_NONE);
	FString Text = Line.Mid(At + Category.Len());
	FString Verbosity;
	for (const TCHAR* Level : {TEXT("Warning: "), TEXT("Error: "), TEXT("Display: ")})
	{
		if (Text.StartsWith(Level, ESearchCase::CaseSensitive))
		{
			Verbosity = Level;
			Text.RightChopInline(Verbosity.Len());
			break;
		}
	}
	const FString Head = Line.Left(At + Category.Len()) + Verbosity;
	FRegexMatcher StartupMatcher(DecalStartupDiagnostic(), Text);
	if (StartupMatcher.FindNext() && StartupMatcher.GetMatchBeginning() == 0)
	{
		OutSummary = Head + Text;
		return true;
	}

	// A plugin or service that failed to start (PluginLifecycle.cs AnnounceFailure), or a network filter that failed on
	// a message (HostServices.h NetService::Report): its name, CLSID and HRESULT, and of the exception after them only
	// its type and a missing assembly (a failed message's text after it is the filter's own, and is dropped).
	// A service or filter with no display name goes by its braced CLSID (ServiceLifecycle.cs ServiceName, Program.cs).
	static const FRegexPattern FailedComponent(TEXT("^((?:(?:plugin|service) ")
		TEXT("(?:[A-Za-z0-9][A-Za-z0-9 ._()+'-]{0,63}|\\{[0-9A-Fa-f-]{36}\\}) \\{[0-9A-Fa-f-]{36}\\}: failed to start ")
		TEXT("|filter (?:[A-Za-z0-9][A-Za-z0-9 ._()+'-]{0,63}|\\{[0-9A-Fa-f-]{36}\\}) \\{[0-9A-Fa-f-]{36}\\}: failed on a message )")
		TEXT("\\(0x[0-9A-Fa-f]{8}\\)(?: of type 0x[0-9A-Fa-f]{1,8})?)")
		TEXT("(?:; skipped, the others still (?:start|see it)\\.(?: Its later failures are not reported\\.)? ?)?"));
	FRegexMatcher FailedMatcher(FailedComponent, Text);
	if (FailedMatcher.FindNext())
	{
		const FString Exception = SummarizeException(Text.Mid(FailedMatcher.GetMatchEnding()));
		OutSummary = Head + FailedMatcher.GetCaptureGroup(1) + (Exception.IsEmpty() ? FString() : TEXT(" ") + Exception);
		return true;
	}
	// The host's own exceptions (Program.cs, PluginLifecycle.cs) and an inner exception on a line of its own: likewise
	// only the type. A stack trace's frames are dropped.
	// #7814: "start cause: " is a failed start's root exception (PluginLifecycle.cs LogStartCause).
	static const FRegexPattern ExceptionHead(TEXT("^(\\s*---> |plugin stop failed; dropped: |plugin (?:timer|window) exception(?: x[0-9]+)?: |")
		TEXT("fatal UI-thread exception: |unhandled exception on a plugin thread \\(terminating=(?:True|False)\\): |Shutdown: |")
		TEXT("start cause: )"));
	FRegexMatcher ExceptionMatcher(ExceptionHead, Text);
	if (ExceptionMatcher.FindNext())
	{
		const FString Exception = SummarizeException(Text.Mid(ExceptionMatcher.GetMatchEnding()));
		if (Exception.IsEmpty())
		{
			return false;
		}
		OutSummary = Head + ExceptionMatcher.GetCaptureGroup(1) + Exception;
		return true;
	}
	// #8961: the host's crash (tools/decal_plugin_host/CrashDump.cpp): the exception, the faulting module's file name and
	// offset, and the dump's file name. Its "crash dump path:" line, which names the player's folders, is dropped.
	static const FRegexPattern Crashed(TEXT("^Decal plugin host crashed: exception 0x[0-9A-Fa-f]{8} at [A-Za-z0-9._-]{1,63}")
		TEXT("\\+0x[0-9A-Fa-f]{1,8}; crash dump (?:DecalHost-[0-9]{8}-[0-9]{6}-[0-9]{1,10}\\.dmp|not written \\(error [0-9]{1,10}\\))$"));
	// A plugin's filter repaired that exception and the host ran on: the crash line above was no crash.
	static const FRegexPattern Recovered(TEXT("^Decal plugin host recovered from exception 0x[0-9A-Fa-f]{8}; ")
		TEXT("(?:crash dump deleted|crash dump not deleted \\(error [0-9]{1,10}\\)|no crash dump)$"));
	if (FRegexMatcher(Crashed, Text).FindNext() || FRegexMatcher(Recovered, Text).FindNext())
	{
		OutSummary = Head + Text;
		return true;
	}
	// #9029: a plugin's failure the host skipped. The exception's own text after it is dropped.
	static const FRegexPattern Skipped(TEXT("^(plugin event sink failed: [A-Za-z]{1,32} event -?[0-9]{1,10} sink [0-9]{1,10}|")
		TEXT("Decal host step failed: [A-Za-z][A-Za-z ]{0,39}) \\(0x[0-9A-Fa-f]{8}\\) x[0-9]{1,10}(?=;)"));
	FRegexMatcher SkippedMatcher(Skipped, Text);
	if (SkippedMatcher.FindNext())
	{
		OutSummary = Head + Text.Left(SkippedMatcher.GetMatchEnding());
		return true;
	}
	// #7814: a failed start's top frames, as code names (namespace, type, method, parameter types) and nothing else.
	static const FRegexPattern StartFrame(TEXT("^start frame: at [A-Za-z_<][A-Za-z0-9_.`<>+$]{0,200}")
		TEXT("\\((?:[A-Za-z_][A-Za-z0-9_.`<>+\\[\\]&*]{0,80}(?:, [A-Za-z_][A-Za-z0-9_.`<>+\\[\\]&*]{0,80}){0,15})?\\)$"));
	if (FRegexMatcher(StartFrame, Text).FindNext())
	{
		OutSummary = Head + Text;
		return true;
	}
	// The host's start of a plugin, filter or service, by its registered name.
	static const FRegexPattern Started(TEXT("^(plugin [A-Za-z0-9][A-Za-z0-9 ._()+'-]{0,63}: Initialize|")
		TEXT("audit (service|filter) [A-Za-z0-9{}][A-Za-z0-9 ._()+'{}-]{0,63}: ")
		TEXT("(Initialize|BeforePlugins|AfterPlugins|activate registered x86 COM class|activate managed type [A-Za-z0-9_.+`]{1,200}))$"));
	FRegexMatcher StartedMatcher(Started, Text);
	if (StartedMatcher.FindNext())
	{
		OutSummary = Head + Text;
		return true;
	}
	// #7652: a running host and a successful GetD3DDevice do not establish that the overlay published a frame.
	// Keep the fixed phrases and their typed fields without carrying arbitrary plugin text.
	static const FRegexPattern OverlayStatus(TEXT("^(")
		TEXT("Decal overlay (?:attached as generation [1-9][0-9]{0,5}|")
		TEXT("(?:published first frame at|device recovered at) [0-9]{1,5}x[0-9]{1,5})")
		TEXT("|(?:")
		TEXT("(?:Decal overlay (?:(?:device reset to|services' reset at) [0-9]{1,5}x[0-9]{1,5} failed|")
		TEXT("graphics startup failed|device did not recover|frame failed)|Decal service Render2D failed): 0x[0-9A-Fa-f]{8}")
		TEXT("))(?=$| )"));
	FRegexMatcher OverlayMatcher(OverlayStatus, Text);
	if (OverlayMatcher.FindNext())
	{
		OutSummary = Head + OverlayMatcher.GetCaptureGroup(1);
		return true;
	}
	// #7666: keep bounded counters and the registered names of slow components, but no
	// pointer coordinates, message data, or arbitrary text from plugin callbacks.
	static const FRegexPattern PumpStatus(TEXT("^(?:")
		TEXT("Decal overlay progress: readbacks=[0-9]{1,10} published=[0-9]{1,10} mouse=[0-9]{1,10}")
		TEXT("(?: frames=[0-9]{1,10} draws=[0-9]{1,10} fencePending=[0-9]{1,10} lockBusy=[0-9]{1,10}")
		TEXT(" queueFull=[0-9]{1,10} failed=[0-9]{1,10} lockPath=(?:probe|nonblocking|completed-surface))?|")
		TEXT("Decal overlay D3D9 adapter: vendor=0x[0-9A-Fa-f]{4,8} device=0x[0-9A-Fa-f]{4,8}")
		TEXT("(?: driver=[0-9]{1,5}[.][0-9]{1,5}[.][0-9]{1,5}[.][0-9]{1,5})?|")
		TEXT("Decal overlay readback stalled: elapsed=[0-9]{1,12} ms stage=(?:gpu-fence|surface-lock)|")
		TEXT("Decal overlay received mouse message 0x02[0-9A-Fa-f]{2}|")
		TEXT("Decal window-message drain reached its budget: elapsed=[0-9]{1,12} ms|")
		TEXT("Decal pump stalled in (?:device reset|window messages|ring records|frame callbacks|overlay readback|component initialization): ")
		TEXT("elapsed=[0-9]{1,12} ms|")
		TEXT("Decal pump resumed: elapsed=[0-9]{1,12} ms|")
		TEXT("Decal pump waiting for (?:plugin|filter) (?:[A-Za-z0-9][A-Za-z0-9 ._()+'-]{0,63}|[{][0-9A-Fa-f-]{36}[}])|")
		TEXT("plugin limit reached: [A-Za-z0-9 ]{1,32} x[0-9]{1,10}|")
		TEXT("Decal pump waiting for (?:[A-Za-z]{1,32} event -?[0-9]{1,10} sink [0-9]{1,10}|native action [0-9]{1,10})|")
		TEXT("Decal filter (?:[A-Za-z0-9][A-Za-z0-9 ._()+'-]{0,63}|[{][0-9A-Fa-f-]{36}[}]) exceeded callback budget: ")
		TEXT("elapsed=[0-9]{1,12} ms)$"));
	if (FRegexMatcher(PumpStatus, Text).FindNext())
	{
		OutSummary = Head + Text;
		return true;
	}
	// #7702: the host's VVS settings and SQLite probe (VvsStorage.cs): only its status, from a fixed set. The
	// explanation and the registry key or path after it are dropped.
	static const FRegexPattern VvsStorage(TEXT("^(VVS storage \\[(?:setting-(?:missing|not-string|empty)|")
		TEXT("database-(?:missing|found)|folder-unregistered|probe-failed|")
		TEXT("provider-(?:missing|unreadable|not-managed|native-(?:x86|x64|arm64|other))|")
		TEXT("sqlite-(?:missing|(?:beside|search)-(?:x86|x64|arm64|other|unreadable)))\\])(?=: )"));
	FRegexMatcher VvsStorageMatcher(VvsStorage, Text);
	if (VvsStorageMatcher.FindNext())
	{
		OutSummary = Head + VvsStorageMatcher.GetCaptureGroup(1);
		return true;
	}
	// The game's own lines about the host (AcNativeDecalSidecar.cpp) and the host's fixed status lines
	// (tools/decal_plugin_host: Program.cs, PluginLifecycle.cs, Bootstrap.cpp, PluginActivation.h, Native.cpp,
	// HostRendering.h, HostRingPump.h, MessageRingTransport.h, MessageRingReader.h): the fixed text and the numbers right
	// after it (a pid, an exit code, an HRESULT, ring counters), nothing else (a path, an endpoint, an adapter name).
	static const TCHAR* const LifecyclePrefixes[] = {TEXT("Started the Decal plugin host (pid "),
		TEXT("The Decal plugin host exited with code "), TEXT("The Decal plugin host did not exit with the session"),
		TEXT("This install has no Decal plugin host"), TEXT("Could not create the Decal plugin host's output pipe"),
		TEXT("Could not create the Decal plugin host's stop event"), TEXT("Could not start the Decal plugin host"),
		TEXT("Could not locate the Decal sidecar executable"), TEXT("Could not mark the guarded Decal child: "),
		TEXT("Could not start the Decal sidecar: "), TEXT("Could not prepare the Decal sidecar address range: "),
		TEXT("Could not resume the Decal sidecar: "), TEXT("Retrying the Decal sidecar with the Wine address layout"),
		TEXT("Decal sidecar startup blocked by Wine address layout"), TEXT("Decal sidecar address conflict: "),
		TEXT("Decal sidecar address query failed: "),
		TEXT("plugins: restart for the next character"), TEXT("sidecar pid="), TEXT("the failed-plugin notice was not queued: "),
		TEXT("CLR host failed: "), TEXT("retail image reservation failed: "), TEXT("managed surrogate activation: "),
		TEXT("managed surrogate CreateInstance: "), TEXT("native plugin activation: "), TEXT("native IPlugin2.Initialize: "),
		TEXT("native IPlugin.Initialize: "), TEXT("IDecal.GetD3DDevice: "), TEXT("audit service has no IDecalRender interface"),
		TEXT("audit service graphics: ChangeHWND, ChangeDirectX, PostReset"), TEXT("no native ring matched the session"),
		TEXT("no skill formulas from Decal's PortalPath"), TEXT("no identity names from Decal's PortalPath"),
		TEXT("no Decal markers section for this session"), TEXT("no Decal.dll chat box for plugins: "),
		TEXT("ring read rejected: status="), TEXT("ring lapped: laps="), TEXT("ring records dropped: drops="), TEXT("replay log unavailable"), TEXT("replay log overflow"),
		TEXT("replay log lapped"), TEXT("Decal plugin host hung")};
	static const FRegexPattern Numbers(TEXT("^(?:[ ,;]*(?:[a-z]{1,16}=)?-?(?:0x[0-9A-Fa-f]{1,16}|[0-9]{1,20}))*\\)?"));
	for (const TCHAR* Prefix : LifecyclePrefixes)
	{
		if (Text.StartsWith(Prefix, ESearchCase::CaseSensitive))
		{
			const FString Rest = Text.Mid(FCString::Strlen(Prefix));
			FRegexMatcher NumbersMatcher(Numbers, Rest);
			OutSummary = Head + Prefix + (NumbersMatcher.FindNext() ? Rest.Left(NumbersMatcher.GetMatchEnding()) : FString());
			return true;
		}
	}
	// Anything else on the host's pipe: a plugin's own console output, a window title, a stack frame, a line of a
	// multi-line exception message.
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
		const FString* Line = &Lines[Index];
		// The Decal plugin host's pipe also carries whatever its plugins print (chat among it). None of it is passed
		// on: a host line is rebuilt from the parts a report uses, or dropped. The drop rules then judge the rebuilt line
		// (an assembly's load failure names its PublicKeyToken, which is no credential and is not kept).
		FString Summary;
		if (Line->Contains(TEXT("LogAcDecalHost: "), ESearchCase::CaseSensitive))
		{
			if (!SummarizeDecalHostLine(*Line, Summary))
			{
				continue;
			}
			Line = &Summary;
		}
		if (ShouldDropLine(*Line))
		{
			continue;
		}
		// Cut before redacting so a long line costs no more than a short one; redaction only shortens a
		// value or keeps its length within a few characters.
		FString Redacted = Redact(Line->Left(MaximumLogLineCharacters));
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

TArray<uint8> AcFeedback::BuildLineExcerpt(const FRedactor& Redactor, const TArray<FString>& Lines)
{
	FString Text;
	for (const FString& Line : Lines)
	{
		if (FRedactor::ShouldDropLine(Line))
		{
			continue;
		}
		Text += Redactor.Redact(Line.Left(MaximumLogLineCharacters));
		Text += TEXT("\n");
	}
	TArray<uint8> Bytes;
	const FTCHARToUTF8 Utf8(*Text, Text.Len());
	Bytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	return Bytes;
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

AcFeedback::FGpu AcFeedback::ReadRhiGpu()
{
	FGpu Gpu;
	if (!GDynamicRHI)
	{
		return Gpu;
	}
	Gpu.Name = GRHIAdapterName.TrimStartAndEnd();
	Gpu.InternalDriverVersion = GRHIAdapterInternalDriverVersion.TrimStartAndEnd();
	Gpu.DriverVersion = GRHIAdapterUserDriverVersion.TrimStartAndEnd();
	if (Gpu.DriverVersion.IsEmpty())
	{
		Gpu.DriverVersion = Gpu.InternalDriverVersion;
	}
	Gpu.VendorId = GRHIVendorId;
	Gpu.DeviceId = GRHIDeviceId;
	Gpu.Api = GDynamicRHI->GetName();
	return Gpu;
}

// Sentry's gpu context (https://develop.sentry.dev/sdk/data-model/event-payloads/contexts/#gpu-context): name,
// version (the driver), id (the PCI device id) and vendor_id, plus the internal driver version. Null when empty.
static TSharedPtr<FJsonObject> BuildGpuContext(const AcFeedback::FGpu& Gpu)
{
	if (Gpu.Name.IsEmpty() && Gpu.DriverVersion.IsEmpty())
	{
		return nullptr;
	}
	const TSharedRef<FJsonObject> Context = MakeShared<FJsonObject>();
	if (!Gpu.Name.IsEmpty())
	{
		Context->SetStringField(TEXT("name"), Gpu.Name);
	}
	if (!Gpu.DriverVersion.IsEmpty())
	{
		Context->SetStringField(TEXT("version"), Gpu.DriverVersion);
	}
	if (!Gpu.InternalDriverVersion.IsEmpty() && Gpu.InternalDriverVersion != Gpu.DriverVersion)
	{
		Context->SetStringField(TEXT("internal_driver_version"), Gpu.InternalDriverVersion);
	}
	if (Gpu.VendorId != 0)
	{
		Context->SetStringField(TEXT("vendor_id"), FString::Printf(TEXT("0x%04x"), Gpu.VendorId));
	}
	if (Gpu.DeviceId != 0)
	{
		Context->SetStringField(TEXT("id"), FString::Printf(TEXT("0x%04x"), Gpu.DeviceId));
	}
	if (!Gpu.Api.IsEmpty())
	{
		Context->SetStringField(TEXT("api_type"), Gpu.Api);
	}
	return Context;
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
	const FString Contact = NormalizeContact(Report.Contact);
	// Whether the player can be asked more, without the contact itself in an indexed tag.
	Tags->SetStringField(TEXT("contact"), Contact.IsEmpty() ? TEXT("no") : TEXT("yes"));
	if (!Report.Gpu.DriverVersion.IsEmpty())
	{
		Tags->SetStringField(TEXT("gpu.driver"), Report.Gpu.DriverVersion);
	}
	for (const TPair<FString, FString>& Tag : Report.Tags)
	{
		Tags->SetStringField(Tag.Key, Tag.Value);
	}
	Event->SetObjectField(TEXT("tags"), Tags);
	const TSharedRef<FJsonObject> Contexts = MakeShared<FJsonObject>();
	const TSharedRef<FJsonObject> Feedback = MakeShared<FJsonObject>();
	Feedback->SetStringField(TEXT("message"), Report.Message.TrimStartAndEnd().Left(MaximumMessageLength));
	Feedback->SetStringField(TEXT("source"), TEXT("mattekar-game"));
	// Sentry's User Feedback shows both fields: an address as the contact e-mail, a Discord or Reddit name as the name.
	if (!Contact.IsEmpty())
	{
		Feedback->SetStringField(IsEmailAddress(Contact) ? TEXT("contact_email") : TEXT("name"), Contact);
	}
	Contexts->SetObjectField(TEXT("feedback"), Feedback);
	if (!Report.OsVersion.IsEmpty())
	{
		const TSharedRef<FJsonObject> Os = MakeShared<FJsonObject>();
		Os->SetStringField(TEXT("name"), TEXT("Windows"));
		Os->SetStringField(TEXT("version"), Report.OsVersion);
		Contexts->SetObjectField(TEXT("os"), Os);
	}
	if (const TSharedPtr<FJsonObject> Gpu = BuildGpuContext(Report.Gpu))
	{
		Contexts->SetObjectField(TEXT("gpu"), Gpu);
	}
	if (!Report.Presentation.IsEmpty())
	{
		const TSharedRef<FJsonObject> Presentation = MakeShared<FJsonObject>();
		for (const TPair<FString, FString>& Field : Report.Presentation)
		{
			Presentation->SetStringField(Field.Key, Field.Value);
		}
		Contexts->SetObjectField(TEXT("presentation"), Presentation);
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

static const TCHAR* KindLabel(const EAcFeedbackKind Kind)
{
	return Kind == EAcFeedbackKind::Bug ? TEXT("Bug report") : TEXT("Feedback");
}

// The version and machine lines both the saved report and a GitHub issue carry.
static void AppendMachineLines(const AcFeedback::FReport& Report, TArray<FString>& OutLines)
{
	OutLines.Add(FString::Printf(TEXT("Version: %s (%s)"), Report.Release.IsEmpty() ? TEXT("development build") : *Report.Release,
		Report.Environment.IsEmpty() ? TEXT("development") : *Report.Environment));
	if (!Report.OsVersion.IsEmpty())
	{
		OutLines.Add(FString::Printf(TEXT("Windows: %s"), *Report.OsVersion));
	}
	if (!Report.Gpu.Name.IsEmpty())
	{
		OutLines.Add(Report.Gpu.DriverVersion.IsEmpty()
			? FString::Printf(TEXT("Graphics card: %s"), *Report.Gpu.Name)
			: FString::Printf(TEXT("Graphics card: %s (driver %s)"), *Report.Gpu.Name, *Report.Gpu.DriverVersion));
	}
}

FString AcFeedback::FormatReportText(const FReport& Report, const FString& EventId)
{
	TArray<FString> Lines;
	Lines.Add(FString::Printf(TEXT("Mattekar %s (the game could not send it)"), KindLabel(Report.Kind)));
	Lines.Add(FString::Printf(TEXT("Report id: %s"), *EventId));
	AppendMachineLines(Report, Lines);
	const FString Contact = NormalizeContact(Report.Contact);
	if (!Contact.IsEmpty())
	{
		Lines.Add(FString::Printf(TEXT("Contact: %s"), *Contact));
	}
	Lines.Add(FString());
	Lines.Add(Report.Message.TrimStartAndEnd().Left(MaximumMessageLength));
	Lines.Add(FString());
	Lines.Add(TEXT("Details:"));
	for (const TPair<FString, FString>& Tag : Report.Tags)
	{
		Lines.Add(FString::Printf(TEXT("  %s: %s"), *Tag.Key, *Tag.Value));
	}
	if (!Report.Attachments.IsEmpty())
	{
		TArray<FString> Names;
		for (const FAttachment& Attachment : Report.Attachments)
		{
			Names.Add(Attachment.FileName);
		}
		Lines.Add(FString::Printf(TEXT("Attached: %s"), *FString::Join(Names, TEXT(", "))));
	}
	return FString::Join(Lines, TEXT("\n")) + TEXT("\n");
}

FString AcFeedback::EncodeQueryValue(const FString& Text)
{
	const FTCHARToUTF8 Utf8(*Text, Text.Len());
	FString Out;
	Out.Reserve(Utf8.Length() * 3);
	for (int32 Index = 0; Index < Utf8.Length(); ++Index)
	{
		const uint8 Byte = static_cast<uint8>(Utf8.Get()[Index]);
		const bool bUnreserved = (Byte >= 'A' && Byte <= 'Z') || (Byte >= 'a' && Byte <= 'z') || (Byte >= '0' && Byte <= '9') ||
			Byte == '-' || Byte == '_' || Byte == '.' || Byte == '~';
		if (bUnreserved)
		{
			Out.AppendChar(static_cast<TCHAR>(Byte));
		}
		else
		{
			Out.Appendf(TEXT("%%%02X"), Byte);
		}
	}
	return Out;
}

// Text cut to at most Length characters, never through a surrogate pair.
static FString CutText(const FString& Text, int32 Length)
{
	Length = FMath::Clamp(Length, 0, Text.Len());
	if (Length > 0 && Length < Text.Len() && StringConv::IsHighSurrogate(static_cast<uint32>(Text[Length - 1])))
	{
		--Length;
	}
	return Text.Left(Length);
}

FString AcFeedback::BuildIssueUrl(const FString& NewIssueUrl, const FReport& Report)
{
	if (!NewIssueUrl.StartsWith(TEXT("https://"), ESearchCase::IgnoreCase) || NewIssueUrl.Contains(TEXT("?")))
	{
		return FString();
	}
	const FString Message = Report.Message.TrimStartAndEnd().Left(MaximumMessageLength);
	FString FirstLine;
	Message.Split(TEXT("\n"), &FirstLine, nullptr);
	FirstLine = (FirstLine.IsEmpty() ? Message : FirstLine).TrimStartAndEnd();
	const FString Title = FString::Printf(TEXT("%s: %s"), KindLabel(Report.Kind),
		FirstLine.Len() > 80 ? *(CutText(FirstLine, 77) + TEXT("...")) : *FirstLine);

	TArray<FString> Details;
	AppendMachineLines(Report, Details);
	for (const TPair<FString, FString>& Tag : Report.Tags)
	{
		// Whether a screenshot or log went with it means nothing here: the issue carries neither.
		if (Tag.Key != TEXT("screenshot") && Tag.Key != TEXT("log"))
		{
			Details.Add(FString::Printf(TEXT("%s: %s"), *Tag.Key, *Tag.Value));
		}
	}
	const FString Footer = TEXT("\n\n---\n```\n") + FString::Join(Details, TEXT("\n")) +
		TEXT("\n```\n_Written in the game's feedback window, which could not reach the report service._\n");
	const FString Prefix = NewIssueUrl + TEXT("?title=") + EncodeQueryValue(Title) + TEXT("&body=");

	// The whole message when it fits; else cut until it does (a long non-Latin message encodes to nine bytes a letter).
	int32 Length = Message.Len();
	for (;;)
	{
		const bool bCut = Length < Message.Len();
		const FString Body = CutText(Message, Length) +
			(bCut ? TEXT("\n\n(The message was cut short to fit in the link.)") : TEXT("")) + Footer;
		const FString Url = Prefix + EncodeQueryValue(Body);
		if (Url.Len() <= MaximumIssueUrlLength || Length == 0)
		{
			return Url;
		}
		Length = FMath::Max(0, FMath::Min(Length - 50, Length * 9 / 10));
	}
}

static const TCHAR* PresentationFamilyName(const EMattekarRenditionFamily Family)
{
	switch (Family)
	{
	case EMattekarRenditionFamily::WorldArt: return TEXT("world_art");
	case EMattekarRenditionFamily::Characters: return TEXT("characters");
	case EMattekarRenditionFamily::Animation: return TEXT("animation");
	case EMattekarRenditionFamily::Effects: return TEXT("effects");
	case EMattekarRenditionFamily::InterfaceArt: return TEXT("interface_art");
	case EMattekarRenditionFamily::AudioSources: return TEXT("audio_sources");
	case EMattekarRenditionFamily::Environment: return TEXT("environment");
	case EMattekarRenditionFamily::Water: return TEXT("water");
	}
	return TEXT("unknown");
}

static const TCHAR* PresentationChoiceName(const EMattekarRenditionChoiceV1 Choice)
{
	switch (Choice)
	{
	case EMattekarRenditionChoiceV1::Classic: return TEXT("classic");
	case EMattekarRenditionChoiceV1::Restored: return TEXT("restored");
	case EMattekarRenditionChoiceV1::Remastered: return TEXT("remastered");
	}
	return TEXT("unknown");
}

static const TCHAR* PresentationStateName(const EMattekarRenditionTransitionState State)
{
	switch (State)
	{
	case EMattekarRenditionTransitionState::Idle: return TEXT("idle");
	case EMattekarRenditionTransitionState::Preparing: return TEXT("preparing");
	case EMattekarRenditionTransitionState::WaitingForAbort: return TEXT("waiting_for_abort");
	case EMattekarRenditionTransitionState::ReadyToCommit: return TEXT("ready_to_commit");
	case EMattekarRenditionTransitionState::Committed: return TEXT("committed");
	case EMattekarRenditionTransitionState::RetainedPreviousGeneration: return TEXT("retained_previous_generation");
	case EMattekarRenditionTransitionState::AbortUnresponsive: return TEXT("abort_unresponsive");
	case EMattekarRenditionTransitionState::OwnerBlocked: return TEXT("owner_blocked");
	}
	return TEXT("unknown");
}

void AcFeedback::AddPresentation(const FMattekarRenditionStatusSnapshot& Status, const TOptional<bool> bCreaturesRemastered,
	FReport& Report)
{
	// Settled as the creature replacements read it (AcCreaturePilotRemastered): no transition under way.
	const bool bSettled = (Status.State == EMattekarRenditionTransitionState::Idle ||
		Status.State == EMattekarRenditionTransitionState::Committed) && Status.RequestedGeneration == Status.CommittedGeneration;
	Report.Tags.Emplace(TEXT("pres.state"), bSettled ? TEXT("settled") : PresentationStateName(Status.State));
	for (const FMattekarRenditionFamilyStatus& Family : Status.Families)
	{
		const FString Name = PresentationFamilyName(Family.Family);
		Report.Tags.Emplace(TEXT("pres.") + Name, PresentationChoiceName(Family.Requested));
		Report.Presentation.Emplace(Name + TEXT(".requested"), PresentationChoiceName(Family.Requested));
		Report.Presentation.Emplace(Name + TEXT(".effective"), PresentationChoiceName(Family.Effective));
		if (!Family.FallbackReason.IsNone())
		{
			Report.Presentation.Emplace(Name + TEXT(".fallback"), Family.FallbackReason.ToString());
		}
	}
	if (bCreaturesRemastered.IsSet())
	{
		const TCHAR* Creatures = bCreaturesRemastered.GetValue() ? TEXT("remastered") : TEXT("local");
		Report.Tags.Emplace(TEXT("pres.creatures"), Creatures);
		Report.Presentation.Emplace(TEXT("creatures"), Creatures);
	}
	Report.Presentation.Emplace(TEXT("state"), PresentationStateName(Status.State));
	Report.Presentation.Emplace(TEXT("requested_generation"), LexToString(Status.RequestedGeneration));
	Report.Presentation.Emplace(TEXT("committed_generation"), LexToString(Status.CommittedGeneration));
	if (!Status.FailureReason.IsEmpty())
	{
		// Only that it failed: the reason is free text that can name a local path, and the log carries it.
		Report.Presentation.Emplace(TEXT("failed"), TEXT("true"));
	}
}
