"use client";

// Adapted from beui.dev/components/motion/loader.
import { motion, useReducedMotion } from "motion/react";

import { EASE_IN_OUT } from "@/lib/ease";

type LoaderProps = {
  label?: string;
  size?: number;
};

export function Loader({ label = "Loading", size = 20 }: LoaderProps) {
  const reduce = useReducedMotion() ?? false;
  const barWidth = size * 0.15;

  return (
    <span className="rain-loader" role="status" aria-label={label}>
      {[0, 1, 2, 3].map((index) => (
        <motion.span
          key={index}
          aria-hidden="true"
          style={{ width: barWidth, height: size, originY: 1 }}
          animate={
            reduce
              ? { opacity: [0.35, 1, 0.35] }
              : { scaleY: [0.25, 1, 0.25] }
          }
          transition={{
            duration: 0.9,
            ease: EASE_IN_OUT,
            repeat: Infinity,
            delay: index * 0.1,
          }}
        />
      ))}
    </span>
  );
}
