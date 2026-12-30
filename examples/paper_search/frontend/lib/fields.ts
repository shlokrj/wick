/** Plain names for the arXiv computer science categories. */
const NAMES: Record<string, string> = {
  "cs.AI": "Artificial intelligence", "cs.AR": "Hardware", "cs.CC": "Complexity",
  "cs.CE": "Computational science", "cs.CG": "Geometry", "cs.CL": "Language",
  "cs.CR": "Security", "cs.CV": "Vision", "cs.CY": "Society", "cs.DB": "Databases",
  "cs.DC": "Distributed computing", "cs.DL": "Digital libraries", "cs.DM": "Discrete math",
  "cs.DS": "Algorithms", "cs.ET": "Emerging tech", "cs.FL": "Formal languages",
  "cs.GL": "General", "cs.GR": "Graphics", "cs.GT": "Game theory",
  "cs.HC": "Human interaction", "cs.IR": "Information retrieval", "cs.IT": "Information theory",
  "cs.LG": "Machine learning", "cs.LO": "Logic", "cs.MA": "Multi-agent systems",
  "cs.MM": "Multimedia", "cs.MS": "Math software", "cs.NA": "Numerical analysis",
  "cs.NE": "Neural computing", "cs.NI": "Networks", "cs.OH": "Other",
  "cs.OS": "Operating systems", "cs.PF": "Performance", "cs.PL": "Programming languages",
  "cs.RO": "Robotics", "cs.SC": "Symbolic computation", "cs.SD": "Sound",
  "cs.SE": "Software engineering", "cs.SI": "Social networks", "cs.SY": "Control systems",
};

const COLORS: Record<string, string> = {
  "cs.CV": "#3d7bff", "cs.LG": "#22c8ff", "cs.CL": "#ff4f9a", "cs.AI": "#a86bff",
  "cs.RO": "#ffab1f", "cs.CR": "#ff5a36", "cs.SE": "#ff86c8", "cs.HC": "#ffd84d",
  "cs.NA": "#5cf08a", "cs.SY": "#19e0b0", "cs.IT": "#22d6c5", "cs.DC": "#7fb2ff",
  "cs.IR": "#ff7a7a", "cs.DS": "#a5f04a", "cs.SD": "#6f8cff", "cs.GR": "#58a6ff",
};

export function fieldName(code: string): string {
  return NAMES[code] ?? code;
}

export function fieldColor(code: string): string {
  return COLORS[code] ?? "#a9b4c6";
}
