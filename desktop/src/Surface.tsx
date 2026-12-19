import { useLayoutEffect, useState, useRef, useEffect } from "react";
import { LiveColor } from "./LiveColor";
import type { PointerEvent, RefObject } from "react";

// Unit square to quadrilateral homography. Matches the native sampler.
function project(q: number[], u: number, v: number) {
  const [a, b, c, d, e, f, g, h] = q;
  const dx = c - e,
    dy = d - f,
    xx = g - e,
    yy = h - f,
    sx = a - c + e - g,
    sy = b - d + f - h;
  const det = dx * yy - xx * dy;
  if (Math.abs(det) < 1e-8) return "0,0";
  const k = (sx * yy - xx * sy) / det,
    l = (dx * sy - sx * dy) / det,
    z = 1 + k * u + l * v;
  return [
    ((c - a + k * c) * u + (g - a + l * g) * v + a) / z,
    ((d - b + k * d) * u + (h - b + l * h) * v + b) / z,
  ].join(",");
}
const clamp = (v: number, min = 0, max = 1) => Math.min(max, Math.max(min, v));
type Props = {
  url: string;
  delta?: number[];
  gpuReady?: RefObject<boolean>;
  zoom?: number | "native";
  onZoom?: (value: number) => void;
  quad?: number[];
  crop?: number[];
  change?: (v: number[]) => void;
};
export function Surface({ url, delta, gpuReady, zoom = 1, onZoom, quad, crop, change }: Props) {
  const source = useRef<HTMLImageElement>(null);
  const box = useRef<HTMLDivElement>(null),
    stage = useRef<HTMLDivElement>(null);
  const [space, resize] = useState([1, 1]),
    [img, loaded] = useState([4, 3]);
  useEffect(() => {
    const obs = new ResizeObserver(([entry]) =>
      resize([entry.contentRect.width, entry.contentRect.height]),
    );
    obs.observe(box.current!);
    return () => obs.disconnect();
  }, []);
  const drag = useRef<{
    index: number;
    x: number;
    y: number;
    from: number[];
  } | null>(null);
  const fit = Math.min(...space.map((n, i) => n / img[i]));
  const scale = zoom === "native" ? 1 : fit * zoom;
  const anchor = useRef<{ u: number; v: number; x: number; y: number } | null>(
    null,
  );
  useLayoutEffect(() => {
    const el = box.current!;
    const a = anchor.current;
    if (a) {
      const rect = stage.current!.getBoundingClientRect();
      el.scrollLeft += rect.left + a.u * rect.width - a.x;
      el.scrollTop += rect.top + a.v * rect.height - a.y;
      anchor.current = null;
    } else if (zoom === "native") {
      el.scrollLeft = (el.scrollWidth - el.clientWidth) / 2;
      el.scrollTop = (el.scrollHeight - el.clientHeight) / 2;
    }
  }, [zoom, space[0], space[1], img[0], img[1]]);
  useLayoutEffect(() => {
    if (!onZoom || !url || !fit) return;
    const el = box.current!;
    function wheel(e: WheelEvent) {
      e.preventDefault();
      if (drag.current || !e.deltaY) return;
      const rect = stage.current!.getBoundingClientRect();
      const delta = e.deltaY * (e.deltaMode ? 16 : 1);
      const next = clamp(
        (scale / fit) * Math.exp(-delta * 0.002),
        1,
        Math.max(16, 4 / fit),
      );
      if (next === zoom) return;
      anchor.current = {
        u: clamp((e.clientX - rect.left) / rect.width),
        v: clamp((e.clientY - rect.top) / rect.height),
        x: e.clientX,
        y: e.clientY,
      };
      onZoom!(next);
    }
    el.addEventListener("wheel", wheel, { passive: false });
    return () => el.removeEventListener("wheel", wheel);
  }, [onZoom, url, scale, fit, zoom]);
  const [x, y, w, h] = crop ?? [0, 0, 1, 1];
  const corners = quad ?? [x, y, x + w, y, x + w, y + h, x, y + h];
  function move(e: PointerEvent) {
    if (!drag.current) return;
    const { index: i, x: px, y: py, from } = drag.current;
    if (i === -2) {
      box.current!.scrollLeft = from[0] + px - e.clientX;
      box.current!.scrollTop = from[1] + py - e.clientY;
      return;
    }
    const dx = (e.clientX - px) / stage.current!.clientWidth,
      dy = (e.clientY - py) / stage.current!.clientHeight;
    if (i === -1) {
      change?.([
        clamp(from[0] + dx, 0, 1 - w),
        clamp(from[1] + dy, 0, 1 - h),
        w,
        h,
      ]);
      return;
    }
    const q = from.slice();
    q[i] = clamp(q[i] + dx);
    q[i + 1] = clamp(q[i + 1] + dy);
    if (quad) change?.(q);
    else {
      const left =
        i === 0 || i === 6 ? Math.min(q[i], from[2] - 0.05) : from[0];
      const top = i < 4 ? Math.min(q[i + 1], from[5] - 0.05) : from[1];
      const right = i === 2 || i === 4 ? Math.max(q[i], left + 0.05) : from[2];
      const bottom = i >= 4 ? Math.max(q[i + 1], top + 0.05) : from[5];
      change?.([left, top, right - left, bottom - top]);
    }
  }
  function start(e: PointerEvent, index: number) {
    if (e.button !== 0) return;
    e.currentTarget.setPointerCapture(e.pointerId);
    drag.current = { index, x: e.clientX, y: e.clientY, from: corners };
  }
  return (
    <div className={onZoom ? "surface viewer" : "surface"} ref={box}>
      <div
        className="stage"
        style={{ width: img[0] * scale, height: img[1] * scale }}
        ref={stage}
        onPointerDown={(e) => {
          if (!onZoom || e.button !== 0 || !url) return;
          e.currentTarget.setPointerCapture(e.pointerId);
          const el = box.current!;
          drag.current = {
            index: -2,
            x: e.clientX,
            y: e.clientY,
            from: [el.scrollLeft, el.scrollTop],
          };
        }}
        onPointerMove={move}
        onLostPointerCapture={() => (drag.current = null)}
      >
        {url && (
          <img
            ref={source}
            src={url}
            draggable={false}
            onLoad={(e) =>
              loaded([
                e.currentTarget.naturalWidth,
                e.currentTarget.naturalHeight,
              ])
            }
          />
        )}
        {url && onZoom && gpuReady && <LiveColor ready={gpuReady} source={source} url={url} delta={delta} />}
        {url && quad && (
          <svg viewBox="0 0 1 1" preserveAspectRatio="none">
            <polygon points={quad.join(" ")} fill="none" />
            {Array.from({ length: 24 }, (_, i) => (
              <polygon
                key={i}
                points={[
                  [0.3, 0.3],
                  [0.7, 0.3],
                  [0.7, 0.7],
                  [0.3, 0.7],
                ]
                  .map(([a, b]) =>
                    project(
                      quad,
                      ((i % 6) + a) / 6,
                      (Math.floor(i / 6) + b) / 4,
                    ),
                  )
                  .join(" ")}
                fill="#ffffff16"
              />
            ))}
          </svg>
        )}
        {url && crop && (
          <div
            className="crop"
            style={{
              left: x * 100 + "%",
              top: y * 100 + "%",
              width: w * 100 + "%",
              height: h * 100 + "%",
            }}
            onPointerDown={(e) => start(e, -1)}
          />
        )}
        {url &&
          (quad || crop) &&
          [0, 2, 4, 6].map((i) => (
            <button
              key={i}
              aria-label={"角点 " + (i / 2 + 1)}
              className="point"
              style={{
                left: corners[i] * 100 + "%",
                top: corners[i + 1] * 100 + "%",
              }}
              onPointerDown={(e) => start(e, i)}
              onKeyDown={(e) => {
                if (!e.key.startsWith("Arrow")) return;
                e.preventDefault();
                drag.current = { index: i, x: 0, y: 0, from: corners };
                move({
                  clientX:
                    e.key === "ArrowRight" ? 2 : e.key === "ArrowLeft" ? -2 : 0,
                  clientY:
                    e.key === "ArrowDown" ? 2 : e.key === "ArrowUp" ? -2 : 0,
                } as PointerEvent);
                drag.current = null;
              }}
            >
              {quad ? i / 2 + 1 : ""}
            </button>
          ))}
      </div>
    </div>
  );
}
