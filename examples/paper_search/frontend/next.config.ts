import type { NextConfig } from "next";

const nextConfig: NextConfig = {
  allowedDevOrigins: ["127.0.0.1"],
  devIndicators: false,
  // Vercel hosts only this page. Without an engine to call, it is a demo.
  env: { NEXT_PUBLIC_DEMO: process.env.VERCEL && !process.env.WICK_URL ? "1" : (process.env.NEXT_PUBLIC_DEMO ?? "") },
  output: "standalone",
};

export default nextConfig;
