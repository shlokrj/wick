import { fieldColor } from "./fields";
import { buildProgram, type Program } from "./gl";
import { Liquid } from "./liquid";
import { MAP_STRIDE, mapPosition, type PaperMap } from "./paper-map";
import type { PathSegment } from "./search-path";

/** What the camera and points ease toward. Shift is in half-screens. */
export type SceneView = {
  shiftX: number;
  shiftY: number;
  zoom: number;
  pitch: number;
  /** 0 is one cloud, 1 is the index pulled apart into layers. */
  split: number;
  /** How strongly the points show. */
  light: number;
  /** How strongly the search path shows. */
  path: number;
  /** 0 stays put on screen, 1 scrolls with the page. */
  anchor: number;
};

const START: SceneView = {
  shiftX: 0,
  shiftY: 0,
  zoom: 1,
  pitch: 0.35,
  split: 0,
  light: 0,
  path: 0,
  anchor: 0,
};
const NAMES = Object.keys(START) as (keyof SceneView)[];
/** How long the cloud keeps drifting after the last sign of a visitor. */
const DRIFT_MS = 20_000;

const PLACE = `
uniform float uSplit, uYaw, uPitch, uZoom, uAspect, uLayers;
uniform vec2 uShift;
vec3 inView(vec3 p, float layer) {
  float gap = 2.1 / max(uLayers - 1.0, 1.0);
  vec3 stacked = vec3(p.x * 1.15, (layer - (uLayers - 1.0) * 0.5) * gap + p.z * 0.03, p.y * 1.15);
  // The top layers lift away first and the rest follow.
  float turn = clamp(uSplit * 1.5 - (uLayers - 1.0 - layer) * 0.1, 0.0, 1.0);
  vec3 q = mix(p, stacked, turn * turn * (3.0 - 2.0 * turn));
  float c = cos(uYaw), s = sin(uYaw);
  q = vec3(c * q.x + s * q.z, q.y, c * q.z - s * q.x);
  c = cos(uPitch); s = sin(uPitch);
  return vec3(q.x, c * q.y - s * q.z, c * q.z + s * q.y);
}
vec4 toClip(vec3 v) {
  float w = 3.4 - v.z;
  vec2 at = v.xy * uZoom * 2.6 * vec2(min(1.0, 1.0 / uAspect), min(1.0, uAspect));
  return vec4(at + uShift * w, 0.0, w);
}`;

const POINT_VERTEX = `#version 300 es
precision highp float;
layout(location=0) in vec3 aAt;
layout(location=1) in vec2 aKind;
uniform vec3 uColors[48];
uniform float uGrow, uScale, uLight, uGlow;
uniform vec2 uPointer, uWave;
out vec4 vColor;
${PLACE}
void main() {
  vec3 v = inView(aAt * uGrow, aKind.y);
  gl_Position = toClip(v);
  float near = 3.4 / (3.4 - v.z);
  float upper = min(aKind.y, 1.0);
  gl_PointSize = uScale * near * near * mix(1.0, 1.0 + aKind.y * 0.9, uSplit);
  float shown = upper * uSplit + (1.0 - upper);
  float fade = mix(1.0, mix(0.6, 1.0, upper), uSplit);
  // Papers never move for the pointer. They light up near it, and as a search rings out.
  vec2 square = vec2(uAspect, 1.0);
  vec2 spot = gl_Position.xy / gl_Position.w;
  vec2 away = (spot - uPointer) * square;
  float lit = exp(-dot(away, away) * 30.0) * uGlow;
  lit += exp(-pow((length((spot - uShift) * square) - uWave.x) * 7.0, 2.0)) * uWave.y;
  gl_PointSize *= 1.0 + lit * 0.14;
  vColor = vec4(uColors[int(aKind.x)], uLight * shown * fade * clamp(near * near * 0.62, 0.2, 1.0) * (1.0 + lit * 0.55));
}`;

const POINT_FRAGMENT = `#version 300 es
precision mediump float;
in vec4 vColor;
out vec4 color;
void main() {
  float d = length(gl_PointCoord - 0.5) * 2.0;
  float a = vColor.a * smoothstep(1.0, 0.2, d);
  color = vec4(vColor.rgb * a, a);
}`;

const LINE_VERTEX = `#version 300 es
precision highp float;
layout(location=0) in vec4 aFrom;
layout(location=1) in vec4 aTo;
layout(location=2) in vec2 aInfo;
uniform vec2 uScreen;
uniform float uReveal, uRatio;
out vec2 vInfo;
out float vHead;
${PLACE}
void main() {
  float along = float(gl_VertexID / 2);
  float side = float(gl_VertexID % 2) * 2.0 - 1.0;
  float shown = clamp((uReveal - aInfo.x) * 60.0, 0.0, 1.0);
  vec4 a = toClip(inView(aFrom.xyz, aFrom.w));
  vec4 b = toClip(inView(aTo.xyz, aTo.w));
  vec2 pa = a.xy / a.w, pb = mix(pa, b.xy / b.w, shown);
  vec2 dir = (pb - pa) * uScreen;
  float len = length(dir);
  vec2 normal = len > 0.001 ? vec2(-dir.y, dir.x) / len : vec2(0.0);
  float width = mix(0.8, 2.0, aInfo.y) * uRatio;
  gl_Position = vec4(mix(pa, pb, along) + normal * side * width / uScreen, 0.0, 1.0);
  vInfo = vec2(shown, aInfo.y);
  vHead = exp(-max(uReveal - aInfo.x, 0.0) * 26.0);
}`;

const LINE_FRAGMENT = `#version 300 es
precision mediump float;
in vec2 vInfo;
in float vHead;
uniform vec3 uInk;
uniform float uPath;
out vec4 color;
void main() {
  if (vInfo.x <= 0.0) discard;
  float a = uPath * mix(0.1 + vHead * 0.4, 0.95, vInfo.y);
  color = vec4(uInk * a, a);
}`;

const MARK_VERTEX = `#version 300 es
precision highp float;
layout(location=0) in vec3 aAt;
uniform float uSize;
${PLACE}
void main() {
  gl_Position = toClip(inView(aAt, 0.0));
  gl_PointSize = uSize;
}`;

const MARK_FRAGMENT = `#version 300 es
precision mediump float;
uniform vec3 uInk;
uniform float uPath, uRing;
out vec4 color;
void main() {
  float d = length(gl_PointCoord - 0.5) * 2.0;
  float dot_ = smoothstep(0.42, 0.34, d) * (1.0 - uRing);
  float ring = smoothstep(0.98, 0.9, d) * smoothstep(0.76, 0.84, d) * uRing;
  float a = (dot_ + ring) * uPath;
  color = vec4(uInk * a, a);
}`;

/** Draws every paper as a point, and the route a search took through them. */
export class PaperScene {
  private gl: WebGL2RenderingContext;
  private now: SceneView = { ...START };
  private goal: SceneView = { ...START };
  private speed: SceneView = { ...START, pitch: 0, zoom: 0 };
  private liquid: Liquid;
  private points: Program;
  private lines: Program;
  private marks: Program;
  private pointArray: WebGLVertexArrayObject;
  private pointCount: number;
  private lineArray: WebGLVertexArrayObject;
  private lineBuffer: WebGLBuffer;
  private lineCount = 0;
  private markArray: WebGLVertexArrayObject;
  private markBuffer: WebGLBuffer;
  private marked: number[] = [];
  private hovered = -1;
  private ringArray: WebGLVertexArrayObject;
  private ringBuffer: WebGLBuffer;
  private ringAt: [number, number, number] = [0, 0, 0];
  private ringSize = 0;
  private colors: Float32Array;
  private dark = true;
  private yaw = 0.1;
  private spin = 0.5;
  private scroll = 0;
  private scrollTurn = 0;
  private dirty = true;
  private pointer = { x: 0, y: 0 };
  private lean = { x: 0, y: 0 };
  private wake = { x: 0, y: 0 };
  private glow = 0;
  private lastInput = performance.now();
  private started = performance.now();
  private last = this.started;
  private revealStart = -1e6;
  private frame = 0;
  private observer: ResizeObserver;

  constructor(
    private canvas: HTMLCanvasElement,
    private map: PaperMap,
    private still: boolean,
    private onFrame?: (scene: PaperScene) => void,
  ) {
    const gl = canvas.getContext("webgl2", { antialias: false, premultipliedAlpha: true });
    if (!gl) {
      throw new Error("WebGL is not available.");
    }
    this.gl = gl;
    this.liquid = new Liquid(gl);
    this.points = buildProgram(gl, POINT_VERTEX, POINT_FRAGMENT);
    this.lines = buildProgram(gl, LINE_VERTEX, LINE_FRAGMENT);
    this.marks = buildProgram(gl, MARK_VERTEX, MARK_FRAGMENT);

    // Upper layers repeat the papers below them, so each copy is its own point.
    const source = new Uint8Array(map.rows);
    const total = map.layerSizes.reduce((sum, size) => sum + size, 0);
    const rows = new Uint8Array(total * MAP_STRIDE);
    let next = 0;
    for (let index = 0; index < map.count; index += 1) {
      const start = index * MAP_STRIDE;
      for (let layer = 0; layer <= source[start + 7]; layer += 1) {
        rows.set(source.subarray(start, start + 7), next);
        rows[next + 7] = layer;
        next += MAP_STRIDE;
      }
    }
    this.pointCount = total;
    this.pointArray = gl.createVertexArray();
    gl.bindVertexArray(this.pointArray);
    gl.bindBuffer(gl.ARRAY_BUFFER, gl.createBuffer());
    gl.bufferData(gl.ARRAY_BUFFER, rows, gl.STATIC_DRAW);
    gl.enableVertexAttribArray(0);
    gl.vertexAttribPointer(0, 3, gl.SHORT, true, MAP_STRIDE, 0);
    gl.enableVertexAttribArray(1);
    gl.vertexAttribPointer(1, 2, gl.UNSIGNED_BYTE, false, MAP_STRIDE, 6);

    this.lineArray = gl.createVertexArray();
    this.lineBuffer = gl.createBuffer();
    gl.bindVertexArray(this.lineArray);
    gl.bindBuffer(gl.ARRAY_BUFFER, this.lineBuffer);
    for (const [slot, size, offset] of [[0, 4, 0], [1, 4, 16], [2, 2, 32]]) {
      gl.enableVertexAttribArray(slot);
      gl.vertexAttribPointer(slot, size, gl.FLOAT, false, 40, offset);
      gl.vertexAttribDivisor(slot, 1);
    }
    this.markArray = gl.createVertexArray();
    this.markBuffer = gl.createBuffer();
    gl.bindVertexArray(this.markArray);
    gl.bindBuffer(gl.ARRAY_BUFFER, this.markBuffer);
    gl.enableVertexAttribArray(0);
    gl.vertexAttribPointer(0, 3, gl.FLOAT, false, 12, 0);

    this.ringArray = gl.createVertexArray();
    this.ringBuffer = gl.createBuffer();
    gl.bindVertexArray(this.ringArray);
    gl.bindBuffer(gl.ARRAY_BUFFER, this.ringBuffer);
    gl.bufferData(gl.ARRAY_BUFFER, 12, gl.DYNAMIC_DRAW);
    gl.enableVertexAttribArray(0);
    gl.vertexAttribPointer(0, 3, gl.FLOAT, false, 12, 0);

    this.colors = new Float32Array(48 * 3);
    map.fields.forEach((field, index) => {
      const value = parseInt(fieldColor(field).slice(1), 16);
      this.colors.set([value >> 16, (value >> 8) & 255, value & 255].map((c) => c / 255), index * 3);
    });

    this.observer = new ResizeObserver(() => this.resize());
    this.observer.observe(canvas);
    this.resize();
    window.addEventListener("pointermove", this.follow, { passive: true });
    window.addEventListener("keydown", this.stay);
    document.documentElement.dataset.liquid = "";
    this.frame = requestAnimationFrame(this.draw);
  }

  get layers() {
    return this.map.layerSizes.length;
  }

  aim(view: SceneView) {
    this.goal = view;
  }

  setDark(dark: boolean) {
    this.dirty = true;
    this.dark = dark;
  }

  setPath(segments: PathSegment[], results: number[]) {
    const gl = this.gl;
    const data = new Float32Array(segments.length * 10);
    segments.forEach((segment, index) => {
      data.set(
        [
          ...mapPosition(this.map, segment.from),
          segment.fromLevel,
          ...mapPosition(this.map, segment.to),
          segment.toLevel,
          segment.order,
          segment.route ? 1 : 0,
        ],
        index * 10,
      );
    });
    gl.bindBuffer(gl.ARRAY_BUFFER, this.lineBuffer);
    gl.bufferData(gl.ARRAY_BUFFER, data, gl.DYNAMIC_DRAW);
    gl.bindBuffer(gl.ARRAY_BUFFER, this.markBuffer);
    gl.bufferData(
      gl.ARRAY_BUFFER,
      new Float32Array(results.flatMap((id) => mapPosition(this.map, id))),
      gl.DYNAMIC_DRAW,
    );
    this.lineCount = segments.length;
    this.marked = results;
    this.hovered = -1;
    this.revealStart = performance.now();
    this.dirty = true;
  }

  setHover(id: number | null) {
    this.hovered = id === null ? -1 : this.marked.indexOf(id);
    if (this.hovered >= 0 && this.ringSize < 0.05) {
      this.ringAt = mapPosition(this.map, this.marked[this.hovered]);
    }
    this.dirty = true;
  }

  /** How far down the screen a layer sits, in pixels. */
  layerTop(layer: number): number {
    const gap = 2.1 / Math.max(this.layers - 1, 1);
    const y = (layer - (this.layers - 1) / 2) * gap;
    const aspect = this.canvas.width / this.canvas.height;
    const w = 3.4 - Math.sin(this.now.pitch) * y;
    const scale = (this.now.zoom * 2.6) / w;
    const up = Math.cos(this.now.pitch) * y * scale * Math.min(1, aspect) + this.shiftY;
    return ((1 - up) / 2) * this.canvas.clientHeight;
  }

  /** The camera's height, counting how far an anchored view has scrolled. */
  private get shiftY() {
    const scrolled = (window.scrollY * 2) / Math.max(this.canvas.clientHeight, 1);
    return this.now.shiftY + this.now.anchor * scrolled;
  }

  get split() {
    return this.now.split;
  }

  destroy() {
    cancelAnimationFrame(this.frame);
    this.observer.disconnect();
    window.removeEventListener("pointermove", this.follow);
    window.removeEventListener("keydown", this.stay);
    this.liquid.destroy();
    delete document.documentElement.dataset.liquid;
  }

  private stay = () => {
    this.lastInput = performance.now();
  };

  private follow = (event: PointerEvent) => {
    this.stay();
    this.pointer = {
      x: event.clientX / window.innerWidth - 0.5,
      y: event.clientY / window.innerHeight - 0.5,
    };
  };

  private resize() {
    this.dirty = true;
    const ratio = Math.min(window.devicePixelRatio || 1, 2);
    this.canvas.width = Math.max(1, Math.round(this.canvas.clientWidth * ratio));
    this.canvas.height = Math.max(1, Math.round(this.canvas.clientHeight * ratio));
    this.liquid.resize(this.canvas.width, this.canvas.height);
  }

  private draw = (time: number) => {
    this.frame = requestAnimationFrame(this.draw);
    const elapsed = Math.min((time - this.last) / 1000, 0.1);
    this.last = time;
    const ease = this.still ? 1 : 1 - Math.exp(-elapsed * 6);
    let moving = 0;
    for (const name of NAMES) {
      const before = this.now[name];
      if (this.still) {
        this.now[name] = this.goal[name];
      } else {
        // Builds up speed and lets it go again, so a change of view never jerks.
        const far = this.goal[name] - before;
        const rate = 5.2;
        const push = Math.exp(-rate * elapsed);
        const drive = this.speed[name] - rate * far;
        this.now[name] = this.goal[name] + (drive * elapsed - far) * push;
        this.speed[name] = (this.speed[name] - rate * drive * elapsed) * push;
      }
      moving += Math.abs(this.now[name] - before);
    }
    if (!this.still) {
      // The opening spin settles within a few seconds. Then scrolling turns the cloud.
      this.spin *= Math.exp(-elapsed * 0.9);
      const scrolled = window.scrollY - this.scroll;
      if (scrolled !== 0) {
        this.lastInput = time;
        this.dirty = true;
      }
      const idle = (time - this.lastInput) / DRIFT_MS;
      const drift = 0.035 * Math.min(1, Math.max(0, 1 - idle) * 4) * (1 - this.now.split);
      this.scrollTurn += (scrolled * 0.0005 - this.scrollTurn) * ease;
      const turn = (this.spin + drift) * elapsed + this.scrollTurn;
      const leanX = (this.pointer.x - this.lean.x) * ease * 0.5;
      const leanY = (this.pointer.y - this.lean.y) * ease * 0.5;
      this.scroll = window.scrollY;
      this.yaw += turn;
      this.lean.x += leanX;
      this.lean.y += leanY;
      const wakeX = (this.pointer.x * 2 - this.wake.x) * Math.min(1, ease * 1.6);
      const wakeY = (-this.pointer.y * 2 - this.wake.y) * Math.min(1, ease * 1.6);
      this.wake.x += wakeX;
      this.wake.y += wakeY;
      // The glow stays while the pointer is around, and dims once it has rested a while.
      const glows = time - this.lastInput < 4000 ? 1 : 0;
      const glowed = (glows - this.glow) * Math.min(1, ease * 0.5);
      this.glow += glowed;
      moving += Math.abs(turn) + Math.abs(leanX) + Math.abs(leanY) + Math.abs(glowed);
    }
    const target = this.hovered >= 0 ? mapPosition(this.map, this.marked[this.hovered]) : null;
    const grown = ((target ? 1 : 0) - this.ringSize) * (this.still ? 1 : Math.min(1, ease * 2));
    this.ringSize += grown;
    moving += Math.abs(grown);
    if (target) {
      const slide = this.still ? 1 : Math.min(1, ease * 2);
      this.ringAt = this.ringAt.map((at, axis) => {
        moving += Math.abs((target[axis] - at) * slide);
        return at + (target[axis] - at) * slide;
      }) as [number, number, number];
    }
    this.onFrame?.(this);
    // Nothing changed, so the last frame still stands and the GPU can rest.
    const playing = time - this.started < 2000 || time - this.revealStart < 2500;
    const idle = (time - this.lastInput) / DRIFT_MS;
    const awake = Math.min(1, Math.max(0, 1 - idle) * 4);
    if (moving >= 0.0001 || playing || this.dirty) {
      this.drawScene(time);
    } else if (awake === 0) {
      return;
    }
    this.liquid.draw(this.still ? 0 : elapsed * awake, ease, this.dark);
  };

  private drawScene(time: number) {
    const gl = this.gl;
    this.dirty = false;
    this.liquid.beginScene();

    const { width, height } = this.canvas;
    gl.viewport(0, 0, width, height);
    gl.clearColor(0, 0, 0, 0);
    gl.clear(gl.COLOR_BUFFER_BIT);
    gl.enable(gl.BLEND);
    // Light adds up on black. On white, points cover each other like ink.
    gl.blendFunc(gl.ONE, this.dark ? gl.ONE : gl.ONE_MINUS_SRC_ALPHA);

    const age = (time - this.started) / 1800;
    const grow = this.still ? 1 : 1 - Math.pow(1 - Math.min(Math.max(age, 0), 1), 4);
    const ratio = width / Math.max(this.canvas.clientWidth, 1);
    // The same papers in less space need smaller points, or they merge into white.
    const fit = Math.min(1, Math.max(0.5, this.canvas.clientWidth / 900));

    gl.useProgram(this.points.program);
    this.place(this.points);
    gl.uniform3fv(this.points.at("uColors"), this.colors);
    gl.uniform1f(this.points.at("uGrow"), 0.15 + grow * 0.85);
    gl.uniform1f(this.points.at("uScale"), (this.dark ? 2.1 : 2.3) * ratio * fit * Math.sqrt(this.now.zoom));
    gl.uniform1f(this.points.at("uLight"), this.now.light * grow * (this.dark ? 0.62 : 0.8));
    gl.uniform2f(this.points.at("uPointer"), this.wake.x, this.wake.y);
    gl.uniform1f(this.points.at("uGlow"), this.glow);
    const since = this.still ? 9 : (time - this.revealStart) / 1000;
    gl.uniform2f(this.points.at("uWave"), since * 1.1, 0.9 * Math.exp(-since * 1.8));
    gl.bindVertexArray(this.pointArray);
    gl.drawArrays(gl.POINTS, 0, this.pointCount);

    if (this.lineCount > 0 && this.now.path > 0.01) {
      gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
      const ink = this.dark ? 1 : 0;
      const reveal = this.still ? 1.1 : Math.min((time - this.revealStart) / 1500, 1.1);
      gl.useProgram(this.lines.program);
      this.place(this.lines);
      gl.uniform2f(this.lines.at("uScreen"), width, height);
      gl.uniform1f(this.lines.at("uReveal"), reveal);
      gl.uniform1f(this.lines.at("uRatio"), ratio);
      gl.uniform1f(this.lines.at("uPath"), this.now.path);
      gl.uniform3f(this.lines.at("uInk"), ink, ink, ink);
      gl.bindVertexArray(this.lineArray);
      gl.drawArraysInstanced(gl.TRIANGLE_STRIP, 0, 4, this.lineCount);

      if (reveal > 0.97) {
        gl.useProgram(this.marks.program);
        this.place(this.marks);
        gl.uniform3f(this.marks.at("uInk"), ink, ink, ink);
        gl.uniform1f(this.marks.at("uPath"), this.now.path);
        gl.uniform1f(this.marks.at("uRing"), 0);
        gl.uniform1f(this.marks.at("uSize"), 16 * ratio);
        gl.bindVertexArray(this.markArray);
        gl.drawArrays(gl.POINTS, 0, this.marked.length);
        if (this.ringSize > 0.02) {
          gl.bindBuffer(gl.ARRAY_BUFFER, this.ringBuffer);
          gl.bufferSubData(gl.ARRAY_BUFFER, 0, new Float32Array(this.ringAt));
          gl.bindVertexArray(this.ringArray);
          gl.uniform1f(this.marks.at("uRing"), 1);
          gl.uniform1f(this.marks.at("uPath"), this.now.path * this.ringSize);
          gl.uniform1f(this.marks.at("uSize"), (92 - 48 * this.ringSize) * ratio);
          gl.drawArrays(gl.POINTS, 0, 1);
        }
      }
    }
    this.liquid.endScene();
  }

  private place(program: Program) {
    const gl = this.gl;
    gl.uniform1f(program.at("uSplit"), this.now.split);
    gl.uniform1f(program.at("uYaw"), this.yaw + this.lean.x * 0.12);
    gl.uniform1f(program.at("uPitch"), this.now.pitch + this.lean.y * 0.04 * (1 - this.now.split));
    gl.uniform1f(program.at("uZoom"), this.now.zoom);
    gl.uniform1f(program.at("uAspect"), this.canvas.width / this.canvas.height);
    gl.uniform1f(program.at("uLayers"), this.layers);
    gl.uniform2f(program.at("uShift"), this.now.shiftX, this.shiftY);

  }
}
