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
      <div className="code-words">
        <h1>
          <span className="line">Search</span> <span className="line">from code.</span>
        </h1>
        <p className="lede">
          <a href="https://github.com/shlokrj/wick/tree/main/examples/paper_search#readme">
            Set up wick
          </a>{" "}
          on your computer, then run this.
        </p>
      </div>
      <UseIt query="Robots that grasp new objects" topK={RESULT_COUNTS[0]} depth={DEPTH.initial} />
    </main>
  );
}
