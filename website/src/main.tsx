import { StrictMode } from 'react';
import { createRoot } from 'react-dom/client';
import './index.css';
import App from './App';

// Preserve links shared before the technical sections moved into the guide.
if (
  ['#streaming-guide', '#signal-flow', '#build'].includes(location.hash) &&
  !location.pathname.endsWith('/guide/')
) {
  const locale = location.pathname.match(/\/(zh|en)\/$/)?.[1];
  const prefix = locale ? '' : /^en/i.test(navigator.language) ? 'en/' : 'zh/';
  location.replace(prefix + 'guide/' + location.hash);
}

createRoot(document.getElementById('root')!).render(
  <StrictMode>
    <App />
  </StrictMode>
);
