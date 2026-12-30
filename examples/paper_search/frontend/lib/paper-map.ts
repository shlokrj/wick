/** The 3D map of the corpus, written by ingestion/paper_map.py. */

export const MAP_STRIDE = 8;
const HEADER_BYTES = 16;
const MAGIC = "WICKMAP1";

export type PaperMap = {
  count: number;
  /** int16 x, y, z, uint8 field, uint8 top layer, per paper. */
  rows: ArrayBuffer;
  fields: string[];
  /** Papers present on each layer, from the bottom up. */
  layerSizes: number[];
};

export function parsePaperMap(buffer: ArrayBuffer, fields: string[]): PaperMap {
  const view = new DataView(buffer);
  const magic = String.fromCharCode(...new Uint8Array(buffer, 0, MAGIC.length));
  if (magic !== MAGIC) {
    throw new Error("This is not a wick map.");
  }
  const count = view.getUint32(8, true);
  if (
    view.getUint32(12, true) !== fields.length ||
    buffer.byteLength !== HEADER_BYTES + count * MAP_STRIDE
  ) {
    throw new Error("The map is incomplete.");
  }

  const rows = buffer.slice(HEADER_BYTES);
  const bytes = new Uint8Array(rows);
  const layerSizes: number[] = [];
  for (let index = 0; index < count; index += 1) {
    const top = bytes[index * MAP_STRIDE + 7];
    for (let layer = 0; layer <= top; layer += 1) {
      layerSizes[layer] = (layerSizes[layer] ?? 0) + 1;
    }
  }
  return { count, rows, fields, layerSizes };
}

/** Position from -1 to 1 on each axis. */
export function mapPosition(map: PaperMap, id: number): [number, number, number] {
  const view = new DataView(map.rows, id * MAP_STRIDE, 6);
  return [0, 2, 4].map((offset) => view.getInt16(offset, true) / 32767) as [
    number,
    number,
    number,
  ];
}
