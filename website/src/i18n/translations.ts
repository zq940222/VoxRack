export type Lang = 'zh' | 'en';

export type BentoAccent = 'cyan' | 'emerald' | 'violet' | 'amber' | 'crimson';

export interface PresetTranslation {
  name: string;
  tag: string;
  description: string;
}

export interface DspModuleTranslation {
  short: string;
  name: string;
  detail: string;
}

export interface VstSlotTranslation {
  slot: string;
  pluginName: string;
  vendorTag: string;
  latencySamples: string;
}

export interface FeatureBentoCard {
  id: 'engine' | 'dsp' | 'hosting' | 'dualBus' | 'ducking' | 'recorder';
  accent: BentoAccent;
  badge: string;
  title: string;
  subtitle: string;
  description: string;
  highlights: [string, string, string];
}

export interface SignalNodeTranslation {
  title: string;
  subtitle: string;
  badge: string;
}

export interface StreamingStepTranslation {
  stepNumber: string;
  title: string;
  description: string;
  codeOrRoute: string;
}

export interface StreamingPlatformTabTranslation {
  label: string;
  badge: string;
  driverName: string;
  driverUrl: string;
  driverCta: string;
  steps: [StreamingStepTranslation, StreamingStepTranslation, StreamingStepTranslation];
}

export interface PlatformDownloadCardTranslation {
  osName: string;
  subtitle: string;
  requirements: string;
  packageFormat: string;
  assetFileName: string;
  ctaDirect: string;
  ctaFallback: string;
}

export interface FaqItemTranslation {
  question: string;
  answer: string;
}

export interface AiTuningPillarTranslation {
  value: string;
  label: string;
  detail: string;
}

export interface AiTuningStepTranslation {
  stepNumber: string;
  title: string;
  description: string;
  badge: string;
}

export interface AiMcpToolTranslation {
  name: string;
  summary: string;
}

export interface AiTuningTranslation {
  eyebrow: string;

  title: string;
  subtitle: string;
  tabListAria: string;
  copyButton: string;
  copiedButton: string;
  pillars: [AiTuningPillarTranslation, AiTuningPillarTranslation, AiTuningPillarTranslation];
  tabs: {
    agent: {
      tabLabel: string;
      badge: string;
      headline: string;
      description: string;
      installLabel: string;
      installCommand: string;
      workflowLabel: string;
      workflowCommands: string;
      steps: [AiTuningStepTranslation, AiTuningStepTranslation, AiTuningStepTranslation];
    };
    doubao: {
      tabLabel: string;
      badge: string;
      headline: string;
      description: string;
      steps: [AiTuningStepTranslation, AiTuningStepTranslation, AiTuningStepTranslation];
      samplePatchLabel: string;
      samplePatchCode: string;
      safetyNote: string;
    };
    mcp: {
      tabLabel: string;
      badge: string;
      headline: string;
      description: string;
      configLabel: string;
      mcpConfigJson: string;
      toolsTitle: string;
      tools: [
        AiMcpToolTranslation,
        AiMcpToolTranslation,
        AiMcpToolTranslation,
        AiMcpToolTranslation,
        AiMcpToolTranslation,
        AiMcpToolTranslation,
      ];
    };
  };
}

export interface TranslationDictionary {
  meta: {
    title: string;
    description: string;
  };
  nav: {
    brand: string;
    editionBadge: string;
    console: string;
    features: string;
    aiTuning: string;
    signalFlow: string;
    streamingGuide: string;
    download: string;
    faq: string;
    github: string;
    downloadCta: string;
    langToggle: string;
    langSwitchAria: string;
  };
  hero: {
    titlePrefix: string;
    titleHighlight: string;
    titleSuffix: string;
    subtitle: string;
    downloadMac: string;
    downloadWindows: string;
    exploreConsole: string;
  };
  console: {
    eyebrow: string;
    title: string;
    subtitle: string;
    presetsLabel: string;
    resetEqLabel: string;
    hpfLabel: string;
    eqActiveBadge: string;
    eqBypassBadge: string;
    oledTitle: string;
    dragHint: string;
    sampleRateBadge: string;
    freqReadoutLabel: string;
    gainReadoutLabel: string;
    qReadoutLabel: string;
    presets: {
      talk: PresetTranslation;
      pop: PresetTranslation;
      clean: PresetTranslation;
      dry: PresetTranslation;
    };
    bands: {
      lowShelf: string;
      mid1: string;
      mid2: string;
      highShelf: string;
    };
    modulesSectionLabel: string;
    modules: {
      gate: DspModuleTranslation;
      eq: DspModuleTranslation;
      comp: DspModuleTranslation;
      deEsser: DspModuleTranslation;
      reverb: DspModuleTranslation;
      delay: DspModuleTranslation;
      ducking: DspModuleTranslation;
    };
    vstRack: {
      title: string;
      formatBadge: string;
      crashGuardBadge: string;
      crossfadeNote: string;
      slots: [
        VstSlotTranslation,
        VstSlotTranslation,
        VstSlotTranslation,
        VstSlotTranslation,
      ];
    };
    mixer: {
      sectionLabel: string;
      micLabel: string;
      micSublabel: string;
      bgmLabel: string;
      bgmSublabel: string;
      fxLabel: string;
      fxSublabel: string;
      earReturnTitle: string;
      earReturnOn: string;
      earReturnMuted: string;
      earReturnHint: string;
      streamBusTitle: string;
      limiterBadge: string;
      recorderTitle: string;
      pdcBadge: string;
      stemsLabel: string;
    };
  };
  features: {
    eyebrow: string;
    title: string;
    subtitle: string;
    cards: [
      FeatureBentoCard,
      FeatureBentoCard,
      FeatureBentoCard,
      FeatureBentoCard,
      FeatureBentoCard,
      FeatureBentoCard,
    ];
  };
  aiTuning: AiTuningTranslation;
  signalFlow: {
    eyebrow: string;
    title: string;
    subtitle: string;
    legend: {
      micBus: string;
      bgmBus: string;
      fxBus: string;
      masterBus: string;
      recorderBus: string;
    };
    nodes: {
      micInput: SignalNodeTranslation;
      dryTap: SignalNodeTranslation;
      builtInDsp: SignalNodeTranslation;
      vstRack: SignalNodeTranslation;
      fxSendBus: SignalNodeTranslation;
      bgmPlayer: SignalNodeTranslation;
      autoDucker: SignalNodeTranslation;
      vocalWetSubmix: SignalNodeTranslation;
      monitorBus: SignalNodeTranslation;
      streamBus: SignalNodeTranslation;
      multiStemRecorder: SignalNodeTranslation;
    };
    callouts: {
      monitorIsolationTitle: string;
      monitorIsolationBody: string;
      pdcAlignmentTitle: string;
      pdcAlignmentBody: string;
    };
  };
  streamingGuide: {
    eyebrow: string;
    title: string;
    subtitle: string;
    tabs: {
      macos: StreamingPlatformTabTranslation;
      windows: StreamingPlatformTabTranslation;
    };
    driftBridgeCallout: {
      badge: string;
      title: string;
      description: string;
    };
  };
  download: {
    title: string;
    macos: PlatformDownloadCardTranslation;
    windows: PlatformDownloadCardTranslation;
    firstLaunch: {
      mainScreenshotAlt: string;
      aiScreenshotAlt: string;
    };
    source: {
      title: string;
      subtitle: string;
      requirementsTitle: string;
      requirements: [string, string, string];
      macosTab: string;
      windowsTab: string;
      macosCommands: string;
      windowsCommands: string;
      asioTitle: string;
      asioDescription: string;
      asioCommand: string;
      copyButton: string;
      copiedButton: string;
    };
  };
  faq: {
    eyebrow: string;
    title: string;
    subtitle: string;
    items: [
      FaqItemTranslation,
      FaqItemTranslation,
      FaqItemTranslation,
      FaqItemTranslation,
      FaqItemTranslation,
    ];
  };
  footer: {
    tagline: string;
    licenseBadge: string;
    licenseNotice: string;
    juceNotice: string;
    vstNotice: string;
    links: {
      releases: string;
      actions: string;
      sourceCode: string;
      issues: string;
      license: string;
    };
    copyright: string;
  };
}

export const translations: Record<Lang, TranslationDictionary> = {
  zh: {
    meta: {
      title: 'VoxRack — 跨平台实时人声机架调音台 | Real-Time Vocal Rack & Live Mixer',
      description:
        '免费开源的实时人声调音台，支持直播、翻唱、OBS 推流与三轨录音。适用于 macOS 和 Windows。',
    },
    nav: {
      brand: 'VoxRack',
      editionBadge: 'C++20 · JUCE 8',
      console: '交互调音台',
      features: '核心特性',
      aiTuning: 'AI 调音',
      signalFlow: '信号拓扑',
      streamingGuide: '推流指南',
      download: '下载与构建',
      faq: '常见问题',
      github: 'GitHub',
      downloadCta: '立即下载',
      langToggle: 'EN',
      langSwitchAria: 'Switch language to English',
    },
    hero: {
      titlePrefix: '让你的声音',
      titleHighlight: '更有录音室质感',
      titleSuffix: '',
      subtitle:
        '把麦克风和伴奏接进 VoxRack。实时听到调音效果，给直播间送出清晰人声，录完还能分轨精修。',
      downloadMac: '下载 macOS 版 (.dmg)',
      downloadWindows: '下载 Windows 版 (.zip)',
      exploreConsole: '试玩交互式调音台',
    },
    console: {
      eyebrow: 'INTERACTIVE HARDWARE PREVIEW',
      title: '交互式人声调音台与 OLED 参量均衡预览',
      subtitle:
        '切换出厂四大场景预设，或直接在 OLED 频响屏上拖拽 L / 1 / 2 / H 四个频段控制点，实时演算双精度 RBJ Biquad 滤波器传递函数曲线。',
      presetsLabel: '出厂场景预设',
      resetEqLabel: '复位当前预设',
      hpfLabel: '高通滤波 HPF',
      eqActiveBadge: '64-BIT IIR IN',
      eqBypassBadge: 'EQ BYPASSED',
      oledTitle: 'RBJ 4-BAND PARAMETRIC EQ ANALYZER',
      dragHint: '拖拽彩色频段节点可实时调节频率 (Hz) 与增益 (±15 dB)',
      sampleRateBadge: '48.0 kHz · FP64',
      freqReadoutLabel: '频率 FREQ',
      gainReadoutLabel: '增益 GAIN',
      qReadoutLabel: '品质因数 Q',
      presets: {
        talk: {
          name: '直播聊天',
          tag: 'LIVE TALK',
          description: '90 Hz 低切滤除桌面震动，3 kHz 提升口播清晰度，开启说话自动闪避压低背景音乐。',
        },
        pop: {
          name: '流行唱歌',
          tag: 'POP VOCAL',
          description: '削减 450 Hz 鼻音浑浊，提亮 3.2 kHz 穿透力与万赫兹空气感，并联立体声混响与延迟。',
        },
        clean: {
          name: '清唱录制',
          tag: 'ACAPELLA',
          description: '温润自然的压缩比与细腻房间混响，静音伴奏通道，适合纯粹人声 Demo 与配音录制。',
        },
        dry: {
          name: '纯干声',
          tag: 'PURE DRY',
          description: '旁通内置动态与空间效果，保留零染色原始话筒电平与防爆音保护限制器。',
        },
      },
      bands: {
        lowShelf: '低频搁架 Low Shelf',
        mid1: '中低峰值 Mid-Low Peak',
        mid2: '中高峰值 Presence Peak',
        highShelf: '高频空气 High Shelf',
      },
      modulesSectionLabel: '内置人声 DSP 信号链',
      modules: {
        gate: {
          short: 'GATE',
          name: '噪声门',
          detail: 'Hold 保持 + Range 自然抑制键盘与底噪',
        },
        eq: {
          short: '4-EQ',
          name: '参量均衡',
          detail: 'Butterworth HPF + 4 段 64 位 RBJ 滤波',
        },
        comp: {
          short: 'COMP',
          name: '人声压缩',
          detail: '实时 GR 衰减表头 + 20ms 平滑补偿增益',
        },
        deEsser: {
          short: 'DE-ESS',
          name: '动态去齿音',
          detail: '5–9 kHz 带通侧链精准抑制刺耳齿音',
        },
        reverb: {
          short: 'REVERB',
          name: '立体声混响',
          detail: '独立预延迟发送总线，丰满空间包裹感',
        },
        delay: {
          short: 'DELAY',
          name: '立体声延迟',
          detail: '内置低通反馈滤波，回声温润不抢人声',
        },
        ducking: {
          short: 'DUCKER',
          name: '说话闪避',
          detail: '话筒侧链触发，开口自动平滑压低伴奏',
        },
      },
      vstRack: {
        title: '4-Slot VST3 / AU 插件机架',
        formatBadge: 'VST3 · AU',
        crashGuardBadge: '插件扫描保护',
        crossfadeNote: '20 ms 交叉淡入淡出热切换',
        slots: [
          {
            slot: 'INSERT 01',
            pluginName: 'Pitch Tune Live',
            vendorTag: 'AU / VST3',
            latencySamples: '64 smp',
          },
          {
            slot: 'INSERT 02',
            pluginName: 'Fab-Q3 Surgical',
            vendorTag: 'VST3',
            latencySamples: '0 smp',
          },
          {
            slot: 'INSERT 03',
            pluginName: 'Opto-2A Vocal Leveler',
            vendorTag: 'VST3',
            latencySamples: '32 smp',
          },
          {
            slot: 'INSERT 04',
            pluginName: 'Empty Insert Slot',
            vendorTag: 'READY',
            latencySamples: '0 smp',
          },
        ],
      },
      mixer: {
        sectionLabel: '通道推子与双母线输出总线',
        micLabel: 'MIC IN',
        micSublabel: '单声道自动居中',
        bgmLabel: 'BGM',
        bgmSublabel: '侧链闪避伴奏',
        fxLabel: 'FX RET',
        fxSublabel: '混响 / 延迟返回',
        earReturnTitle: '软件耳返监听 (Monitor)',
        earReturnOn: '耳返已开启 · 耳机实时监听',
        earReturnMuted: '耳返已关闭 · 仅静音耳机人声',
        earReturnHint: '声卡开启硬件直通监听时可一键关闭软件耳返，不影响伴奏与直播推流！',
        streamBusTitle: '直播推流母线 (Stream Out)',
        limiterBadge: '-1.0 dBFS 防爆限制器',
        recorderTitle: '24-Bit 三轨同录',
        pdcBadge: 'PDC 自动延迟补偿',
        stemsLabel: 'dry / wet / mix .wav',
      },
    },
    features: {
      eyebrow: 'STUDIO-GRADE ARCHITECTURE',
      title: '把人声、伴奏和录音放在一起',
      subtitle:
        '从麦克风输入到耳机监听和 OBS 推流，一套调音台处理整条人声链。',
      cards: [
        {
          id: 'engine',
          accent: 'cyan',
          badge: 'REAL-TIME ENGINE',
          title: '低延迟耳返',
          subtitle: 'CoreAudio · WASAPI · 可选 ASIO',
          description:
            '用耳机监听处理后的人声。连接带硬件直通的声卡时，可以单独关闭软件耳返，避免听见两重声音。',
          highlights: [
            '原生对接 macOS CoreAudio 与 Windows WASAPI / ASIO',
            '单声道 USB 麦克风自动居中扩展为双声道立体声',
            '101 项自动化 DSP、Agent/CLI、自更新与多线程压力测试护航',
          ],
        },
        {
          id: 'dsp',
          accent: 'amber',
          badge: '64-BIT VOCAL DSP',
          title: '开箱即用的 64 位双精度人声效果链',
          subtitle: 'Gate · HPF + 4-Band EQ · Comp · De-Esser · FX',
          description:
            '无需到处搜集第三方插件即可获得广播级人声质感：内置噪声门、双精度 RBJ 参量均衡、带实时 GR 表头的压缩器、动态去齿音、混响/延迟总线与双母线防爆限制器。',
          highlights: [
            'OLED 可拖拽频响曲线，64 位内部状态杜绝低频量化底噪',
            '压缩器和补偿增益采用 20 ms 平滑过渡，减少调节杂音',
            '双母线独立 -1.0 dBFS 砖墙限制器，飙高音或连麦互动不破音',
          ],
        },
        {
          id: 'hosting',
          accent: 'violet',
          badge: 'VST3 & AU HOST',
          title: 'VST3 / AU 插件机架',
          subtitle: '4 个插槽 · 插件扫描保护',
          description:
            '把常用效果器放进人声链。扫描异常的插件会被记录，后续启动时可跳过。',
          highlights: [
            '双平台支持 VST3，macOS 原生额外支持 Audio Unit (AU)',
            '一键呼出原生插件 GUI 窗口、单槽位 Bypass 与自由拖拽排序',
            '切换插件链时用 20 ms 交叉淡化减少突变',
          ],
        },
        {
          id: 'dualBus',
          accent: 'emerald',
          badge: 'DUAL-BUS ROUTING',
          title: '监听与直播双母线隔离 + 时钟漂移桥接',
          subtitle: '告别复杂的系统聚合声卡与双重回声',
          description:
            '主监听直连耳机、第二路推流直连虚拟声卡（BlackHole / VB-Cable），内置 PI 自适应时钟漂移重采样器自动吸收双设备晶振偏差；一键开关软件耳返互不干扰。',
          highlights: [
            '关闭软件耳返仅静音耳机里的人声与混响，伴奏与 OBS 推流照常输出',
            '内置 DriftCompensatedFifo 消除双独立声卡长期运行累积爆音',
            '同时兼容专业多通道声卡（Ch 1–2 耳机监听 / Ch 3–4 直播回路）',
          ],
        },
        {
          id: 'ducking',
          accent: 'emerald',
          badge: 'BGM & AUTO-DUCKER',
          title: '高保真伴奏播放器与侧链说话闪避',
          subtitle: '拖拽即播 + 话筒触发平滑闪避',
          description:
            '直接拖入伴奏音频即可自动完成跨采样率重采样与无缝循环；开启说话闪避（Auto-Ducker）后，主播一开口背景音乐便如电台导播般自然压低，停顿后柔和恢复。',
          highlights: [
            '支持 WAV / MP3 / FLAC / AIFF（macOS 原生额外支持 M4A / AAC）',
            '麦克风静音（Mute）时自动切断侧链触发，防止底噪误压伴奏',
            '独立闪避阈值、最大衰减深度与释放时间精细可控',
          ],
        },
        {
          id: 'recorder',
          accent: 'crimson',
          badge: 'SCENES & PDC RECORDER',
          title: '完整场景快照与采样级 PDC 三轨同录',
          subtitle: '一键录下对齐好的干声、湿声与完整混音',
          description:
            '支持保存包含第三方插件二进制状态（Base64）的自定义场景预设；点击录音即可同步写入 3 轨 24-bit WAV，并按插件总延迟自动做采样级延迟补偿（PDC）。',
          highlights: [
            '出厂内置直播聊天 / 流行唱歌 / 清唱录制 / 纯干声 4 套专业场景',
            '同步生成 *_dry.wav（纯干声）、*_wet.wav（湿声）与 *_mix.wav（混音）',
            '高达 16,384 采样 PDC 自动对齐，拖入 Logic / Cubase / Reaper 严丝合缝',
          ],
        },
      ],
    },
    aiTuning: {
      eyebrow: 'BYOA · BRING YOUR OWN AGENT · 100% LOCAL DSP DIAGNOSIS',

      title: '用 5 秒试音，找到适合你的音色',
      subtitle:
        'VoxRack 在本地分析音频。你可以把分析数据交给常用的 AI 服务，再把调音建议带回桌面端试听。第三方服务可能收费。',
      tabListAria: '选择 AI 调音工作流',
      copyButton: '复制',
      copiedButton: '已复制',
      pillars: [
        {
          value: 'BYOA',
          label: '使用已有的 AI 服务',
          detail: '直接复用本机已有 Coding Agent 或免费豆包对话 AI',
        },
        {
          value: 'FFT',
          label: '零录音上传 · 本地 C++ 听诊',
          detail: '本地 7 频段相对频谱 FFT + 底噪与动态分析，由你决定是否分享分析数据',
        },
        {
          value: 'A/B + Clamp',
          label: '防爆音钳制 · 盲听与一键撤回',
          detail: '参数越界自动安全限幅，内置 Before / After 盲听切换与原声快照回滚',
        },
      ],
      tabs: {
        agent: {
          tabLabel: 'Antigravity / Codex (CLI + Skill)',
          badge: 'SKILL.MD + VOXRACK-CLI · LIVE LOOPBACK IPC',
          headline: '一键安装调音师 Skill，Agent 终端直连桌面端实时拧旋钮',
          description:
            '执行一次 skill install 即可向 ~/.agents/skills、~/.codex/skills 与 ~/.claude/skills 写入专业声学调音指南。随后对 Antigravity、Codex 或 Claude Code 说一句“帮我调个通透唱歌音色”，Agent 会自动采集 5 秒干声并实时驱动打开着的 VoxRack 桌面端旋钮与 OLED EQ 曲线！',
          installLabel: '1. 一键安装调音师 Skill (Antigravity / Codex / Claude Code)',
          installCommand: 'voxrack-cli skill install',
          workflowLabel: '2. CLI 实时声学听诊与无锁参数热更新',
          workflowCommands: `# 5 秒本地干声 7 频段 FFT + 动态听诊（亦可通过 --file 离线分析录音）
voxrack-cli analyze --seconds 5 --json

# 实时热更新高通、参量 EQ、压缩与混响（桌面端旋钮与 OLED 曲线同步跳动）
voxrack-cli set --eq-enabled on --hpf 105 --eq-mid1-freq 280 --eq-mid1-gain -3.0 \\
  --comp-enabled on --comp-thresh -19 --comp-ratio 3.2 --reverb-enabled on --reverb-wet 0.18

# 前后盲听对比 (Before / After) · 一键撤回 · 保存专属场景预设
voxrack-cli ab && voxrack-cli scene save "我的通透人声"`,
          steps: [
            {
              stepNumber: '01',
              badge: 'SKILL.MD',
              title: '注入专业混音师工程经验',
              description:
                '内置低频浑浊 (180–400Hz)、盒音鼻音 (400–1kHz)、齿音抑制 (5–9kHz) 与动态压缩映射表，亦可在桌面端「✨ AI 调音」窗口一键点击安装。',
            },
            {
              stepNumber: '02',
              badge: '5S FFT',
              title: '5 秒干声听诊与声学问题定位',
              description:
                '通过无锁 Pre-FX 采样旁路实时提取底噪、有效人声占比、波峰因数及 7 段相对能量 dB，自动标记削波、闷糊、齿音等听感痛点。',
            },
            {
              stepNumber: '03',
              badge: '127.0.0.1 IPC',
              title: '边听边调 · 多轮微调即时可见',
              description:
                '通过 127.0.0.1 鉴权回环接口下发局部补丁，打开着的 VoxRack 界面旋钮与 OLED 频响曲线实时跳动，支持自然语言多轮微调。',
            },
          ],
        },
        doubao: {
          tabLabel: '豆包 / 对话 AI (一键闭环)',
          badge: 'DESKTOP ✨ AI 调音 · ZERO TERMINAL CONFIG',
          headline: '不装命令行也能用：桌面端「✨ AI 调音」三步零门槛闭环',
          description:
            '在桌面端打开「AI 调音」，将生成的提示词交给你选择的对话服务。发送前可以检查和编辑内容。',
          steps: [
            {
              stepNumber: '01',
              badge: '🎙 5 秒试音',
              title: '点击「🎙 开始 5 秒试音」并选择目标风格',
              description:
                '靠近麦克风正常说话或清唱两句，OLED 7 频段柱状图即时标出浑浊、盒音或刺耳齿音，并可一键点选「清晰直播聊天 / 温暖磁性播客 / 通透流行唱歌 / 高音防爆清唱」。',
            },
            {
              stepNumber: '02',
              badge: '📋 复制提示词',
              title: '点击「📋 1. 复制诊断提示词（粘贴给豆包）」',
              description:
                '自动拼装干声声学特征数字、当前机架参数快照与严格的 JSON Patch 规范，直接粘贴发给豆包或任意免费对话 AI。',
            },
            {
              stepNumber: '03',
              badge: '✨ 一键应用',
              title: '整段复制豆包回复 → 点「✨ 2. 一键应用豆包回复」',
              description:
                '无需手动删减文字！解析器会自动从夹带中文解说与 ```json``` 代码块的整段回复中抠出 JSON，经防爆音钳制后立即生效，随时点「🔀 A/B」盲听对比或「↩ 撤回修改」。',
            },
          ],
          samplePatchLabel: '自动从对话回复抠取并安全钳制的局部补丁示例 (Partial JSON Patch)',
          samplePatchCode: `{
  "summary": "105Hz 低切滤除桌面震动，轻削 280Hz 浑浊，提亮 3.2kHz 咬字并开启 3:1 柔顺压缩",
  "vocal": {
    "eq": {
      "enabled": true,
      "hpfHz": 105,
      "mid1": { "freqHz": 280, "gainDb": -3.0, "q": 1.5 },
      "mid2": { "freqHz": 3200, "gainDb": 2.4, "q": 1.1 }
    },
    "comp": { "enabled": true, "thresholdDb": -19.0, "ratio": 3.0, "makeupDb": 2.5 },
    "deEsser": { "enabled": true, "freqHz": 6800, "thresholdDb": -23.0 }
  }
}`,
          safetyNote:
            '内置 VocalPatchProtocol 安全护栏：若大模型幻觉输出极端增益或越界频率，引擎会自动将其钳制在安全物理范围内并汇报被限幅字段，同时确保双母线 -1.0 dBFS 防爆限制器护航。',
        },
        mcp: {
          tabLabel: 'MCP 客户端 (voxrack-cli mcp)',
          badge: 'STDIO JSON-RPC 2.0 · 6 NATIVE C++ TOOLS',
          headline: '单文件原生内置 MCP Server，零 Node.js / Python 运行时依赖',
          description:
            '随安装包附带的 voxrack-cli 原生内置标准 Model Context Protocol (stdio JSON-RPC 2.0) 服务端。将下方配置加入 Claude Desktop、Cursor、Windsurf 或任意 MCP 客户端，即可直接调用 6 个结构化人声调音工具。',
          configLabel: '标准 MCP 配置 JSON（也可运行 voxrack-cli skill mcp-config 生成带绝对路径配置）',
          mcpConfigJson: `{
  "mcpServers": {
    "voxrack": {
      "command": "voxrack-cli",
      "args": ["mcp"]
    }
  }
}`,
          toolsTitle: '暴露的 6 个原生 MCP 调音工具',
          tools: [
            {
              name: 'voxrack_status',
              summary: '查询桌面端连接状态、音频设备、采样率、当前预设及 A/B 调音会话历史。',
            },
            {
              name: 'voxrack_analyze_voice',
              summary: '实时采集 5 秒麦克风干声（或离线分析音频文件），返回 7 频段相对频谱与问题标签。',
            },
            {
              name: 'voxrack_get_state',
              summary: '读取当前推子、噪声门、4 段参量 EQ、压缩、去齿音、混响/延迟与闪避完整参数。',
            },
            {
              name: 'voxrack_apply_patch',
              summary: '应用局部调音 JSON 补丁，自动执行防爆音安全限幅并建立 Before/After 快照。',
            },
            {
              name: 'voxrack_ab_or_undo',
              summary: '一键切换调音前后 A/B 盲听对比、撤回至 AI 介入前原声，或加载指定场景预设。',
            },
            {
              name: 'voxrack_save_scene',
              summary: '将满意的人声效果链与插件机架状态持久化保存为自定义用户场景预设。',
            },
          ],
        },
      },
    },
    signalFlow: {
      eyebrow: 'AUDIO SIGNAL TOPOLOGY',
      title: '全链路无锁音频信号拓扑图',
      subtitle:
        '从话筒前级进入、Pre-FX 干声分流、64 位 DSP 与 VST3/AU 串联处理，到伴奏侧链闪避、双母线独立限幅与采样级 PDC 三轨落盘——每一处分流都清晰可控。',
      legend: {
        micBus: '人声主干通路 (Mic)',
        bgmBus: '伴奏与侧链闪避 (BGM)',
        fxBus: '空间效果发送 (FX Aux)',
        masterBus: '监听 / 推流双母线 (Master)',
        recorderBus: 'PDC 三轨录音分流 (24-Bit WAV)',
      },
      nodes: {
        micInput: {
          title: 'Mic Input & Gain',
          subtitle: '输入增益 + 单声道自动转立体声',
          badge: 'CH 1 / L+R',
        },
        dryTap: {
          title: 'Pre-FX 干声分流',
          subtitle: '经 PDC 延迟对齐写入 *_dry.wav',
          badge: 'STEM 01',
        },
        builtInDsp: {
          title: '内置 64 位人声 DSP',
          subtitle: 'Gate → HPF + 4-Band EQ → Comp → De-Esser',
          badge: 'FP64 IIR',
        },
        vstRack: {
          title: 'VST3 / AU 插件机架',
          subtitle: '4 槽串联挂载 · 20ms 无锁交叉淡化',
          badge: '4 SLOTS',
        },
        fxSendBus: {
          title: 'Vocal FX 发送总线',
          subtitle: '立体声混响 Reverb + 低通反馈延迟 Delay',
          badge: 'AUX SEND',
        },
        bgmPlayer: {
          title: '伴奏播放器 BGM',
          subtitle: 'WAV / MP3 / FLAC / AIFF 跨采样率重采样',
          badge: 'STEREO',
        },
        autoDucker: {
          title: 'Auto-Ducker 说话闪避',
          subtitle: '由话筒信号侧链触发平滑压低伴奏',
          badge: 'SIDECHAIN',
        },
        vocalWetSubmix: {
          title: '人声湿声汇流 Wet Submix',
          subtitle: '合并处理后人声与空间混响并分流 *_wet.wav',
          badge: 'STEM 02',
        },
        monitorBus: {
          title: 'Monitor 耳机监听母线',
          subtitle: '软件耳返开关仅切人声 · 独立防爆限制器',
          badge: 'HEADPHONES',
        },
        streamBus: {
          title: 'Stream 直播混音母线',
          subtitle: 'PI 时钟漂移重采样桥接虚拟声卡 + *_mix.wav',
          badge: 'OBS / STEM 03',
        },
        multiStemRecorder: {
          title: 'PDC 采样对齐三轨录音机',
          subtitle: '*_dry.wav · *_wet.wav · *_mix.wav 后台无锁写盘',
          badge: '24-BIT WAV',
        },
      },
      callouts: {
        monitorIsolationTitle: '为什么关闭耳返不会影响直播间观众？',
        monitorIsolationBody:
          '软件耳返开关位于 Monitor 母线汇流节点：关闭时仅切断耳机里的人声与混响（适合声卡已开硬件直接监听的场景），耳机里的伴奏音乐与送往 OBS 的 Stream 母线始终保持完整输出。',
        pdcAlignmentTitle: '采样级插件延迟补偿 (PDC) 如何工作？',
        pdcAlignmentBody:
          '当挂载线性相位 EQ 或修音等高延迟插件时，VoxRack 自动统计机架总延迟采样数（最高支持 16,384 samples），对 Pre-FX 干声轨与 BGM 伴奏总线施加精确环形缓冲延迟，确保三轨 WAV 与直播混音相位完全一致。',
      },
    },
    streamingGuide: {
      eyebrow: '3-STEP LIVE STREAMING SETUP',
      title: '三步接入 OBS / 直播伴侣 / 语音会议',
      subtitle:
        '无需在操作系统里折腾复杂的“聚合设备”或“多输出设备”，利用 VoxRack 第二路直播推流输出即可将棚级混音直通任意直播与会议软件。',
      tabs: {
        macos: {
          label: 'macOS (BlackHole 2ch)',
          badge: 'macOS 13.0+ · CoreAudio',
          driverName: 'BlackHole 2ch 免费开源虚拟声卡',
          driverUrl: 'https://existential.audio/blackhole/',
          driverCta: '访问 BlackHole 官网',
          steps: [
            {
              stepNumber: '01',
              title: '安装 BlackHole 2ch 虚拟音频驱动',
              description:
                '使用 Homebrew 一键安装免费开源的 BlackHole 2 通道虚拟声卡（亦可从官网下载安装包）。',
              codeOrRoute: 'brew install blackhole-2ch',
            },
            {
              stepNumber: '02',
              title: '在 VoxRack 中配置主监听与第二路推流输出',
              description:
                '打开「VoxRack → ⚙ 设置 → 音频设备与路由」，分别指定话筒、有线耳机与虚拟推流声卡：',
              codeOrRoute: '输入: 你的麦克风  |  主输出(监听): 耳机/声卡  |  第二路推流: BlackHole 2ch',
            },
            {
              stepNumber: '03',
              title: '在 OBS / 抖音直播伴侣 / 腾讯会议中选择音源',
              description:
                '在直播或会议软件的麦克风/辅助音频输入中选中 BlackHole 2ch，观众即可听到人声+混响+闪避伴奏的完整立体声混音。',
              codeOrRoute: 'OBS 麦克风/辅助音频 ──► BlackHole 2ch',
            },
          ],
        },
        windows: {
          label: 'Windows (VB-CABLE)',
          badge: 'Windows 10 / 11 x64 · WASAPI / ASIO',
          driverName: 'VB-CABLE Virtual Audio Device',
          driverUrl: 'https://vb-audio.com/Cable/',
          driverCta: '访问 VB-Audio 官网',
          steps: [
            {
              stepNumber: '01',
              title: '安装 VB-CABLE 虚拟音频线驱动',
              description:
                '下载并解压 VB-CABLE 驱动包，右键以管理员身份运行安装程序，完成后重启一次音频服务或系统。',
              codeOrRoute: 'VBCABLE_Setup_x64.exe (Run as Administrator)',
            },
            {
              stepNumber: '02',
              title: '在 VoxRack 中绑定耳机监听与 CABLE Input',
              description:
                '打开「VoxRack → ⚙ 设置 → 音频设备与路由」，将主输出设为耳机，将第二路直播推流输出指向虚拟输入端：',
              codeOrRoute:
                '输入: 你的麦克风  |  主输出(监听): 声卡/耳机  |  第二路推流: CABLE Input (VB-Audio)',
            },
            {
              stepNumber: '03',
              title: '在 OBS / 直播伴侣中选用 CABLE Output',
              description:
                '将 OBS Studio、B 站直播姬或抖音直播伴侣的麦克风输入设备设为 CABLE Output，即刻开播。',
              codeOrRoute: 'OBS 麦克风/辅助音频 ──► CABLE Output (VB-Audio Virtual Cable)',
            },
          ],
        },
      },
      driftBridgeCallout: {
        badge: 'PI ADAPTIVE DRIFT RESAMPLER',
        title: '内置跨设备自适应时钟漂移重采样器',
        description:
          '耳机和虚拟声卡的时钟可能存在偏差。VoxRack 根据缓冲区状态微调重采样比例，减少长时间推流时的断音和爆音。',
      },
    },
    download: {
      title: '下载桌面版',
      macos: {
        osName: 'macOS',
        subtitle: '原生 CoreAudio 低延迟引擎 + VST3 & Audio Unit (AU) 双格式宿主',
        requirements: '支持 macOS 13.0 Ventura 及更高版本',
        packageFormat: 'DMG 磁盘映像安装包',
        assetFileName: 'VoxRack-macOS.dmg',
        ctaDirect: '下载 VoxRack-macOS.dmg',
        ctaFallback: '前往 GitHub Releases 下载 (macOS)',
      },
      windows: {
        osName: 'Windows',
        subtitle: '原生 WASAPI 低延迟引擎（支持源码选配 ASIO）+ VST3 插件宿主',
        requirements: '支持 Windows 10 / 11 (64-bit x64)',
        packageFormat: 'ZIP 绿色免安装压缩包',
        assetFileName: 'VoxRack-Windows-x64.zip',
        ctaDirect: '下载 VoxRack-Windows-x64.zip',
        ctaFallback: '前往 GitHub Releases 下载 (Windows)',
      },
      firstLaunch: {
        mainScreenshotAlt: 'VoxRack 主调音台与 64 位 OLED 参量均衡实机截图',
        aiScreenshotAlt: 'VoxRack AI 调音工作台实机截图',
      },
      source: {
        title: '使用 CMake 从源码构建',
        subtitle:
          '首次配置时 CMake FetchContent 会自动拉取 JUCE 8.0.11 依赖，无需手动安装第三方音频库。',
        requirementsTitle: '构建环境要求',
        requirements: [
          'CMake >= 3.22',
          'C++20 编译器：Xcode 15+ (AppleClang) 或 Visual Studio 2022 (MSVC)',
          '畅通的网络连接（首次自动拉取 JUCE 8.0.11 源码）',
        ],
        macosTab: 'macOS (zsh / bash)',
        windowsTab: 'Windows (PowerShell)',
        macosCommands: `cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target VoxRackTests VoxRackCLI VoxRack -j$(sysctl -n hw.ncpu)

# 运行 101 项自动化单元测试
./build/VoxRackTests_artefacts/Release/VoxRackTests

# 启动应用（内含 Contents/MacOS/voxrack-cli）
open build/VoxRack_artefacts/Release/VoxRack.app`,
        windowsCommands: `cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target VoxRackTests VoxRackCLI VoxRack --parallel

# 运行 101 项自动化单元测试
.\\build\\VoxRackTests_artefacts\\Release\\VoxRackTests.exe`,
        asioTitle: '可选开启 Windows ASIO 驱动支持',
        asioDescription:
          '若本地已下载 Steinberg ASIO SDK，可在配置阶段传入 SDK 目录编译原生 ASIO 驱动后端：',
        asioCommand: 'cmake -B build -DVOXRACK_ASIO_SDK_DIR="C:/path/to/asiosdk"',
        copyButton: '复制命令',
        copiedButton: '已复制',
      },
    },
    faq: {
      eyebrow: 'FREQUENTLY ASKED QUESTIONS',
      title: '常见问题与技术解答',
      subtitle: '关于硬件监听防回声、虚拟声卡桥接、插件扫描保护与后期多轨对齐的核心细节。',
      items: [
        {
          question: '我的声卡自带硬件直接监听（Direct Monitor），开启软件会听到双重人声回声吗？',
          answer:
            '不会。点击顶部栏的「软件耳返」开关即可一键关闭耳机里的人声与混响输出，彻底消除硬件监听与软件监听叠加的梳状滤波回声；与此同时，耳机里的伴奏音乐以及送往 OBS / 直播伴侣的混音湿声依然保持正常输出。',
        },
        {
          question: '为什么在 macOS 上推流不需要去“音频 MIDI 设置”里手动创建多输出/聚合设备？',
          answer:
            '因为 VoxRack 内置了双设备无锁异步桥接引擎（DriftCompensatedFifo + PI 自适应时钟漂移重采样器）。你只需在 VoxRack 设置里将主输出选为耳机、第二路推流选为 BlackHole 2ch，软件内部即可自动同步两块声卡的采样时钟。',
        },
        {
          question: '电脑里装了老旧或损坏的第三方 VST3 / AU 插件，会导致软件启动卡死或直播闪退吗？',
          answer:
            '插件与 VoxRack 在同一进程运行，故障插件仍可能导致程序退出。扫描时发生崩溃，VoxRack 会在下次启动时记录并跳过相关插件。建议开播前先测试插件链。',
        },
        {
          question: '一键三轨录音生成的干声、湿声和混音文件，拖进后期 DAW 会因为插件延迟而错位吗？',
          answer:
            '完全对齐，无需手动拖轨！VoxRack 会实时读取第三方插件机架汇报的总延迟（最高支持 16,384 采样 PDC），自动对纯干声（*_dry.wav）和伴奏混音施加精确到单个采样的延迟补偿，与湿声（*_wet.wav）严格时间同步。',
        },
        {
          question: '单声道 USB 麦克风为什么不会“只有左声道响”？VoxRack 采用什么开源协议？',
          answer:
            '许多入门 USB 麦克风与单话放声卡仅在 Ch 1 传输单声道信号，VoxRack 默认开启 Mono-to-Stereo 自动居中扩展，让双耳监听与立体声直播间均衡饱满。本项目基于 GNU AGPLv3 协议完全开源发布。',
        },
      ],
    },
    footer: {
      tagline: '跨平台实时人声机架调音台、双母线直播混音器与采样对齐三轨快捷录音工具。',
      licenseBadge: 'GNU AGPL v3.0 开源许可',
      licenseNotice:
        '本项目遵循 GNU Affero General Public License v3.0 (AGPL-3.0-or-later) 发布，所有 C++20 源码、DSP 算法与测试套件均公开透明。',
      juceNotice: '基于 JUCE 8 (8.0.11) 框架构建，遵循其 AGPLv3 开源授权条款。',
      vstNotice: 'VST 是 Steinberg Media Technologies GmbH 的注册商标。',
      links: {
        releases: '发行版下载 (Releases)',
        actions: 'CI 自动构建 (Actions)',
        sourceCode: 'GitHub 源码仓库',
        issues: '问题反馈 (Issues)',
        license: 'AGPLv3 许可证',
      },
      copyright: '© 2026 VoxRack Contributors. Open-Source Pro-Audio Software.',
    },
  },

  en: {
    meta: {
      title: 'VoxRack — Cross-Platform Real-Time Vocal Rack, Live Mixer & 3-Stem Recorder',
      description:
        'Lightweight C++20 & JUCE 8 real-time vocal rack and broadcast mixer with 64-bit RBJ DSP, VST3/AU plugin hosting, dual-bus monitor/stream routing, and PDC-aligned 3-stem WAV recording.',
    },
    nav: {
      brand: 'VoxRack',
      editionBadge: 'C++20 · JUCE 8',
      console: 'Interactive Console',
      features: 'Features',
      aiTuning: 'AI Tuning',
      signalFlow: 'Signal Flow',
      streamingGuide: 'Streaming Setup',
      download: 'Download & Build',
      faq: 'FAQ',
      github: 'GitHub',
      downloadCta: 'Download',
      langToggle: '中文',
      langSwitchAria: '切换界面语言为中文',
    },
    hero: {
      titlePrefix: 'Give your voice',
      titleHighlight: 'a studio sound',
      titleSuffix: '',
      subtitle:
        'Mix your mic and backing track, hear the results live, and send a separate mix to OBS. Keep all three tracks for editing later.',
      downloadMac: 'Download for macOS (.dmg)',
      downloadWindows: 'Download for Windows (.zip)',
      exploreConsole: 'Try Interactive Console',
    },
    console: {
      eyebrow: 'INTERACTIVE HARDWARE PREVIEW',
      title: 'Interactive Vocal Console & OLED Parametric EQ',
      subtitle:
        'Audition VoxRack’s four factory scene presets or drag the L / 1 / 2 / H band nodes directly on the recessed OLED analyzer to compute exact 64-bit RBJ Biquad transfer curves in real time.',
      presetsLabel: 'Factory Scene Presets',
      resetEqLabel: 'Reset Preset',
      hpfLabel: 'High-Pass HPF',
      eqActiveBadge: '64-BIT IIR IN',
      eqBypassBadge: 'EQ BYPASSED',
      oledTitle: 'RBJ 4-BAND PARAMETRIC EQ ANALYZER',
      dragHint: 'Drag luminous band nodes to sweep frequency (Hz) and gain (±15 dB)',
      sampleRateBadge: '48.0 kHz · FP64',
      freqReadoutLabel: 'FREQ',
      gainReadoutLabel: 'GAIN',
      qReadoutLabel: 'Q FACTOR',
      presets: {
        talk: {
          name: 'Live Talk',
          tag: 'BROADCAST',
          description: '90 Hz rumble cut, +2 dB presence lift at 3 kHz, and sidechain Auto-Ducker to dip BGM whenever you speak.',
        },
        pop: {
          name: 'Pop Singing',
          tag: 'LEAD VOCAL',
          description: 'Cleans 450 Hz boxiness, boosts 3.2 kHz clarity & 10.5 kHz air, and engages stereo Reverb + low-passed Delay.',
        },
        clean: {
          name: 'Acapella Rec',
          tag: 'STUDIO TAKE',
          description: 'Gentle 2.5:1 leveling compression with intimate room ambience and muted BGM bus for pure vocal takes.',
        },
        dry: {
          name: 'Pure Dry',
          tag: 'BYPASS CHAIN',
          description: 'Bypasses built-in EQ, dynamics, and spatial sends for uncolored mic capture with safety brickwall limiting.',
        },
      },
      bands: {
        lowShelf: 'Low Shelf',
        mid1: 'Low-Mid Peak',
        mid2: 'Presence Peak',
        highShelf: 'Air High Shelf',
      },
      modulesSectionLabel: 'Built-In Vocal DSP Chain',
      modules: {
        gate: {
          short: 'GATE',
          name: 'Noise Gate',
          detail: 'Hold & Range floor control filters room & keyboard noise',
        },
        eq: {
          short: '4-EQ',
          name: 'Parametric EQ',
          detail: 'Butterworth HPF + 4-band 64-bit RBJ biquad filters',
        },
        comp: {
          short: 'COMP',
          name: 'Vocal Compressor',
          detail: 'Live GR metering with 20 ms smoothed makeup gain',
        },
        deEsser: {
          short: 'DE-ESS',
          name: 'Dynamic De-Esser',
          detail: '5–9 kHz bandpass sidechain tames harsh sibilance',
        },
        reverb: {
          short: 'REVERB',
          name: 'Stereo Reverb',
          detail: 'Dedicated pre-delay aux send bus for lush vocal space',
        },
        delay: {
          short: 'DELAY',
          name: 'Stereo Delay',
          detail: 'Warm low-pass filtered feedback echoes',
        },
        ducking: {
          short: 'DUCKER',
          name: 'Auto-Ducker',
          detail: 'Mic-triggered sidechain smoothly dips backing music',
        },
      },
      vstRack: {
        title: '4-Slot VST3 / AU Insert Rack',
        formatBadge: 'VST3 · AU',
        crashGuardBadge: 'DeadMansPedal Guard',
        crossfadeNote: '20 ms click-free RCU crossfade switching',
        slots: [
          {
            slot: 'INSERT 01',
            pluginName: 'Pitch Tune Live',
            vendorTag: 'AU / VST3',
            latencySamples: '64 smp',
          },
          {
            slot: 'INSERT 02',
            pluginName: 'Fab-Q3 Surgical',
            vendorTag: 'VST3',
            latencySamples: '0 smp',
          },
          {
            slot: 'INSERT 03',
            pluginName: 'Opto-2A Vocal Leveler',
            vendorTag: 'VST3',
            latencySamples: '32 smp',
          },
          {
            slot: 'INSERT 04',
            pluginName: 'Empty Insert Slot',
            vendorTag: 'READY',
            latencySamples: '0 smp',
          },
        ],
      },
      mixer: {
        sectionLabel: 'Channel Faders & Dual Master Buses',
        micLabel: 'MIC IN',
        micSublabel: 'Mono-to-Stereo',
        bgmLabel: 'BGM',
        bgmSublabel: 'Sidechain Ducked',
        fxLabel: 'FX RET',
        fxSublabel: 'Reverb / Delay',
        earReturnTitle: 'Software Ear-Return (Monitor)',
        earReturnOn: 'Monitor Active · Real-Time Headphones',
        earReturnMuted: 'Vocal Muted in Cans · Stream Unaffected',
        earReturnHint: 'Using hardware direct monitoring? Mute software vocal foldback without affecting BGM or OBS stream!',
        streamBusTitle: 'Broadcast Stream Bus',
        limiterBadge: '-1.0 dBFS Brickwall Limiter',
        recorderTitle: '24-Bit 3-Stem Rec',
        pdcBadge: 'Sample-Accurate PDC',
        stemsLabel: 'dry / wet / mix .wav',
      },
    },
    features: {
      eyebrow: 'STUDIO-GRADE ARCHITECTURE',
      title: 'One mixer, from mic to recording',
      subtitle:
        'One signal chain for recording, monitoring and sending your mix to OBS.',
      cards: [
        {
          id: 'engine',
          accent: 'cyan',
          badge: 'REAL-TIME ENGINE',
          title: 'Low-latency monitoring',
          subtitle: 'CoreAudio · WASAPI · Optional ASIO',
          description:
            'Monitor your processed voice in headphones. If your interface provides direct monitoring, switch off software monitoring to avoid hearing your voice twice.',
          highlights: [
            'Native macOS CoreAudio and Windows WASAPI (plus compile-time ASIO)',
            'Automatic Mono-to-Stereo centering for single-capsule USB & XLR interfaces',
            'Covered by 101 automated tests for DSP, Agent/CLI, updates, and concurrency',
          ],
        },
        {
          id: 'dsp',
          accent: 'amber',
          badge: '64-BIT VOCAL DSP',
          title: '64-Bit Double-Precision Built-In Vocal Chain',
          subtitle: 'Gate · HPF + 4-Band EQ · Comp · De-Esser · FX',
          description:
            'Dial in broadcast-ready vocals out of the box with a Noise Gate, 64-bit RBJ Parametric EQ, Vocal Compressor with live GR metering, high-band De-Esser, Reverb/Delay sends, and dual brickwall limiters.',
          highlights: [
            'Interactive OLED EQ curve backed by 64-bit internal biquad state',
            '20 ms smoothed makeup gain eliminates zipper noise during live tweaks',
            'Independent -1.0 dBFS brickwall safety limiters on Monitor and Stream buses',
          ],
        },
        {
          id: 'hosting',
          accent: 'violet',
          badge: 'VST3 & AU HOST',
          title: 'VST3 and AU plugin rack',
          subtitle: 'Four inserts · Plugin scan recovery',
          description:
            'Add your favorite effects. If a plugin interrupts scanning, VoxRack can skip it on the next launch.',
          highlights: [
            'Cross-platform VST3 hosting plus native Audio Unit (AU) on macOS',
            'Pop-out native plugin editors, per-slot bypass, and drag-reordering',
            'Lock-free RCU chain swaps with 20 ms crossfades reduce clicks',
          ],
        },
        {
          id: 'dualBus',
          accent: 'emerald',
          badge: 'DUAL-BUS ROUTING',
          title: 'Isolated Monitor & Stream Buses + Drift Resampler',
          subtitle: 'No OS Aggregate Devices or Double-Monitoring Echo',
          description:
            'Route primary monitoring straight to your headphones while feeding a secondary virtual device (BlackHole / VB-Cable) for OBS, bridged by an internal PI adaptive clock-drift resampler.',
          highlights: [
            'One-click Software Ear-Return mutes headphone vocal while keeping BGM & OBS live',
            'DriftCompensatedFifo continuously absorbs crystal clock skew between two devices',
            'Also supports single-interface multi-channel routing (Ch 1–2 Mon / Ch 3–4 Stream)',
          ],
        },
        {
          id: 'ducking',
          accent: 'emerald',
          badge: 'BGM & AUTO-DUCKER',
          title: 'Backing Track Deck & Sidechain Auto-Ducker',
          subtitle: 'Drag-and-Drop Playback + Voice-Triggered Dipping',
          description:
            'Drop in backing tracks with automatic sample-rate conversion and seamless looping. Engage Auto-Ducker so background music dips smoothly the instant you speak into the mic.',
          highlights: [
            'Plays WAV, MP3, FLAC, and AIFF (plus native M4A / AAC on macOS)',
            'Automatically suppresses false sidechain ducking whenever Mic Mute is active',
            'Precision controls for threshold, ducking attenuation depth, and release',
          ],
        },
        {
          id: 'recorder',
          accent: 'crimson',
          badge: 'SCENES & PDC RECORDER',
          title: 'Full Scene Snapshots & PDC-Aligned 3-Stem Recorder',
          subtitle: 'Capture Time-Aligned Dry, Wet & Mix WAVs in One Click',
          description:
            'Save complete studio scenes—including Base64 third-party plugin states—and record three 24-bit WAV stems simultaneously with automatic sample-accurate Plugin Delay Compensation.',
          highlights: [
            'Ships with Live Talk, Pop Singing, Acapella Rec, and Pure Dry factory presets',
            'Writes *_dry.wav, *_wet.wav, and *_mix.wav simultaneously via background thread',
            'Up to 16,384 samples of automatic PDC keeps stems phase-locked in any DAW',
          ],
        },
      ],
    },
    aiTuning: {
      eyebrow: 'BYOA · BRING YOUR OWN AGENT · 100% LOCAL DSP DIAGNOSIS',

      title: 'Find your sound with a five-second voice check',
      subtitle:
        'VoxRack analyzes audio locally. Share the measurements with an AI service you choose, then paste its suggestions back into the app. Third-party fees may apply.',
      tabListAria: 'Select AI Tuning Workflow',
      copyButton: 'Copy',
      copiedButton: 'Copied',
      pillars: [
        {
          value: 'BYOA',
          label: 'Use your preferred AI service',
          detail: 'Reuse your existing local coding agent or any free web/mobile chat AI',
        },
        {
          value: 'FFT',
          label: 'Zero Audio Upload · Local C++ FFT',
          detail: '7-band relative spectrum + noise floor & dynamics computed 100% offline',
        },
        {
          value: 'A/B + Clamp',
          label: 'Safety Clamping · Instant A/B & Undo',
          detail: 'Out-of-bounds values are clamped automatically with 1-click Before/After & Undo',
        },
      ],
      tabs: {
        agent: {
          tabLabel: 'Antigravity / Codex (CLI + Skill)',
          badge: 'SKILL.MD + VOXRACK-CLI · LIVE LOOPBACK IPC',
          headline: 'Install the Vocal Coach Skill Once — Watch Knobs & OLED EQ Animate Live',
          description:
            'Run skill install once to populate ~/.agents/skills, ~/.codex/skills, and ~/.claude/skills with VoxRack’s acoustic engineering playbook. Tell Antigravity, Codex, or Claude Code your target vocal vibe—your agent captures 5 seconds of dry voice and adjusts knobs and the OLED EQ curve on the open desktop app live!',
          installLabel: '1. One-Command Skill Install (Antigravity / Codex / Claude Code)',
          installCommand: 'voxrack-cli skill install',
          workflowLabel: '2. Live 5-Second Acoustic Diagnosis & Real-Time DSP Patching',
          workflowCommands: `# 5s local dry-mic 7-band FFT + dynamics analysis (or pass --file for offline WAV/MP3/FLAC)
voxrack-cli analyze --seconds 5 --json

# Hot-patch HPF, 4-band EQ, Compressor & Reverb (desktop knobs & OLED curve move live!)
voxrack-cli set --eq-enabled on --hpf 105 --eq-mid1-freq 280 --eq-mid1-gain -3.0 \\
  --comp-enabled on --comp-thresh -19 --comp-ratio 3.2 --reverb-enabled on --reverb-wet 0.18

# Blind Before/After A/B check · 1-click undo · save named user scene
voxrack-cli ab && voxrack-cli scene save "My Lead Vocal"`,
          steps: [
            {
              stepNumber: '01',
              badge: 'SKILL.MD',
              title: 'Acoustic Playbook Installed Locally',
              description:
                'Equips local agents with calibrated rules for low-mid mud (180–400 Hz), nasal boxiness (400–1 kHz), harsh sibilance (5–9 kHz), and smooth vocal leveling.',
            },
            {
              stepNumber: '02',
              badge: '5S FFT',
              title: 'Wait-Free Pre-FX Dry Voice Tap',
              description:
                'Measures noise floor, voiced speech ratio, crest factor, and 7 relative spectral bands without disturbing live headphone monitoring or OBS streaming.',
            },
            {
              stepNumber: '03',
              badge: '127.0.0.1 IPC',
              title: 'Authenticated Loopback Live Control',
              description:
                'Applies incremental patches over token-authenticated 127.0.0.1 IPC while you speak, animating hardware knobs and the OLED EQ curve in real time.',
            },
          ],
        },
        doubao: {
          tabLabel: 'Doubao / Any Chat AI (1-Click Loop)',
          badge: 'DESKTOP ✨ AI 调音 · ZERO TERMINAL CONFIG',
          headline: 'No Terminal Required: 3-Click Prompt & Paste Loop Inside the Desktop App',
          description:
            'Prefer a pure GUI workflow? Click the "✨ AI 调音" button in VoxRack’s top bar and pair it with Doubao, ChatGPT, DeepSeek, or Claude in your browser—custom vocal tuning in 15 seconds.',
          steps: [
            {
              stepNumber: '01',
              badge: '🎙 5S AUDITION',
              title: 'Click "🎙 5-Second Audition" & Pick Your Style',
              description:
                'Speak or sing naturally for 5 seconds. The recessed 7-band OLED spectrum meter flags mud, boxiness, or sibilance while you pick Live Chat, Warm Podcast, Pop Singing, or Anti-Clip Acapella.',
            },
            {
              stepNumber: '02',
              badge: '📋 COPY PROMPT',
              title: 'Click "📋 Copy Diagnostic Prompt" & Send to Chat AI',
              description:
                'Generates a self-contained acoustic prompt packing numeric dry-voice metrics, current rack parameters, and the exact JSON patch schema.',
            },
            {
              stepNumber: '03',
              badge: '✨ 1-CLICK APPLY',
              title: 'Copy the Full AI Reply → Click "✨ Apply from Clipboard"',
              description:
                'Copy the AI’s entire response—prose explanations and ```json``` blocks included. VoxRack extracts and safety-clamps the JSON automatically, with instant "🔀 A/B" blind listening and 1-click Undo.',
            },
          ],
          samplePatchLabel: 'Auto-Extracted & Safety-Clamped Partial JSON Patch Example',
          samplePatchCode: `{
  "summary": "105 Hz HPF rumble cut, -3 dB mud cleanup at 280 Hz, +2.4 dB presence lift at 3.2 kHz, smooth 3:1 compression",
  "vocal": {
    "eq": {
      "enabled": true,
      "hpfHz": 105,
      "mid1": { "freqHz": 280, "gainDb": -3.0, "q": 1.5 },
      "mid2": { "freqHz": 3200, "gainDb": 2.4, "q": 1.1 }
    },
    "comp": { "enabled": true, "thresholdDb": -19.0, "ratio": 3.0, "makeupDb": 2.5 },
    "deEsser": { "enabled": true, "freqHz": 6800, "thresholdDb": -23.0 }
  }
}`,
          safetyNote:
            'Built-in VocalPatchProtocol Guardrails: Any hallucinated out-of-range gain, Q, or frequency is automatically clamped to safe hardware limits and reported, backed by dual -1.0 dBFS brickwall limiters.',
        },
        mcp: {
          tabLabel: 'MCP Clients (voxrack-cli mcp)',
          badge: 'STDIO JSON-RPC 2.0 · 6 NATIVE C++ TOOLS',
          headline: 'Native C++20 MCP Stdio Server — Zero Node.js or Python Dependencies',
          description:
            'The bundled voxrack-cli binary ships a complete Model Context Protocol (stdio JSON-RPC 2.0) server. Add the config snippet below to Claude Desktop, Cursor, Windsurf, or any MCP client to unlock 6 structured vocal tuning tools.',
          configLabel: 'Standard MCP Config JSON (or run voxrack-cli skill mcp-config for full executable path)',
          mcpConfigJson: `{
  "mcpServers": {
    "voxrack": {
      "command": "voxrack-cli",
      "args": ["mcp"]
    }
  }
}`,
          toolsTitle: '6 Exposed Native MCP Vocal Engineering Tools',
          tools: [
            {
              name: 'voxrack_status',
              summary: 'Inspect desktop connection, audio interface, sample rate, active scene, and A/B tuning history.',
            },
            {
              name: 'voxrack_analyze_voice',
              summary: 'Capture 5s of live dry mic audio (or analyze an offline file) for 7-band spectrum & issue tags.',
            },
            {
              name: 'voxrack_get_state',
              summary: 'Read current faders, Noise Gate, 4-Band EQ, Compressor, De-Esser, Reverb/Delay, and Auto-Ducker.',
            },
            {
              name: 'voxrack_apply_patch',
              summary: 'Apply a partial vocal tuning JSON patch with safety clamping and automatic Before/After snapshot.',
            },
            {
              name: 'voxrack_ab_or_undo',
              summary: 'Toggle blind Before/After A/B listening, revert to pre-AI sound, or recall a scene preset.',
            },
            {
              name: 'voxrack_save_scene',
              summary: 'Persist the finished vocal chain and plugin rack snapshot as a named user scene preset.',
            },
          ],
        },
      },
    },
    signalFlow: {
      eyebrow: 'AUDIO SIGNAL TOPOLOGY',
      title: 'End-to-End Lock-Free Signal Topology',
      subtitle:
        'Trace every sample from Mic Preamp and Pre-FX dry tap through 64-bit DSP, 4-slot VST3/AU inserts, sidechain BGM ducking, isolated Monitor/Stream limiters, and PDC-aligned 3-stem disk recording.',
      legend: {
        micBus: 'Vocal Signal Path (Mic)',
        bgmBus: 'Backing Track & Ducker (BGM)',
        fxBus: 'Spatial Send Bus (FX Aux)',
        masterBus: 'Monitor & Stream Master Buses',
        recorderBus: 'PDC 3-Stem WAV Tap (24-Bit)',
      },
      nodes: {
        micInput: {
          title: 'Mic Input & Gain',
          subtitle: 'Preamp trim + automatic Mono-to-Stereo expansion',
          badge: 'CH 1 / L+R',
        },
        dryTap: {
          title: 'Pre-FX Dry Tap',
          subtitle: 'PDC delay-aligned capture to *_dry.wav',
          badge: 'STEM 01',
        },
        builtInDsp: {
          title: '64-Bit Vocal DSP',
          subtitle: 'Gate → HPF + 4-Band EQ → Comp → De-Esser',
          badge: 'FP64 IIR',
        },
        vstRack: {
          title: 'VST3 / AU Insert Rack',
          subtitle: '4 serial slots · 20 ms lock-free crossfade swap',
          badge: '4 SLOTS',
        },
        fxSendBus: {
          title: 'Vocal FX Aux Bus',
          subtitle: 'Pre-delay Stereo Reverb + LP-filtered Stereo Delay',
          badge: 'AUX SEND',
        },
        bgmPlayer: {
          title: 'BGM Backing Player',
          subtitle: 'WAV / MP3 / FLAC / AIFF auto-resampling deck',
          badge: 'STEREO',
        },
        autoDucker: {
          title: 'Sidechain Auto-Ducker',
          subtitle: 'Smoothly attenuates BGM when vocal is detected',
          badge: 'SIDECHAIN',
        },
        vocalWetSubmix: {
          title: 'Vocal Wet Submix',
          subtitle: 'Sums processed vocal + FX returns and taps *_wet.wav',
          badge: 'STEM 02',
        },
        monitorBus: {
          title: 'Monitor Headphone Bus',
          subtitle: 'Ear-Return toggle mutes vocal only · Safety Limiter',
          badge: 'HEADPHONES',
        },
        streamBus: {
          title: 'Stream Broadcast Bus',
          subtitle: 'PI drift-resampled virtual output + *_mix.wav tap',
          badge: 'OBS / STEM 03',
        },
        multiStemRecorder: {
          title: 'PDC 3-Stem WAV Recorder',
          subtitle: '*_dry.wav · *_wet.wav · *_mix.wav lock-free writer',
          badge: '24-BIT WAV',
        },
      },
      callouts: {
        monitorIsolationTitle: 'Why Muting Ear-Return Never Cuts Your Stream',
        monitorIsolationBody:
          'The Software Ear-Return switch sits exclusively on the vocal feed entering the Monitor Bus. Disabling it eliminates double-monitoring echo when using your audio interface’s hardware direct monitor—while BGM in your headphones and the full vocal+FX mix sent to OBS continue uninterrupted.',
        pdcAlignmentTitle: 'How Sample-Accurate Plugin Delay Compensation Works',
        pdcAlignmentBody:
          'Whenever third-party VST3/AU inserts introduce lookahead latency, VoxRack sums total rack latency (up to 16,384 samples) and applies exact ring-buffer delay lines to both the Pre-FX Dry stem and BGM bus so all three recorded WAVs align to the sample.',
      },
    },
    streamingGuide: {
      eyebrow: '3-STEP LIVE STREAMING SETUP',
      title: 'Route Studio Vocals into OBS in Three Steps',
      subtitle:
        'Skip fragile OS Multi-Output or Aggregate Device setups. Point VoxRack’s secondary stream output directly at a free virtual audio cable and go live in under two minutes.',
      tabs: {
        macos: {
          label: 'macOS (BlackHole 2ch)',
          badge: 'macOS 13.0+ · CoreAudio',
          driverName: 'BlackHole 2ch Open-Source Virtual Driver',
          driverUrl: 'https://existential.audio/blackhole/',
          driverCta: 'Get BlackHole 2ch',
          steps: [
            {
              stepNumber: '01',
              title: 'Install BlackHole 2ch Virtual Audio Driver',
              description:
                'Install the free open-source 2-channel virtual loopback driver via Homebrew (or download the pkg installer from Existential Audio).',
              codeOrRoute: 'brew install blackhole-2ch',
            },
            {
              stepNumber: '02',
              title: 'Assign Headphones & Secondary Stream Output in VoxRack',
              description:
                'Open "VoxRack → ⚙ Settings → Audio Devices & Routing" and assign your physical mic, monitoring headphones, and virtual stream bus:',
              codeOrRoute:
                'Input: Your Mic  |  Primary Out (Monitor): Headphones  |  Secondary Stream: BlackHole 2ch',
            },
            {
              stepNumber: '03',
              title: 'Select BlackHole 2ch in OBS / Streaming / Meeting Apps',
              description:
                'Set Mic/Auxiliary Audio in OBS Studio, Twitch Studio, Discord, or Zoom to BlackHole 2ch to broadcast your polished stereo mix.',
              codeOrRoute: 'OBS Mic / Aux Audio ──► BlackHole 2ch',
            },
          ],
        },
        windows: {
          label: 'Windows (VB-CABLE)',
          badge: 'Windows 10 / 11 x64 · WASAPI / ASIO',
          driverName: 'VB-CABLE Virtual Audio Device',
          driverUrl: 'https://vb-audio.com/Cable/',
          driverCta: 'Get VB-CABLE',
          steps: [
            {
              stepNumber: '01',
              title: 'Install VB-CABLE Virtual Audio Driver',
              description:
                'Download and extract the VB-CABLE package, right-click the x64 installer to Run as Administrator, then restart audio services once.',
              codeOrRoute: 'VBCABLE_Setup_x64.exe (Run as Administrator)',
            },
            {
              stepNumber: '02',
              title: 'Bind Headphone Monitor & CABLE Input in VoxRack',
              description:
                'Open "VoxRack → ⚙ Settings → Audio Devices & Routing", keep your headphones as Primary Monitor, and assign the virtual cable to Secondary Stream:',
              codeOrRoute:
                'Input: Your Mic  |  Primary Out (Monitor): Headphones  |  Secondary Stream: CABLE Input (VB-Audio)',
            },
            {
              stepNumber: '03',
              title: 'Select CABLE Output in OBS / Broadcast Software',
              description:
                'Choose CABLE Output as your Microphone / Aux Input source inside OBS Studio or your streaming client and start broadcasting.',
              codeOrRoute: 'OBS Mic / Aux Audio ──► CABLE Output (VB-Audio Virtual Cable)',
            },
          ],
        },
      },
      driftBridgeCallout: {
        badge: 'PI ADAPTIVE DRIFT RESAMPLER',
        title: 'Built-In Adaptive Clock-Drift Resampling Bridge',
        description:
          'VoxRack adjusts the resampling ratio as your devices drift apart to reduce dropouts and clicks on long streams.',
      },
    },
    download: {
      title: 'Download VoxRack',
      macos: {
        osName: 'macOS',
        subtitle: 'Native CoreAudio engine + dual VST3 & Audio Unit (AU) plugin hosting',
        requirements: 'Requires macOS 13.0 Ventura or later',
        packageFormat: 'DMG Disk Image Installer',
        assetFileName: 'VoxRack-macOS.dmg',
        ctaDirect: 'Download VoxRack-macOS.dmg',
        ctaFallback: 'View macOS Releases on GitHub',
      },
      windows: {
        osName: 'Windows',
        subtitle: 'Native WASAPI low-latency engine (optional ASIO build) + VST3 hosting',
        requirements: 'Requires Windows 10 / 11 (64-bit x64)',
        packageFormat: 'Portable ZIP Archive',
        assetFileName: 'VoxRack-Windows-x64.zip',
        ctaDirect: 'Download VoxRack-Windows-x64.zip',
        ctaFallback: 'View Windows Releases on GitHub',
      },
      firstLaunch: {
        mainScreenshotAlt: 'VoxRack desktop main mixer and 64-bit OLED parametric EQ screenshot',
        aiScreenshotAlt: 'VoxRack desktop AI tuning dialog',
      },
      source: {
        title: 'Build from Source with CMake',
        subtitle:
          'CMake FetchContent automatically pulls JUCE 8.0.11 on first configure—no manual SDK wiring required.',
        requirementsTitle: 'Build Prerequisites',
        requirements: [
          'CMake >= 3.22',
          'C++20 compiler: Xcode 15+ (AppleClang) or Visual Studio 2022 (MSVC)',
          'Internet access on first configure to fetch JUCE 8.0.11',
        ],
        macosTab: 'macOS (zsh / bash)',
        windowsTab: 'Windows (PowerShell)',
        macosCommands: `cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target VoxRackTests VoxRackCLI VoxRack -j$(sysctl -n hw.ncpu)

# Run all 101 unit & concurrency tests
./build/VoxRackTests_artefacts/Release/VoxRackTests

# Launch VoxRack (bundles Contents/MacOS/voxrack-cli)
open build/VoxRack_artefacts/Release/VoxRack.app`,
        windowsCommands: `cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target VoxRackTests VoxRackCLI VoxRack --parallel

# Run all 101 unit & concurrency tests
.\\build\\VoxRackTests_artefacts\\Release\\VoxRackTests.exe`,
        asioTitle: 'Optional Windows ASIO Backend',
        asioDescription:
          'If you have downloaded the Steinberg ASIO SDK locally, pass its path at configure time to enable native ASIO support:',
        asioCommand: 'cmake -B build -DVOXRACK_ASIO_SDK_DIR="C:/path/to/asiosdk"',
        copyButton: 'Copy Commands',
        copiedButton: 'Copied',
      },
    },
    faq: {
      eyebrow: 'FREQUENTLY ASKED QUESTIONS',
      title: 'Technical & Setup FAQ',
      subtitle: 'Everything you need to know about hardware direct monitoring, dual-device clock sync, plugin scanning, and stem alignment.',
      items: [
        {
          question: 'How do I avoid double-monitoring echo if my audio interface has hardware direct monitoring?',
          answer:
            'Toggle off "Software Ear-Return" in VoxRack’s top bar. It mutes only your vocal and vocal FX on the headphone Monitor Bus—eliminating comb-filtered double echo—while keeping backing tracks audible in your headphones and sending the full wet vocal + BGM mix to OBS.',
        },
        {
          question: 'Why don’t I need to create a macOS Multi-Output or Aggregate Device for streaming?',
          answer:
            'VoxRack bridges your Primary Monitor device (headphones) and Secondary Stream device (BlackHole 2ch or VB-Cable) internally via a lock-free DriftCompensatedFifo and PI adaptive clock-drift resampler, absorbing sample-clock skew automatically.',
        },
        {
          question: 'Can a buggy third-party VST3 or AU plugin freeze startup or crash my live stream?',
          answer:
            'Plugins run in the VoxRack process and a faulty plugin can still crash the app. After a scan crashes, VoxRack can skip the offending plugin on the next launch. Test your chain before going live.',
        },
        {
          question: 'Are the 3 recorded WAV stems (Dry, Wet, Mix) automatically aligned for DAW post-production?',
          answer:
            'Yes. VoxRack queries total latency across all active third-party plugins (up to 16,384 samples) and applies sample-accurate Plugin Delay Compensation (PDC) to the Pre-FX *_dry.wav stem and BGM bus so *_dry.wav, *_wet.wav, and *_mix.wav line up down to the sample.',
        },
        {
          question: 'How does VoxRack handle single-channel USB microphones, and what license does it use?',
          answer:
            'Many USB microphones and 1-preamp interfaces output vocal audio on Channel 1 only. VoxRack enables Mono-to-Stereo centering by default so your voice sits dead-center in both headphones and stereo streams. VoxRack is free software under the GNU AGPLv3 license.',
        },
      ],
    },
    footer: {
      tagline:
        'Cross-platform real-time vocal rack, dual-bus broadcast mixer, and sample-accurate multi-stem recorder.',
      licenseBadge: 'GNU AGPL v3.0 Open Source',
      licenseNotice:
        'Released under the GNU Affero General Public License v3.0 (AGPL-3.0-or-later). All C++20 source code, DSP modules, and automated tests are open and auditable.',
      juceNotice: 'Built with JUCE 8 (8.0.11) under JUCE AGPLv3 open-source terms.',
      vstNotice: 'VST is a registered trademark of Steinberg Media Technologies GmbH.',
      links: {
        releases: 'Releases',
        actions: 'CI Builds (Actions)',
        sourceCode: 'GitHub Repository',
        issues: 'Issue Tracker',
        license: 'AGPLv3 License',
      },
      copyright: '© 2026 VoxRack Contributors. Open-Source Pro-Audio Software.',
    },
  },
};
