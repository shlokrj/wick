"use client";

import {
  useEffect,
  useId,
  useRef,
  useState,
  useSyncExternalStore,
  type CSSProperties,
  type ReactNode,
} from "react";

import { createLoop, prefersStill, Spring } from "@/lib/spring";

type GlassProps = {
  children?: ReactNode;
  className?: string;
  style?: CSSProperties;
  /** Corner radius in pixels. Large values make a capsule. */
  radius?: number;
  /** Width of the curved edge that bends what is behind it. */
  bezel?: number;
  /** How far the edge bends light, in pixels. */
  bend?: number;
  blur?: number;
  /** Bend each color separately. Turn off over see-through surfaces. */
  fringe?: boolean;
  /** Drawn by the canvas as liquid. For glass that floats over the papers. */
  liquid?: boolean;
};

const lit = new Set<HTMLElement>();
let lightFrame = 0;

/** One light follows the pointer and catches the rim of every piece of glass. */
function light(event: PointerEvent) {
  const { clientX, clientY } = event;
  cancelAnimationFrame(lightFrame);
  lightFrame = requestAnimationFrame(() => {
    const boxes = [...lit].map((element) => [element, element.getBoundingClientRect()] as const);
    for (const [element, box] of boxes) {
      element.style.setProperty("--light-x", `${clientX - box.left}px`);
      element.style.setProperty("--light-y", `${clientY - box.top}px`);
    }
  });
}

const never = () => () => {};
// Only Chromium can run an SVG filter on what is behind an element.
const canBend = () => /Chrome\//.test(navigator.userAgent);

/** A surface that refracts the page behind it, with a frosted fallback elsewhere. */
export function Glass({
  children,
  className = "",
  style,
  radius = 24,
  bezel = 18,
  bend = 46,
  blur = 2,
  fringe = true,
  liquid = false,
}: GlassProps) {
  const id = `glass-${useId().replace(/[^a-z0-9]/gi, "")}`;
  const ref = useRef<HTMLDivElement>(null);
  const [lens, setLens] = useState<{ width: number; height: number; href: string } | null>(null);
  const bends = useSyncExternalStore(never, canBend, () => false);

  useEffect(() => {
    const element = ref.current;
    if (!element || !bends) {
      return;
    }
    const observer = new ResizeObserver(() => {
      const width = element.offsetWidth;
      const height = element.offsetHeight;
      if (width > 0 && height > 0) {
        setLens({ width, height, href: drawLens(width, height, radius, bezel) });
      }
    });
    observer.observe(element);
    return () => observer.disconnect();
  }, [bends, radius, bezel]);

  useEffect(() => {
    const element = ref.current;
    if (!element) {
      return;
    }
    if (lit.size === 0) {
      window.addEventListener("pointermove", light, { passive: true });
    }
    lit.add(element);
    return () => {
      lit.delete(element);
      if (lit.size === 0) {
        window.removeEventListener("pointermove", light);
      }
    };
  }, []);

  // A touch sends a wobble through the glass: the edge bends more, then settles.
  useEffect(() => {
    const element = ref.current;
    if (!element || !lens || prefersStill()) {
      return;
    }
    const wobble = new Spring(1, 260, 11);
    const loop = createLoop((seconds) => {
      const moving = wobble.step(seconds, 0.004);
      element.querySelectorAll(":scope > .glass-lens feDisplacementMap").forEach((map, index) => {
        map.setAttribute("scale", String(bend * (1 + index * 0.09) * wobble.value));
      });
      return moving;
    });
    function press() {
      wobble.velocity += 13;
      loop.wake();
    }
    element.addEventListener("pointerdown", press);
    element.addEventListener("focusin", press);
    return () => {
      loop.stop();
      element.removeEventListener("pointerdown", press);
      element.removeEventListener("focusin", press);
    };
  }, [lens, bend]);

  return (
    <div
      ref={ref}
      className={`glass ${liquid ? "lens " : ""}${className}`}
      style={{ ...style, borderRadius: radius, ...(lens ? { "--bend": `url(#${id})` } : {}) } as CSSProperties}
    >
      {liquid ? <canvas className="glass-paint" aria-hidden="true" /> : null}
      {lens ? (
        <svg className="glass-lens" aria-hidden="true">
          <filter
            id={id}
            x="0"
            y="0"
            width={lens.width}
            height={lens.height}
            filterUnits="userSpaceOnUse"
            primitiveUnits="userSpaceOnUse"
            colorInterpolationFilters="sRGB"
          >
            <feImage
              href={lens.href}
              x="0"
              y="0"
              width={lens.width}
              height={lens.height}
              preserveAspectRatio="none"
              result="lens"
            />
            <feGaussianBlur in="SourceGraphic" stdDeviation={blur} result="soft" />
            {fringe ? (
              <>
            {/* Red, green and blue bend by different amounts, as in real glass. */}
            {(["red", "green", "blue"] as const).map((channel, index) => (
              <Channel key={channel} name={channel} index={index} scale={bend * (1 + index * 0.09)} />
            ))}
            <feBlend in="red" in2="green" mode="screen" result="redgreen" />
            <feBlend in="redgreen" in2="blue" mode="screen" />
              </>
            ) : (
              <feDisplacementMap
                in="soft"
                in2="lens"
                scale={bend}
                xChannelSelector="R"
                yChannelSelector="G"
              />
            )}
          </filter>
        </svg>
      ) : null}
      {children}
    </div>
  );
}

function Channel({ name, index, scale }: { name: string; index: number; scale: number }) {
  const row = (at: number) => (at === index ? [0, 1, 2].map((c) => +(c === at)).join(" ") : "0 0 0");
  return (
    <>
      <feDisplacementMap
        in="soft"
        in2="lens"
        scale={scale}
        xChannelSelector="R"
        yChannelSelector="G"
        result={`${name}-bent`}
      />
      <feColorMatrix
        in={`${name}-bent`}
        values={`${row(0)} 0 0  ${row(1)} 0 0  ${row(2)} 0 0  0 0 0 1 0`}
        result={name}
      />
    </>
  );
}

/** Red and green hold how far each pixel looks sideways; 128 means straight through. */
function drawLens(width: number, height: number, radius: number, bezel: number): string {
  const canvas = document.createElement("canvas");
  canvas.width = width;
  canvas.height = height;
  const context = canvas.getContext("2d")!;
  const image = context.createImageData(width, height);
  const corner = Math.min(radius, width / 2, height / 2);
  const edge = Math.min(bezel, width / 2, height / 2);

  for (let y = 0; y < height; y += 1) {
    for (let x = 0; x < width; x += 1) {
      const px = x + 0.5 - width / 2;
      const py = y + 0.5 - height / 2;
      const qx = Math.abs(px) - (width / 2 - corner);
      const qy = Math.abs(py) - (height / 2 - corner);
      const outside = Math.hypot(Math.max(qx, 0), Math.max(qy, 0));
      const depth = corner - outside - Math.min(Math.max(qx, qy), 0);
      const slope = Math.max(0, 1 - depth / edge);
      const strength = 1 - Math.sqrt(1 - Math.min(slope, 1) ** 2);
      let nx = 0;
      let ny = 0;
      if (outside > 0) {
        nx = (Math.max(qx, 0) / outside) * Math.sign(px);
        ny = (Math.max(qy, 0) / outside) * Math.sign(py);
      } else if (qx > qy) {
        nx = Math.sign(px);
      } else {
        ny = Math.sign(py);
      }
      const at = (y * width + x) * 4;
      image.data[at] = 128 - nx * strength * 127;
      image.data[at + 1] = 128 - ny * strength * 127;
      image.data[at + 2] = 128;
      image.data[at + 3] = 255;
    }
  }
  context.putImageData(image, 0, 0);
  return canvas.toDataURL();
}
