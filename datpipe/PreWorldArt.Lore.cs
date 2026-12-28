using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

// Character-generation lore corroboration and assignment (partial of
// <see cref="PreWorldArt"/>): the heuristic that joins heritage/profession/town
// display names to their retail prose passages, its town-lore variant, and the
// DAT-independent self-test. Split out of PreWorldArt.cs.
internal static partial class PreWorldArt
{
    /// <summary>
    /// DAT-independent fixtures for the lore corroboration rules, so the reasoning
    /// behind them is executable rather than asserted. Mirrors the shapes retail
    /// actually contains plus the coincidences the rules must refuse.
    /// </summary>
    public static int LoreSelfTest()
    {
        var failures = 0;
        void Check(
            string what, IEnumerable<string> names,
            IEnumerable<(uint, string)> passages,
            params string[] expectResolved)
        {
            var entries = names
                .Select(name => new ArtEntry { Key = Normalize(name), DisplayName = name })
                .ToList();
            var problems = new List<string>();
            AssignLore(entries, passages.ToList(), problems, new List<string>());
            var resolved = entries
                .Where(entry => entry.Lore.Count > 0)
                .Select(entry => entry.DisplayName)
                .OrderBy(name => name, StringComparer.Ordinal)
                .ToList();
            var expected = expectResolved
                .OrderBy(name => name, StringComparer.Ordinal).ToList();
            if (!resolved.SequenceEqual(expected))
            {
                Console.Error.WriteLine(
                    $"  FAIL {what}: resolved [{string.Join(", ", resolved)}], " +
                    $"expected [{string.Join(", ", expected)}]");
                ++failures;
                return;
            }
            Console.WriteLine($"  ok   {what}");
        }

        var filler = new string('x', LoreMinimumLength);

        // A whole-name anchor stands on its own.
        Check("whole name",
            new[] { "Lugian" },
            new[] { (1u, $"The LUGIANS are a race of giants. {filler}") },
            "Lugian");

        // Retail's TUMEROK passage names its people in capitals and the Aun Tumerok in
        // ordinary case (#10052). Both together are the evidence; either alone is not.
        Check("people in capitals, full name in ordinary case",
            new[] { "Aun Tumerok" },
            new[] { (1u, $"The TUMEROK are lizard folk; the Aun Tumerok returned. {filler}") },
            "Aun Tumerok");
        Check("full name only in ordinary case",
            new[] { "Aun Tumerok" },
            new[] { (1u, $"The town was raised by the Aun Tumerok. {filler}") });

        // A word-only anchor with one authored copy per sharing option: retail
        // stores the Olthoi race passage twice, once per Olthoi heritage.
        var olthoi = $"The OLTHOI are insect-like creatures that infest. {filler}";
        // Retail's shared OLTHOI passage never names either Olthoi heritage in full,
        // so it is refused however many copies exist. Cross-option agreement is this
        // resolver agreeing with itself, and per-option duplication does not say the
        // passage is about either option.
        Check("genus passage naming no option in full",
            new[] { "Olthoi Soldier", "Olthoi Spitter" },
            new[] { (1u, olthoi), (2u, olthoi) });
        Check("generic passage with one copy per option",
            new[] { "Red Knight", "Blue Knight" },
            new[] { (1u, $"The KNIGHTS of the realm are sworn. {filler}"),
                    (2u, $"The KNIGHTS of the realm are sworn. {filler}") });
        Check("generic passage with a single copy",
            new[] { "Red Knight", "Blue Knight" },
            new[] { (1u, $"The KNIGHTS of the realm are sworn. {filler}") });

        // A passage whose subject is another option is not evidence about this one,
        // in ordinary case or in capitals.
        Check("incidental mention of another option",
            new[] { "Red Knight", "Blue Knight" },
            new[] { (1u, $"The BLUE KNIGHTS fought the Red Knight once. {filler}") },
            "Blue Knight");
        Check("incidental mention in capitals",
            new[] { "Red Knight", "Blue Knight" },
            new[] { (1u, $"The BLUE KNIGHTS fought the RED KNIGHT once. {filler}") },
            "Blue Knight");

        // Retail's one genuinely shared passage conjoins its subjects, and both get it.
        Check("conjoined subjects share one passage",
            new[] { "Umbraen", "Penumbraen" },
            new[] { (1u, $"The UMBRAEN and PENUMBRAEN are a people born from chaos. {filler}") },
            "Umbraen", "Penumbraen");

        // The capitals convention is what distinguishes subject from mention.
        Check("subject named in capitals",
            new[] { "Red Knight" },
            new[] { (1u, $"The RED KNIGHTS hold the pass. {filler}") },
            "Red Knight");

        // A word shared with an unrelated option's passage is not evidence: this is
        // "Olthoi Soldier" reaching the SOLDIERS profession text.
        Check("word anchor with no corroboration",
            new[] { "Olthoi Soldier" },
            new[] { (1u, $"SOLDIERS are the essential shield fighter. {filler}") });

        PresentationFallbackSelfTest();
        Console.WriteLine(
            failures == 0
                ? "preworld lore self-test: all cases passed"
                : $"preworld lore self-test: {failures} case(s) failed");
        return failures == 0 ? 0 : 1;
    }

    private static void PresentationFallbackSelfTest()
    {
        var illustrations = new Dictionary<string, string> { ["settler"] = "0x06000002" };
        var labels = new Dictionary<string, (string Text, string? Tooltip)> { ["settler"] = (" ", null) };
        var problems = new List<string>();
        var custom = BuildHeritageArt(17, new DatHeritageGroup { Name = "Custom Heritage", IconImage = 0x06000001 },
            illustrations, labels, problems);
        if (custom is null || custom.HeritageKey != 17 || custom.DisplayName != "Custom Heritage" ||
            custom.Illustration is not null || custom.Icon != "0x06000001")
            throw new InvalidOperationException("missing layout state discarded the CharGen heritage");

        var settler = BuildHeritageArt(18, new DatHeritageGroup { Name = "Settler" }, illustrations, labels, problems);
        if (settler is null || settler.DisplayName != "Settler" || settler.Illustration != "0x06000002")
            throw new InvalidOperationException("blank layout label lost the CharGen name or illustration");

        var town = new TownArt { Name = "Custom Town" };
        AssignTownLore(town, Array.Empty<(uint, string)>(), problems);
        if (problems.Count != 0 || town.Lore is not null || town.LoreString is not null)
            throw new InvalidOperationException("town without authored lore did not stay presentable");

        illustrations.Add("hillnomad", "0x06000003");
        illustrations.Add("forestnomad", "0x06000004");
        var ambiguous = BuildHeritageArt(19, new DatHeritageGroup { Name = "Nomad" }, illustrations, labels, problems);
        if (ambiguous is not null || problems.Count != 1)
            throw new InvalidOperationException("an ambiguous heritage layout state was accepted as missing art");
    }

    /// <summary>
    /// Every character-generation passage long enough to be lore, paired with its
    /// stable string id.
    /// </summary>
    private static List<(uint Id, string Text)> LoreCandidates()
    {
        var result = new List<(uint, string)>();
        DatStringTable table;
        try
        {
            table = Dats.Language!.Get<DatStringTable>(CharGenStringTable);
        }
        catch
        {
            return result;
        }
        foreach (var row in table.StringTableData)
        {
            if (row.Strings.Count == 0)
                continue;
            var text = row.Strings[0];
            if (text.Length < LoreMinimumLength)
                continue;
            if (LoreExclusions.Any(marker => text.Contains(marker, StringComparison.Ordinal)))
                continue;
            result.Add((row.Id, text));
        }
        return result;
    }

    /// <summary>
    /// Resolve lore for a set of options of the same kind against a shared passage pool.
    ///
    /// One rule: a passage may be assigned to an option only if that option is one of
    /// its subjects, which MatchLore defines as its whole client-authored display name
    /// (or that name pluralised) appearing as a whole word in capitals, either first
    /// among the option names in the passage or conjoined to the one before it by
    /// "and". Every assignment is therefore self-evidencing.
    ///
    /// Nothing weaker is admissible. Matching a single word of a multi-word name would
    /// let "Olthoi Soldier" reach the SOLDIERS profession passage, and no amount of
    /// cross-option agreement repairs that: two options reaching one passage is this
    /// resolver agreeing with itself, and retail duplicating a passage per option does
    /// not say the passage is about either of them. There is no independent
    /// client-authored association to appeal to instead -- the heritage page's RaceDesc
    /// element binds no string, and the client binary contains none of these string ids,
    /// so the client selects this prose in code by means not present in the data. Two
    /// consequences are accepted deliberately: retail's shared OLTHOI race passage,
    /// which never names either Olthoi heritage in full, is left unassigned so those
    /// heritages present only the variant sentence that does name them; and an
    /// ordinary-case mention alone is refused, because that is what town prose does to
    /// heritages ("a picturesque Aluvian hill town"). The one passage that names its
    /// people in capitals and the option in full in ordinary case (the TUMEROK, for
    /// "Aun Tumerok") goes to an option left without one (MatchPeopleLore).
    ///
    /// A single passage may legitimately serve several options -- retail's
    /// "The UMBRAEN and PENUMBRAEN are ..." names both -- and duplicate copies of one
    /// passage pair off deterministically by ascending string id. Absence is honest and
    /// merely reported; ambiguity between genuinely different passages is an error.
    /// </summary>
    private static void AssignLore(
        IEnumerable<ArtEntry> entries, IReadOnlyList<(uint Id, string Text)> pool,
        List<string> problems, List<string> unresolved)
    {
        var ordered = entries
            .OrderByDescending(entry => entry.DisplayName.Length)
            .ThenBy(entry => entry.DisplayName, StringComparer.Ordinal)
            .ToList();
        var allNames = ordered.Select(entry => entry.DisplayName).ToList();
        var reserved = new HashSet<uint>();
        foreach (var entry in ordered)
        {
            var matches = MatchLore(entry.DisplayName, pool, allNames);
            if (matches.Count == 0)
                matches = MatchPeopleLore(entry.DisplayName, pool, allNames);
            if (matches.Count == 0)
            {
                unresolved.Add(entry.DisplayName);
                continue;
            }
            if (matches.Count > 1)
            {
                // Interchangeable copies pair off; different passages are ambiguous.
                if (matches.Select(match => Clean(match.Text)).Distinct().Count() > 1)
                {
                    problems.Add(
                        $"lore for \"{entry.DisplayName}\" resolved {matches.Count} distinct passages " +
                        $"({string.Join(", ", matches.Select(match => $"0x{match.Id:X8}"))})");
                    continue;
                }
                var free = matches
                    .Where(match => !reserved.Contains(match.Id))
                    .OrderBy(match => match.Id)
                    .ToList();
                if (free.Count == 0)
                {
                    problems.Add(
                        $"lore for \"{entry.DisplayName}\" has no unclaimed copy of its passage");
                    continue;
                }
                reserved.Add(free[0].Id);
                entry.Lore.Add(free[0]);
                continue;
            }
            entry.Lore.Add(matches[0]);
        }
        // Retail appends a short variant sentence for options whose plural name it names
        // directly ("Olthoi Spitters fight by ..."); it sits below the length floor.
        foreach (var entry in ordered)
        {
            var variant = VariantSentence(entry.DisplayName);
            if (variant is not null)
                entry.Lore.Add(variant.Value);
        }
    }

    /// <summary>
    /// Passages whose subject is this option.
    ///
    /// The name must appear as a whole word in capitals, which is the client author's
    /// own marker of what a passage is about ("The LUGIANS are ...", "SOLDIERS are
    /// ..."). Those capitals are load-bearing: matching case-insensitively instead
    /// pulls in passages that merely mention the option, because retail's town prose
    /// says "Holtburg is a picturesque Aluvian hill town" and "Yaraq was founded by
    /// hardy Gharu'ndim", which would hand town descriptions to heritages.
    ///
    /// Capitals alone are still not enough, because a passage may name another option
    /// in capitals too ("The BLUE KNIGHTS fought the RED KNIGHT"). Retail distinguishes
    /// its one genuinely shared passage by conjoining its subjects -- "The UMBRAEN and
    /// PENUMBRAEN are a people born from ..." -- so an option qualifies only if its
    /// name is the first option name in the passage, or is joined to the one before it
    /// by "and". A later, unconjoined mention is somebody else's subject.
    /// </summary>
    private static List<(uint Id, string Text)> MatchLore(
        string displayName, IReadOnlyList<(uint Id, string Text)> pool,
        IReadOnlyList<string> allDisplayNames)
    {
        if (displayName.Length < 3)
        {
            return new List<(uint, string)>();
        }
        return pool
            .Where(candidate => IsSubjectOf(candidate.Text, displayName, allDisplayNames))
            .ToList();
    }

    /// <summary>
    /// Passages about the people this option belongs to that also name the option in full:
    /// its final word in capitals, its whole name in ordinary case, and no option as the
    /// passage's own subject.
    /// </summary>
    private static List<(uint Id, string Text)> MatchPeopleLore(
        string displayName, IReadOnlyList<(uint Id, string Text)> pool,
        IReadOnlyList<string> allDisplayNames)
    {
        var words = displayName.Split(' ', StringSplitOptions.RemoveEmptyEntries);
        if (words.Length < 2)
        {
            return new List<(uint, string)>();
        }
        return pool
            .Where(candidate => SubjectIndex(candidate.Text, words[^1]) >= 0 &&
                WordIndex(candidate.Text, displayName) >= 0 &&
                !allDisplayNames.Any(name => IsSubjectOf(candidate.Text, name, allDisplayNames)))
            .ToList();
    }

    /// <summary>
    /// Index of this option's name as a whole word in capitals, or -1. Searched in the
    /// passage as written: the capitals are the signal, so this must stay
    /// case-sensitive.
    /// </summary>
    private static int SubjectIndex(string text, string displayName)
    {
        var upper = displayName.ToUpperInvariant();
        foreach (var form in new[] { upper, upper + "S" })
        {
            var index = WordIndex(text, form);
            if (index >= 0)
            {
                return index;
            }
        }
        return -1;
    }

    /// <summary>
    /// True when this option is a subject of the passage: the first option named in
    /// capitals in it, or conjoined by "and" to the option named before it.
    /// </summary>
    private static bool IsSubjectOf(
        string text, string displayName, IReadOnlyList<string> allDisplayNames)
    {
        var own = SubjectIndex(text, displayName);
        if (own < 0)
        {
            return false;
        }
        var earlier = allDisplayNames
            .Where(other => !string.Equals(other, displayName, StringComparison.Ordinal))
            .Select(other => SubjectIndex(text, other))
            .Where(index => index >= 0 && index < own)
            .ToList();
        if (earlier.Count == 0)
        {
            return true;
        }
        // Conjoined to the nearest earlier subject, as in "The UMBRAEN and PENUMBRAEN
        // are ...". Anything else between them means this is another passage's subject.
        var nearest = earlier.Max();
        var between = text[nearest..own];
        var separator = between[
            (between.IndexOf(' ') >= 0 ? between.IndexOf(' ') : 0)..].Trim();
        return separator.Equals("and", StringComparison.OrdinalIgnoreCase) ||
            separator.Equals(", and", StringComparison.OrdinalIgnoreCase);
    }

    /// <summary>Index of a whole-word occurrence, or -1.</summary>
    private static int WordIndex(string text, string word)
    {
        var index = text.IndexOf(word, StringComparison.Ordinal);
        while (index >= 0)
        {
            var beforeOk = index == 0 || !IsWordChar(text[index - 1]);
            var after = index + word.Length;
            var afterOk = after >= text.Length || !IsWordChar(text[after]);
            if (beforeOk && afterOk)
            {
                return index;
            }
            index = text.IndexOf(word, index + 1, StringComparison.Ordinal);
        }
        return -1;
    }

    /// <summary>
    /// The short client-authored sentence naming this option's plural directly, if any.
    /// </summary>
    private static (uint Id, string Text)? VariantSentence(string displayName)
    {
        DatStringTable table;
        try
        {
            table = Dats.Language!.Get<DatStringTable>(CharGenStringTable);
        }
        catch
        {
            return null;
        }
        var plural = displayName + "s";
        var matches = table.StringTableData
            .Where(row => row.Strings.Count > 0)
            .Select(row => (row.Id, Text: row.Strings[0]))
            .Where(row => row.Text.Length < LoreMinimumLength)
            .Where(row => row.Text.StartsWith(plural + " ", StringComparison.Ordinal))
            .ToList();
        return matches.Count == 1 ? matches[0] : null;
    }

    /// <summary>
    /// Town prose names the town in ordinary case and describes Dereth rather than a
    /// people, so it anchors on the town name plus a settlement marker.
    /// </summary>
    private static void AssignTownLore(
        TownArt town, IReadOnlyList<(uint Id, string Text)> lore, List<string> problems)
    {
        var matches = lore
            .Where(candidate => ContainsWord(candidate.Text, town.Name))
            .Where(candidate =>
                candidate.Text.Contains("town", StringComparison.OrdinalIgnoreCase) ||
                candidate.Text.Contains("founded", StringComparison.OrdinalIgnoreCase) ||
                candidate.Text.Contains("city", StringComparison.OrdinalIgnoreCase))
            .ToList();
        if (matches.Count > 1)
        {
            var narrowed = matches
                .Where(candidate => candidate.Text.StartsWith(town.Name, StringComparison.Ordinal))
                .ToList();
            if (narrowed.Count == 1)
                matches = narrowed;
        }
        if (matches.Count == 1)
        {
            town.LoreString = $"0x{matches[0].Id:X8}";
            town.Lore = Clean(matches[0].Text);
            return;
        }
        if (matches.Count == 0)
        {
            Console.Error.WriteLine($"  warning: no lore for town \"{town.Name}\". Keeping its map marker.");
            return;
        }
        problems.Add(
            $"lore for town \"{town.Name}\" resolved {matches.Count} passages " +
            $"({string.Join(", ", matches.Select(m => $"0x{m.Id:X8}"))})");
    }

    /// <summary>Case-sensitive whole-word containment (PENUMBRAEN is not UMBRAEN).</summary>
    private static bool ContainsWord(string text, string word)
    {
        var index = text.IndexOf(word, StringComparison.Ordinal);
        while (index >= 0)
        {
            var beforeOk = index == 0 || !IsWordChar(text[index - 1]);
            var after = index + word.Length;
            var afterOk = after >= text.Length || !IsWordChar(text[after]);
            if (beforeOk && afterOk)
                return true;
            index = text.IndexOf(word, index + 1, StringComparison.Ordinal);
        }
        return false;
    }

    private static bool IsWordChar(char value) =>
        char.IsLetterOrDigit(value) || value == '\'';
}
