import { fieldColor } from "./fields";
import { buildProgram, type Program } from "./gl";

const VERTEX = `#version 300 es
void main() {
  gl_Position = vec4(vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0), 0.0, 1.0);
}`;

/*
 * A pane of liquid glass: flat in the middle, curving down to a squircle rim.
 * The rim bends light by Snell's law, as in glass.outpacestudios.com. It bends
 * the papers behind it and a slow current of their colors, so it stays liquid
 * over plain ground too. Lengths are in canvas pixels, with y up.
 */
const FRAGMENT = `#version 300 es
precision highp float;
uniform sampler2D uScene;
uniform vec4 uBox;
uniform float uRadius, uRatio, uTime, uShow, uWobble, uDark, uBody;
uniform vec3 uHues[3];
out vec4 color;

float edge(vec2 p, float r) {
  vec2 q = abs(p) - uBox.zw + r;
  return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

// How far a ray is thrown at x, from 0 on the rim to 1 where the pane is flat.
float bend(float x) {
  float i = 1.0 - clamp(x, 0.012, 1.0);
  float cube = i * i * i;
  float slope = atan(cube / pow(1.0 - cube * i, 0.75));
  return sin(slope - asin(sin(slope) / 1.5));
}

// Pink runs into blue and blue into green, never pink into green, which turns
// to mud. Slow, wide waves keep it one blend. Alpha is its strength.
vec4 current(vec2 at) {
  // Measured from the middle of the screen, where the bar sits: pink left, green right.
  vec2 p = (at - vec2(float(textureSize(uScene, 0).x) * 0.5, 0.0)) / (150.0 * uRatio);
  p += 0.32 * vec2(sin(p.y * 1.3 + uTime * 0.3), cos(p.x * 1.1 - uTime * 0.24));
  p += 0.14 * vec2(sin(p.y * 2.1 - uTime * 0.2), cos(p.x * 1.9 + uTime * 0.27));
  float along = 0.5 + 0.5 * sin(p.x * 1.3 + 0.45 * sin(p.y * 1.2 + uTime * 0.22));
  vec3 hue = along < 0.5
    ? mix(uHues[0], uHues[1], smoothstep(0.0, 1.0, along * 2.0))
    : mix(uHues[1], uHues[2], smoothstep(0.0, 1.0, along * 2.0 - 1.0));
  return vec4(hue, 0.72 + 0.28 * sin(p.y * 1.7 - p.x * 0.9));
}

vec4 behind(vec2 at) {
  return texture(uScene, at / vec2(textureSize(uScene, 0)));
}

void main() {
  vec2 at = gl_FragCoord.xy;
  vec4 back = behind(at);
  vec2 p = at - uBox.xy;
  float d = edge(p, uRadius);
  if (d > 1.0) {
    discard;
  }
  float bezel = min(uBox.w * 0.92, 30.0 * uRatio);
  // The slope is read from a rounder shape, so corners swirl and do not crease.
  float round_ = min(max(uRadius, bezel * 1.25), min(uBox.z, uBox.w));
  vec2 n = vec2(
    edge(p + vec2(1.0, 0.0), round_) - edge(p - vec2(1.0, 0.0), round_),
    edge(p + vec2(0.0, 1.0), round_) - edge(p - vec2(0.0, 1.0), round_)
  );
  n /= max(length(n), 1e-4);
  float x = clamp(-d / bezel, 0.0, 1.0);
  vec2 throw_ = n * bend(x) * bezel * 3.8 * uShow * (1.0 + uWobble);

  // Red bends most and blue least, which splits color along the rim.
  vec4 seen = vec4(0.0);
  vec4 ink = vec4(0.0);
  for (int i = -1; i <= 1; i += 1) {
    float j = float(i) * 0.02;
    vec4 r = behind(at - throw_ * (1.07 + j)), g = behind(at - throw_ * (1.0 + j)), b = behind(at - throw_ * (0.93 + j));
    seen += vec4(r.r, g.g, b.b, max(max(r.a, g.a), b.a)) / 3.0;
  }
  vec4 r = current(at - throw_ * 1.12), g = current(at - throw_), b = current(at - throw_ * 0.88);
  ink = vec4(r.r, g.g, b.b, g.a);

  float rim = pow(1.0 - x, 1.6);
  float amount = ink.a * mix(uBody, uDark > 0.5 ? 0.78 : 0.62, rim);
  vec4 pane = vec4(ink.rgb * amount, amount) + seen * (1.0 - amount * 0.5);

  // Light from the upper left: a gleam along the curve and a hairline on the edge.
  float facing = dot(n, normalize(vec2(-0.42, 0.91)));
  float gleam = pow(1.0 - x, 3.0) * (0.34 * max(facing, 0.0) + 0.12 * max(-facing, 0.0));
  float line = 1.0 - smoothstep(0.8 * uRatio - 0.5, 0.8 * uRatio + 0.5, -d);
  float shine = max(gleam, line * mix(0.2, facing > 0.0 ? 0.85 : 0.5, facing * facing));
  pane = mix(pane, vec4(1.0), shine);
  // On white, a white edge needs a little shade under it to be seen.
  float shade = (1.0 - uDark) * line * 0.16 * (1.0 - max(facing, 0.0) * 0.5);
  pane.rgb *= 1.0 - shade;
  pane = min(pane, vec4(1.0));
  pane.a = max(pane.a, max(pane.r, max(pane.g, pane.b)));
  color = mix(back, pane, uShow * (1.0 - smoothstep(-0.5, 0.5, d)));
}`;

const HUES = ["cs.CL", "cs.CV", "cs.SY"];

type Layer = { frame: WebGLFramebuffer; texture: WebGLTexture };
type Pane = { show: number; radius: number; pressed: number };

/** Draws every `.lens` element on the page as liquid glass over the scene. */
export class Liquid {
  private pane: Program;
  private panes = new WeakMap<Element, Pane>();
  private elements = document.getElementsByClassName("lens");
  private paints = document.getElementsByClassName("glass-paint") as HTMLCollectionOf<HTMLCanvasElement>;
  private empty: WebGLVertexArrayObject;
  private soft: WebGLFramebuffer;
  private softColor: WebGLRenderbuffer;
  private flat: Layer;
  /** The scene plus the glass drawn so far, so glass can sit on glass. */
  private under: Layer;
  private hues: Float32Array;
  private time = 20;

  constructor(private gl: WebGL2RenderingContext) {
    this.pane = buildProgram(gl, VERTEX, FRAGMENT);
    this.empty = gl.createVertexArray();
    this.soft = gl.createFramebuffer();
    this.softColor = gl.createRenderbuffer();
    this.flat = { frame: gl.createFramebuffer(), texture: gl.createTexture() };
    this.under = { frame: gl.createFramebuffer(), texture: gl.createTexture() };
    this.hues = new Float32Array(
      HUES.flatMap((field) => {
        const value = parseInt(fieldColor(field).slice(1), 16);
        return [value >> 16, (value >> 8) & 255, value & 255].map((part) => part / 255);
      }),
    );
    window.addEventListener("pointerdown", this.press, { passive: true });
  }

  resize(width: number, height: number) {
    const { gl } = this;
    gl.bindRenderbuffer(gl.RENDERBUFFER, this.softColor);
    gl.renderbufferStorageMultisample(gl.RENDERBUFFER, 4, gl.RGBA8, width, height);
    gl.bindFramebuffer(gl.FRAMEBUFFER, this.soft);
    gl.framebufferRenderbuffer(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.RENDERBUFFER, this.softColor);
    for (const { frame, texture } of [this.flat, this.under]) {
      gl.bindTexture(gl.TEXTURE_2D, texture);
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA8, width, height, 0, gl.RGBA, gl.UNSIGNED_BYTE, null);
      for (const [name, value] of [
        [gl.TEXTURE_MIN_FILTER, gl.LINEAR],
        [gl.TEXTURE_MAG_FILTER, gl.LINEAR],
        [gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE],
        [gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE],
      ]) {
        gl.texParameteri(gl.TEXTURE_2D, name, value);
      }
      gl.bindFramebuffer(gl.FRAMEBUFFER, frame);
      gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, texture, 0);
    }
    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
  }

  /** Everything drawn until `endScene` is what the glass will bend. */
  beginScene() {
    this.gl.bindFramebuffer(this.gl.FRAMEBUFFER, this.soft);
  }

  endScene() {
    this.copy(this.soft, this.flat.frame);
  }

  /** `seconds` moves the current along. Pass 0 to hold it still. */
  draw(seconds: number, ease: number, dark: boolean) {
    const { gl, pane } = this;
    const { width, height } = gl.canvas;
    const ratio = width / Math.max((gl.canvas as HTMLCanvasElement).clientWidth, 1);
    this.time += seconds;
    this.copy(this.flat.frame, null);
    this.copy(this.flat.frame, this.under.frame);
    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    gl.viewport(0, 0, width, height);
    gl.disable(gl.BLEND);
    gl.enable(gl.SCISSOR_TEST);
    gl.useProgram(pane.program);
    gl.bindVertexArray(this.empty);
    gl.bindTexture(gl.TEXTURE_2D, this.under.texture);
    gl.uniform3fv(pane.at("uHues"), this.hues);
    gl.uniform1f(pane.at("uRatio"), ratio);
    gl.uniform1f(pane.at("uTime"), this.time);
    gl.uniform1f(pane.at("uDark"), dark ? 1 : 0);
    const leaving = "leaving" in document.documentElement.dataset;
    const now = performance.now();

    for (const element of this.elements) {
      let state = this.panes.get(element);
      if (!state) {
        const radius = parseFloat(getComputedStyle(element).borderTopLeftRadius);
        state = { show: 0, radius, pressed: -1e6 };
        this.panes.set(element, state);
      }
      const { on } = (element as HTMLElement).dataset;
      const wanted = on === "false" || (leaving && element.closest("main")) ? 0 : 1;
      state.show += (wanted - state.show) * Math.min(1, ease * 2);
      const box = element.getBoundingClientRect();
      if (state.show < 0.01 || box.width < 4 || box.bottom < 0 || box.top > window.innerHeight) {
        continue;
      }
      const halfX = (box.width / 2) * ratio;
      const halfY = (box.height / 2) * ratio;
      const x = box.left * ratio + halfX;
      const y = height - box.top * ratio - halfY;
      const age = (now - state.pressed) / 1000;
      const area = [
        Math.max(0, Math.floor(x - halfX - 2)),
        Math.max(0, Math.floor(y - halfY - 2)),
        Math.min(width, Math.ceil(x + halfX + 2)),
        Math.min(height, Math.ceil(y + halfY + 2)),
      ] as const;
      gl.scissor(area[0], area[1], area[2] - area[0], area[3] - area[1]);
      gl.uniform4f(pane.at("uBox"), x, y, halfX, halfY);
      gl.uniform1f(pane.at("uRadius"), Math.min(state.radius * ratio, halfX, halfY));
      gl.uniform1f(pane.at("uShow"), state.show);
      gl.uniform1f(pane.at("uWobble"), age < 2 ? Math.exp(-age * 4) * Math.sin(age * 20) * 0.7 : 0);
      gl.uniform1f(pane.at("uBody"), on === undefined ? 0.1 : 0.3);
      gl.drawArrays(gl.TRIANGLES, 0, 3);
      this.copy(null, this.under.frame, area);
      gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    }
    for (const paint of this.paints) {
      this.moveInto(paint, ratio);
    }
    gl.disable(gl.SCISSOR_TEST);
  }

  /**
   * Moves finished glass from this canvas into the element it belongs to. There
   * it sits above the blurred page text, which would otherwise smear it.
   */
  private moveInto(paint: HTMLCanvasElement, ratio: number) {
    const { gl } = this;
    const box = paint.getBoundingClientRect();
    const width = Math.round(box.width * ratio);
    const height = Math.round(box.height * ratio);
    const left = Math.round(box.left * ratio);
    const top = Math.round(box.top * ratio);
    if (width < 1 || height < 1 || top + height <= 0) {
      return;
    }
    if (paint.width !== width || paint.height !== height) {
      paint.width = width;
      paint.height = height;
    }
    const context = paint.getContext("2d")!;
    context.clearRect(0, 0, width, height);
    context.drawImage(gl.canvas, left, top, width, height, 0, 0, width, height);
    const area = [
      Math.max(0, left - 2),
      Math.max(0, gl.canvas.height - top - height - 2),
      Math.min(gl.canvas.width, left + width + 2),
      Math.min(gl.canvas.height, gl.canvas.height - top + 2),
    ] as const;
    gl.scissor(area[0], area[1], area[2] - area[0], area[3] - area[1]);
    this.copy(this.flat.frame, null, area);
    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
  }

  destroy() {
    window.removeEventListener("pointerdown", this.press);
  }

  /** A press sends a wobble through the glass under it. */
  private press = (event: PointerEvent) => {
    for (const element of this.elements) {
      const box = element.getBoundingClientRect();
      const inside =
        event.clientX > box.left &&
        event.clientX < box.right &&
        event.clientY > box.top &&
        event.clientY < box.bottom;
      const state = this.panes.get(element);
      if (inside && state) {
        state.pressed = performance.now();
      }
    }
  };

  private copy(
    from: WebGLFramebuffer | null,
    to: WebGLFramebuffer | null,
    area: readonly [number, number, number, number] = [0, 0, this.gl.canvas.width, this.gl.canvas.height],
  ) {
    const { gl } = this;
    gl.bindFramebuffer(gl.READ_FRAMEBUFFER, from);
    gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER, to);
    gl.blitFramebuffer(...area, ...area, gl.COLOR_BUFFER_BIT, gl.NEAREST);
  }
}
