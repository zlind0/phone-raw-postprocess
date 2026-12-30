import React, { memo, useRef, useState, useEffect } from "react";
import { createRoot } from "react-dom/client";
import { invoke } from "@tauri-apps/api/core";
import {
  FolderOpen,
  Plus,
  ChevronLeft,
  ChevronRight,
  Download,
  ScanLine,
  RotateCcw,
  RotateCw,
  Crop,
  SlidersHorizontal,
  Check,
  Columns2,
  Grid2X2,
  SwatchBook,
  ImagePlus,
  LoaderCircle,
  Sun,
  Layers,
  Palette,
  Focus,
  Maximize2,
  X,
  Grid3X3,
  Scan,
} from "lucide-react";
import {
  Photo,
  Edit,
  Profile,
  defaults,
  chartDefaults,
  renderArgs,
  bounds,
  initialQuad,
  identity,
  useSaved,
  useImage,
  analyze,
  useThumb,
  parseMeta,
  ScanRow,
  info,
} from "./engine";
import { Surface } from "./Surface";
import "./style.css";
import { ProfileManager } from "./ProfileManager";
import { Profiles, matchKey, dimensions } from "./profiles";

const labels = [
  "曝光",
  "色温 · 蓝 / 黄",
  "色调 · 红 / 绿",
  "高光",
  "阴影",
  "白点",
  "黑点",
  "降噪",
  "",
  "旋转微调",
  ...Array(4).fill(""),
  "HDR 强度",
  "清晰度",
  "去朦胧",
  "饱和度",
  "自然饱和度",
  "动态范围压缩",
  "局部对比度",
];
const rawControls = [
  ["DNG 基准曝光", "按原片记录的正负 EV 调整曝光", true],
  ["相机色调曲线", "使用 DNG 内嵌曲线调整亮度，无曲线时保留原有色调", true],
  ["白平衡增益归一化", "根据白平衡增益计算基础曝光，关闭后固定为 +1.25 EV"],
  ["高质量去马赛克", "使用 AHD，首次预览较慢。关闭后使用双线性插值"],
  ["DNG 镜头畸变校正", "应用单平面 WarpRectilinear 指令，无有效形变时保持原图", true],
] as const;
const clean = [...defaults.slice(0, 14), ...identity];
type Message = (s: string) => void;
// One observer for every tile keeps large libraries cheap to mount.
const nearHandlers = new WeakMap<Element, (near: boolean) => void>();
let nearObserver: IntersectionObserver | undefined;
function observeNear(el: Element, update: (near: boolean) => void) {
  if (!("IntersectionObserver" in window)) {
    update(true);
    return () => {};
  }
  nearObserver ??= new IntersectionObserver(
    (entries) => {
      for (const entry of entries)
        nearHandlers.get(entry.target)?.(entry.isIntersecting);
    },
    { rootMargin: "600px 0px" },
  );
  nearHandlers.set(el, update);
  nearObserver.observe(el);
  return () => {
    nearHandlers.delete(el);
    nearObserver?.unobserve(el);
  };
}
const Thumb = memo(function Thumb({
  p,
  onError,
  profile,
}: {
  p: Photo;
  onError: Message;
  profile?: Profile;
}) {
  const box = useRef<HTMLDivElement>(null);
  const [near, show] = useState(false);
  useEffect(() => {
    const el = box.current;
    if (el) return observeNear(el, show);
  }, []);
  const reference = profile?.version === 5 && profile.path === p.path;
  const { url, pending } = useThumb(
    p,
    reference ? 2 : 1,
    reference ? renderArgs(chartDefaults, profile, true) : [],
    onError,
    near,
  );
  return (
    <div className="thumb" ref={box}>
      {url ? (
        <img src={url} alt={p.name} />
      ) : near && pending ? (
        <LoaderCircle className="spin" />
      ) : null}
    </div>
  );
});
function Slider({
  i,
  v,
  set,
}: {
  i: number;
  v: number;
  set: (n: number) => void;
}) {
  const max = i === 0 ? 4 : i === 9 ? 15 : i === 19 ? 16 : 100,
    min = i === 19 ? 1 : i === 7 || i === 14 || i === 20 ? 0 : -max;
  return (
    <label className={"slider s" + i} onDoubleClick={() => set(i >= 19 ? defaults[i] : 0)}>
      <span>
        {labels[i]}
        <b>
          {v > 0 && min < 0 ? "+" : ""}
          {v.toFixed(i === 0 ? 2 : i === 9 ? 1 : 0)}
          {i === 0 ? " EV" : i === 9 ? "°" : i === 19 ? "×" : ""}
        </b>
      </span>
      <input
        type="range"
        min={min}
        max={max}
        step={i === 0 ? 0.05 : i === 9 ? 0.1 : 1}
        value={v}
        onChange={(e) => set(+e.target.value)}
      />
    </label>
  );
}
type Props = { profileKey?: string; p: Photo; profile?: Profile; msg: Message };
function Editor({
  previous,
  profileKey,
  p,
  profile,
  msg,
  edit,
  save: persist,
  fresh,
  back,
  calibrate,
}: {
  fresh: boolean;
  previous?: Edit;
  edit: Edit;
  save: (v: Edit) => void;
  back: () => void;
  calibrate: () => void;
} & Props) {
  const [compare, show] = useState(false),
    [zoom, enlarge] = useState<number | "native">(1),
    [cropping, crop] = useState(false),
    [busy, wait] = useState(false);
  const v =
    edit.values.length < defaults.length
      ? [...edit.values, ...chartDefaults.slice(edit.values.length)]
      : edit.values,
    enabled =
      profile?.version === 5 &&
      (edit.enabled ?? profile.after < profile.before);
  const reference = profile?.version === 5 && profile.path === p.path;
  const useNeutral = edit.useNeutral ?? reference;
  const chartExposure = profile?.version === 5 && useNeutral;
  const allRaw = rawControls.reduce<number>(
    (mask, [, , dngOnly], i) =>
      dngOnly && p.format !== "DNG" ? mask : mask | (1 << i),
    0,
  );
  const raw = (edit.rawOptions ?? (reference ? 0 : allRaw)) & allRaw;
  const args = renderArgs(v, profile, useNeutral, enabled, raw);
  const [analyzing, setAnalyzing] = useState(fresh && !reference);
  const cancel = useRef<(() => void) | undefined>(undefined);
  function save(next: Edit) {
    cancel.current?.();
    setAnalyzing(false);
    persist(next);
  }
  const analysisId = JSON.stringify(args);
  useEffect(() => {
    if (!analyzing || reference) return;
    const stop = analyze(
      p.path,
      analysisId,
      ({ values, ...auto }) => save({ ...edit, auto, values: [...values, ...v.slice(3)] }),
      (err) => {
        setAnalyzing(false);
        msg("自动调整失败，保留原参数。" + err);
      },
    );
    cancel.current = stop;
    return stop;
  }, [analyzing, reference, p.path, analysisId]);
  const { url, pending, delta, gpuReady } = useImage(
    p,
    zoom !== 1 ? 7 : 2,
    compare
      ? renderArgs([...chartDefaults.slice(0, 8), ...v.slice(8, 14), ...chartDefaults.slice(14)], undefined, false, false, raw)
      : cropping
        ? [...args.slice(0, 10), ...bounds, ...args.slice(14)]
        : args,
    msg,
    analyzing,
    true,
  );
  function update(i: number, ...n: number[]) {
    const values = v.slice();
    values.splice(i, n.length, ...n);
    save({ ...edit, values, auto: i < 3 ? undefined : edit.auto });
  }
  async function output() {
    wait(true);
    try {
      const path = await invoke<string | null>("export", {
        path: p.path,
        args,
        recipe: {
          version: 5,
          source: p.path,
          edit: { ...edit, values: v },
          enabled,
          profileKey,
          profile,
          args,
        },
      });
      if (path) msg("已导出至 " + path);
    } catch (e) {
      msg(String(e));
    } finally {
      wait(false);
    }
  }
  const sliders = (...ids: number[]) =>
    ids.map((i) => <Slider key={i} i={i} v={v[i]} set={(n) => update(i, n)} />);
  return (
    <>
      <header>
        <button onClick={back}>
          <ChevronLeft />
          图库
        </button>
        <strong>{p.name}</strong>
        <span className="dim">
          {p.mm}　 ƒ/{p.ap}
        </span>
        <div className="grow" />
        <button
          disabled={cropping}
          className={compare ? "selected" : ""}
          onPointerDown={(e) => {
            e.currentTarget.setPointerCapture(e.pointerId);
            show(true);
          }}
          onLostPointerCapture={() => show(false)}
          onKeyDown={(e) => {
            if (e.key === " ") show(true);
          }}
          onKeyUp={() => show(false)}
        >
          <Columns2 />
          按住对比
        </button>
        <button
          className="primary"
          disabled={busy || cropping || analyzing || pending || !url}
          onClick={output}
        >
          {busy ? <LoaderCircle className="spin" /> : <Download />}
          {busy ? "导出中" : "导出 JPEG"}
        </button>
      </header>
      <main className="work">
        <section className="canvas">
          <Surface
            url={url}
            gpuReady={gpuReady}
            delta={compare || cropping || analyzing ? undefined : delta}
            zoom={zoom} onZoom={cropping ? undefined : enlarge}
            crop={cropping ? v.slice(10, 14) : undefined}
            change={(rect) => update(10, ...rect)}
          />
          <footer>
            <span>
              {p.w} × {p.h}　{p.format}
            </span>
            {analyzing ? (
              <span><LoaderCircle className="spin" />自动分析中</span>
            ) : pending ? (
              <span>
                <LoaderCircle className="spin" />
                渲染中
              </span>
            ) : compare ? (
              <span>原始显影</span>
            ) : edit.auto ? (
              <span>
                曝光 {edit.auto.zeroec ? "ZeroEC" : "统计"} · 白平衡 {edit.auto.ccmnet ? "CCMNet" : "统计"}
              </span>
            ) : null}
            <button disabled={cropping} onClick={() => enlarge(zoom === 1 ? "native" : 1)}>
              <Maximize2 />
              {zoom !== 1 ? "适应窗口" : "100%"}
            </button>
          </footer>
        </section>
        <aside>
          <div className="row">
            <h3>
              <SlidersHorizontal />
              调整
            </h3>
            <button
              className="text"
              onClick={() =>
                save({ values: reference ? chartDefaults : defaults })
              }
            >
              <RotateCcw />
              重置
            </button>
          </div>
          {!reference && (
            <div className="row">
              <button disabled={analyzing || busy} onClick={() => setAnalyzing(true)}>
                自动曝光与白平衡
              </button>
              <button className="text" onClick={() => update(0, 0, 0, 0)}>
                恢复原值
              </button>
            </div>
          )}
          <div className="profile">
            <label>
              <SwatchBook />
              镜头色彩校准
              <input
                type="checkbox"
                checked={enabled}
                disabled={profile?.version !== 5}
                onChange={() => save({ ...edit, enabled: !enabled })}
              />
            </label>
            <small>
              {profile
                ? p.mm + "　" + profile.path.split("/").pop()
                : "未匹配 · 可在镜头校准管理中导入色卡"}
            </small>
            {profile && profile.version !== 5 && (
              <small className="warn">旧版校准已停用，请重新导入原色卡。</small>
            )}
            {profile?.version === 5 && (
              <label style={{ marginTop: 12, fontSize: 13 }}>
                使用色卡白平衡与曝光
                <input
                  type="checkbox"
                  checked={useNeutral}
                  onChange={() => save({ ...edit, useNeutral: !useNeutral })}
                />
              </label>
            )}
            {reference && (
              <>
                <small>色卡校验 · 重置后关闭局部调色</small>
                {previous && (
                  <button className="text" onClick={() => save(previous)}>
                    载入旧版微调
                  </button>
                )}
              </>
            )}
            {profileKey && profileKey !== p.key && (
              <small>
                同镜头匹配 · 色卡 {profile?.mm} · {dimensions(profileKey).join(" × ")}
              </small>
            )}
            {profile?.version === 5 && profile.after >= profile.before && (
              <small className="warn">留出平均色差增大，建议关闭</small>
            )}
            <button className="text" disabled={busy} onClick={calibrate}>
              {reference ? "重新校准这张色卡" : "用当前 RAW 原片校准色卡"}
            </button>
          </div>
          <details className="profile raw-options">
            <summary>RAW 显影 <small>{raw === allRaw ? "全部开启" : raw === 0 ? "旧版" : "自定义"}</small></summary>
            <div className="row">
              <button className="text" onClick={() => save({ ...edit, rawOptions: allRaw })}>全部开启</button>
              <button className="text" onClick={() => save({ ...edit, rawOptions: 0 })}>切回旧版</button>
            </div>
            {rawControls.map(([label, hint], i) => !(allRaw & (1 << i)) ? null : (
              <label key={label} title={hint}>
                {label}
                <input type="checkbox" checked={!!(raw & (1 << i))}
                  disabled={chartExposure && (i === 0 || i === 2)}
                  onChange={() => save({ ...edit, rawOptions: raw ^ (1 << i) })} />
              </label>
            ))}
            <small>{chartExposure ? "色卡曝光已接管基准曝光与白平衡增益归一化，关闭色卡曝光后恢复原设置。" : "仅应用原片中可用的校正数据。悬停查看说明。"}</small>
          </details>
          <h4>
            <Sun />
            光线
          </h4>
          {sliders(0, 3, 4, 5, 6)}
          <h4>
            <Layers />
            HDR+
          </h4>
          {sliders(14, 19, 20)}
          <h4>
            <Palette />
            白平衡
          </h4>
          {sliders(1, 2)}
          <h4>
            <SwatchBook />
            色彩
          </h4>
          {sliders(17, 18)}
          <h4>
            <Focus />
            细节
          </h4>
          {sliders(15, 16, 7)}
          <h4>
            <Crop />
            构图
          </h4>
          <div className="row">
            <button
              className={cropping ? "primary" : ""}
              onClick={() => {
                enlarge(1);
                crop(!cropping);
              }}
            >
              {cropping ? <Check /> : <Crop />}
              {cropping ? "完成" : "裁剪"}
            </button>
            <button
              title="逆时针旋转"
              onClick={() => update(8, (v[8] + 3) % 4, v[9], ...bounds)}
            >
              <RotateCcw />
            </button>
            <button
              title="顺时针旋转"
              onClick={() => update(8, (v[8] + 1) % 4, v[9], ...bounds)}
            >
              <RotateCw />
            </button>
            <button
              onClick={async () => {
                try {
                  update(9, await info(6, p.path, args));
                } catch (e) {
                  msg(String(e));
                }
              }}
            >
              <ScanLine />
              自动水平
            </button>
          </div>
          {cropping && (
            <button className="text" onClick={() => update(10, ...bounds)}>
              清除裁剪
            </button>
          )}
          {sliders(9)}
        </aside>
      </main>
    </>
  );
}

function Chart({
  p,
  profile,
  msg,
  save,
  profileKey,
}: { save: (c: Profile) => Promise<void> } & Props) {
  const [preview, display] = useState<Profile | undefined>(
    profile?.version === 5 ? profile : undefined,
  );
  const { url, pending } = useImage(
    p,
    2,
    preview ? renderArgs(chartDefaults, preview, true) : clean,
    msg,
  );
  const [quad, set] = useState(profile?.quad ?? initialQuad),
    [working, wait] = useState(false);
  const [failure, fail] = useState("");
  async function locate() {
    display(undefined);
    wait(true);
    fail("");
    try {
      set(await info(4, p.path));
    } catch (e) {
      fail(String(e));
    } finally {
      wait(false);
    }
  }
  useEffect(() => {
    if (!profile) void locate();
  }, []);
  async function calibrate(commit: boolean) {
    wait(true);
    fail("");
    try {
      const result = preview ?? {
        ...(await info(5, p.path, quad)),
        path: p.path,
        mm: p.mm,
        quad,
      };
      if (commit) await save(result);
      else display(result);
    } catch (e) {
      fail(String(e));
    } finally {
      wait(false);
    }
  }
  return (
    <main className="work">
      <section className="canvas">
        <Surface
          url={url}
          quad={preview ? undefined : quad}
          change={(q) => {
            if (!working) set(q);
          }}
        />
        <footer>
          <span>{p.name}</span>
          <span>
            {working || pending
              ? "分析中…"
              : preview
                ? "已校准 · 灰阶增益 + 3×3 色彩矩阵"
                : "拖动角点，检查色块取样区"}
          </span>
        </footer>
      </section>
      <aside>
        <h2>{p.mm}</h2>
        <p>{p.lens || p.model}</p>
        <h4>
          <Scan />
          色卡定位
        </h4>
        <p>
          将四个角点对齐色卡外框。1 号角靠近深肤色色块，4 号角靠近白色色块。
        </p>
        <div className="row">
          <button disabled={working} onClick={locate}>
            <ScanLine />
            重新识别
          </button>
          <button
            disabled={working}
            onClick={() => {
              display(undefined);
              set([...quad.slice(2), ...quad.slice(0, 2)]);
            }}
          >
            <RotateCw />
            旋转网格
          </button>
        </div>
        <h4>
          <Palette />
          参考色
        </h4>
        <p>
          Classic 24 · 近似 sRGB
          <br />
          灰阶估计增益，18 个彩色块留出验证，矩阵保持中性轴。
        </p>
        {failure && <p className="warn">{failure}</p>}
        <button
          className="wide"
          disabled={working || pending || !url}
          onClick={() => (preview ? display(undefined) : calibrate(false))}
        >
          {preview ? "返回取样" : "预览校准效果"}
        </button>
        {preview && (
          <div className="profile">
            留出平均色差 ΔE00
            <h2>
              {preview.before.toFixed(2)} → {preview.after.toFixed(2)}
            </h2>
            <small>
              {preview.after < preview.before
                ? "匹配此镜头时默认应用"
                : "误差未降低，默认关闭"}
            </small>
          </div>
        )}
        <button
          className="primary wide"
          disabled={pending || working || !url}
          onClick={() => calibrate(true)}
        >
          <Check />
          {profileKey ? "替换同镜头校准并继续" : "保存校准并继续"}
        </button>
      </aside>
    </main>
  );
}

const defaultTileSize = 155;
const tileGap = 2;

function App() {
  const [tileSize, setTileSize] = useSaved("galleryTileSize", defaultTileSize);
  const gallery = useRef<HTMLDivElement>(null);
  const [galleryWidth, setGalleryWidth] = useState(
    () => document.documentElement.clientWidth,
  );
  const columns = Math.max(
    1,
    Math.round((galleryWidth + tileGap) / (tileSize + tileGap)),
  );
  const [photos, list] = useState<Photo[]>([]),
    [cards, batch] = useState<Photo[]>([]);
  const [index, select] = useState(0),
    [active, open] = useState<Photo>(),
    [filter, filterBy] = useState("");
  const [profiles, setProfiles] = useState<Profiles>({});
  async function syncProfiles(key?: string, profile?: Profile) {
    const legacy = JSON.parse(localStorage.getItem("studio1.profiles") ?? "{}");
    const data = await invoke<Profiles>("lens_profiles", {
      legacy,
      key: key ?? null,
      profile: profile ?? null,
    });
    setProfiles(data);
    localStorage.removeItem("studio1.profiles");
  }
  useEffect(() => {
    const reload = () => void syncProfiles().catch((e) => msg(String(e)));
    reload();
    window.addEventListener("focus", reload);
    return () => window.removeEventListener("focus", reload);
  }, []);
  const [edits, setEdits] = useSaved<Record<string, Edit>>("edits", {});
  const [toast, msg] = useState(""),
    [loading, load] = useState(false),
    [progress, readProgress] = useState({ done: 0, total: 0 });
  useEffect(() => {
    if (toast) {
      const t = setTimeout(() => msg(""), 6000);
      return () => clearTimeout(t);
    }
  }, [toast]);
  useEffect(() => {
    void pick("start");
  }, []);
  async function pick(mode: string) {
    load(true);
    readProgress({ done: 0, total: 0 });
    try {
      const paths = await invoke<string[]>("choose", { mode });
      if (!paths.length) {
        if (mode === "folder") msg("未选择目录或目录中没有 DNG 或 CR3");
        return;
      }
      const replace = mode === "folder" || mode === "start";
      if (replace) filterBy("");
      const items: Photo[] = [];
      let failed = 0,
        firstError = "";
      const chunk = 64;
      readProgress({ done: 0, total: paths.length });
      for (let start = 0; start < paths.length; start += chunk) {
        const rows = await invoke<ScanRow[]>("scan", {
          paths: paths.slice(start, start + chunk),
        });
        for (const row of rows) {
          if (row.meta) items.push(parseMeta(row.path, row.meta));
          else {
            failed++;
            if (!firstError)
              firstError =
                row.path.split(/[\\/]/).pop() +
                " · " +
                (row.error ?? "读取失败");
          }
        }
        readProgress({
          done: Math.min(start + chunk, paths.length),
          total: paths.length,
        });
        if (replace && items.length) list(items.slice());
      }
      if (failed)
        msg(
          failed +
            " 张 RAW 读取失败" +
            (failed === 1 && firstError ? " · " + firstError : ""),
        );
      if (!items.length) return;
      if (!replace)
        list((prev) => [
          ...items,
          ...prev.filter((p) => !paths.includes(p.path)),
        ]);
      if (mode === "cards") {
        galleryY.current = window.scrollY;
        startCalibration(items);
      }
      if (mode === "photo") {
        if (filter && items[0].mm !== filter) filterBy("");
        enter(items[0]);
      }
    } catch (e) {
      msg(String(e));
    } finally {
      load(false);
      readProgress({ done: 0, total: 0 });
    }
  }
  const selected = active && matchKey(profiles, active.key);
  const isReference =
    active &&
    selected &&
    profiles[selected].version === 5 &&
    profiles[selected].path === active.path;
  const editKey = (active?.path ?? "") + (isReference ? "#reference-v5" : "");
  const card = cards[index],
    filtered = photos.filter((p) => !filter || p.mm === filter);
  const inGallery = !active && !card;
  React.useLayoutEffect(() => {
    const grid = gallery.current;
    if (!inGallery || !grid) return;
    setGalleryWidth(grid.clientWidth);
    const observer = new ResizeObserver(([entry]) => {
      setGalleryWidth(entry.contentRect.width);
    });
    observer.observe(grid);
    return () => observer.disconnect();
  }, [inGallery]);

  const galleryY = useRef(0);
  function startCalibration(items: Photo[]) {
    select(0);
    batch(items);
  }
  function enter(photo: Photo) {
    galleryY.current = window.scrollY;
    open(photo);
  }
  React.useLayoutEffect(() => {
    window.scrollTo(0, active || card ? 0 : galleryY.current);
  }, [active, card]);
  useEffect(() => {
    if (!active && !card) return;
    function navigate(e: KeyboardEvent) {
      if (
        e.defaultPrevented ||
        e.altKey ||
        e.ctrlKey ||
        e.metaKey ||
        e.shiftKey ||
        (e.target instanceof HTMLElement &&
          (e.target.isContentEditable ||
            e.target.closest("input, textarea, select, .point, [role=slider]")))
      )
        return;
      const step = e.key === "ArrowLeft" ? -1 : e.key === "ArrowRight" ? 1 : 0;
      if (!step) return;
      e.preventDefault();
      if (card) {
        if (cards[index + step]) select(index + step);
      } else {
        const current = filtered.findIndex((p) => p.path === active?.path);
        if (current >= 0 && filtered[current + step])
          open(filtered[current + step]);
      }
    }
    window.addEventListener("keydown", navigate);
    return () => window.removeEventListener("keydown", navigate);
  }, [active, card, cards, index, filtered]);
  const close = () => batch([]);
  return (
    <>
      {card ? (
        <>
          <header>
            <button onClick={close}>
              <ChevronLeft />
              {active ? "返回编辑" : "图库"}
            </button>
            <strong>镜头校准</strong>
            <div className="grow" />
            <button disabled={!index} onClick={() => select(index - 1)}>
              <ChevronLeft />
            </button>
            {index + 1} / {cards.length}
            <button
              disabled={index === cards.length - 1}
              onClick={() => select(index + 1)}
            >
              <ChevronRight />
            </button>
          </header>
          <Chart
            key={card.path}
            p={card}
            profileKey={matchKey(profiles, card.key)}
            msg={msg}
            profile={
              profiles[card.key]?.path === card.path
                ? profiles[card.key]
                : undefined
            }
            save={async (pr) => {
              await syncProfiles(card.key, pr);
              if (index + 1 < cards.length) select(index + 1);
              else close();
              msg(
                card.mm +
                  " 已保存 · 留出平均色差 ΔE00 " +
                  pr.before.toFixed(2) +
                  " → " +
                  pr.after.toFixed(2) +
                  (pr.after >= pr.before ? "，默认关闭" : ""),
              );
            }}
          />
        </>
      ) : active ? (
        <Editor
          key={editKey}
          fresh={!edits[editKey]}
          p={active}
          msg={msg}
          profileKey={selected}
          profile={selected ? profiles[selected] : undefined}
          previous={isReference ? edits[active.path] : undefined}
          edit={
            edits[editKey] ?? { values: isReference ? chartDefaults : defaults }
          }
          save={(v) => setEdits((prev) => ({ ...prev, [editKey]: v }))}
          back={() => open(undefined)}
          calibrate={() => startCalibration([active])}
        />
      ) : (
        <>
          <header className="library-bar">
            <div className="logo">
              <i />
              <i />
              <i />
            </div>
            <strong className="brand">光谱</strong>
            <span className="wordmark">RAW STUDIO</span>
            <div className="grow" />
            <label
              className="grid-size"
              title={`约 ${tileSize} px · 每行 ${columns} 张 · 双击恢复默认`}
            >
              <Grid3X3 />
              <input
                aria-label="缩略图大小"
                aria-valuetext={`约 ${tileSize} 像素，每行 ${columns} 张`}
                type="range"
                min={65}
                max={385}
                step={5}
                value={tileSize}
                onChange={(e) => setTileSize(e.currentTarget.valueAsNumber)}
                onDoubleClick={() => setTileSize(defaultTileSize)}
              />
              <Grid2X2 />
            </label>
            <ProfileManager
              profiles={profiles}
              remove={(key) => syncProfiles(key)}
              loading={loading}
              importCards={() => pick("cards")}
            />
            <button disabled={loading} onClick={() => pick("folder")}>
              <FolderOpen />
              打开文件夹
            </button>
            <button
              disabled={loading}
              className="primary"
              onClick={() => pick("photo")}
            >
              <Plus />
              打开 RAW
            </button>
          </header>
          <main className="library">
            <div className="filters">
              <h1>照片图库</h1>
              {[
                "",
                ...Array.from(new Set(photos.map((p) => p.mm))).sort(
                  (a, b) => parseFloat(a) - parseFloat(b),
                ),
              ].map((mm) => (
                <button
                  key={mm}
                  onClick={() => filterBy(mm)}
                  className={filter === mm ? "selected" : ""}
                >
                  {mm || "全部"}
                </button>
              ))}
              <div className="grow" />
              <span className="dim">
                {loading && <LoaderCircle className="spin" />}
                {loading && progress.total
                  ? `正在读取 ${progress.done} / ${progress.total}`
                  : `${filtered.length} 张 RAW`}
              </span>
            </div>
            <div
              className="gallery"
              ref={gallery}
              style={{
                gap: tileGap,
                gridTemplateColumns: `repeat(${columns}, minmax(0, 1fr))`,
              }}
            >
              {filtered.map((p) => (
                <button
                  className="tile"
                  key={p.path}
                  aria-label={p.name}
                  title={`${p.name} · ${p.mm} · ƒ/${p.ap} · ${p.w} × ${p.h}`}
                  onClick={() => enter(p)}
                >
                  <Thumb p={p} onError={msg} profile={profiles[p.key]} />
                  {matchKey(profiles, p.key) && (
                    <span title="已匹配校准档">
                      <SwatchBook />
                    </span>
                  )}
                </button>
              ))}
            </div>
            {!photos.length && !loading && (
              <div className="empty">
                <ImagePlus size={42} />
                <h2>打开 DNG 或 CR3 照片</h2>
                <p>选择一个文件夹，或导入不同镜头拍摄的色卡。</p>
                <button onClick={() => pick("folder")}>
                  <FolderOpen />
                  选择文件夹
                </button>
              </div>
            )}
          </main>
        </>
      )}
      {toast && (
        <div className="toast" role="status">
          {toast}
          <button onClick={() => msg("")}>
            <X />
          </button>
        </div>
      )}
    </>
  );
}
createRoot(document.getElementById("root")!).render(<App />);
