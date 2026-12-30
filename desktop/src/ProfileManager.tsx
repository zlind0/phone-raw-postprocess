import { useRef, useState } from "react";
import { Aperture, SwatchBook, Trash2, X } from "lucide-react";
import { Profiles, lensKey, dimensions } from "./profiles";

export function ProfileManager({
  profiles,
  remove,
  importCards,
  loading,
}: {
  profiles: Profiles;
  importCards: () => void;
  loading: boolean;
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
      <button onClick={() => dialog.current?.showModal()}>
        <Aperture />
        镜头校准管理
      </button>
      <dialog ref={dialog} aria-labelledby="manager-title">
        <div className="row">
          <h1 id="manager-title">镜头校准管理</h1>
          <form method="dialog">
            <button aria-label="关闭">
              <X />
            </button>
          </form>
        </div>
        <div className="row calibration-summary">
          <strong>{count} 个镜头已校准</strong>
          <button
            className="primary"
            disabled={loading}
            onClick={() => {
              dialog.current?.close();
              importCards();
            }}
          >
            <SwatchBook />
            导入色卡
          </button>
        </div>
        <p>
          支持多选 DNG 和 CR3 色卡照片。
          {count
            ? "同一机型和镜头共用一份校准，重新保存会替换旧档。"
            : "导入色卡后，可在这里查看和删除校准档。"}
        </p>
        {Object.entries(profiles)
          .sort(([, a], [, b]) => parseFloat(a.mm) - parseFloat(b.mm))
          .map(([id, p]) => (
            <div className="row profile" key={id}>
              <div>
                <strong>
                  {id.split("|")[1] || "未知镜头"}
                </strong>
                <small>{id.split("|")[0]}　·　色卡拍摄于 {p.mm}</small>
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
        <h1 id="delete-title">删除 {key.split("|")[1] || profiles[key]?.mm} 校准档？</h1>
        <p>
          {profiles[key]?.path.split(/[\\/]/).pop()}{" "}
          对应的校准数据将从本机移除。原始 RAW 和已导出的照片会保留。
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
