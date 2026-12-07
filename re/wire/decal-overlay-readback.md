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
- Poll an earlier slot once with `LockRect(READONLY | DONOTWAIT)`. A busy
  slot remains pending; there is no retry loop inside a pump pass.
- Read completed slots in submission order. Compare their pixels with the
  last published image and publish only the changed rectangle.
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
