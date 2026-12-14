export type Lang = 'zh' | 'en';

export type BentoAccent = 'cyan' | 'emerald' | 'violet' | 'amber' | 'crimson';

export interface TelemetrySpecItem {
  value: string;
  label: string;
  detail: string;
}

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
    eyebrow: string;
    titlePrefix: string;
    titleHighlight: string;
    titleSuffix: string;
    subtitle: string;
    downloadMac: string;
    downloadWindows: string;
    downloadGeneric: string;
    exploreConsole: string;
    viewGithub: string;
    osRecommendedPrefix: string;
    directAssetReady: string;
    releasesFallbackHint: string;
    ciArtifactsLink: string;
    allPlatformsAnchor: string;
    specs: [TelemetrySpecItem, TelemetrySpecItem, TelemetrySpecItem, TelemetrySpecItem];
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
    eyebrow: string;
    title: string;
    subtitle: string;
    recommendedBadge: string;
    directDownloadBadge: string;
    releasePageBadge: string;
    ciFallbackPrefix: string;
    ciFallbackLink: string;
    ciFallbackSuffix: string;
    macos: PlatformDownloadCardTranslation;
    windows: PlatformDownloadCardTranslation;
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
        '基于 C++20 与 JUCE 8 构建的低延迟实时人声机架调音台：内置 64 位 RBJ 参量均衡与动态效果链、VST3/AU 插件宿主、监听/直播双母线隔离路由与 PDC 对齐三轨录音。',
    },
    nav: {
      brand: 'VoxRack',
      editionBadge: 'C++20 · JUCE 8',
      console: '交互调音台',
      features: '核心特性',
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
      eyebrow: 'C++20 · JUCE 8 · 64-BIT RBJ DSP · VST3 / AU HOST',
      titlePrefix: '录音室级实时人声机架，',
      titleHighlight: '为直播与翻唱而生',
      titleSuffix: '',
      subtitle:
        '砍掉传统重型 DAW 的冗余音序负担，专注于无锁超低延迟监听、64 位双精度内置人声效果链、第三方 VST3/AU 崩溃隔离机架、监听/直播双母线时钟桥接，以及采样级 PDC 对齐三轨同步录音。',
      downloadMac: '下载 macOS 安装包 (.dmg)',
      downloadWindows: '下载 Windows 免安装版 (.zip)',
      downloadGeneric: '获取最新发行版',
      exploreConsole: '试玩交互式调音台',
      viewGithub: 'GitHub 源码',
      osRecommendedPrefix: '已为你匹配当前系统',
      directAssetReady: 'GitHub Release 直链就绪',
      releasesFallbackHint: '亦可前往 GitHub Actions 获取每次提交的最新自动构建产物',
      ciArtifactsLink: '查看 CI 构建包 (Actions)',
      allPlatformsAnchor: '查看全部平台与源码编译 →',
      specs: [
        {
          value: 'Wait-Free',
          label: '无锁音频引擎',
          detail: 'CoreAudio / WASAPI / 可选 ASIO 零分配回调',
        },
        {
          value: '64-Bit',
          label: '双精度 RBJ 滤波',
          detail: 'HPF + 4 段参量均衡与动态链',
        },
        {
          value: 'Dual-Bus',
          label: '监听/推流隔离',
          detail: '内置 PI 自适应时钟漂移重采样桥接',
        },
        {
          value: '3-Stem',
          label: '24-Bit PDC 同录',
          detail: '干声 / 湿声 / 混音自动采样级对齐',
        },
      ],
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
        crashGuardBadge: 'DeadMansPedal 崩溃隔离',
        crossfadeNote: '20 ms 无爆音交叉淡入淡出热切换',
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
        earReturnHint: '声卡开启硬件直通监听时可一键关闭软件耳返，绝不影响伴奏与直播推流！',
        streamBusTitle: '直播推流母线 (Stream Out)',
        limiterBadge: '-1.0 dBFS 防爆限制器',
        recorderTitle: '24-Bit 三轨同录',
        pdcBadge: 'PDC 自动延迟补偿',
        stemsLabel: 'dry / wet / mix .wav',
      },
    },
    features: {
      eyebrow: 'STUDIO-GRADE ARCHITECTURE',
      title: '专为实时人声打造的六大核心引擎模块',
      subtitle:
        '每一个模块均围绕直播间与家庭录音室的真实痛点设计：不卡顿、不爆音、不惧劣质插件崩溃、无需折腾系统聚合声卡。',
      cards: [
        {
          id: 'engine',
          accent: 'cyan',
          badge: 'REAL-TIME ENGINE',
          title: '无锁零分配低延迟音频引擎',
          subtitle: 'CoreAudio · WASAPI · 可选 ASIO',
          description:
            '音频线程全程采用 Wait-Free SPSC 队列与无锁状态槽同步，严禁任何堆内存分配、互斥锁或磁盘阻塞 I/O，连续数小时高强度直播依然稳如硬件调音台。',
          highlights: [
            '原生对接 macOS CoreAudio 与 Windows WASAPI / ASIO',
            '单声道 USB 麦克风自动居中扩展为双声道立体声',
            '44 项自动化 DSP 单元测试与多线程压力测试护航',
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
            '压缩器与补偿增益内置 20 ms 平滑过渡，拧旋钮绝无拉链杂音',
            '双母线独立 -1.0 dBFS 砖墙限制器，飙高音或连麦互动不破音',
          ],
        },
        {
          id: 'hosting',
          accent: 'violet',
          badge: 'VST3 & AU HOST',
          title: '第三方 VST3 / AU 插件挂载与崩溃隔离',
          subtitle: 'DeadMansPedal 黑名单保护 + 无锁热插拔',
          description:
            '支持挂载 Auto-Tune、FabFilter、Waves、Valhalla 等行业标准效果器；内置崩溃哨兵机制，扫描遇到损坏插件自动拉黑跳过，绝不拖垮主程序启动。',
          highlights: [
            '双平台支持 VST3，macOS 原生额外支持 Audio Unit (AU)',
            '一键呼出原生插件 GUI 窗口、单槽位 Bypass 与自由拖拽排序',
            '切换插件链自动执行 RCU 无锁快照交换与 20 ms 无爆音交叉淡化',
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
          '物理声卡与虚拟声卡各自拥有独立时钟源，直接硬连极易在直播半小时后出现缓冲区欠载爆音。VoxRack 通过无锁 FIFO + 比例积分（PI）控制器实时微调重采样比率，持久保持极低延迟与零爆音同步。',
      },
    },
    download: {
      eyebrow: 'DOWNLOAD & BUILD FROM SOURCE',
      title: '免费开源下载，跨平台即刻开唱',
      subtitle:
        '基于 GNU AGPLv3 协议完全开源，无订阅付费墙、无账号登录绑架、无后台遥测追踪。自动检测当前系统，优先提供最新 Release 安装包直链。',
      recommendedBadge: '当前系统推荐',
      directDownloadBadge: '直链安装包',
      releasePageBadge: 'GitHub Releases',
      ciFallbackPrefix: '每次代码提交均通过 GitHub Actions 自动编译并运行全套 44 项测试，你也可以直接前往 ',
      ciFallbackLink: 'GitHub Actions 构建流水线',
      ciFallbackSuffix: ' 下载最新 Artifacts 构建包。',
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
cmake --build build --config Release --target VoxRackTests VoxRack -j$(sysctl -n hw.ncpu)

# 运行 44 项自动化单元测试
./build/VoxRackTests_artefacts/Release/VoxRackTests

# 启动应用
open build/VoxRack_artefacts/Release/VoxRack.app`,
        windowsCommands: `cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target VoxRackTests VoxRack --parallel

# 运行 44 项自动化单元测试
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
      subtitle: '关于硬件监听防回声、虚拟声卡桥接、插件防崩溃与后期多轨对齐的核心细节。',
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
            'VoxRack 实现了 DeadMansPedal 崩溃哨兵黑名单机制：扫描插件时若某个插件引发异常崩溃，下次启动会自动将其记入隔离黑名单并跳过扫描；运行期切换或旁通插件槽位均采用无锁 RCU 快照交换与 20 ms 交叉淡化，保障音频流稳定不断连。',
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
      eyebrow: 'C++20 · JUCE 8 · 64-BIT RBJ DSP · VST3 / AU HOST',
      titlePrefix: 'Studio-Grade Real-Time Vocal Rack ',
      titleHighlight: 'Built for Live Streaming & Recording',
      titleSuffix: '',
      subtitle:
        'Strip away heavy DAW sequencing bloat. VoxRack delivers wait-free low-latency vocal monitoring, a 64-bit built-in vocal DSP chain, crash-isolated VST3/AU plugin hosting, drift-compensated dual-bus OBS routing, and sample-accurate 3-stem WAV recording.',
      downloadMac: 'Download for macOS (.dmg)',
      downloadWindows: 'Download for Windows (.zip)',
      downloadGeneric: 'Download Latest Release',
      exploreConsole: 'Try Interactive Console',
      viewGithub: 'View on GitHub',
      osRecommendedPrefix: 'Detected & matched for your OS',
      directAssetReady: 'Direct GitHub Release binary ready',
      releasesFallbackHint: 'Every commit is also built & tested automatically via GitHub Actions',
      ciArtifactsLink: 'Browse CI Build Artifacts',
      allPlatformsAnchor: 'All platforms & CMake source build →',
      specs: [
        {
          value: 'Wait-Free',
          label: 'Lock-Free Audio Thread',
          detail: 'Zero-allocation CoreAudio, WASAPI & optional ASIO',
        },
        {
          value: '64-Bit',
          label: 'Double-Precision RBJ',
          detail: 'Butterworth HPF + 4-band parametric EQ & dynamics',
        },
        {
          value: 'Dual-Bus',
          label: 'Monitor / Stream Split',
          detail: 'PI adaptive clock-drift resampler across devices',
        },
        {
          value: '3-Stem',
          label: '24-Bit PDC Recorder',
          detail: 'Sample-aligned Dry, Wet & Full Mix WAV stems',
        },
      ],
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
      title: 'Six Core Systems Engineered for Live Vocalists',
      subtitle:
        'Every subsystem is purpose-built for zero-glitch live streaming, karaoke covers, podcasting, and multi-stem vocal tracking—without DAW complexity.',
      cards: [
        {
          id: 'engine',
          accent: 'cyan',
          badge: 'REAL-TIME ENGINE',
          title: 'Wait-Free Zero-Allocation Audio Engine',
          subtitle: 'CoreAudio · WASAPI · Optional ASIO',
          description:
            'The real-time audio callback runs 100% wait-free with lock-free SPSC queues and triple-slot atomic parameter exchange—zero heap allocations, zero mutexes, and zero blocking disk I/O.',
          highlights: [
            'Native macOS CoreAudio and Windows WASAPI (plus compile-time ASIO)',
            'Automatic Mono-to-Stereo centering for single-capsule USB & XLR interfaces',
            'Verified by 44 automated DSP, concurrency, and engine stress tests',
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
          title: 'Third-Party VST3 / AU Rack with Crash Isolation',
          subtitle: 'DeadMansPedal Scanner + Click-Free Hot-Swaps',
          description:
            'Load your favorite Auto-Tune, FabFilter, Waves, or Valhalla plugins across 4 insert slots. Faulty plugins encountered during scanning are isolated automatically so they never block startup.',
          highlights: [
            'Cross-platform VST3 hosting plus native Audio Unit (AU) on macOS',
            'Pop-out native plugin editors, per-slot bypass, and drag-reordering',
            'Lock-free RCU chain swaps with 20 ms crossfades prevent audio clicks',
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
          'Hardware interfaces and virtual drivers run on independent clocks that inevitably drift apart over long streams. VoxRack’s lock-free FIFO and proportional-integral (PI) controller continuously micro-adjust resampling ratios for glitch-free multi-hour broadcasts.',
      },
    },
    download: {
      eyebrow: 'DOWNLOAD & BUILD FROM SOURCE',
      title: 'Free & Open-Source Desktop Downloads',
      subtitle:
        'Licensed under GNU AGPLv3 with zero subscriptions, zero sign-in walls, and zero telemetry. Automatically matched to your desktop OS with progressive GitHub Release binary resolution.',
      recommendedBadge: 'Recommended for Your OS',
      directDownloadBadge: 'Direct Binary',
      releasePageBadge: 'GitHub Releases',
      ciFallbackPrefix: 'Every push compiles and passes all 44 unit tests on GitHub Actions — grab bleeding-edge artifacts anytime from ',
      ciFallbackLink: 'GitHub Actions Workflows',
      ciFallbackSuffix: '.',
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
cmake --build build --config Release --target VoxRackTests VoxRack -j$(sysctl -n hw.ncpu)

# Run all 44 unit & concurrency tests
./build/VoxRackTests_artefacts/Release/VoxRackTests

# Launch VoxRack
open build/VoxRack_artefacts/Release/VoxRack.app`,
        windowsCommands: `cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target VoxRackTests VoxRack --parallel

# Run all 44 unit & concurrency tests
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
      subtitle: 'Everything you need to know about hardware direct monitoring, dual-device clock sync, crash-safe plugins, and stem alignment.',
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
            'VoxRack uses a DeadMansPedal crash-sentinel file during plugin scanning: if an unstable plugin crashes during scan, it is automatically blacklisted and skipped on subsequent launches. Live rack edits and bypasses use lock-free RCU swaps with 20 ms crossfades.',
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
