import { invoke } from "@tauri-apps/api/core";
import { useState, useEffect } from "react";

export const identity = [1, 0, 0, 0, 1, 0, 0, 0, 1];
export const bounds = [0, 0, 1, 1];
export const defaults = [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, ...bounds, 75, 0, 0, 0, 0, 4, 50];
export const initialQuad = [0.1, 0.1, 0.9, 0.1, 0.9, 0.9, 0.1, 0.9];
export type Photo = {
  path: string;
  name: string;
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
) {
  const [frame, set] = useState({ url: "", path: "" });
  const [pending, wait] = useState(true);
  const id = JSON.stringify(args);
  // A full-size render also satisfies fit-to-window, even while decoding.
  const [full, setFull] = useState<{ path: string; id: string }>();
  const op =
    requestedOp === 2 && full?.path === photo.path && full.id === id
      ? 7
      : requestedOp;
  useEffect(() => {
    if (paused) return;
    let active = true;
    setFull(undefined);
    wait(true);
    const timer = setTimeout(
      () => {
        const task = async () => {
          if (!active) return;
            if (op === 7) setFull({ path: photo.path, id });
          try {
            const bytes = await call(op, photo.path, JSON.parse(id));
            if (active)
              set({
                url: URL.createObjectURL(
                  new Blob([bytes], { type: "image/jpeg" }),
                ),
                path: photo.path,
              });
          } catch (e) {
              if (active) {
                setFull(undefined);
                error(String(e));
              }
          } finally {
            if (active) wait(false);
          }
        };
        queue = queue.then(task);
      },
      op === 7 ? 350 : op === 2 ? 45 : 0,
    );
    return () => {
      active = false;
      clearTimeout(timer);
    };
  }, [op, id, photo.path, paused]);
  useEffect(
    () => () => {
      if (frame.url) URL.revokeObjectURL(frame.url);
    },
    [frame],
  );
  return { url: frame.path === photo.path ? frame.url : "", pending };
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
