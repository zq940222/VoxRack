import { AudioLines, ChevronDown, Headphones, Layers, ListMusic, SlidersHorizontal, Split } from 'lucide-react';
import { useI18n } from '../i18n/I18nContext';

const icons = { engine: Headphones, dsp: SlidersHorizontal, hosting: Layers,
  dualBus: Split, ducking: ListMusic, recorder: AudioLines };

export function BentoFeatures() {
  const { t, lang } = useI18n();
  return (
    <section id="features" className="wrap block-section" aria-labelledby="feature-title">
      <p className="kicker">{t.nav.features}</p>
      <h2 id="feature-title">{t.features.title}</h2>
      <p className="section-lead">{t.features.subtitle}</p>
      <div className="features-grid">
        {t.features.cards.map(card => {
          const Icon = icons[card.id as keyof typeof icons];
          return (
            <article key={card.id} data-testid={'feature-card-' + card.id}>
              <Icon size={29} strokeWidth={1.65} aria-hidden="true"/>
              <h3>{card.title}</h3>
              <p>{card.description}</p>
              <details>
                <summary>{lang === 'zh' ? '技术细节' : 'Specifications'} <ChevronDown size={15}/></summary>
                <b>{card.subtitle}</b>
                <ul>{card.highlights.map(item => <li key={item}>{item}</li>)}</ul>
              </details>
            </article>
          );
        })}
      </div>
    </section>
  );
}
