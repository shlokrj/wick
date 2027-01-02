import type { Metadata, Viewport } from "next";
import { Funnel_Display, Funnel_Sans, Geist_Mono } from "next/font/google";

import { Sky } from "@/components/sky";
import { TopBar } from "@/components/top-bar";

import "./globals.css";

const display = Funnel_Display({ subsets: ["latin"], variable: "--font-display", display: "swap" });
const sans = Funnel_Sans({ subsets: ["latin"], variable: "--font-sans", display: "swap" });
const mono = Geist_Mono({ subsets: ["latin"], variable: "--font-mono", display: "swap" });

const title = "wick";
const description = "Search 100,000 research papers by meaning, on a vector database built from scratch.";

export const metadata: Metadata = {
  title,
  description,
  icons: { icon: "/icon.svg?v=7" },
  openGraph: { description, title, type: "website" },
  twitter: { card: "summary", description, title },
};

export const viewport: Viewport = { width: "device-width", initialScale: 1, themeColor: "#000000" };

// Runs before the first paint, so the page never flashes the other theme.
const pickTheme = `try{var t=localStorage.getItem("wick.theme")}catch(e){}
document.documentElement.dataset.theme=t==="light"||t==="dark"?t:matchMedia("(prefers-color-scheme: light)").matches?"light":"dark";
if(document.documentElement.dataset.theme==="light")document.querySelectorAll('meta[name="theme-color"]').forEach(function(m){m.content="#ffffff"})`;

export default function RootLayout({ children }: Readonly<{ children: React.ReactNode }>) {
  return (
    <html
      lang="en"
      data-theme="dark"
      suppressHydrationWarning
      className={`${display.variable} ${sans.variable} ${mono.variable}`}
    >
      <body>
        <script dangerouslySetInnerHTML={{ __html: pickTheme }} />
        <Sky />
        <TopBar />
        {children}
        <footer>
          <span>
            Papers from <a href="https://arxiv.org/">arXiv</a>. Made by{" "}
            <a href="https://shlok.fyi/">shlok.fyi</a>
          </span>
          <a href="https://github.com/shlokrj/wick">GitHub</a>
        </footer>
      </body>
    </html>
  );
}
