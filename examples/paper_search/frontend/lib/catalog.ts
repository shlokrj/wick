export type CorpusCatalog = {
  kind: "synthetic" | "public";
  label: string;
  records: number;
  years: number[];
  fields: string[];
  sources: string[];
  defaultQuery: string;
  attributionLabel: string;
  attributionUrl: string;
  licenseLabel: string;
  licenseUrl: string;
  generatedAt: string;
};

export const DEFAULT_CATALOG: CorpusCatalog = {
  kind: "synthetic",
  label: "original wick demo",
  records: 18,
  years: [2025, 2024, 2023, 2022, 2021, 2020],
  fields: [
    "Animal biomechanics",
    "Aquaculture behavior",
    "Aquaculture vision",
    "Computational biology",
    "Database systems",
    "Information retrieval",
    "Marine ecology",
    "Medical imaging",
    "Precision livestock",
    "Remote sensing",
    "Robotics",
    "Urban computing",
  ],
  sources: [
    "Applied ecology archive",
    "Civic data review",
    "Clinical AI notes",
    "Coastal methods journal",
    "Comparative motion reports",
    "Earth data letters",
    "Embodied systems workshop",
    "Marine imaging notes",
    "Molecular systems preprints",
    "wick demo proceedings",
    "Systems research exchange",
  ],
  defaultQuery: "How does animal orientation affect image-based weight estimation?",
  attributionLabel: "",
  attributionUrl: "",
  licenseLabel: "",
  licenseUrl: "",
  generatedAt: "",
};

type CatalogDocument = {
  schema_version: number;
  kind: string;
  label: string;
  records: number;
  years: number[];
  fields: string[];
  sources: string[];
  default_query: string;
  attribution_label: string;
  attribution_url: string;
  license_label: string;
  license_url: string;
  generated_at: string;
};

export function parseCatalogDocument(value: unknown): CorpusCatalog {
  if (!isObject(value)) {
    throw new Error("catalog must be an object");
  }
  const document = value as Partial<CatalogDocument>;
  if (document.schema_version !== 1) {
    throw new Error("catalog schema version is unsupported");
  }
  if (document.kind !== "synthetic" && document.kind !== "public") {
    throw new Error("catalog kind is invalid");
  }

  const records = requireInteger(document.records, "records");
  const years = requireArray(document.years, "years", (item) =>
    requireInteger(item, "year"),
  );
  const fields = requireArray(document.fields, "fields", (item) =>
    requireString(item, "field"),
  );
  const sources = requireArray(document.sources, "sources", (item) =>
    requireString(item, "source"),
  );

  return {
    kind: document.kind,
    label: requireString(document.label, "label"),
    records,
    years,
    fields,
    sources,
    defaultQuery: requireString(document.default_query, "default_query"),
    attributionLabel: optionalString(document.attribution_label),
    attributionUrl: optionalString(document.attribution_url),
    licenseLabel: optionalString(document.license_label),
    licenseUrl: optionalString(document.license_url),
    generatedAt: optionalString(document.generated_at),
  };
}

function requireArray<T>(
  value: unknown,
  name: string,
  parse: (item: unknown) => T,
): T[] {
  if (!Array.isArray(value) || value.length === 0) {
    throw new Error(`${name} must be a non-empty array`);
  }
  return value.map(parse);
}

function requireInteger(value: unknown, name: string): number {
  if (typeof value !== "number" || !Number.isInteger(value) || value < 1) {
    throw new Error(`${name} must be a positive integer`);
  }
  return value;
}

function requireString(value: unknown, name: string): string {
  if (typeof value !== "string" || !value.trim()) {
    throw new Error(`${name} must be a non-empty string`);
  }
  return value.trim();
}

function optionalString(value: unknown): string {
  return typeof value === "string" ? value.trim() : "";
}

function isObject(value: unknown): value is Record<string, unknown> {
  return typeof value === "object" && value !== null && !Array.isArray(value);
}
