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

const title = "Wick";
const description =
  "A lightweight vector database for fast similarity search.";

export const metadata: Metadata = {
  title,
  description,
  icons: {
    icon: "/icon.svg?v=5",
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
