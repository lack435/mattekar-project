// Read-only probe: dump the live GameSky CelestialPosition array (sun, moons,
// stars, cloud layers). Backs issue #1437 (present Auberean's two moons).
//
// Walk: active LScape* global -> LScape.sky (GameSky*) -> GameSky.sky_obj_pos
// SmartArray -> CelestialPosition[]. Offsets from re/offsets/weather.md
// (non-ASLR acclient.exe, imagebase 0x400000). The SmartArray header is
// {data +0x00, capacity +0x04, count +0x08}; each element is a 44-byte record.
//
// The 44-byte record, mapped byte-for-byte from a live raw-word dump (see
// weather.md "Celestial bodies"):
//   +0x00 u32  gfx_id           (0x01.. GfxObj; celestials)
//   +0x04 u32  pes_id           (0x33.. PhysicsScript; set on cloud/weather rows only)
//   +0x08 f32  heading-ish angle (0 for most; 270 seen on one star slot)
//   +0x0C f32  rotate / arc angle (the moon's sky-arc position -- the value #1437 renders by)
//   +0x10 f32  tex velocity X   (cloud/rain layers)
//   +0x14 f32  tex velocity Y
//   +0x18 f32  (0 in all observed rows)
//   +0x1C f32  Transparent       (-1 opaque, [0,99) translucent, 100 hidden)
//   +0x20 f32  Luminosity
//   +0x24 f32  MaxBright
//              (These three map to the dat SkyObjectReplace Transparent/Luminosity/
//              MaxBright fields; pinned by a dat-to-runtime cross-check -- see
//              re/offsets/weather.md "Celestial bodies".)
//   +0x28 u32  properties        (weather gate bit 0x4)
//
// The array is time-of-day filtered by the client, so the moons (0x01001F67
// Rez'arel, 0x01001F6A Alb'arel) only populate at night -- drive the client to a
// night phase before running to see them.
//
//   run via: mcp ac-bridge run_frida_probe --script_name ac_celestial_probe.js
try {
  const m = Process.getModuleByName('acclient.exe');
  const base = m.base;

  const lscapePtr = base.add(0x4456F0).readPointer();       // active LScape* (DAT_008456f0)
  if (lscapePtr.isNull()) throw new Error('LScape* global is null (not in-world?)');
  const sky = lscapePtr.add(0x20).readPointer();            // LScape.sky -> GameSky*
  if (sky.isNull()) throw new Error('GameSky* is null');

  // This runs on the injected JS thread, not the client's frame pump, so a concurrent
  // GetSky resize could tear the SmartArray header out from under us. A fully
  // synchronized read belongs in the bridge's end-frame producer (PR 2); here we take a
  // stable snapshot: re-read {data,capacity,count} until two consecutive reads agree,
  // then validate. Fail closed rather than fault on a torn/implausible header.
  function readHeader() {
    return {
      data: sky.add(0x00).readPointer(),
      capacity: sky.add(0x04).readU32() & 0x7FFFFFFF,       // mask ownership/packed high bit
      count: sky.add(0x08).readU32(),
    };
  }
  function sameHeader(a, b) {
    return a.data.equals(b.data) && a.capacity === b.capacity && a.count === b.count;
  }
  let h = readHeader();
  let stable = false;
  for (let attempt = 0; attempt < 16; attempt++) {
    const h2 = readHeader();
    if (sameHeader(h, h2)) { stable = true; break; }
    h = h2;
  }
  if (!stable) throw new Error('sky_obj_pos header never settled (client resizing?)');
  const { data, capacity, count } = h;
  if (data.isNull()) throw new Error('sky_obj_pos.data is null');
  if (capacity === 0 || capacity > 4096) throw new Error('implausible capacity ' + capacity);
  if (count > capacity) throw new Error('count ' + count + ' > capacity ' + capacity);

  const rows = [];
  const n = Math.min(count, capacity, 64);
  for (let i = 0; i < n; i++) {
    const e = data.add(i * 44);                             // CelestialPosition stride
    const gfx = e.readU32() >>> 0;
    if (gfx === 0) continue;                                // skip empty slots
    rows.push({
      i,
      gfx_id: '0x' + gfx.toString(16).padStart(8, '0'),
      pes_id: '0x' + (e.add(0x04).readU32() >>> 0).toString(16).padStart(8, '0'),
      heading: Number(e.add(0x08).readFloat().toFixed(4)),
      rotate: Number(e.add(0x0C).readFloat().toFixed(4)),   // sky-arc angle (moon position)
      tex_velocity: [Number(e.add(0x10).readFloat().toFixed(4)), Number(e.add(0x14).readFloat().toFixed(4))],
      f18: Number(e.add(0x18).readFloat().toFixed(4)),
      transparent: Number(e.add(0x1C).readFloat().toFixed(3)),
      luminosity: Number(e.add(0x20).readFloat().toFixed(3)),
      max_bright: Number(e.add(0x24).readFloat().toFixed(3)),
      properties: '0x' + (e.add(0x28).readU32() >>> 0).toString(16),
    });
  }
  send({ ok: true, capacity, count, populated: rows.length, rows });
} catch (err) {
  send({ ok: false, error: String(err), stack: err.stack });
}
