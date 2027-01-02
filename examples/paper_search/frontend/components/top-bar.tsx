"use client";

import { usePathname } from "next/navigation";
import { useEffect, useLayoutEffect } from "react";

import { Flow } from "./flow";
import { Glass } from "./glass";
import { GoLink } from "./go-link";
import { ThemeSwitch } from "./theme-switch";

const PAGES = [
  { href: "/how", name: "How it works" },
  { href: "/code", name: "Code" },
];

export function TopBar() {
  const path = usePathname();

  useLayoutEffect(() => {
    delete document.documentElement.dataset.leaving;
    delete document.documentElement.dataset.reading;
  }, [path]);

  // Scrolling down makes room for reading. Scrolling up brings the bar back.
  useEffect(() => {
    let last = window.scrollY;
    function scroll() {
      const now = Math.max(0, window.scrollY);
      document.documentElement.toggleAttribute("data-scrolled", now > 8);
      if (now < 80) {
        delete document.documentElement.dataset.reading;
      } else if (Math.abs(now - last) < 6) {
        return;
      } else if (now > last) {
        document.documentElement.dataset.reading = "";
      } else {
        delete document.documentElement.dataset.reading;
      }
      last = now;
    }
    window.addEventListener("scroll", scroll, { passive: true });
    return () => window.removeEventListener("scroll", scroll);
  }, []);

  return (
    <header className="bar">
      <div className="bar-hold">
        <span className="bar-light" aria-hidden="true" />
        <Glass className="bar-glass" radius={28} bezel={20} bend={58} blur={5} still>
          <GoLink className="name" href="/" translate="no">wick</GoLink>
          <nav aria-label="Main">
            <Flow watch={path} />
            {PAGES.map(({ href, name }) => (
              <GoLink key={href} href={href} data-flow aria-current={path === href ? "page" : undefined}>
                {name}
              </GoLink>
            ))}
          </nav>
          <ThemeSwitch />
        </Glass>
      </div>
    </header>
  );
}
