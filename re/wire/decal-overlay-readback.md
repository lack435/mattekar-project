# Native Decal overlay readback

The sidecar owns its D3D9 device and calls the installed rendering service's
2D pass. This is presentation only; plugin callbacks, native chat offers and
message-ring dispatch share its main thread. A GPU read must not hold that
thread while waiting for rendering to finish.

## Observed boundary

The synchronous `GetRenderTargetData` path in native PIE averaged 547 ms per
frame and peaked at 2.3 s on dan. The session's unclaimed chat offer expires
after 0.3 s. A notice arriving during a single read therefore reaches the
plugin too late even when the message ring is otherwise drained.

The shared overlay frame stays a premultiplied A8R8G8B8 image, published with
its existing generation and seqlock. A delayed frame is acceptable; holding
plugin dispatch until a GPU frame completes is not.

## Readback behavior

- Keep three standalone lockable render targets. Draw only into a free slot.
- After drawing, issue the slot's event query and submit it once with
  `GetData(D3DGETDATA_FLUSH)`. The offscreen device has no `Present` loop.
- On a later pump pass, check the oldest event with `GetData(0)`. Try
  `LockRect(READONLY | DONOTWAIT)` when the event is ready. A busy slot
  remains pending until the next attempt.
- If the event is still pending after 250 ms, the next scheduled draw pass
  can flush it again to submit stalled work or detect device loss.
- While the overlay is active, poll pending targets between scheduled draws
  and plugin callbacks. The extra polling uses the nonblocking lock and resets
  any refusal streak when a nonblocking readback succeeds. The Intel
  completed-surface fallback runs on scheduled draw passes.
- On non-Intel adapters, keep using `LockRect(READONLY | DONOTWAIT)` so
  transient misses never block the pump. Only when all three slots are pending
  and scheduled passes see completed events refuse `DONOTWAIT` with no readback
  progress for one second (at least four scheduled passes), take one blocking
  `LockRect(READONLY)` on the oldest completed slot to drain it, then return to
  `DONOTWAIT` immediately on the next pass.
- Read completed slots in submission order. Compare their pixels with the
  last completed service image. Compose recorded HUDs and classic views over
  that image, then publish only the rectangle that changed in the composite.
- Compose recorded HUD changes on plugin frames even when a service slot is
  busy. The sidecar already has the HUD pixels in CPU memory.
- If all slots are pending, skip drawing. Never overwrite a pending target.
- On resize discard the old slots and pixels, allocate the new size, and
  publish the first completed frame as entirely dirty.
- Drain native notices before the next frame so an already available chat
  offer gets its acknowledgment before rendering work begins.

The D3D9 contract permits `D3DLOCK_DONOTWAIT` on a standalone surface created
by `CreateRenderTarget` with `Lockable=TRUE`. It returns
`D3DERR_WASSTILLDRAWING` when an immediate lock is unavailable:
[D3DLOCK](https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3dlock),
[LockRect](https://learn.microsoft.com/en-us/windows/win32/api/d3d9helper/nf-d3d9helper-idirect3dsurface9-lockrect).
This does not apply to a render-target texture, whose surface is not lockable.
The [D3D9 query contract](https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3dquery9-getdata)
describes the need to flush batched commands and how a flush reports device loss.
