import type { Metadata } from "next";
import { connection } from "next/server";

import { HowPage } from "@/components/how-page";

export const metadata: Metadata = { title: "How it works | wick" };

export default async function Page() {
  await connection();
  return <HowPage />;
}
