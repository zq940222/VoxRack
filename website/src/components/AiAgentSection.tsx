import React, { useId, useState } from 'react';
import {
  Bot,
  Check,
  Copy,
  Lock,
  MessageSquareText,
  ShieldCheck,
  Sparkles,
  Terminal,
  Wrench,
} from 'lucide-react';
import { useI18n } from '../i18n/I18nContext';
import { getCopyStatusLabel, useCopyFeedback, type CopyStatus } from '../utils/clipboard';

type AiWorkflowTab = 'agent' | 'doubao' | 'mcp';

function CopyCommandButton({
  status,
  label,
  onClick,
  testId,
}: {
  status: CopyStatus;
  label: string;
  onClick: () => void;
  testId: string;
}): React.JSX.Element {
  return (
    <button
      type="button"
      data-testid={testId}
      onClick={onClick}
      aria-live="polite"
      className={`inline-flex shrink-0 items-center gap-1.5 rounded-md border px-2.5 py-1 text-[11px] font-medium transition-colors cursor-pointer ${
        status === 'copied'
          ? 'border-emerald-400/50 bg-emerald-500/15 text-emerald-300'
          : status === 'unavailable'
            ? 'border-amber-400/45 bg-amber-500/15 text-amber-200'
            : 'border-white/10 bg-[#141824] text-slate-300 hover:border-white/25 hover:text-white'
      }`}
    >
      {status === 'copied' ? (
        <Check className="h-3.5 w-3.5" aria-hidden="true" />
      ) : (
        <Copy className="h-3.5 w-3.5" aria-hidden="true" />
      )}
      <span>{label}</span>
    </button>
  );
}

export function AiAgentSection(): React.JSX.Element {
  const { lang, t } = useI18n();
  const [activeTab, setActiveTab] = useState<AiWorkflowTab>('doubao');
  const panelId = useId();

  const skillCopy = useCopyFeedback();
  const workflowCopy = useCopyFeedback();
  const patchCopy = useCopyFeedback();
  const mcpCopy = useCopyFeedback();

  const pillarIcons = [Sparkles, Lock, ShieldCheck] as const;
  const pillarAccents = [
    {
      border: 'border-sky-400/30',
      iconBox: 'border-sky-400/30 bg-sky-500/10 text-sky-300',
      valueText: 'text-sky-300',
    },
    {
      border: 'border-emerald-400/30',
      iconBox: 'border-emerald-400/30 bg-emerald-500/10 text-emerald-300',
      valueText: 'text-emerald-300',
    },
    {
      border: 'border-violet-400/30',
      iconBox: 'border-violet-400/30 bg-violet-500/10 text-violet-300',
      valueText: 'text-violet-300',
    },
  ] as const;

  const tabConfigs: ReadonlyArray<{
    id: AiWorkflowTab;
    label: string;
    activeClass: string;
    Icon: React.ComponentType<{ className?: string }>;
  }> = [
    {
      id: 'doubao',
      label: t.aiTuning.tabs.doubao.tabLabel,
      activeClass:
        'border-emerald-300/55 bg-emerald-400 text-[#06090f] shadow-[0_0_18px_rgba(16,185,129,0.45)]',
      Icon: MessageSquareText,
    },
    {
      id: 'agent',
      label: t.aiTuning.tabs.agent.tabLabel,
      activeClass:
        'border-sky-300/55 bg-sky-400 text-[#06090f] shadow-[0_0_18px_rgba(56,189,248,0.45)]',
      Icon: Terminal,
    },
    {
      id: 'mcp',
      label: t.aiTuning.tabs.mcp.tabLabel,
      activeClass:
        'border-violet-300/55 bg-violet-400 text-[#06090f] shadow-[0_0_18px_rgba(167,139,250,0.45)]',
      Icon: Bot,
    },
  ];

  return (
    <section
      id="ai-tuning"
      aria-labelledby="ai-tuning-heading"
      className="relative py-12 sm:py-16 scroll-mt-20 border-t border-white/[0.06]"
    >
      <div className="mx-auto max-w-7xl px-4 sm:px-6 lg:px-8">
        {/* Header + Zero-Subscription BYOA Highlight Pill */}
        <div className="max-w-4xl">
          <div className="flex flex-wrap items-center gap-2.5">
            <span className="studio-readout inline-flex items-center gap-2 rounded-full border border-sky-400/40 bg-gradient-to-r from-sky-500/15 via-violet-500/15 to-emerald-500/15 px-3.5 py-1 text-xs font-bold text-sky-200 shadow-[0_0_24px_-6px_rgba(56,189,248,0.45)]">
              <span className="h-2 w-2 rounded-full led-cyan" aria-hidden="true" />
              {lang === 'zh' ? '本地人声分析' : 'Local voice analysis'}
            </span>
            <span className="studio-readout text-[11px] font-semibold uppercase tracking-[0.16em] text-violet-300/90">
              VoxRack · AI
            </span>
          </div>

          <h2
            id="ai-tuning-heading"
            className="mt-3.5 text-2xl sm:text-4xl font-bold tracking-tight text-slate-50"
          >
            {t.aiTuning.title}
          </h2>
          <p className="mt-3 text-sm sm:text-base leading-relaxed text-slate-400">
            {t.aiTuning.subtitle}
          </p>
        </div>

        {/* 3 BYOA Hardware Telemetry Pillars */}
        <div className="mt-8 grid grid-cols-1 md:grid-cols-3 gap-4">
          {t.aiTuning.pillars.map((pillar, index) => {
            const Icon = pillarIcons[index];
            const accent = pillarAccents[index];
            return (
              <div
                key={pillar.label}
                className={`rounded-2xl border bg-[#0d111a]/90 p-4 sm:p-5 shadow-[inset_0_1px_0_rgba(255,255,255,0.08)] ${accent.border}`}
              >
                <div className="flex items-center justify-between gap-3">
                  <span className={`studio-readout text-xl sm:text-2xl font-bold ${accent.valueText}`}>
                    {pillar.value}
                  </span>
                  <span
                    className={`flex h-9 w-9 shrink-0 items-center justify-center rounded-xl border ${accent.iconBox}`}
                  >
                    <Icon className="h-4 w-4" aria-hidden="true" />
                  </span>
                </div>
                <p className="mt-2 text-sm font-bold text-slate-100">{pillar.label}</p>
                <p className="mt-1 text-xs leading-relaxed text-slate-400">{pillar.detail}</p>
              </div>
            );
          })}
        </div>

        {/* 3-Workflow Segmented Hardware Tab Bar */}
        <div className="mt-9 flex flex-col gap-5">
          <div
            role="tablist"
            aria-label={t.aiTuning.tabListAria}
            className="inline-flex flex-wrap self-start items-center gap-1.5 rounded-xl border border-white/10 bg-[#07090e] p-1.5 shadow-[inset_0_2px_6px_rgba(0,0,0,0.85)]"
          >
            {tabConfigs.map(({ id, label, activeClass, Icon }) => {
              const isSelected = activeTab === id;
              return (
                <button
                  key={id}
                  type="button"
                  role="tab"
                  aria-selected={isSelected}
                  aria-controls={panelId}
                  data-testid={`ai-tab-${id}`}
                  onClick={() => setActiveTab(id)}
                  className={`inline-flex items-center gap-2 rounded-lg px-3.5 sm:px-4 py-2 text-xs font-semibold transition-all cursor-pointer ${
                    isSelected
                      ? `border ${activeClass}`
                      : 'border border-transparent text-slate-300 hover:bg-white/[0.05] hover:text-white'
                  }`}
                >
                  <Icon className="h-3.5 w-3.5 shrink-0" aria-hidden="true" />
                  <span>{label}</span>
                </button>
              );
            })}
          </div>

          {/* Active Tab Panel */}
          <div
            id={panelId}
            role="tabpanel"
            aria-label={t.aiTuning.tabs[activeTab].tabLabel}
            className="studio-panel relative overflow-hidden rounded-2xl p-5 sm:p-7"
          >
            <div
              aria-hidden="true"
              className={`absolute inset-x-0 top-0 h-[3px] ${
                activeTab === 'agent'
                  ? 'bg-sky-400 shadow-[0_0_12px_rgba(56,189,248,0.85)]'
                  : activeTab === 'doubao'
                    ? 'bg-emerald-400 shadow-[0_0_12px_rgba(16,185,129,0.85)]'
                    : 'bg-violet-400 shadow-[0_0_12px_rgba(167,139,250,0.85)]'
              }`}
            />

            {activeTab !== 'doubao' && (
              <aside className="mb-5 space-y-2 text-sm text-slate-300">
                <p>{lang === 'zh'
                  ? '先打开 VoxRack。若系统找不到 voxrack-cli，请在命令中使用以下路径，或在 MCP 配置中填写实际的完整路径。'
                  : 'Open VoxRack first. If voxrack-cli is not on PATH, use these paths in commands, or enter the full executable path in your MCP settings.'}</p>
                <code className="block text-xs">macOS · /Applications/VoxRack.app/Contents/MacOS/voxrack-cli</code>
                <code className="block text-xs">Windows · {lang === 'zh' ? '在解压目录中运行' : 'Run in the extracted folder'} .\voxrack-cli.exe</code>
              </aside>
            )}
            {activeTab === 'agent' && (
              <div>
                <div className="max-w-3xl">
                  <span className="studio-readout inline-flex items-center gap-1.5 rounded-md border border-sky-400/30 bg-sky-500/10 px-2.5 py-1 text-[11px] font-semibold text-sky-300">
                    <span className="h-1.5 w-1.5 rounded-full led-cyan" aria-hidden="true" />
                    {t.aiTuning.tabs.agent.badge}
                  </span>
                  <h3 className="mt-3 text-lg sm:text-2xl font-bold text-slate-50">
                    {t.aiTuning.tabs.agent.headline}
                  </h3>
                  <p className="mt-2 text-xs sm:text-sm leading-relaxed text-slate-400">
                    {t.aiTuning.tabs.agent.description}
                  </p>
                </div>

                <div className="mt-6 grid grid-cols-1 lg:grid-cols-12 gap-5">
                  {/* Left: Copyable CLI Skill Install & Live Workflow Terminal */}
                  <div className="lg:col-span-7 space-y-4">
                    {/* 1-Line Skill Install Box */}
                    <div className="overflow-hidden rounded-xl border border-sky-400/25 bg-[#06080d] shadow-[inset_0_2px_10px_rgba(0,0,0,0.9)]">
                      <div className="flex items-center justify-between gap-2 border-b border-white/[0.06] bg-[#0c1018] px-4 py-2.5">
                        <span className="studio-readout text-[11px] font-semibold text-sky-300">
                          {t.aiTuning.tabs.agent.installLabel}
                        </span>
                        <CopyCommandButton
                          status={skillCopy.status}
                          label={getCopyStatusLabel(
                            skillCopy.status,
                            lang,
                            t.aiTuning.copyButton,
                            t.aiTuning.copiedButton
                          )}
                          onClick={() => void skillCopy.copy(t.aiTuning.tabs.agent.installCommand)}
                          testId="ai-skill-copy-btn"
                        />
                      </div>
                      <div className="flex items-center gap-2.5 px-4 py-3.5">
                        <span className="studio-readout select-none text-xs font-bold text-sky-400">
                          $
                        </span>
                        <code className="studio-readout text-xs sm:text-sm font-semibold text-sky-200">
                          {t.aiTuning.tabs.agent.installCommand}
                        </code>
                      </div>
                    </div>

                    {/* Full CLI Diagnosis & Patching Terminal */}
                    <div className="overflow-hidden rounded-xl border border-white/[0.08] bg-[#06080d] shadow-[inset_0_2px_10px_rgba(0,0,0,0.9)]">
                      <div className="flex items-center justify-between gap-2 border-b border-white/[0.06] bg-[#0c1018] px-4 py-2.5">
                        <div className="flex items-center gap-2">
                          <span className="h-2.5 w-2.5 rounded-full bg-rose-500/75" aria-hidden="true" />
                          <span className="h-2.5 w-2.5 rounded-full bg-amber-400/75" aria-hidden="true" />
                          <span className="h-2.5 w-2.5 rounded-full bg-emerald-400/75" aria-hidden="true" />
                          <span className="ml-1.5 studio-readout text-[11px] text-slate-400">
                            {t.aiTuning.tabs.agent.workflowLabel}
                          </span>
                        </div>
                        <CopyCommandButton
                          status={workflowCopy.status}
                          label={getCopyStatusLabel(
                            workflowCopy.status,
                            lang,
                            t.aiTuning.copyButton,
                            t.aiTuning.copiedButton
                          )}
                          onClick={() =>
                            void workflowCopy.copy(t.aiTuning.tabs.agent.workflowCommands)
                          }
                          testId="ai-workflow-copy-btn"
                        />
                      </div>
                      <pre className="overflow-x-auto p-4 text-xs leading-relaxed text-sky-200/95">
                        <code>{t.aiTuning.tabs.agent.workflowCommands}</code>
                      </pre>
                    </div>
                  </div>

                  {/* Right: 3 Architectural Step Cards */}
                  <div className="lg:col-span-5 flex flex-col justify-between gap-3.5">
                    {t.aiTuning.tabs.agent.steps.map((step) => (
                      <div
                        key={step.stepNumber}
                        className="rounded-xl border border-white/[0.08] bg-[#0b0e16] p-4 shadow-[inset_0_1px_0_rgba(255,255,255,0.06)]"
                      >
                        <div className="flex items-center justify-between gap-2">
                          <span className="studio-readout inline-flex items-center rounded-md border border-sky-400/30 bg-sky-500/10 px-2 py-0.5 text-[11px] font-bold text-sky-300">
                            STEP {step.stepNumber}
                          </span>
                          <span className="studio-readout text-[10px] font-semibold text-slate-400">
                            {step.badge}
                          </span>
                        </div>
                        <h4 className="mt-2.5 text-sm font-bold text-slate-100">{step.title}</h4>
                        <p className="mt-1 text-xs leading-relaxed text-slate-400">
                          {step.description}
                        </p>
                      </div>
                    ))}
                  </div>
                </div>
              </div>
            )}

            {activeTab === 'doubao' && (
              <div>
                <div className="max-w-3xl">
                  <span className="studio-readout inline-flex items-center gap-1.5 rounded-md border border-emerald-400/30 bg-emerald-500/10 px-2.5 py-1 text-[11px] font-semibold text-emerald-300">
                    <span className="h-1.5 w-1.5 rounded-full led-emerald" aria-hidden="true" />
                    {t.aiTuning.tabs.doubao.badge}
                  </span>
                  <h3 className="mt-3 text-lg sm:text-2xl font-bold text-slate-50">
                    {t.aiTuning.tabs.doubao.headline}
                  </h3>
                  <p className="mt-2 text-xs sm:text-sm leading-relaxed text-slate-400">
                    {t.aiTuning.tabs.doubao.description}
                  </p>
                </div>

                {/* 3-Step Desktop GUI Loop Cards */}
                <div className="mt-6 grid grid-cols-1 md:grid-cols-3 gap-4">
                  {t.aiTuning.tabs.doubao.steps.map((step) => (
                    <div
                      key={step.stepNumber}
                      className="rounded-xl border border-white/[0.08] bg-[#0b0e16] p-5 flex flex-col justify-between shadow-[inset_0_1px_0_rgba(255,255,255,0.06)]"
                    >
                      <div>
                        <div className="flex items-center justify-between gap-2">
                          <span className="studio-readout inline-flex h-7 items-center rounded-md border border-emerald-400/30 bg-emerald-500/10 px-2.5 text-xs font-bold text-emerald-300">
                            STEP {step.stepNumber}
                          </span>
                          <span className="rounded border border-white/10 bg-[#121620] px-2 py-0.5 text-[11px] font-semibold text-emerald-200">
                            {step.badge}
                          </span>
                        </div>
                        <h4 className="mt-3.5 text-base font-bold text-slate-100">{step.title}</h4>
                        <p className="mt-2 text-xs sm:text-sm leading-relaxed text-slate-400">
                          {step.description}
                        </p>
                      </div>
                    </div>
                  ))}
                </div>

                {/* Sample Partial JSON Patch & Safety Guardrail Strip */}
                <div className="mt-5 grid grid-cols-1 lg:grid-cols-12 gap-4 items-stretch">
                  <div className="lg:col-span-8 overflow-hidden rounded-xl border border-white/[0.08] bg-[#06080d] shadow-[inset_0_2px_10px_rgba(0,0,0,0.9)]">
                    <div className="flex items-center justify-between gap-2 border-b border-white/[0.06] bg-[#0c1018] px-4 py-2.5">
                      <span className="studio-readout text-[11px] text-emerald-300 font-semibold">
                        {t.aiTuning.tabs.doubao.samplePatchLabel}
                      </span>
                      <CopyCommandButton
                        status={patchCopy.status}
                        label={getCopyStatusLabel(
                          patchCopy.status,
                          lang,
                          t.aiTuning.copyButton,
                          t.aiTuning.copiedButton
                        )}
                        onClick={() =>
                          void patchCopy.copy(t.aiTuning.tabs.doubao.samplePatchCode)
                        }
                        testId="ai-patch-copy-btn"
                      />
                    </div>
                    <pre className="overflow-x-auto p-4 text-xs leading-relaxed text-emerald-200/95">
                      <code>{t.aiTuning.tabs.doubao.samplePatchCode}</code>
                    </pre>
                  </div>

                  <div className="lg:col-span-4 rounded-xl border border-emerald-400/25 bg-gradient-to-b from-emerald-500/[0.08] to-[#0b0e16] p-5 flex flex-col justify-center">
                    <div className="flex items-center gap-2.5">
                      <span className="flex h-9 w-9 shrink-0 items-center justify-center rounded-xl border border-emerald-400/30 bg-emerald-500/10 text-emerald-300">
                        <ShieldCheck className="h-4 w-4" aria-hidden="true" />
                      </span>
                      <span className="studio-readout text-xs font-bold uppercase tracking-wider text-emerald-300">
                        🔀 A/B · CLAMP · UNDO
                      </span>
                    </div>
                    <p className="mt-3 text-xs sm:text-sm leading-relaxed text-slate-300">
                      {t.aiTuning.tabs.doubao.safetyNote}
                    </p>
                  </div>
                </div>
              </div>
            )}

            {activeTab === 'mcp' && (
              <div>
                <div className="max-w-3xl">
                  <span className="studio-readout inline-flex items-center gap-1.5 rounded-md border border-violet-400/30 bg-violet-500/10 px-2.5 py-1 text-[11px] font-semibold text-violet-300">
                    <span className="h-1.5 w-1.5 rounded-full led-violet" aria-hidden="true" />
                    {t.aiTuning.tabs.mcp.badge}
                  </span>
                  <h3 className="mt-3 text-lg sm:text-2xl font-bold text-slate-50">
                    {t.aiTuning.tabs.mcp.headline}
                  </h3>
                  <p className="mt-2 text-xs sm:text-sm leading-relaxed text-slate-400">
                    {t.aiTuning.tabs.mcp.description}
                  </p>
                </div>

                <div className="mt-6 grid grid-cols-1 lg:grid-cols-12 gap-5">
                  {/* Left: MCP JSON Config Snippet */}
                  <div className="lg:col-span-5 overflow-hidden rounded-xl border border-violet-400/25 bg-[#06080d] shadow-[inset_0_2px_10px_rgba(0,0,0,0.9)] flex flex-col">
                    <div className="flex items-center justify-between gap-2 border-b border-white/[0.06] bg-[#0c1018] px-4 py-2.5">
                      <span className="studio-readout text-[11px] font-semibold text-violet-300">
                        mcp_config.json
                      </span>
                      <CopyCommandButton
                        status={mcpCopy.status}
                        label={getCopyStatusLabel(
                          mcpCopy.status,
                          lang,
                          t.aiTuning.copyButton,
                          t.aiTuning.copiedButton
                        )}
                        onClick={() => void mcpCopy.copy(t.aiTuning.tabs.mcp.mcpConfigJson)}
                        testId="ai-mcp-copy-btn"
                      />
                    </div>
                    <div className="px-4 pt-3 text-[11px] text-slate-400">
                      {t.aiTuning.tabs.mcp.configLabel}
                    </div>
                    <pre className="overflow-x-auto p-4 text-xs sm:text-[13px] leading-relaxed text-violet-200/95 flex-1">
                      <code>{t.aiTuning.tabs.mcp.mcpConfigJson}</code>
                    </pre>
                  </div>

                  {/* Right: 6 Exposed MCP Tools Grid */}
                  <div className="lg:col-span-7">
                    <div className="flex items-center gap-2 mb-3">
                      <Wrench className="h-4 w-4 text-violet-300" aria-hidden="true" />
                      <h4 className="text-sm font-bold text-slate-100">
                        {t.aiTuning.tabs.mcp.toolsTitle}
                      </h4>
                    </div>
                    <div className="grid grid-cols-1 sm:grid-cols-2 gap-3">
                      {t.aiTuning.tabs.mcp.tools.map((tool) => (
                        <div
                          key={tool.name}
                          className="rounded-xl border border-white/[0.08] bg-[#0b0e16] p-3.5 shadow-[inset_0_1px_0_rgba(255,255,255,0.06)]"
                        >
                          <code className="studio-readout inline-block rounded border border-violet-400/30 bg-violet-500/10 px-2 py-0.5 text-xs font-semibold text-violet-200">
                            {tool.name}
                          </code>
                          <p className="mt-2 text-xs leading-relaxed text-slate-400">
                            {tool.summary}
                          </p>
                        </div>
                      ))}
                    </div>
                  </div>
                </div>
              </div>
            )}
          </div>
        </div>
      </div>
    </section>
  );
}
