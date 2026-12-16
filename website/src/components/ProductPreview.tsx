import { useRef, useState } from 'react';
import { ArrowUpRight, ChevronLeft, ChevronRight, Maximize2, X } from 'lucide-react';
import { useI18n } from '../i18n/I18nContext';
import { siteFile } from '../utils/routes';

const screens = [
  ['mixer', '人声机架', 'Vocal rack', '调整人声音色，拖动波形定位伴奏，分别控制监听和直播音量。', 'Shape your vocals, scrub the backing track and set separate levels for headphones and stream.'],
  ['pro', '专业调音', 'Processing', '调整效果顺序，对比两套参数，观察均衡器如何响应人声。', 'Reorder effects, compare two settings and watch the dynamic EQ respond to your voice.'],
  ['console', '混音台', 'Mixer', '把人声、伴奏和其他输入分配给不同的输出。', 'Route vocals, backing tracks and other inputs to separate outputs.'],
  ['stage', '演唱工作台', 'Stage', '按歌单排练，跟随滚动歌词，循环练习一个乐句。', 'Rehearse a set, follow synced lyrics and loop a tricky phrase.'],
  ['singing', '智能演唱', 'Pitch', '对照目标音符查看音高轨迹，找到适合自己的调。', 'Compare your live pitch with target notes and find a key that fits.'],
  ['studio', '录音工作室', 'Studio', '分轨回听表演，用录下的干声重新调音，再导出成品。', 'Review individual tracks, remix the dry vocal and export the result.'],
  ['live', '现场控制', 'Live control', '使用 MIDI 或手机切换歌曲、调整推子和触发音效。', 'Use MIDI or your phone to change songs, ride faders and trigger effects.'],
];

export function ProductPreview() {
  const { lang } = useI18n();
  const zh = lang === 'zh';
  const [index, setIndex] = useState(0);
  const dialog = useRef<HTMLDialogElement>(null);
  const [magnified, setMagnified] = useState(false);
  const tabs = useRef<HTMLDivElement>(null);
  const frame = useRef<HTMLButtonElement>(null);
  const screen = screens[index];
  const title = screen[zh ? 1 : 2];
  const file = siteFile(screen[0] + '.webp');
  const description = screen[zh ? 3 : 4];
  const zoom = zh ? '放大查看' : 'Enlarge preview';
  const select = (i: number, focus = false) => {
    const next = (i + screens.length) % screens.length;
    setIndex(next);
    setMagnified(false);
    if (focus) tabs.current?.querySelectorAll('button')[next]?.focus({ preventScroll: true });
    if (!dialog.current?.open && frame.current && frame.current.getBoundingClientRect().bottom < 180) {
      frame.current.scrollIntoView?.({ block: 'center' });
    }
  };

  return (
    <div className="product-preview" id="overview">
      <div id="preview-panel" role="tabpanel" aria-labelledby={'view-' + screen[0]}>
        <button ref={frame} className="app-frame" aria-label={zoom + ' · ' + title} onClick={() => dialog.current?.showModal()}>
          <span className="window-bar" aria-hidden="true">
            <i/><i/><i/><strong>VoxRack</strong><Maximize2 size={14}/>
          </span>
          <img key={file} width="1360" height="820" fetchPriority="high" src={file}
            srcSet={index === 0 ? siteFile('mixer-small.webp') + ' 816w, ' + file + ' 1360w' : undefined}
            sizes="(max-width: 1000px) 94vw, 1020px" alt={'VoxRack · ' + title} />
        </button>
      </div>
      <div className="view-options" role="tablist" aria-label={zh ? '工作区预览' : 'Workspace previews'} ref={tabs}>
        {screens.map(([id, cn, en], i) => (
          <button key={id} id={'view-' + id} role="tab" aria-selected={index === i}
            aria-controls="preview-panel" tabIndex={index === i ? 0 : -1} onClick={() => select(i)}
            onKeyDown={(e) => {
              const keys: Record<string, number> = { ArrowLeft: i - 1, ArrowRight: i + 1, Home: 0, End: screens.length - 1 };
              if (Object.hasOwn(keys, e.key)) { e.preventDefault(); select(keys[e.key], true); }
            }}>{zh ? cn : en}</button>
        ))}
      </div>
      <p aria-live="polite">{description}</p>
      <dialog className="image-viewer" ref={dialog} aria-label={zoom} onClose={() => setMagnified(false)}
        onClick={(e) => { if (e.target === e.currentTarget) dialog.current?.close(); }}
        onKeyDown={(e) => {
          if (e.key === 'ArrowLeft') select(index - 1);
          if (e.key === 'ArrowRight') select(index + 1);
        }}>
        <div className="viewer-bar">
          <button aria-label={zh ? '上一页' : 'Previous'} onClick={() => select(index - 1)}><ChevronLeft/></button>
          <span aria-live="polite">{title} · {index + 1} / {screens.length}</span>
          <button aria-label={zh ? '下一页' : 'Next'} onClick={() => select(index + 1)}><ChevronRight/></button>
          <a href={file} target="_blank" rel="noreferrer">{zh ? '原图' : 'Full size'}<ArrowUpRight size={16}/></a>
          <button aria-label={zh ? '关闭' : 'Close'} onClick={() => dialog.current?.close()}><X/></button>
        </div>
        <div className="viewer-scroll">
          <button className="viewer-image" aria-pressed={magnified}
            aria-label={zh ? '切换原始尺寸' : 'Toggle actual size'}
            onClick={(e) => {
              const button = e.currentTarget;
              const box = button.getBoundingClientRect();
              const x = e.detail ? (e.clientX - box.left) / box.width : .5;
              const y = e.detail ? (e.clientY - box.top) / box.height : .5;
              setMagnified(!magnified);
              if (!magnified) requestAnimationFrame(() => {
                const pane = button.parentElement;
                if (!pane) return;
                pane.scrollLeft = x * pane.scrollWidth - pane.clientWidth / 2;
                pane.scrollTop = y * pane.scrollHeight - pane.clientHeight / 2;
              });
            }}>
            <img width="1360" height="820" src={file} loading="lazy" alt={title} />
          </button>
        </div>
      </dialog>
    </div>
  );
}
