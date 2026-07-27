import type { Metadata } from "next";
import { Lato, Poppins } from "next/font/google";

import "./globals.css";

const lato = Lato({
  subsets: ["latin"],
  weight: ["400", "700", "900"],
  variable: "--font-lato",
  display: "swap",
});

const poppins = Poppins({
  subsets: ["latin"],
  weight: ["500", "600", "700"],
  variable: "--font-poppins",
  display: "swap",
});

const title = "rune";
const description =
  "Search 100,000 public research papers by meaning with the Rune vector database.";

export const metadata: Metadata = {
  title,
  description,
  icons: {
    icon: "/icon.svg?v=4",
  },
  openGraph: {
    description,
    title,
    type: "website",
  },
  twitter: {
    card: "summary",
    description,
    title,
  },
};

export default function RootLayout({
  children,
}: Readonly<{
  children: React.ReactNode;
}>) {
  return (
    <html lang="en">
      <body className={`${lato.variable} ${poppins.variable}`}>{children}</body>
    </html>
  );
}
