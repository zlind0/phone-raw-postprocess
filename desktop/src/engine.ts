import { invoke } from "@tauri-apps/api/core";
import { useState, useEffect, useRef } from "react";

export const identity = [1, 0, 0, 0, 1, 0, 0, 0, 1];
export const bounds = [0, 0, 1, 1];
export const defaults = [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, ...bounds, 75, 0, 0, 0, 0, 4, 50];
export const initialQuad = [0.1, 0.1, 0.9, 0.1, 0.9, 0.9, 0.1, 0.9];
export type Photo = {
  path: string;
  name: string;
  format: string;
  model: string;
  lens: string;
  key: string;
  mm: string;
  w: number;
  h: number;
  ap: string;
};
export type Profile = {
  version?: number;
  neutral?: number[];
  matrix?: number[];
  path: string;
  quad: number[];
  before: number;
  after: number;
  mm: string;
};
type AutoResult = {
  values: [number, number, number];
  ccmnet: boolean;
  zeroec: boolean;
};
export type Edit = {
  auto?: Omit<AutoResult, "values">;
  values: number[];
  enabled?: boolean;
  useNeutral?: boolean;
  rawOptions?: number;
};
export function useSaved<T>(name: string, initial: T) {
  const [value, set] = useState<T>(
    () =>
      JSON.parse(localStorage.getItem("studio1." + name) ?? "null") ?? initial,
  );
  useEffect(
    () => localStorage.setItem("studio1." + name, JSON.stringify(value)),
    [value, name],
  );
  return [value, set] as const;
}
export const call = (op: number, path: string, args: number[] = []) =>
  invoke<ArrayBuffer>("engine", { op, path, args });
export async function info(op: number, path: string, args?: number[]) {
  const text = new TextDecoder().decode(await call(op, path, args));
  return JSON.parse(text);
}
export type ScanRow = { path: string; meta?: string; error?: string };
export function parseMeta(path: string, text: string): Photo {
  const [model, lens, focal, eq, w, h, ap] = text.split("\t");
  return {
    path,
    name: path.split(/[\\/]/).pop()!,
    format: path.slice(path.lastIndexOf(".") + 1).toUpperCase(),
    model,
    lens,
    mm: (+eq ? eq : focal) + " mm",
    key: [model, lens, focal, ...[w, h].sort()].join("|"),
    w: +w,
    h: +h,
    ap,
  };
}
export async function describe(path: string): Promise<Photo> {
  return parseMeta(path, new TextDecoder().decode(await call(0, path)));
}
// Keep at most one pending slider request. Superseded results never replace a newer frame.
let queue = Promise.resolve();
// Share the preview queue so skipped photos never start a queued RAW decode.
export function analyze(
  path: string,
  id: string,
  apply: (result: AutoResult) => void,
  fail: (message: string) => void,
) {
  let active = true;
  queue = queue.then(async () => {
    if (!active) return;
    try {
      const result: AutoResult = await info(8, path, JSON.parse(id));
      if (active) apply(result);
    } catch (e) {
      if (active) fail(String(e));
    }
  });
  return () => { active = false; };
}

export function useImage(
  photo: Photo,
  requestedOp: number,
  args: number[],
  error: (s: string) => void,
  paused = false,
  interactive = false,
) {
  const [frame, set] = useState({ url: "", path: "", id: "" });
  const [pending, wait] = useState(true);
  const id = JSON.stringify(args);
  const current = frame.path === photo.path;
  const [full, setFull] = useState<{ path: string; id: string }>();
  const op = requestedOp === 2 && full?.path === photo.path && full.id === id
    ? 7 : requestedOp;
  const base: number[] | undefined = interactive && current && frame.id && frame.id !== id
    ? JSON.parse(frame.id) : undefined;
  // A display-space approximation is valid only for the same geometry and profile.
  const delta = base && args.length === base.length &&
    args.every((v, i) => (i < 8 || (i >= 23 && i <= 27) || i >= 32) || v === base[i])
    ? args.map((v, i) => v - base[i]) : undefined;
  const gpuReady = useRef(false);
  const lastStart = useRef(0);
  const ready = useRef("");
  const path = photo.path;
  useEffect(() => {
    if (!interactive) return;
    let active = true;
    ready.current = "";
    // Independent of the analysis queue. Never replace a finished RAW frame.
    void call(9, path).then(bytes => {
      if (active && bytes.byteLength && ready.current !== path)
        set({ url: jpegUrl(bytes), path, id: "" });
    }).catch(() => {}); // Embedded previews are optional.
    return () => { active = false; };
  }, [path, interactive]);

  useEffect(() => {
    if (paused) return;
    let active = true;
    wait(true);
    // While the shader is presenting edits, defer native work until input settles.
    const interval = op === 7 ? 120 : 32;
    const delay = delta && gpuReady.current
      ? 85
      : Math.max(0, lastStart.current + interval - performance.now());
    const timer = setTimeout(() => {
      queue = queue.then(async () => {
        if (!active) return;
        lastStart.current = performance.now();
        if (op === 7) setFull({ path, id });
        else setFull(undefined);
        try {
          const bytes = await call(op, path, JSON.parse(id));
          if (active) {
            ready.current = path;
            set({ url: jpegUrl(bytes), path, id });
          }
        } catch (e) {
          if (active) {
            setFull(undefined);
            error(String(e));
          }
        } finally {
          if (active) wait(false);
        }
      });
    }, delay);
    return () => {
      active = false;
      clearTimeout(timer);
    };
  }, [op, id, path, paused]);
  useEffect(() => () => {
    if (frame.url) URL.revokeObjectURL(frame.url);
  }, [frame]);

  return { url: current ? frame.url : "", pending, delta, gpuReady };
}

function jpegUrl(bytes: ArrayBuffer) {
  return URL.createObjectURL(new Blob([bytes], { type: "image/jpeg" }));
}

// Gallery thumbnails use a bounded worker queue instead of starting every
// decode at once. Only tiles near the viewport enter this queue.
const THUMB_WORKERS = 4;
const thumbQueue: Array<() => void> = [];
let thumbRunning = 0;
function nextThumb() {
  if (thumbRunning >= THUMB_WORKERS) return;
  const run = thumbQueue.shift();
  if (!run) return;
  thumbRunning++;
  run();
}
function doneThumb() {
  thumbRunning--;
  nextThumb();
}
function enqueueThumb(run: () => void) {
  thumbQueue.push(run);
  nextThumb();
}
export function useThumb(
  photo: Photo,
  op: number,
  args: number[],
  error: (s: string) => void,
  active: boolean,
) {
  const [frame, setFrame] = useState({ url: "", path: "" });
  const [pending, wait] = useState(false);
  const id = JSON.stringify(args);
  useEffect(() => {
    if (!active) {
      wait(false);
      setFrame((prev) => (prev.url || prev.path ? { url: "", path: "" } : prev));
      return;
    }
    let live = true;
    wait(true);
    enqueueThumb(() => {
      if (!live) {
        doneThumb();
        return;
      }
      void (async () => {
        try {
          const bytes = await call(op, photo.path, JSON.parse(id));
          if (!live) return;
          const url = URL.createObjectURL(
            new Blob([bytes], { type: "image/jpeg" }),
          );
          setFrame({ url, path: photo.path });
        } catch (e) {
          if (live) error(String(e));
        } finally {
          if (live) wait(false);
          doneThumb();
        }
      })();
    });
    return () => {
      live = false;
    };
  }, [op, id, photo.path, active]);
  useEffect(
    () => () => {
      if (frame.url) URL.revokeObjectURL(frame.url);
    },
    [frame],
  );
  return { url: frame.path === photo.path ? frame.url : "", pending };
}

export const chartDefaults = [...defaults.slice(0, 14), 0, ...defaults.slice(15)];
export function renderArgs(
  values: number[],
  profile?: Profile,
  useNeutral = false,
  apply = true,
  rawOptions = 0,
) {
  const v5 =
    profile?.version === 5 &&
    profile.matrix?.length === 9 &&
    profile.neutral?.length === 3;
  const args = [
    ...values.slice(0, 14),
    ...(v5 && apply ? profile.matrix! : identity),
    ...values.slice(14, 19),
  ];
  // Legacy profiles are ignored instead of silently falling back to V3/V4.
  args.push(...(v5 && useNeutral ? profile.neutral! : [1, 1, 1]), rawOptions, values[19] ?? 4, values[20] ?? 50);
  return args;
}
