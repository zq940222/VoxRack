import { lazy, Suspense, useCallback, useEffect, useRef, useState } from 'react';
import { ChevronDown, FolderOpen, Pause, Play } from 'lucide-react';
import { useI18n } from '../i18n/I18nContext';
import { CONSOLE_PRESETS } from '../utils/eqMath';
import { siteFile } from '../utils/routes';
import { createPlayer, peaks, type PreviewSettings, type Profile } from '../utils/preview';
import waveforms from '../utils/waveforms.json';

const Console = lazy(() =>
  import('./InteractiveConsole').then((m) => ({ default: m.InteractiveConsole }))
);
const scenes = ['talk', 'pop', 'clean'] as const;
type Session = {
  context: AudioContext;
  abort: AbortController;
  player?: ReturnType<typeof createPlayer>;
};

export function ListeningRoom() {
  const { lang, t } = useI18n();
  const zh = lang === 'zh';
  const [clip, setClip] = useState<number | File>(0);
  const [bars, setBars] = useState<number[]>(waveforms[0]);
  const [profile, setProfile] = useState<Profile>('talk');
  const [settings, setSettings] = useState<PreviewSettings>(CONSOLE_PRESETS.talk);
  const [dry, setDry] = useState(false);
  const [status, setStatus] = useState<'idle' | 'loading' | 'playing' | 'error'>('idle');
  const [expanded, setExpanded] = useState(false);
  const [rackVersion, setRackVersion] = useState(0);
  const [opened, setOpened] = useState(false);
  const session = useRef<Session | null>(null);
  const waveform = useRef<HTMLDivElement>(null);
  const isPlaying = status === 'playing';
  const playing = isPlaying && !dry;
  const onChange = useCallback((id: Profile, next: PreviewSettings) => {
    setProfile(id);
    setSettings(next);
  }, []);

  const close = useCallback(() => {
    session.current?.abort.abort();
    void session.current?.context.close();
    session.current = null;
  }, []);
  useEffect(() => close, [close]);
  useEffect(() => {
    session.current?.player?.update(profile, settings, dry);
  }, [profile, settings, dry, status]);

  useEffect(() => {
    if (!isPlaying) return;
    const wave = waveform.current;
    if (!wave) return;
    let tick: number | undefined;
    const update = () => {
      const value = session.current?.player?.position() ?? 0;
      waveform.current?.style.setProperty('--progress', `${value * 100}%`);
    };
    if (!window.IntersectionObserver) return;
    const observer = new IntersectionObserver(([entry]) => {
      clearInterval(tick);
      if (entry.isIntersecting) tick = window.setInterval(update, 65);
    });
    observer.observe(wave);
    return () => {
      observer.disconnect();
      clearInterval(tick);
    };
  }, [isPlaying]);

  function choose(value: number | File) {
    close();
    setStatus('idle');
    setClip(value);
    setBars(typeof value === 'number' ? waveforms[value] : []);
    waveform.current?.style.setProperty('--progress', '0%');
  }

  async function toggle() {
    let active = session.current;
    try {
      if (isPlaying && active) {
        await active.context.suspend();
        if (session.current === active) setStatus('idle');
        return;
      }
      setStatus('loading');
      if (!active) {
        active = { context: new AudioContext(), abort: new AbortController() };
        session.current = active;
      }
      const { context, abort } = active;
      await context.resume();
      if (!active.player) {
        let bytes: ArrayBuffer;
        if (typeof clip === 'number') {
          const response = await fetch(siteFile(`audio/voice-${clip + 1}.mp3`), {
            signal: abort.signal,
          });
          if (!response.ok) throw new Error('Clip unavailable');
          bytes = await response.arrayBuffer();
        } else {
          if (clip.size > 10 * 1024 ** 2) throw new Error('File too large');
          bytes = await clip.arrayBuffer();
        }
        const decoded = await context.decodeAudioData(bytes);
        if (abort.signal.aborted) return;
        if (!decoded.length || decoded.duration > 30 || decoded.numberOfChannels > 2)
          throw new Error('Unsupported clip');
        setBars(peaks(decoded));
        active.player = createPlayer(context, decoded);
        active.player.start();
      }
      if (session.current === active) setStatus('playing');
    } catch {
      if (session.current === active) {
        close();
        setStatus('error');
      }
    }
  }

  const playLabel = isPlaying ? (zh ? '暂停' : 'Pause') : zh ? '播放' : 'Play';
  const descriptions = zh
    ? ['直播聊天 · 突出说话的清晰度', '流行翻唱 · 加入混响和短延迟', '清唱录制 · 保留自然空间感']
    : [
        'Streaming · Bring speech forward',
        'Covers · Add reverb and echo',
        'Recording · A natural room sound',
      ];
  return (
    <section className="wrap block-section" id="listen">
      <p className="kicker">{zh ? '在线试听' : 'Listening room'}</p>
      <h2>{zh ? '同一句人声，两种听感。' : 'One voice. Two takes.'}</h2>
      <p className="section-lead">
        {zh ? '播放样本，随时切换原声与调音后的人声。也可以选用自己的录音。'
          : 'Play a sample or load a recording, then switch between the original and processed voice.'}
      </p>
      <div className="player studio-panel mt-9">
        <div className="flex flex-wrap items-center justify-between gap-4">
          <h3 className="text-lg font-semibold">{zh ? '人声对比' : 'Vocal comparison'}</h3>
          <div className="flex gap-3 flex-wrap items-center text-sm min-w-0">
            <select
              aria-label={zh ? '试听音频' : 'Audio clip'}
              className="clip"
              value={typeof clip === 'number' ? clip : 'file'}
              onChange={(e) => choose(Number(e.target.value))}
            >
              {waveforms.map((_, i) => (
                <option key={i} value={i}>
                  {zh ? '人声样本' : 'Voice'} 0{i + 1}
                </option>
              ))}
              {typeof clip !== 'number' && (
                <option value="file" disabled>
                  {clip.name}
                </option>
              )}
            </select>
            <label className="alternate cursor-pointer relative">
              <FolderOpen size={16} /> {zh ? '选择本地音频' : 'Local audio'}
              <input
                type="file"
                className="sr-only"
                accept="audio/*"
                onChange={(e) => {
                  const file = e.target.files?.[0];
                  if (file) choose(file);
                  e.target.value = '';
                }}
              />
            </label>
          </div>
        </div>
        <div className="transport">
          <button
            type="button"
            className="play"
            aria-label={playLabel}
            disabled={status === 'loading'}
            onClick={toggle}
          >
            {isPlaying ? <Pause fill="currentColor" /> : <Play fill="currentColor" />}
          </button>
          <div className="wave" ref={waveform} aria-hidden="true">
            {bars.map((value, i) => (
              <i key={i} style={{ height: `${Math.max(5, value * 100)}%` }} />
            ))}
          </div>
          <div className="compare">
            <button aria-pressed={dry} onClick={() => setDry(true)}>
              A · {zh ? '原声' : 'Original'}
            </button>
            <button aria-pressed={!dry} onClick={() => setDry(false)}>
              B · {zh ? '调音后' : 'Processed'}
            </button>
          </div>
        </div>
        {status === 'error' && (
          <p role="alert">
            {zh
              ? '无法播放。请重试或选择 30 秒、10 MB 以内的单声道或立体声音频。'
              : 'Cannot play audio. Retry or choose a mono or stereo clip under 30 seconds and 10 MB.'}
          </p>
        )}
        <p className="text-xs leading-5 text-slate-400" aria-live="polite">
          {status === 'loading'
            ? zh
              ? '载入中…'
              : 'Loading…'
            : zh
              ? '浏览器模拟均衡、压缩、混响与延迟，预设按平均能量匹配音量。文件仅在本机处理，限 30 秒、10 MB。'
              : 'Browser preview of EQ, compression, reverb and echo. Presets use RMS matching. Files stay local (30 s, 10 MB).'}
        </p>
      </div>
      <div className="scenes">
        {scenes.map((id, i) => (
          <button
            key={id}
            aria-pressed={profile === id && !dry}
            onClick={() => {
              setRackVersion((version) => version + 1);
              onChange(id, CONSOLE_PRESETS[id]);
              setDry(false);
            }}
          >
            <span>0{i + 1}</span>
            {descriptions[i]}
          </button>
        ))}
      </div>
      <button
        className="rack-toggle"
        id="console"
        aria-expanded={expanded}
        onClick={() => {
          setOpened(true);
          setExpanded(!expanded);
        }}
      >
        {t.hero.exploreConsole} <ChevronDown size={18} className={expanded ? 'rotate-180' : ''} />
      </button>
      {opened && (
        <div hidden={!expanded}>
          <Suspense fallback={<p>VoxRack …</p>}>
            <div className="sticky top-16 z-20 bg-canvas py-3 flex gap-3 items-center text-xs">
              <button
                className="action"
                disabled={status === 'loading'}
                onClick={() => {
                  if (!playing) setDry(false);
                  if (!isPlaying || playing) void toggle();
                }}
              >
                {playing ? playLabel : zh ? '试听调音' : 'Play processed'}
              </button>
              <span>
                {zh
                  ? '试听联动 EQ、压缩、混响与延迟。其他控件和电平表用于演示。'
                  : 'Listen to EQ, compression, reverb and delay. Other controls and meters are illustrative.'}
              </span>
            </div>
            <Console key={rackVersion} preset={profile} onChange={onChange} />
          </Suspense>
        </div>
      )}
    </section>
  );
}
