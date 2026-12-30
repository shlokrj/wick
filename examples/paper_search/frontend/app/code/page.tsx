import type { Metadata } from "next";

import { SetCodeStage } from "@/components/code-stage";
import { UseIt } from "@/components/use-it";
import { DEPTH } from "@/lib/search";
import { RESULT_COUNTS } from "@/lib/search-state";

export const metadata: Metadata = { title: "Code | wick" };

export default function Page() {
  return (
    <main className="code">
      <SetCodeStage />
      <h1>Search from code</h1>
      <p className="lede">With wick and the embedding service running on your computer.</p>
      <UseIt query="Robots that grasp new objects" topK={RESULT_COUNTS[0]} depth={DEPTH.initial} />
    </main>
  );
}
