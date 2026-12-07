# Decal ContainerOpened

The x86 Automation interface `IACHooksEvents.ContainerOpened(containerId)`
uses DISPID 8 with one `VT_I4`. It carries the external container's instance
ID on open and zero on close.

The stock open changed from zero to a generated chest after its inbound
`ViewContents` (`F7B0/0196`). The callback ran after inbound dispatch and
`MessageProcessed`, and `IACHooks.OpenedContainer` still returned zero inside
the handler. Reusing the chest sent `CloseContainer` (`F7B0/0052`). The
callback again followed dispatch and processing, and the getter still held
the chest ID inside the handler. The callback followed the corresponding
processed event by 6.241 ms on open and 5.184 ms on close. Native preserves
the observed ordering and publishes the new getter value on return.

The paired owned-pack control produced no callback. An owned pack still
updates its contents. See [opened-container identity](decal-opened-container.md)
for ownership and projection. The native hook reports changes to the
effective external identity. Repeated same-identity records and a close
when already closed do not emit another callback. Stock duplicate-record
behavior has not been measured.

Private stock evidence: AC/Reports/6787/20261204-stock-container.
