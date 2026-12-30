import type { Profile } from "./engine";

export type Profiles = Record<string, Profile>;
export function lensKey(key: string) {
  // Keep the original five fields for chart refitting and export.
  const [model, lens, focal] = key.split("|");
  if (!model || (!lens && !(+focal > 0))) return key;
  return lens ? [model, lens].join("|") : [model, "", focal].join("|");
}
export function dimensions(key: string) {
  return key
    .split("|")
    .slice(-2)
    .map(Number)
    .sort((a, b) => b - a);
}
export function matchKey(profiles: Profiles, key: string) {
  const lens = lensKey(key);
  // Legacy stores can contain several charts. Choose consistently across
  // the whole zoom range, preferring a usable profile until the next save.
  const candidates = Object.keys(profiles).filter((k) => lensKey(k) === lens).sort();
  return candidates.find((k) => profiles[k].version === 5) ?? candidates[0];
}
