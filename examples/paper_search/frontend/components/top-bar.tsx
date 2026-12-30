"use client";

import Link from "next/link";
import { usePathname } from "next/navigation";

import { Glass } from "./glass";
import { ThemeSwitch } from "./theme-switch";

const PAGES = [
  { href: "/how", name: "How it works" },
  { href: "/code", name: "Code" },
];

export function TopBar() {
  const path = usePathname();
  return (
    <header className="bar">
      <Glass className="bar-glass" radius={28} bezel={16} bend={40} blur={9}>
        <Link className="name" href="/" translate="no">wick</Link>
        <nav aria-label="Main">
          {PAGES.map(({ href, name }) => (
            <Link key={href} href={href} aria-current={path === href ? "page" : undefined}>
              {name}
            </Link>
          ))}
        </nav>
        <ThemeSwitch />
      </Glass>
    </header>
  );
}
