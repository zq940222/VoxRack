import React, { useId, useState } from 'react';
import { ChevronDown } from 'lucide-react';
import { useI18n } from '../i18n/I18nContext';

export function FaqSection(): React.JSX.Element {
  const { t } = useI18n();
  const [openIndices, setOpenIndices] = useState<Set<number>>(() => new Set([0]));
  const baseId = useId();

  const toggleItem = (index: number) => {
    setOpenIndices((prev) => {
      const next = new Set(prev);
      if (next.has(index)) {
        next.delete(index);
      } else {
        next.add(index);
      }
      return next;
    });
  };

  return (
    <section
      id="faq"
      aria-labelledby="faq-heading"
      className="relative py-16 sm:py-24 scroll-mt-20 border-t border-white/[0.06]"
    >
      <div className="mx-auto max-w-4xl px-4 sm:px-6 lg:px-8">
        <div className="text-center">
          <p className="studio-readout text-[11px] sm:text-xs font-semibold uppercase tracking-[0.18em] text-sky-400/90">
            {t.faq.eyebrow}
          </p>
          <h2
            id="faq-heading"
            className="mt-2.5 text-2xl sm:text-4xl font-bold tracking-tight text-slate-50"
          >
            {t.faq.title}
          </h2>
          <p className="mx-auto mt-3 max-w-2xl text-sm sm:text-base leading-relaxed text-slate-400">
            {t.faq.subtitle}
          </p>
        </div>

        <div className="mt-10 space-y-3">
          {t.faq.items.map((item, idx) => {
            const isOpen = openIndices.has(idx);
            const panelId = `${baseId}-panel-${idx}`;
            const buttonId = `${baseId}-btn-${idx}`;
            const num = String(idx + 1).padStart(2, '0');

            return (
              <div
                key={item.question}
                className={`studio-panel overflow-hidden rounded-xl transition-colors ${
                  isOpen ? 'border-sky-400/35' : 'hover:border-white/15'
                }`}
              >
                <button
                  id={buttonId}
                  type="button"
                  aria-expanded={isOpen}
                  aria-controls={panelId}
                  onClick={() => toggleItem(idx)}
                  className="flex w-full items-center justify-between gap-4 px-5 py-4 text-left cursor-pointer focus:outline-none focus-visible:ring-2 focus-visible:ring-sky-400"
                >
                  <span className="flex items-center gap-3 min-w-0">
                    <span
                      className={`studio-readout shrink-0 rounded border px-1.5 py-0.5 text-[10px] font-bold ${
                        isOpen
                          ? 'border-sky-400/40 bg-sky-500/15 text-sky-300'
                          : 'border-white/10 bg-[#0b0e16] text-slate-400'
                      }`}
                    >
                      Q{num}
                    </span>
                    <span className="text-sm sm:text-base font-semibold text-slate-100">
                      {item.question}
                    </span>
                  </span>

                  <ChevronDown
                    className={`h-4 w-4 shrink-0 text-slate-400 transition-transform duration-200 ${
                      isOpen ? 'rotate-180 text-sky-300' : ''
                    }`}
                    aria-hidden="true"
                  />
                </button>

                {isOpen && (
                  <div
                    id={panelId}
                    role="region"
                    aria-labelledby={buttonId}
                    className="border-t border-white/[0.06] bg-[#080b12]/70 px-5 py-4 pl-14 text-xs sm:text-sm leading-relaxed text-slate-300"
                  >
                    {item.answer}
                  </div>
                )}
              </div>
            );
          })}
        </div>
      </div>
    </section>
  );
}
