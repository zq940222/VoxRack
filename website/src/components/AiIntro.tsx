import { ArrowUpRight } from 'lucide-react';
import { useI18n } from '../i18n/I18nContext';
import { siteFile } from '../utils/routes';

export function AiIntro() {
  const { t, lang } = useI18n();
  const zh = lang === 'zh';
  const steps = zh
    ? [
        ['采集人声', '打开「AI 调音」，按平时的音量说话或唱歌。'],
        ['获取建议', '复制带声学数据的提示词，交给你选择的 AI。'],
        ['对比与撤回', '粘贴回复并应用。切换 A/B 盲听，保留喜欢的设置。'],
      ]
    : [
        ['Capture', 'Open AI Tuning and speak or sing at your usual level.'],
        ['Get suggestions', 'Copy the prompt with acoustic data into your preferred AI chat.'],
        ['Compare', 'Paste the reply, apply it, then A/B the mix. Keep it or undo.'],
      ];
  return (
    <section id="ai-tuning" className="wrap block-section grid lg:grid-cols-2 gap-10 items-center">
      <div>
        <p className="kicker">AI TUNING</p>
        <h2>{zh ? t.aiTuning.title.split(/(?<=，)/).map(phrase =>
          <span className="inline-block" key={phrase}>{phrase}</span>
        ) : t.aiTuning.title}</h2>
        <p className="text-sm leading-6 text-slate-400 mt-4">{t.aiTuning.subtitle}</p>
        <ol className="my-6 space-y-5">
          {steps.map(([title, text], i) => (
            <li className="flex gap-4 text-sm" key={i}>
              <span className="text-sky-300 font-mono">0{i + 1}</span>
              <div>
                <b>{title}</b>
                <p className="text-slate-300 mt-1">{text}</p>
              </div>
            </li>
          ))}
        </ol>
        <a
          href={siteFile(lang + '/guide/#ai-tuning')}
          className="inline-flex items-center gap-1 text-sky-300 text-sm"
        >
          {zh ? '查看 AI 调音、CLI 和 MCP 教程' : 'AI tuning, CLI and MCP guide'}{' '}
          <ArrowUpRight size={16} />
        </a>
      </div>
      <a href={siteFile('tuning.webp')} target="_blank" rel="noreferrer">
        <img
          loading="lazy"
          src={siteFile('tuning.webp')}
          alt={t.download.firstLaunch.aiScreenshotAlt}
          className="w-full rounded-xl shadow-2xl"
          width={722}
          height={628}
        />
      </a>
    </section>
  );
}
