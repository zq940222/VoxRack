import { CONSOLE_PRESETS, type ConsoleScenePreset } from './eqMath';

export type Profile = ConsoleScenePreset['id'];
export type PreviewSettings = Pick<
  ConsoleScenePreset,
  'bands' | 'hpfHz' | 'eqEnabled' | 'compEnabled' | 'reverbEnabled' | 'delayEnabled'
>;

export function peaks(buffer: AudioBuffer): number[] {
  const samples = buffer.getChannelData(0);
  const bars = Array<number>(112).fill(0);
  for (let i = 0; i < samples.length; i++) {
    const index = Math.floor((i * bars.length) / samples.length);
    bars[index] = Math.max(bars[index], Math.abs(samples[i]));
  }
  const peak = Math.max(0.001, ...bars);
  return bars.map((value) => Math.sqrt(value / peak));
}

// The browser previews a subset of the rack. The same graph measures each factory
// profile offline and plays the live EQ, so A/B does not restart the source.
function chain(ctx: BaseAudioContext, source: AudioNode, initial: PreviewSettings) {
  const output = ctx.createGain();
  const highpass = ctx.createBiquadFilter();
  highpass.type = 'highpass';
  highpass.Q.value = -3.01;
  source.connect(highpass);
  let tail: AudioNode = highpass;
  const bands = initial.bands.map((band) => {
    const node = ctx.createBiquadFilter();
    node.type =
      band.id === 'lowShelf' ? 'lowshelf' : band.id === 'highShelf' ? 'highshelf' : 'peaking';
    node.Q.value = band.q;
    tail.connect(node);
    tail = node;
    return node;
  });
  const compressor = ctx.createDynamicsCompressor();
  compressor.threshold.value = -23;
  compressor.knee.value = 10;
  compressor.attack.value = 0.006;
  compressor.release.value = 0.15;
  tail.connect(compressor);
  compressor.connect(output);

  // Short, decaying reflections and a separate slapback tap.
  function send(node: AudioNode) {
    const level = ctx.createGain();
    compressor.connect(node).connect(level).connect(output);
    return level.gain;
  }
  const room = ctx.createConvolver();
  const impulse = ctx.createBuffer(1, Math.ceil(ctx.sampleRate * 0.85), ctx.sampleRate);
  const samples = impulse.getChannelData(0);
  let seed = 23;
  for (let i = 0; i < samples.length; i++) {
    seed = Math.imul(seed, 16807) >>> 0;
    samples[i] = (seed / 2147483648 - 1) * (1 - i / samples.length) ** 4;
  }
  room.buffer = impulse;
  const reverb = send(room);
  const echo = ctx.createDelay();
  echo.delayTime.value = 0.19;
  const delay = send(echo);

  function update(s: PreviewSettings, instant = false) {
    function set(param: AudioParam, value: number) {
      if (instant) param.value = value;
      else param.setTargetAtTime(value, ctx.currentTime, 0.012);
    }
    set(highpass.frequency, s.eqEnabled ? s.hpfHz : 0);
    bands.forEach((node, i) => {
      set(node.frequency, Math.min(s.bands[i].freqHz, ctx.sampleRate / 2 - 1));
      set(node.gain, s.eqEnabled ? s.bands[i].gainDb : 0);
    });
    set(compressor.ratio, s.compEnabled ? 3 : 1);
    set(reverb, s.reverbEnabled ? 0.19 : 0);
    set(delay, s.delayEnabled ? 0.14 : 0);
  }
  update(initial, true);
  return { output, update };
}

function energy(buffer: AudioBuffer) {
  let sum = 0;
  for (let channel = 0; channel < buffer.numberOfChannels; channel++) {
    const data = buffer.getChannelData(channel);
    for (const value of data) sum += value * value;
  }
  return sum;
}

async function measure(buffer: AudioBuffer, profile: Profile) {
  const ctx = new OfflineAudioContext(buffer.numberOfChannels, buffer.length, buffer.sampleRate);
  const source = ctx.createBufferSource();
  source.buffer = buffer;
  chain(ctx, source, CONSOLE_PRESETS[profile]).output.connect(ctx.destination);
  source.start();
  const processed = await ctx.startRendering();
  // Match RMS, bounding the correction for silence and very quiet inputs.
  return Math.min(2, Math.sqrt(energy(buffer) / Math.max(energy(processed), 1e-9)));
}

export function createPlayer(ctx: AudioContext, buffer: AudioBuffer) {
  const source = ctx.createBufferSource();
  source.buffer = buffer;
  source.loop = true;
  const wet = chain(ctx, source, CONSOLE_PRESETS.talk);
  // Keep compressor lookahead aligned on both paths even during crossfades.
  const dry = ctx.createDynamicsCompressor();
  dry.ratio.value = 1;
  const dryLevel = ctx.createGain();
  const wetLevel = ctx.createGain();
  const limiter = ctx.createDynamicsCompressor();
  limiter.threshold.value = -4;
  limiter.knee.value = 0;
  limiter.ratio.value = 20;
  limiter.attack.value = 0.001;
  source.connect(dry).connect(dryLevel).connect(limiter);
  wet.output.connect(wetLevel).connect(limiter);
  limiter.connect(ctx.destination);
  dryLevel.gain.value = wetLevel.gain.value = 0;
  const levels = new Map<Profile, Promise<number>>();
  let profile: Profile | undefined;
  let before = false;
  let factor = 1;
  let started = 0;

  function mix() {
    dryLevel.gain.setTargetAtTime(before ? 0.8 : 0, ctx.currentTime, 0.009);
    wetLevel.gain.setTargetAtTime(before ? 0 : 0.8 * factor, ctx.currentTime, 0.009);
  }

  return {
    start() {
      started = ctx.currentTime;
      source.start();
    },
    position: () => ((ctx.currentTime - started) % buffer.duration) / buffer.duration,
    update(next: Profile, settings: PreviewSettings, bypass: boolean) {
      before = bypass;
      wet.update(settings);
      if (next !== profile) {
        profile = next;
        factor = 1;
        if (!levels.has(next))
          levels.set(
            next,
            measure(buffer, next).catch(() => 1)
          );
        void levels.get(next)!.then((value) => {
          if (profile === next && ctx.state !== 'closed') {
            factor = value;
            mix();
          }
        });
      }
      mix();
    },
  };
}
