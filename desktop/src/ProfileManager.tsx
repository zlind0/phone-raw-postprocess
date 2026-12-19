import { useRef, useState } from "react";
import { Aperture, ChevronRight, Trash2, X } from "lucide-react";
import { Profiles, lensKey, dimensions } from "./profiles";

export function ProfileManager({
  profiles,
  remove,
}: {
  profiles: Profiles;
  remove: (key: string) => Promise<void>;
}) {
  const dialog = useRef<HTMLDialogElement>(null);
  const confirm = useRef<HTMLDialogElement>(null);
  const [key, choose] = useState("");
  const [pending, wait] = useState(false);
  const [error, fail] = useState("");
  const count = new Set(Object.keys(profiles).map(lensKey)).size;
  async function erase() {
    wait(true);
    try {
      await remove(key);
      confirm.current?.close();
    } catch (e) {
      fail(String(e));
    } finally {
      wait(false);
    }
  }
  return (
    <>
      <button className="manage" onClick={() => dialog.current?.showModal()}>
        <Aperture />
        {count} 个镜头已校准
        <ChevronRight />
      </button>
      <dialog ref={dialog} aria-labelledby="manager-title">
        <div className="row">
          <h1 id="manager-title">镜头校准档</h1>
          <form method="dialog">
            <button aria-label="关闭">
              <X />
            </button>
          </form>
        </div>
        <p>
          {count
            ? "优先匹配相同分辨率，其次匹配同一镜头的其他分辨率。"
            : "还没有校准档。请从图库导入色卡。"}
        </p>
        {Object.entries(profiles)
          .sort(([, a], [, b]) => parseFloat(a.mm) - parseFloat(b.mm))
          .map(([id, p]) => (
            <div className="row profile" key={id}>
              <div>
                <strong>
                  {p.mm}　{lensKey(id).split("|")[0]}
                </strong>
                <small title={p.path}>
                  {p.path.split(/[\\/]/).pop()}　·　{dimensions(id).join(" × ")}
                </small>
                <small>
                  {p.version === 5 && (
                    <>
                      留出平均色差 ΔE00　{p.before.toFixed(2)} →{" "}
                      {p.after.toFixed(2)}
                    </>
                  )}
                </small>
                <small>
                  {p.version === 5
                    ? "灰阶增益与 3×3 色彩矩阵 · V5"
                    : "旧版校准已停用 · 请重新导入原色卡"}
                </small>
              </div>
              <button
                className="danger"
                aria-label={"删除 " + p.mm}
                onClick={() => {
                  choose(id);
                  fail("");
                  confirm.current?.showModal();
                }}
              >
                <Trash2 />
                删除
              </button>
            </div>
          ))}
      </dialog>
      <dialog
        ref={confirm}
        aria-labelledby="delete-title"
        onCancel={(e) => {
          if (pending) e.preventDefault();
        }}
      >
        <h1 id="delete-title">删除 {profiles[key]?.mm} 校准档？</h1>
        <p>
          {profiles[key]?.path.split(/[\\/]/).pop()}{" "}
          对应的校准数据将从本机移除。原始 DNG 和已导出的照片会保留。
        </p>
        {error && <p className="warn">{error}</p>}
        <div className="row">
          <form method="dialog">
            <button autoFocus disabled={pending}>
              取消
            </button>
          </form>
          <button className="danger" disabled={pending} onClick={erase}>
            确认删除
          </button>
        </div>
      </dialog>
    </>
  );
}
