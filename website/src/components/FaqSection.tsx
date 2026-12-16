import { Plus } from 'lucide-react';
import { useI18n } from '../i18n/I18nContext';
import { useId, useState } from 'react';

export function FaqSection() {
  const { t } = useI18n();
  const [open, setOpen] = useState<number | null>(0);
  const base = useId();
  return (
    <section id="faq" className="wrap block-section" aria-labelledby="faq-heading">
      <div>
        <h2 id="faq-heading">{t.faq.title}</h2>
        <p className="section-lead">{t.faq.subtitle}</p>
      </div>
      <div className="answers">
        {t.faq.items.map(({ question, answer }, i) => (
          <div key={i}>
            <h3><button aria-expanded={open === i} aria-controls={base + i}
              onClick={() => setOpen(open === i ? null : i)}>
              {question}<Plus size={21} aria-hidden="true"/>
            </button></h3>
            <p id={base + i} hidden={open !== i}>{answer}</p>
          </div>
        ))}
      </div>
    </section>
  );
}
