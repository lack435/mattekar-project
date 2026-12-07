// Darkness card draw state (#4657): how retail draws its darkness sprite (GfxObj 0x01001A6F).
//
// Counts the darkness parts CPhysicsPart_Draw sees in a frame and the alpha-list entries queued for
// their mesh (D3DPolyRender_AddMeshToAlphaList), then, for every D3D draw issued while the alpha list
// flushes (D3DPolyRender_FlushAlphaList -> DrawIndexedPrimitive), reads the render states that
// decide how cards stack (depth test and write, blend, alpha test), the bound texture (to tell the
// darkness draws apart) and the view-space depth (draw order). For the first darkness draw it also
// reads what feeds the blend's alpha (texture stage ops, shaders, material, texture factor, lighting,
// the vertex buffer's positions, colours and UVs) and the world pass's camera (position, forward,
// vertical FOV), which a Mattekar shot can copy to frame the same view.
// Then it measures what the cards do to the frame, from read-backs of the render target
// (GetRenderTargetData into a system-memory copy), in stages, one frame each:
//   per_card_measure  a few cards 2-8 m ahead: one pixel near the card's centre, before and after it;
//   stack_grid        8 x 6 pixels before and after the whole alpha flush (what the stack lets through);
//   per_draw_trace    three passage pixels across every darkness draw of a frame, in draw order;
//   card_footprints   a 16 x 12 grid before and after single near, behind-camera and mid cards, with
//                     the quad's corners projected to the screen.
// Read-only toward the game: it calls Get* device methods, read-only locks and copies into its own
// surface, on the render thread inside the client's own draw.
'use strict';

// #include _endscene.js

const PSZ = Process.pointerSize;
const exe = Process.getModuleByName('acclient.exe').base;
function va(address) { return exe.add(address - 0x400000); }
const PART_DRAW = va(0x50E270);      // CPhysicsPart_Draw (thiscall, part in ECX)
const ADD_TO_ALPHA = va(0x59D240);   // D3DPolyRender_AddMeshToAlphaList (mesh, subset, surface, ...)
const FLUSH_ALPHA = va(0x59E3F0);    // D3DPolyRender_FlushAlphaList
const DARK_GFX = 0x01001A6F;
const GFX_CONSTRUCTED_MESH = 108;    // CGfxObj::constructed_mesh
const DEV_RELEASE = 2, DEV_GETTRANSFORM = 45, DEV_GETMATERIAL = 50, DEV_GETRENDERSTATE = 58, DEV_GETTEXTURE = 64,
	DEV_GETTSS = 66, DEV_DIP = 82, DEV_GETFVF = 90, DEV_GETVS = 93, DEV_GETPS = 108;
const TEX_GETLEVELDESC = 17, TEX_LOCKRECT = 19, TEX_UNLOCKRECT = 20;
const TSS = {COLOROP: 1, COLORARG1: 2, COLORARG2: 3, ALPHAOP: 4, ALPHAARG1: 5, ALPHAARG2: 6};
const EXTRA_STATES = {LIGHTING: 137, COLORVERTEX: 141, DIFFUSEMATERIALSOURCE: 145, TEXTUREFACTOR: 60, FOGENABLE: 28};
const STATES = {ZENABLE: 7, ZWRITEENABLE: 14, ALPHATESTENABLE: 15, SRCBLEND: 19, DESTBLEND: 20,
	ZFUNC: 23, ALPHAREF: 24, ALPHAFUNC: 25, ALPHABLENDENABLE: 27};

function vfn(obj, index, ret, args) {
	return new NativeFunction(obj.readPointer().add(index * PSZ).readPointer(), ret, args, 'stdcall');
}
function bytes(at) {
	return Array.from(new Uint8Array(at.readByteArray(8))).map(b => b.toString(16).padStart(2, '0')).join(' ');
}
const prologues = {PART_DRAW: bytes(PART_DRAW), ADD_TO_ALPHA: bytes(ADD_TO_ALPHA), FLUSH_ALPHA: bytes(FLUSH_ALPHA)};

const darkMeshes = new Set();
let partsThisFrame = new Set();
Interceptor.attach(PART_DRAW, { onEnter() {
	try {
		const part = this.context.ecx;
		const array = part.add(32).readPointer();
		if (array.isNull()) { return; }
		const gfx = array.readPointer();
		if (gfx.isNull() || gfx.add(0x28).readU32() !== DARK_GFX) { return; }
		partsThisFrame.add(part.toString());
		const mesh = gfx.add(GFX_CONSTRUCTED_MESH).readPointer();
		if (!mesh.isNull()) { darkMeshes.add(mesh.toString()); }
	} catch (e) { /* a part mid-teardown */ }
}});

let addsThisFrame = 0;
const addShapes = {};
Interceptor.attach(ADD_TO_ALPHA, { onEnter() {
	const stack = i => this.context.esp.add(4 + 4 * i);
	if (!darkMeshes.has(stack(0).readPointer().toString())) { return; }
	++addsThisFrame;
	const key = 'subset=' + stack(1).readS32() + ' surface=' + stack(2).readPointer() +
		' flags=' + [stack(3).readU8(), stack(4).readU8(), stack(5).readU8()].join(',');
	addShapes[key] = (addShapes[key] || 0) + 1;
}});

// The whole stack: a grid of pixels read as the flush starts and as it ends, once, after the other
// measurements (the flush also draws a few other alpha surfaces; they are counted in draws_by_texture).
let inFlush = 0;
let gridDone = false;
let gridBefore = null;
let GRID_X = 8, GRID_Y = 6;
let footprintArmed = false;
let traceArmed = false;
let trace = [];
const TRACE_POINTS = [[0.4375, 0.25], [0.5, 0.4], [0.5625, 0.6]];   // fractions of the viewport (x, y)
function readPoints(dev, points) {
	const port = Memory.alloc(24);
	vfn(dev, DEV_GETVIEWPORT, 'int', ['pointer', 'pointer'])(dev, port);
	const w = port.add(8).readU32(), h = port.add(12).readU32();
	const image = readImage(dev);
	if (!image) { return null; }
	return points.map(([fx, fy]) => {
		const row = image.rows[Math.min(image.rows.length - 1, Math.floor(fy * h / IMAGE_STEP))];
		return row[Math.min(row.length - 1, Math.floor(fx * w / IMAGE_STEP))];
	});
}
let footprints = [];
// The whole frame, every STEP-th pixel, as RGB sums (one copy of the render target).
const IMAGE_STEP = 8;
function readImage(dev) {
	const ppTarget = Memory.alloc(PSZ);
	if (vfn(dev, DEV_GETRENDERTARGET, 'int', ['pointer', 'uint', 'pointer'])(dev, 0, ppTarget) !== 0) { return null; }
	const target = ppTarget.readPointer();
	try {
		const desc = Memory.alloc(32);
		vfn(target, SURF_GETDESC, 'int', ['pointer', 'pointer'])(target, desc);
		const width = desc.add(24).readU32(), height = desc.add(28).readU32();
		if (!readPixel(dev, 0, 0)) { return null; }   // creates the system copy at the right size
		if (vfn(dev, DEV_GETRTDATA, 'int', ['pointer', 'pointer', 'pointer'])(dev, target, systemCopy) !== 0) { return null; }
		const locked = Memory.alloc(8);
		if (vfn(systemCopy, SURF_LOCKRECT, 'int', ['pointer', 'pointer', 'pointer', 'uint'])(systemCopy, locked, ptr(0), 0x10) !== 0) { return null; }
		try {
			const pitch = locked.readS32(), bits = locked.add(4).readPointer();
			const rows = [];
			for (let y = IMAGE_STEP / 2; y < height; y += IMAGE_STEP) {
				const row = [];
				for (let x = IMAGE_STEP / 2; x < width; x += IMAGE_STEP) {
					const at = bits.add(y * pitch + x * 4);
					row.push(at.readU8() + at.add(1).readU8() + at.add(2).readU8());
				}
				rows.push(row);
			}
			return {width, height, step: IMAGE_STEP, rows};
		} finally {
			vfn(systemCopy, SURF_UNLOCKRECT, 'int', ['pointer'])(systemCopy);
		}
	} finally {
		vfn(target, DEV_RELEASE, 'uint', ['pointer'])(target);
	}
}

function readGrid(dev) {
	const port = Memory.alloc(24);
	if (vfn(dev, DEV_GETVIEWPORT, 'int', ['pointer', 'pointer'])(dev, port) !== 0) { return null; }
	const x0 = port.readU32(), y0 = port.add(4).readU32(), w = port.add(8).readU32(), h = port.add(12).readU32();
	const grid = [];
	for (let j = 0; j < GRID_Y; ++j) {
		const row = [];
		for (let i = 0; i < GRID_X; ++i) {
			const px = readPixel(dev, Math.round(x0 + (i + .5) * w / GRID_X), Math.round(y0 + (j + .5) * h / GRID_Y));
			row.push(px ? px[0] + px[1] + px[2] : null);
		}
		grid.push(row);
	}
	return grid;
}
Interceptor.attach(FLUSH_ALPHA, {
	onEnter() {
		++inFlush;
		this.grid = device && measureDone && !gridDone && !gridBefore;
		if (this.grid) {
			gridBefore = readGrid(device);
		}
	},
	onLeave() {
		--inFlush;
		if (footprintArmed && footprints.length) {
			footprintArmed = false;
			send({type: 'card_footprints', note: 'percent kept per 16x12 cell by one darkness draw (null: too dark to tell)', footprints});
		}
		if (traceArmed && trace.length) {
			traceArmed = false;
			send({type: 'per_draw_trace', points: TRACE_POINTS, trace});
			footprintArmed = true;
		}
		if (!this.grid || !gridBefore) { return; }
		gridDone = true;
		const after = readGrid(device);
		const kept = gridBefore.map((row, j) => row.map((b, i) => b > 15 ? +(after[j][i] / b).toFixed(2) : null));
		send({type: 'stack_grid', note: 'sum of RGB per cell, before and after the alpha flush; kept = after/before',
			before: gridBefore, after, kept});
		traceArmed = true;
	}
});

let device = null;
let sampleTexture = null;
const DEV_GETRENDERTARGET = 38, DEV_GETRTDATA = 32, DEV_CREATEOFFSCREEN = 36, DEV_GETVIEWPORT = 48;
const SURF_GETDESC = 12, SURF_LOCKRECT = 13, SURF_UNLOCKRECT = 14;
let systemCopy = null;
let measures = [];
let measureDone = false;
function readPixel(dev, x, y) {
	const ppTarget = Memory.alloc(PSZ);
	if (vfn(dev, DEV_GETRENDERTARGET, 'int', ['pointer', 'uint', 'pointer'])(dev, 0, ppTarget) !== 0) { return null; }
	const target = ppTarget.readPointer();
	try {
		const desc = Memory.alloc(32);
		vfn(target, SURF_GETDESC, 'int', ['pointer', 'pointer'])(target, desc);
		const format = desc.readU32(), width = desc.add(24).readU32(), height = desc.add(28).readU32();
		if (!systemCopy) {
			const pp = Memory.alloc(PSZ);
			if (vfn(dev, DEV_CREATEOFFSCREEN, 'int', ['pointer', 'uint', 'uint', 'uint', 'uint', 'pointer', 'pointer'])(
				dev, width, height, format, 2, pp, ptr(0)) !== 0) { return null; }
			systemCopy = pp.readPointer();
		}
		if (vfn(dev, DEV_GETRTDATA, 'int', ['pointer', 'pointer', 'pointer'])(dev, target, systemCopy) !== 0) { return null; }
		const locked = Memory.alloc(8);
		if (vfn(systemCopy, SURF_LOCKRECT, 'int', ['pointer', 'pointer', 'pointer', 'uint'])(systemCopy, locked, ptr(0), 0x10) !== 0) { return null; }
		try {
			const at = locked.add(4).readPointer().add(y * locked.readS32() + x * 4);
			return [at.add(2).readU8(), at.add(1).readU8(), at.readU8()];
		} finally {
			vfn(systemCopy, SURF_UNLOCKRECT, 'int', ['pointer'])(systemCopy);
		}
	} finally {
		vfn(target, DEV_RELEASE, 'uint', ['pointer'])(target);
	}
}
const DEV_GETSTREAMSOURCE = 101, VB_LOCK = 11, VB_UNLOCK = 12, VB_GETDESC = 13;
function readVertices(args) {
	// DrawIndexedPrimitive(dev, type, BaseVertexIndex, MinVertexIndex, NumVertices, startIndex, primCount)
	const dev = args[0];
	const ppBuffer = Memory.alloc(PSZ), offset = Memory.alloc(4), stride = Memory.alloc(4);
	if (vfn(dev, DEV_GETSTREAMSOURCE, 'int', ['pointer', 'uint', 'pointer', 'pointer', 'pointer'])(dev, 0, ppBuffer, offset, stride) !== 0 ||
		ppBuffer.readPointer().isNull()) { return 'no stream'; }
	const buffer = ppBuffer.readPointer();
	const result = {stride: stride.readU32(), offset: offset.readU32(), base: args[2].toInt32(), min: args[3].toInt32(),
		count: args[4].toInt32(), prims: args[6].toInt32()};
	try {
		const desc = Memory.alloc(24);
		if (vfn(buffer, VB_GETDESC, 'int', ['pointer', 'pointer'])(buffer, desc) === 0) {
			result.pool = desc.add(12).readU32();
			result.usage = '0x' + desc.add(8).readU32().toString(16);
		}
		const bits = Memory.alloc(PSZ);
		if (vfn(buffer, VB_LOCK, 'int', ['pointer', 'uint', 'uint', 'pointer', 'uint'])(buffer, 0, 0, bits, 0x10) !== 0) {
			result.lock = 'failed';
			return result;
		}
		try {
			result.vertices = [];
			const first = result.base + result.min;
			for (let i = 0; i < Math.min(result.count, 8); ++i) {
				const at = bits.readPointer().add(result.offset + (first + i) * result.stride);
				const f = k => +at.add(k).readFloat().toFixed(3);
				const colour = at.add(24).readU32();
				result.vertices.push({xyz: [f(0), f(4), f(8)], diffuse_argb: '0x' + colour.toString(16).padStart(8, '0'),
					uv0: [f(28), f(32)], uv1: [f(36), f(40)]});
			}
		} finally {
			vfn(buffer, VB_UNLOCK, 'int', ['pointer'])(buffer);
		}
	} finally {
		vfn(buffer, DEV_RELEASE, 'uint', ['pointer'])(buffer);
	}
	return result;
}

// The quad's corners (the GfxObj's +-0.7 m in x and z) in screen pixels, with their view depth, and
// the world matrix's rows (its axes and translation).
function projectCorners(dev, getTransform) {
	const world = Memory.alloc(64), view = Memory.alloc(64), proj = Memory.alloc(64), port = Memory.alloc(24);
	if (getTransform(dev, 256, world) !== 0 || getTransform(dev, 2, view) !== 0 || getTransform(dev, 3, proj) !== 0) { return null; }
	vfn(dev, DEV_GETVIEWPORT, 'int', ['pointer', 'pointer'])(dev, port);
	const w = port.add(8).readU32(), h = port.add(12).readU32();
	const mul = (vec, m) => [0, 1, 2, 3].map(c => vec[0] * m.add(4 * c).readFloat() + vec[1] * m.add(16 + 4 * c).readFloat() +
		vec[2] * m.add(32 + 4 * c).readFloat() + vec[3] * m.add(48 + 4 * c).readFloat());
	const rows = [0, 1, 2, 3].map(r => [0, 1, 2].map(c => +world.add(16 * r + 4 * c).readFloat().toFixed(2)));
	const corners = [[-0.7, 0, 0.7], [0.75, 0, 0.7], [0.75, 0, -0.7], [-0.7, 0, -0.7], [0, 0, 0]].map(v => {
		const eye = mul(mul([v[0], v[1], v[2], 1], world), view);
		const clip = mul(eye, proj);
		return clip[3] > 1e-4 ? [Math.round((clip[0] / clip[3] * .5 + .5) * w), Math.round((.5 - clip[1] / clip[3] * .5) * h), +eye[2].toFixed(2)]
			: ['behind', +eye[2].toFixed(2)];
	});
	return {world_rows: rows, corners_tl_tr_br_bl_centre: corners};
}

function projectAbove(dev, getTransform) {
	const world = Memory.alloc(64), view = Memory.alloc(64), proj = Memory.alloc(64), port = Memory.alloc(24);
	if (getTransform(dev, 256, world) !== 0 || getTransform(dev, 2, view) !== 0 || getTransform(dev, 3, proj) !== 0) { return null; }
	if (vfn(dev, DEV_GETVIEWPORT, 'int', ['pointer', 'pointer'])(dev, port) !== 0) { return null; }
	let v = [world.add(48).readFloat(), world.add(52).readFloat(), world.add(56).readFloat() + 0.5, 1];
	const mul = (vec, m) => [0, 1, 2, 3].map(c => vec[0] * m.add(4 * c).readFloat() + vec[1] * m.add(16 + 4 * c).readFloat() +
		vec[2] * m.add(32 + 4 * c).readFloat() + vec[3] * m.add(48 + 4 * c).readFloat());
	const eye = mul(v, view);
	const clip = mul(eye, proj);
	if (clip[3] <= 0.5) { return null; }
	const x0 = port.readU32(), y0 = port.add(4).readU32(), w = port.add(8).readU32(), h = port.add(12).readU32();
	const x = Math.round(x0 + (clip[0] / clip[3] * 0.5 + 0.5) * w), y = Math.round(y0 + (0.5 - clip[1] / clip[3] * 0.5) * h);
	if (x < x0 + 2 || y < y0 + 2 || x >= x0 + w - 2 || y >= y0 + h - 2) { return null; }
	return {x, y, eye_z: +eye[2].toFixed(2)};
}
let frames = 0;
let frameDraws = [];
let sample = null;
let detail = null;
const out = Memory.alloc(80);
function texelProfile(texture) {
	const result = {};
	const desc = Memory.alloc(32);
	if (vfn(texture, TEX_GETLEVELDESC, 'int', ['pointer', 'uint', 'pointer'])(texture, 0, desc) !== 0) { return result; }
	result.format = desc.readU32();
	result.pool = desc.add(12).readU32();
	const width = desc.add(24).readU32(), height = desc.add(28).readU32();
	result.size = [width, height];
	const locked = Memory.alloc(8);
	if (vfn(texture, TEX_LOCKRECT, 'int', ['pointer', 'uint', 'pointer', 'pointer', 'uint'])(texture, 0, locked, ptr(0), 0x10) !== 0) {
		result.lock = 'failed';
		return result;
	}
	try {
		const pitch = locked.readS32(), bits = locked.add(4).readPointer();
		if (result.format === 21 || result.format === 22) {   // A8R8G8B8 / X8R8G8B8
			const row = Math.floor(height / 2);
			result.row_bgra = [];
			for (let x = 0; x < width; x += Math.max(1, Math.floor(width / 16))) {
				const at = bits.add(row * pitch + x * 4);
				result.row_bgra.push([at.readU8(), at.add(1).readU8(), at.add(2).readU8(), at.add(3).readU8()]);
			}
		} else {
			result.first_bytes = bytes(bits);
		}
	} finally {
		vfn(texture, TEX_UNLOCKRECT, 'int', ['pointer', 'uint'])(texture, 0);
	}
	return result;
}
function attachDraw(dev) {
	const getState = vfn(dev, DEV_GETRENDERSTATE, 'int', ['pointer', 'uint', 'pointer']);
	const getTransform = vfn(dev, DEV_GETTRANSFORM, 'int', ['pointer', 'uint', 'pointer']);
	const getTexture = vfn(dev, DEV_GETTEXTURE, 'int', ['pointer', 'uint', 'pointer']);
	Interceptor.attach(dev.readPointer().add(DEV_DIP * PSZ).readPointer(), { onEnter(args) {
		this.measure = null;
		this.footprint = null;
		this.trace = null;
		if (traceArmed && inFlush > 0) {
			if (getTexture(args[0], 0, out) === 0 && !out.readPointer().isNull()) {
				const texture = out.readPointer();
				const isDark = texture.toString() === sampleTexture;
				vfn(texture, DEV_RELEASE, 'uint', ['pointer'])(texture);
				if (isDark) {
					getTransform(args[0], 256, out);
					const x = out.add(48).readFloat(), y = out.add(52).readFloat(), z = out.add(56).readFloat();
					getTransform(args[0], 2, out);
					const m = i => out.add(4 * i).readFloat();
					this.trace = {view_z: +(x * m(2) + y * m(6) + z * m(10) + m(14)).toFixed(2), before: readPoints(args[0], TRACE_POINTS)};
					this.dev = args[0];
				}
			}
		}
		if (footprintArmed && inFlush > 0 && footprints.length < 9) {
			if (getTexture(args[0], 0, out) === 0 && !out.readPointer().isNull()) {
				const texture = out.readPointer();
				const isDark = texture.toString() === sampleTexture;
				vfn(texture, DEV_RELEASE, 'uint', ['pointer'])(texture);
				if (isDark && getTransform(args[0], 256, out) === 0) {
					const x = out.add(48).readFloat(), y = out.add(52).readFloat(), z = out.add(56).readFloat();
					const scale = Math.hypot(out.readFloat(), out.add(4).readFloat(), out.add(8).readFloat());
					getTransform(args[0], 2, out);
					const m = i => out.add(4 * i).readFloat();
					const eyeZ = x * m(2) + y * m(6) + z * m(10) + m(14);
					// The nearest cards, ones centred behind the camera, and a mid one.
					const wanted = (eyeZ > -2.5 && eyeZ < 0) ? 'behind' : (eyeZ >= 0 && eyeZ < 1.5) ? 'near' : (eyeZ > 3.5 && eyeZ < 4.2) ? 'mid' : null;
					const have = footprints.filter(f => f.kind === wanted).length;
					if (wanted && have < 3) {
						GRID_X = 16; GRID_Y = 12;
						this.footprint = {kind: wanted, eye_z: +eyeZ.toFixed(2), world_scale: +scale.toFixed(2),
							corners: projectCorners(args[0], getTransform), before: readGrid(args[0])};
						this.dev = args[0];
					}
				}
			}
		}
		if (sampleTexture && !measureDone && inFlush > 0 && measures.length < 10) {
			if (getTexture(args[0], 0, out) === 0 && !out.readPointer().isNull()) {
				const texture = out.readPointer();
				const isDark = texture.toString() === sampleTexture;
				vfn(texture, DEV_RELEASE, 'uint', ['pointer'])(texture);
				if (isDark) {
					const at = projectAbove(args[0], getTransform);
					if (at && at.eye_z >= 2 && at.eye_z <= 8) {
						this.measure = at;
						at.before = readPixel(args[0], at.x, at.y);
						this.dev = args[0];
					}
				}
			}
		}
		if (inFlush <= 0 || frames < 3 || (sample && detail)) { return; }
		const row = {};
		row.clip_planes = getState(args[0], 152, out) === 0 ? out.readU32() : null;   // D3DRS_CLIPPLANEENABLE
		row.scissor = getState(args[0], 174, out) === 0 ? out.readU32() : null;       // D3DRS_SCISSORTESTENABLE
		if (row.scissor && vfn(args[0], 76, 'int', ['pointer', 'pointer'])(args[0], out) === 0) {
			row.scissor_rect = [out.readS32(), out.add(4).readS32(), out.add(8).readS32(), out.add(12).readS32()];
		}
		const port = Memory.alloc(24);
		if (vfn(args[0], DEV_GETVIEWPORT, 'int', ['pointer', 'pointer'])(args[0], port) === 0) {
			row.viewport = [port.readU32(), port.add(4).readU32(), port.add(8).readU32(), port.add(12).readU32()];
		}
		for (const [name, id] of Object.entries(STATES)) {
			row[name] = getState(args[0], id, out) === 0 ? out.readU32() : null;
		}
		row.texture = 'none';
		if (getTexture(args[0], 0, out) === 0 && !out.readPointer().isNull()) {
			const texture = out.readPointer();
			row.texture = texture.toString();
			if (!detail && sampleTexture && row.texture === sampleTexture) {
				detail = {texture: texelProfile(texture), stage0: {}, stage1: {}, states: {}};
				const tss = vfn(args[0], DEV_GETTSS, 'int', ['pointer', 'uint', 'uint', 'pointer']);
				for (const [name, id] of Object.entries(TSS)) {
					detail.stage0[name] = tss(args[0], 0, id, out) === 0 ? out.readU32() : null;
					detail.stage1[name] = tss(args[0], 1, id, out) === 0 ? out.readU32() : null;
				}
				for (const [name, id] of Object.entries(EXTRA_STATES)) {
					detail.states[name] = getState(args[0], id, out) === 0 ? '0x' + out.readU32().toString(16) : null;
				}
				if (vfn(args[0], DEV_GETMATERIAL, 'int', ['pointer', 'pointer'])(args[0], out) === 0) {
					const f = i => +out.add(4 * i).readFloat().toFixed(3);
					detail.material = {diffuse: [f(0), f(1), f(2), f(3)], ambient: [f(4), f(5), f(6), f(7)], emissive: [f(12), f(13), f(14), f(15)]};
				}
				detail.fvf = vfn(args[0], DEV_GETFVF, 'int', ['pointer', 'pointer'])(args[0], out) === 0 ? '0x' + out.readU32().toString(16) : null;
				for (const [name, index] of [['vertex_shader', DEV_GETVS], ['pixel_shader', DEV_GETPS]]) {
					if (vfn(args[0], index, 'int', ['pointer', 'pointer'])(args[0], out) === 0) {
						const shader = out.readPointer();
						detail[name] = shader.isNull() ? 'none' : 'bound';
						if (!shader.isNull()) { vfn(shader, DEV_RELEASE, 'uint', ['pointer'])(shader); }
					}
				}
				detail.vertices = readVertices(args);
				// The world pass's camera (D3D world: AC x, AC z up, AC y), forward and vertical FOV.
				const view = Memory.alloc(64), proj = Memory.alloc(64);
				if (getTransform(args[0], 2, view) === 0 && getTransform(args[0], 3, proj) === 0) {
					const m = i => view.add(4 * i).readFloat();
					const t = [m(12), m(13), m(14)];
					detail.camera = {
						d3d_position: [0, 1, 2].map(r => +(-(t[0] * m(4 * r) + t[1] * m(4 * r + 1) + t[2] * m(4 * r + 2))).toFixed(3)),
						d3d_forward: [m(2), m(6), m(10)].map(v => +v.toFixed(3)),
						vertical_fov_deg: +(2 * Math.atan(1 / proj.add(20).readFloat()) * 180 / Math.PI).toFixed(2),
						aspect: +(proj.add(20).readFloat() / proj.readFloat()).toFixed(3)};
				}
				send({type: 'dark_draw_detail', detail});
			}
			vfn(texture, DEV_RELEASE, 'uint', ['pointer'])(texture);
		}
		let viewZ = null;
		if (getTransform(args[0], 256, out) === 0) {
			const x = out.add(48).readFloat(), y = out.add(52).readFloat(), z = out.add(56).readFloat();
			if (getTransform(args[0], 2, out) === 0) {
				const m = i => out.add(4 * i).readFloat();
				viewZ = x * m(2) + y * m(6) + z * m(10) + m(14);
			}
		}
		row.view_z = viewZ === null ? null : +viewZ.toFixed(2);
		frameDraws.push(row);
	}, onLeave() {
		if (this.trace) {
			this.trace.after = readPoints(this.dev, TRACE_POINTS);
			trace.push(this.trace);
		}
		if (this.footprint) {
			const after = readGrid(this.dev);
			const f = this.footprint;
			f.kept = f.before.map((row, j) => row.map((b, i) => b > 15 ? Math.round(100 * after[j][i] / b) : null));
			delete f.before;
			footprints.push(f);
		}
		if (!this.measure) { return; }
		this.measure.after = readPixel(this.dev, this.measure.x, this.measure.y);
		const b = this.measure.before, a = this.measure.after;
		if (b && a) {
			this.measure.kept = [0, 1, 2].map(i => b[i] > 8 ? +(a[i] / b[i]).toFixed(3) : null);
		}
		measures.push(this.measure);
		if (measures.length >= 10) {
			measureDone = true;
			send({type: 'per_card_measure', measures});
		}
	}});
}

Interceptor.attach(resolveEndScene(), { onEnter(args) {
	if (!device) {
		device = args[0];
		attachDraw(device);
		// The camera this frame, in the D3D world (AC x, AC z up, AC y): position and forward.
		const view = Memory.alloc(64);
		if (vfn(device, DEV_GETTRANSFORM, 'int', ['pointer', 'uint', 'pointer'])(device, 2, view) === 0) {
			const m = i => view.add(4 * i).readFloat();
			const t = [m(12), m(13), m(14)];
			const camera = [0, 1, 2].map(r => -(t[0] * m(4 * r) + t[1] * m(4 * r + 1) + t[2] * m(4 * r + 2)));
			const forward = [m(2), m(6), m(10)];
			send({type: 'camera', d3d_position: camera.map(v => +v.toFixed(3)), d3d_forward: forward.map(v => +v.toFixed(3))});
		}
		send({type: 'ready', prologues});
	}
	++frames;
	if (frames >= 4 && !sample && frameDraws.length) {
		const byTexture = {};
		for (const d of frameDraws) { byTexture[d.texture] = (byTexture[d.texture] || 0) + 1; }
		const darkTexture = Object.keys(byTexture).sort((a, b) => byTexture[b] - byTexture[a])[0];
		const dark = frameDraws.filter(d => d.texture === darkTexture);
		const stateSets = {};
		for (const d of dark) {
			const key = Object.keys(STATES).map(k => k + '=' + d[k]).join(' ');
			stateSets[key] = (stateSets[key] || 0) + 1;
		}
		sample = {type: 'result', dark_parts_this_frame: partsThisFrame.size, dark_alpha_adds_this_frame: addsThisFrame,
			add_shapes: addShapes, flush_draws: frameDraws.length, draws_by_texture: byTexture,
			dark_texture: darkTexture, dark_draws: dark.length, dark_state_sets: stateSets,
			dark_view_z_in_draw_order: dark.map(d => d.view_z),
			dark_clip_in_draw_order: dark.map(d => [d.view_z, d.clip_planes, d.scissor ? d.scissor_rect : 0, d.viewport.join('x')].join(' '))};
		send(sample);
		sampleTexture = darkTexture;
	}
	partsThisFrame = new Set();
	addsThisFrame = 0;
	frameDraws = [];
}});
