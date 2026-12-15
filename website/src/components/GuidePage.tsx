import { useEffect } from 'react';
import { useI18n } from '../i18n/I18nContext';
import type { VisitorOs } from '../utils/platform';
import { AiAgentSection } from './AiAgentSection';
import { BuildGuide } from './DownloadSection';
import { SignalFlowSection } from './SignalFlowSection';
import { StreamingGuide } from './StreamingGuide';

export default function GuidePage({ visitorOs }: { visitorOs: VisitorOs }) {
  const { lang, t } = useI18n();
  useEffect(() => {
    document.getElementById(window.location.hash.slice(1))?.scrollIntoView();
  }, []);
  return (
    <>
      <section className="wrap pt-14">
        <h1 className="text-4xl font-bold">
          {lang === 'zh' ? 'VoxRack 使用指南' : 'VoxRack guide'}
        </h1>
        <nav className="mt-6 mb-10 flex gap-5 text-sm flex-wrap text-sky-300">
          <a href="#streaming-guide">{t.nav.streamingGuide}</a>
          <a href="#signal-flow">{t.nav.signalFlow}</a>
          <a href="#ai-tuning">{t.nav.aiTuning} / CLI / MCP</a>
          <a href="#build">{t.download.source.title}</a>
        </nav>
      </section>
      <StreamingGuide visitorOs={visitorOs} />
      <SignalFlowSection />
      <AiAgentSection />
      <BuildGuide visitorOs={visitorOs} />
    </>
  );
}
