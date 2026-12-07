# Decal service object discovery

Stock exposes its initialized Input service through both the registered service
class and `IDecal.Object("services\\DecalInput.InputService", requested IID)`.
The public interface is `IInputService` from the installed Decal Input type
library. The paired SDK sweep returned a nonnull object on stock and null on
native. Native's retained startup log independently records activation,
Initialize, BeforePlugins and AfterPlugins for that same registered service;
the per-user missing Enabled value leaves it enabled. This is a path-binding
gap rather than a missing service startup.

The native object path returns the requested interface from the already-loaded
service instance. It does not activate a second service or create a new timer
owner. An unsupported IID preserves QueryInterface's failure. Removing the
service removes the path's object, following the host's existing unloaded-path
behavior. Service lifecycle, timer pacing and input delivery are unchanged.

The separately observed SpellFilter path is not implemented by this binding
slice. Native currently has no registered SpellFilter instance behind either
`IDecal.Object` or `INetService.Filter`. Verify its registration, enablement and
initialization independently before choosing its implementation.

Private paired observations are under `AC\Reports\6814\20261204-paired-v3\`
on the LAN NAS.
