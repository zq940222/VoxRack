import React, { useEffect, useState } from 'react';
import { AiAgentSection } from './components/AiAgentSection';
import { BentoFeatures } from './components/BentoFeatures';
import { DownloadSection } from './components/DownloadSection';
import { FaqSection } from './components/FaqSection';
import { Footer } from './components/Footer';
import { HeroSection } from './components/HeroSection';
import { Navbar } from './components/Navbar';
import { SignalFlowSection } from './components/SignalFlowSection';
import { StreamingGuide } from './components/StreamingGuide';
import { I18nProvider } from './i18n/I18nContext';
import {
  detectVisitorOs,
  fetchLatestReleaseDownloads,
  getDefaultDownloads,
  type ReleaseDownloads,
  type VisitorOs,
} from './utils/platform';

function VoxRackLandingPage(): React.JSX.Element {
  const [visitorOs] = useState<VisitorOs>(() => detectVisitorOs());
  const [downloads, setDownloads] = useState<ReleaseDownloads>(() => getDefaultDownloads());

  useEffect(() => {
    let cancelled = false;

    fetchLatestReleaseDownloads()
      .then((resolved) => {
        if (!cancelled && resolved.isDirectAsset) {
          setDownloads(resolved);
        }
      })
      .catch(() => {
        // fetchLatestReleaseDownloads already falls back safely on all errors
      });

    return () => {
      cancelled = true;
    };
  }, []);

  return (
    <div className="min-h-screen bg-studio-grid text-slate-100 flex flex-col">
      <Navbar downloads={downloads} />
      <main className="flex-1">
        <HeroSection visitorOs={visitorOs} downloads={downloads} />
        <BentoFeatures />
        <AiAgentSection />
        <SignalFlowSection />
        <StreamingGuide visitorOs={visitorOs} />
        <DownloadSection visitorOs={visitorOs} downloads={downloads} />
        <FaqSection />
      </main>
      <Footer downloads={downloads} />
    </div>
  );
}

export function App(): React.JSX.Element {
  return (
    <I18nProvider>
      <VoxRackLandingPage />
    </I18nProvider>
  );
}

export default App;
