import type { Metadata } from "next";

import "./globals.css";

export const metadata: Metadata = {
  title: "Rune / Paper Search",
  description: "Semantic research-paper search powered by the Rune vector database.",
};

export default function RootLayout({
  children,
}: Readonly<{
  children: React.ReactNode;
}>) {
  return (
    <html lang="en">
      <body>{children}</body>
    </html>
  );
}
