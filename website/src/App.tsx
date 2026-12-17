import { lazy, Suspense, useEffect, useState } from 'react';
import { AiIntro } from './components/AiIntro';
import { BentoFeatures } from './components/BentoFeatures';
import { DownloadSection } from './components/DownloadSection';
import { FaqSection } from './components/FaqSection';
import { FeedbackSection } from './components/FeedbackSection';
import { Footer } from './components/Footer';
import { HeroSection } from './components/HeroSection';
import { ListeningRoom } from './components/ListeningRoom';
import { Navbar } from './components/Navbar';
import { I18nProvider } from './i18n/I18nContext';
import {
  detectVisitorOs,
  fetchLatestReleaseDownloads,
  getDefaultDownloads,
} from './utils/platform';
import { currentPage } from './utils/routes';

const GuidePage = lazy(() => import('./components/GuidePage'));

export function App() {
  const [visitorOs] = useState(() => detectVisitorOs());
  const [downloads, setDownloads] = useState(getDefaultDownloads);
  const { guide } = currentPage();

  useEffect(() => {
    let cancelled = false;
    fetchLatestReleaseDownloads().then((data) => {
      if (!cancelled && data.notesUrl !== getDefaultDownloads().notesUrl) setDownloads(data);
    });
    return () => {
      cancelled = true;
    };
  }, []);

  return (
    <I18nProvider>
      <div id="page-start" className={guide ? "guide-site" : "home-site"}>
        <Navbar downloads={downloads} />
        <main>
          {guide ? (
            <Suspense fallback={<p className="wrap py-10">VoxRack …</p>}>
              <GuidePage visitorOs={visitorOs} />
            </Suspense>
          ) : (
            <>
              <HeroSection visitorOs={visitorOs} downloads={downloads} />
              <ListeningRoom />
              <BentoFeatures />
              <AiIntro />
              <DownloadSection visitorOs={visitorOs} downloads={downloads} />
              <FaqSection />
              <FeedbackSection />
            </>
          )}
        </main>
        <Footer downloads={downloads} />
      </div>
    </I18nProvider>
  );
}

export default App;
