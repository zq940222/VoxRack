import { currentPage, siteFile } from '../utils/routes';
import React, { createContext, useCallback, useContext, useEffect, useMemo, useState } from 'react';
import { translations, type Lang } from './translations';

export type { Lang } from './translations';

export interface I18nContextValue {
  lang: Lang;
  setLang: (l: Lang) => void;
  toggleLang: () => void;
  t: typeof translations.zh;
}

const STORAGE_KEY = 'voxrack-lang';

function readStoredLang(): Lang {
  if (typeof window === 'undefined') {
    return 'zh';
  }
  const { locale } = currentPage();
  if (locale) return locale;
  try {
    const stored = window.localStorage.getItem(STORAGE_KEY);
    if (stored === 'zh' || stored === 'en') {
      return stored;
    }
  } catch {
    // Ignore SecurityError / QuotaExceededError in sandboxed or private contexts
  }
  return /^en\b/i.test(navigator.language) ? 'en' : 'zh';
}

function writeStoredLang(nextLang: Lang): void {
  if (typeof window === 'undefined') {
    return;
  }
  try {
    window.localStorage.setItem(STORAGE_KEY, nextLang);
  } catch {
    // Ignore SecurityError / QuotaExceededError in sandboxed or private contexts
  }
}

const defaultContextValue: I18nContextValue = {
  lang: 'zh',
  setLang: () => {},
  toggleLang: () => {},
  t: translations.zh,
};

const I18nContext = createContext<I18nContextValue>(defaultContextValue);

export function I18nProvider({ children }: { children: React.ReactNode }): React.JSX.Element {
  const [lang, setLangState] = useState<Lang>(() => readStoredLang());

  const setLang = useCallback((nextLang: Lang) => {
    const page = currentPage();
    if (page.locale && page.locale !== nextLang) {
      window.location.assign(
        siteFile(nextLang + '/' + (page.guide ? 'guide/' : '') + window.location.hash)
      );
      writeStoredLang(nextLang);
      return;
    }
    setLangState(nextLang);
    writeStoredLang(nextLang);
  }, []);

  const toggleLang = useCallback(() => setLang(lang === 'zh' ? 'en' : 'zh'), [lang, setLang]);

  useEffect(() => {
    if (typeof document !== 'undefined') {
      if (!currentPage().guide) document.title = translations[lang].meta.title;
      document.documentElement.lang = lang === 'zh' ? 'zh-CN' : 'en';
    }
  }, [lang]);

  const value = useMemo<I18nContextValue>(
    () => ({
      lang,
      setLang,
      toggleLang,
      t: translations[lang],
    }),
    [lang, setLang, toggleLang]
  );

  return <I18nContext.Provider value={value}>{children}</I18nContext.Provider>;
}

export function useI18n(): {
  lang: Lang;
  setLang: (l: Lang) => void;
  toggleLang: () => void;
  t: typeof translations.zh;
} {
  return useContext(I18nContext);
}
