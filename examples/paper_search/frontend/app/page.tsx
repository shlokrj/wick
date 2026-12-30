import { connection } from "next/server";

import { SearchPage } from "@/components/search-page";

export default async function Page() {
  await connection(); // The first paint depends on the address.
  return <SearchPage />;
}
