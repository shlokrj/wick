"use client";

import Link from "next/link";
import { useRouter } from "next/navigation";
import type { ComponentProps } from "react";

import { prefersStill } from "@/lib/spring";

const LEAVE_MS = 130;

/** A link that lets the words on this page clear before the next ones arrive. */
export function GoLink({ href, ...props }: Omit<ComponentProps<typeof Link>, "href"> & { href: string }) {
  const router = useRouter();
  return (
    <Link
      {...props}
      href={href}
      onNavigate={(event) => {
        if (prefersStill() || new URL(href, window.location.href).pathname === window.location.pathname) {
          return;
        }
        event.preventDefault();
        const page = document.documentElement;
        page.dataset.leaving = "";
        window.setTimeout(() => router.push(href), LEAVE_MS);
        // The top bar clears this on arrival. Never leave the page blank if that fails.
        window.setTimeout(() => delete page.dataset.leaving, 1500);
      }}
    />
  );
}
