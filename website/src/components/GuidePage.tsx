import { useEffect } from 'react';
import { ArrowDown, BrainCircuit, Cable, Radio, Terminal } from 'lucide-react';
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
  const zh = lang === 'zh';
  const entries = [
    { id: 'streaming-guide', Icon: Radio, title: t.nav.streamingGuide, detail: zh ? '将直播混音送到 OBS' : 'Send your mix to OBS' },
    { id: 'signal-flow', Icon: Cable, title: t.nav.signalFlow, detail: zh ? '查看耳返与直播的声音去向' : 'Trace your monitoring paths' },
    { id: 'ai-tuning', Icon: BrainCircuit, title: t.nav.aiTuning, detail: zh ? '试音、分析与应用建议' : 'Measure and tune your voice' },
    { id: 'build', Icon: Terminal, title: zh ? '源码编译' : 'Build from source', detail: 'macOS / Windows' },
  ];
  return (
    <>
      <section className="guide-intro wrap">
        <h1>VoxRack <span>{zh ? '使用指南' : 'User Guide'}</span></h1>
        <nav aria-label={zh ? '指南目录' : 'Contents'}>
          {entries.map(({id, Icon, title, detail}) => (
            <a href={'#' + id} key={id}><Icon/><strong>{title}</strong><span>{detail}</span><ArrowDown size={16}/></a>
          ))}
        </nav>
      </section>
      <StreamingGuide visitorOs={visitorOs} />
      <SignalFlowSection />
      <AiAgentSection />
      <BuildGuide visitorOs={visitorOs} />
    </>
  );
}
