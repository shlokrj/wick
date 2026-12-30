/** Space around the words for the light to fall in, in pixels. The styles set the same. */
const ROOM = 88;
const ARRIVE_MS = 1700;

const VERTEX = `#version 300 es
void main() {
  vec2 at = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
  gl_Position = vec4(at * 2.0 - 1.0, 0.0, 1.0);
}`;

const FRAGMENT = `#version 300 es
precision highp float;
uniform sampler2D letters, halo;
uniform vec2 size, pointer;
uniform float ratio, time, reveal, near, dark;
out vec4 color;

float hash(vec2 p) {
  p = fract(p * vec2(123.34, 456.21));
  p += dot(p, p + 45.32);
  return fract(p.x * p.y);
}
float noise(vec2 p) {
  vec2 i = floor(p), f = fract(p);
  f = f * f * (3.0 - 2.0 * f);
  return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x),
             mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), f.x), f.y);
}
float bayer2(vec2 a) { a = floor(a); return fract(a.x / 2.0 + a.y * a.y * 0.75); }
float bayer8(vec2 a) {
  return bayer2(a * 0.25) * 0.0625 + bayer2(a * 0.5) * 0.25 + bayer2(a) + 0.0078;
}

void main() {
  vec2 at = vec2(gl_FragCoord.x / ratio, size.y - gl_FragCoord.y / ratio);
  float grain = floor(1.5 * ratio + 0.5) / ratio; // Whole screen pixels stay sharp.
  vec2 cell = floor(at / grain);
  vec2 middle = (cell + 0.5) * grain;
  float order = fract(bayer8(cell));

  // The front that turns points into letters, ragged and moving left to right.
  float along = (middle.x + middle.y * 0.35) / (size.x + size.y * 0.35);
  float ragged = noise(middle * 0.022) * 0.34;
  float front = clamp((reveal * 1.75 - along - ragged) / 0.4, 0.0, 1.0);
  float edge = front * (1.0 - front) * 4.0;

  // Letters: fine points at first, whole at the end.
  float shape = texture(letters, at / size).a;
  float body = shape * (front >= 1.0 ? 1.0 : step(order, front * front));

  // Light: slow drifting bands, held close to the letters.
  float fall = texture(halo, middle / size).a;
  float drift = noise(middle * vec2(0.0055, 0.011) + vec2(-time * 0.32, time * 0.11));
  drift = smoothstep(0.3, 0.85, drift);
  float touch = near * exp(-dot(middle - pointer, middle - pointer) / 16000.0);
  float glow = fall * (0.2 + 0.6 * drift + 0.7 * touch) * front + fall * edge * 0.7;
  glow = min(glow, 0.6); // Never bright enough to wash out the letters.
  float amount = max(glow - 0.15, 0.0) * 1.15;
  // Fine points carry the texture. A soft glow under them joins them up.
  float lit = step(order + 0.02, amount) * mix(0.16, 0.34, dark) * (0.45 + glow);
  lit += glow * mix(0.06, 0.24, dark);

  float alpha = max(body, lit);
  color = vec4(vec3(dark) * alpha, alpha);
}`;

/** Draws one heading and the light around it. The real text stays in the page. */
export class DitherLight {
  private readonly gl: WebGL2RenderingContext;
  private readonly program: WebGLProgram;
  private readonly uniforms = new Map<string, WebGLUniformLocation | null>();
  private readonly resize: ResizeObserver;
  private readonly sight: IntersectionObserver;
  private frame = 0;
  private seen = false;
  private ready = false;
  private gone = false;
  private began = 0;
  private dark = true;
  private words = "";
  private width = 0;
  private height = 0;
  private pointer = { x: 0, y: 0, near: 0, on: false };

  constructor(
    private readonly canvas: HTMLCanvasElement,
    private readonly text: HTMLElement,
    private readonly still: boolean,
    private readonly scrub: boolean,
  ) {
    const gl = canvas.getContext("webgl2", { antialias: false, premultipliedAlpha: true });
    if (!gl) {
      throw new Error("WebGL2 is not available.");
    }
    this.gl = gl;
    this.program = link(gl);
    gl.useProgram(this.program);
    gl.uniform1i(this.at("letters"), 0);
    gl.uniform1i(this.at("halo"), 1);

    this.words = text.textContent ?? "";
    this.resize = new ResizeObserver(() => this.measure());
    this.sight = new IntersectionObserver(([entry]) => {
      this.seen = entry.isIntersecting;
      this.wake();
    }, { rootMargin: "0px 0px -10% 0px" });
    canvas.addEventListener("webglcontextlost", this.lost);
    window.addEventListener("pointermove", this.move, { passive: true });
    void document.fonts.ready.then(() => {
      if (!this.gone) {
        this.resize.observe(text);
        this.sight.observe(text);
      }
    });
  }

  setDark(dark: boolean) {
    this.dark = dark;
    this.redraw();
  }

  setText(words: string) {
    if (words !== this.words) {
      this.words = words;
      this.measure();
    }
  }

  destroy() {
    this.gone = true;
    cancelAnimationFrame(this.frame);
    this.resize.disconnect();
    this.sight.disconnect();
    this.canvas.removeEventListener("webglcontextlost", this.lost);
    window.removeEventListener("pointermove", this.move);
    this.gl.deleteProgram(this.program);
  }

  private readonly lost = () => {
    this.gone = true;
    cancelAnimationFrame(this.frame);
    this.canvas.style.visibility = "hidden";
    this.text.dataset.solid = "";
  };

  private readonly move = (event: PointerEvent) => {
    if (!this.seen || event.pointerType === "touch") {
      return;
    }
    const box = this.canvas.getBoundingClientRect();
    const x = event.clientX - box.left;
    const y = event.clientY - box.top;
    this.pointer.on = x > 0 && y > 0 && x < box.width && y < box.height;
    if (this.pointer.on) {
      this.pointer.x = x;
      this.pointer.y = y;
    }
  };

  private at(name: string) {
    if (!this.uniforms.has(name)) {
      this.uniforms.set(name, this.gl.getUniformLocation(this.program, name));
    }
    return this.uniforms.get(name)!;
  }

  private wake() {
    if (this.seen && this.ready && !this.gone && this.frame === 0) {
      this.frame = requestAnimationFrame(this.tick);
    }
  }

  private readonly tick = (now: number) => {
    this.frame = 0;
    this.draw(now);
    if (!this.still) {
      this.wake();
    }
  };

  private redraw() {
    if (this.still) {
      this.wake();
    }
  }

  private progress(now: number) {
    if (this.still) {
      return 1;
    }
    if (this.scrub) {
      const { top, height } = this.text.getBoundingClientRect();
      const middle = (top + height / 2) / window.innerHeight;
      return Math.min(Math.max((1.02 - middle) / 0.5, 0), 1);
    }
    if (!this.seen) {
      return this.began ? 1 : 0;
    }
    this.began ||= now;
    const part = Math.min((now - this.began) / ARRIVE_MS, 1);
    return 1 - (1 - part) ** 2;
  }

  private draw(now: number) {
    const { gl, pointer } = this;
    pointer.near += ((pointer.on ? 1 : 0) - pointer.near) * 0.08;
    const reveal = this.progress(now);
    gl.viewport(0, 0, this.canvas.width, this.canvas.height);
    gl.uniform2f(this.at("size"), this.width, this.height);
    gl.uniform2f(this.at("pointer"), pointer.x, pointer.y);
    gl.uniform1f(this.at("ratio"), this.canvas.width / this.width);
    gl.uniform1f(this.at("time"), this.still ? 4 : now / 1000);
    gl.uniform1f(this.at("reveal"), reveal);
    gl.uniform1f(this.at("near"), pointer.near);
    gl.uniform1f(this.at("dark"), this.dark ? 1 : 0);
    gl.drawArrays(gl.TRIANGLES, 0, 3);
  }

  /** Copies the words, exactly where the page put them, into two textures. */
  private measure() {
    const box = this.text.getBoundingClientRect();
    if (box.width === 0 || this.gone) {
      return;
    }
    const ratio = Math.min(window.devicePixelRatio || 1, 2);
    this.width = box.width + ROOM * 2;
    this.height = box.height + ROOM * 2;
    this.canvas.width = Math.round(this.width * ratio);
    this.canvas.height = Math.round(this.height * ratio);
    const sheet = document.createElement("canvas");
    sheet.width = this.canvas.width;
    sheet.height = this.canvas.height;
    const pen = sheet.getContext("2d")!;
    pen.scale(this.canvas.width / this.width, this.canvas.height / this.height);
    const style = getComputedStyle(this.text);
    pen.font = `${style.fontWeight} ${style.fontSize} ${style.fontFamily}`;
    const rise = pen.measureText("x").fontBoundingBoxAscent;
    const range = document.createRange();
    const walk = document.createTreeWalker(this.text, NodeFilter.SHOW_TEXT);
    while (walk.nextNode()) {
      const node = walk.currentNode as Text;
      for (let index = 0; index < node.length; index += 1) {
        const letter = node.data[index];
        range.setStart(node, index);
        range.setEnd(node, index + 1);
        const place = range.getBoundingClientRect();
        if (letter.trim() && place.width > 0) {
          pen.fillText(letter, place.left - box.left + ROOM, place.top - box.top + ROOM + rise);
        }
      }
    }
    this.upload(0, sheet);
    // Larger words throw their light further.
    const soft = Math.min(Math.max(parseFloat(style.fontSize) / 16, 3), 8);
    this.upload(1, soften(sheet, Math.ceil(this.width / soft), Math.ceil(this.height / soft)));
    this.ready = true;
    this.text.dataset.drawn = "";
    // Paint now, because resizing a canvas clears it.
    this.draw(performance.now());
    this.wake();
  }

  private upload(unit: number, source: HTMLCanvasElement) {
    const { gl } = this;
    gl.activeTexture(gl.TEXTURE0 + unit);
    if (!gl.getParameter(gl.TEXTURE_BINDING_2D)) {
      gl.bindTexture(gl.TEXTURE_2D, gl.createTexture());
      for (const [name, value] of [
        [gl.TEXTURE_MIN_FILTER, gl.LINEAR],
        [gl.TEXTURE_MAG_FILTER, gl.LINEAR],
        [gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE],
        [gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE],
      ]) {
        gl.texParameteri(gl.TEXTURE_2D, name, value);
      }
    }
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, source);
  }
}

/** A small, blurred copy of the words: how much light reaches each place. */
function soften(sheet: HTMLCanvasElement, width: number, height: number) {
  const small = document.createElement("canvas");
  small.width = width;
  small.height = height;
  const pen = small.getContext("2d", { willReadFrequently: true })!;
  pen.imageSmoothingQuality = "high";
  pen.drawImage(sheet, 0, 0, width, height);
  const image = pen.getImageData(0, 0, width, height);
  let from = Float32Array.from({ length: width * height }, (_, at) => image.data[at * 4 + 3]);
  const reach = 3;
  for (let pass = 0; pass < 6; pass += 1) {
    const step = pass % 2 ? width : 1;
    const to = new Float32Array(from.length);
    for (let y = 0; y < height; y += 1) {
      for (let x = 0; x < width; x += 1) {
        let sum = 0;
        for (let by = -reach; by <= reach; by += 1) {
          const inside = step === 1 ? x + by >= 0 && x + by < width : y + by >= 0 && y + by < height;
          sum += inside ? from[y * width + x + by * step] : 0;
        }
        to[y * width + x] = sum / (reach * 2 + 1);
      }
    }
    from = to;
  }
  const most = from.reduce((high, value) => Math.max(high, value), 1);
  from.forEach((value, at) => {
    image.data[at * 4 + 3] = (value / most) * 255;
  });
  pen.putImageData(image, 0, 0);
  return small;
}

function link(gl: WebGL2RenderingContext) {
  const program = gl.createProgram();
  for (const [kind, source] of [
    [gl.VERTEX_SHADER, VERTEX],
    [gl.FRAGMENT_SHADER, FRAGMENT],
  ] as const) {
    const shader = gl.createShader(kind)!;
    gl.shaderSource(shader, source);
    gl.compileShader(shader);
    gl.attachShader(program, shader);
  }
  gl.linkProgram(program);
  if (!gl.getProgramParameter(program, gl.LINK_STATUS)) {
    throw new Error(gl.getProgramInfoLog(program) ?? "The heading shader did not build.");
  }
  return program;
}
