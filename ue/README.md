# ue/ -- Unreal Engine 5 game project

The modern renderer and input front end: `Mattekar.uproject` with the `Mattekar` and
`MattekarEditor` targets. It reads world state from the bridge's shared memory, renders it,
owns the native UI, and writes input and semantic requests back to the hidden client.

## Engine

Targets the project-exclusive, modifiable fork
[lack435/UnrealEngine](https://github.com/lack435/UnrealEngine) (branch `release`),
provisioned as a gitignored local clone at `../engine` (fetched by `setup.bat`).

The fork is private, like every copy of Epic's source, and cannot be made public. It is
still open to any contributor who can get UE source at all. Link your GitHub account to
Epic Games and accept the UE EULA at
[unrealengine.com/account](https://www.unrealengine.com/account/connections), then accept
the emailed invitation to the `@EpicGames` GitHub organization. That gives you read access
to Epic's repository and, through inherited team permissions, to this fork; no separate
invitation to the fork is needed. The fork is upstream's release tag plus a few small patches,
listed in [building-ue.md](../docs/building-ue.md) under "Engine fork patches".

Engine source is only needed to build this project; bridge, RE and MCP work need none of it.

## Runtime shape

- The **`AcBridge`** project plugin opens the versioned shared region
  (`OpenFileMapping`/`MapViewOfFile`), validates every seqlocked channel, and writes bounded
  input and semantic operation requests back through the bridge. `UAcBridgeSubsystem` is the
  composition root and frame pump for ordered `UAcDomain`s (the registration list in its
  `Initialize` is the source of truth): assets, world mirror and streaming, camera, weather
  and surface response, lighting, audio, Decal, native UI, inventory, character, pre-world,
  the portal transition, and more. New features go in a domain, not the subsystem tick.
- Sibling modules in the same plugin: `MattekarRendition` (rendition catalog and provider
  plans), `MattekarContentBootstrap` and `MattekarSettingsBootstrap` (early-loading content
  mount and settings apply), `MattekarMeshRepresentation` (runtime distance fields and Lumen
  cards), and the editor-only `AcBridgeEditor` and `AcBridgeCommandlets`.
- DAT-derived Classic content comes from the player's Local content set (runtime archives
  built by datpipe), not cooked assets; authored Base and Remastered art ships with the
  game.
- Enhanced Input and native Slate/UMG widgets on the shared UI kit drive the client surface.

## Build

```
py tools\run_ubt.py MattekarEditor Win64 Development ^
  -project="<repo>\ue\Mattekar.uproject" -WaitMutex
```

The build targets use `BuildSettingsVersion.Latest` to match the source engine
(its editor build products are shared with this project's editor target).
For worktrees, use the real engine path with `-project=<worktree>` and never
junction `engine/`; see [building-ue.md](../docs/building-ue.md).
