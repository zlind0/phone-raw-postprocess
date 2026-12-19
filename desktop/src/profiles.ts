import type { Profile } from "./engine";

export type Profiles = Record<string, Profile>;
export function lensKey(key: string) {
  return key.split("|").slice(0, -2).join("|");
}
export function dimensions(key: string) {
  return key
    .split("|")
    .slice(-2)
    .map(Number)
    .sort((a, b) => b - a);
}
function area(key: string) {
  const [w, h] = dimensions(key);
  return w * h;
}
export function matchKey(profiles: Profiles, key: string) {
  if (profiles[key]) return key;
  const lens = lensKey(key);
  const [model, name, focal] = lens.split("|");
  if (!model || (!name && !(+focal > 0))) return undefined;
  // Allow binning and crop modes of the same camera, never cross physical lenses.
  const distance = (candidate: string) =>
    Math.abs(Math.log(area(candidate) / area(key)));
  return Object.keys(profiles)
    .filter((k) => lensKey(k) === lens)
    .sort((a, b) => distance(a) - distance(b) || a.localeCompare(b))[0];
}
