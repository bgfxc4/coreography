// A color per name (executor, node, container), the same in every bar and in the plot, so a thread
// that moves to another core keeps its color.

// FNV-1a, 32 bit
function hash(name: string): number {
  let h = 0x811c9dc5;
  for (let i = 0; i < name.length; i++) {
    h ^= name.charCodeAt(i);
    h = Math.imul(h, 0x01000193);
  }
  return h >>> 0;
}

function hslToHex(h: number, s: number, l: number): string {
  const a = s * Math.min(l, 1 - l);
  const channel = (n: number) => {
    const k = (n + h / 30) % 12;
    const c = l - a * Math.max(-1, Math.min(k - 3, 9 - k, 1));
    return Math.round(c * 255)
      .toString(16)
      .padStart(2, "0");
  };
  return `#${channel(0)}${channel(8)}${channel(4)}`;
}

export function colorOf(name: string, scheme: "light" | "dark"): string {
  const h = hash(name);
  const hue = h % 360;
  // a bit of spread in saturation/lightness too, so names with close hues stay apart
  const saturation = 0.45 + ((h >>> 9) % 4) * 0.08;
  const lightness = (scheme === "dark" ? 0.58 : 0.42) + ((h >>> 13) % 3) * 0.05;
  return hslToHex(hue, saturation, lightness);
}
