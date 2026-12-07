# docs/modding -- the modding guides

Getting-started guides written for readers outside the project, meant to be published on
mattekar.ac as well as read here:

| File | Audience |
|---|---|
| [getting-started-players.md](getting-started-players.md) | Players: install, check, turn off and remove UI mods |
| [getting-started-authors.md](getting-started-authors.md) | Mod authors: make, test, build and share a UI mod |

The technical reference stays [../ui-mods.md](../ui-mods.md); the design is ADR 0050.

## Format (so the website can ingest the guides unchanged)

The site (`lack435/mattekar-site`) is Astro. These files follow its content-collection
conventions, so a sync can copy them in, as `scripts/sync_brand.py` copies the brand:

- **Front matter** carries `title`, `description` and `audience`; the first heading repeats
  the title.
- **Plain Markdown, no HTML.** No bare angle brackets outside code (Astro reads `<word>` in
  a `.md` page as a tag): write placeholders as `VERSION` or in a code span.
- **Links:** the two guides link to each other with relative `.md` links (a sync rewrites
  them to the site's routes); everything else is an absolute URL, to the public repository
  (`https://github.com/lack435/mattekar-project/blob/main/...`) or the release host.
- **Player-facing words:** no ADR numbers, internal tool names or repository jargon in the
  player guide; ASCII only, as everywhere in the repository.

Keep the guides true to the current behaviour: when the mod workflow changes, change them in
the same pull request.
