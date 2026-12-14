export function App() {
  return (
    <div className="min-h-screen bg-studio-grid text-slate-100 flex items-center justify-center p-6">
      <main className="studio-panel rounded-2xl px-8 py-10 max-w-xl w-full text-center">
        <div className="inline-flex items-center gap-2.5 px-3 py-1 rounded-full glass-border bg-white/[0.03] text-xs studio-readout text-sky-300 mb-5">
          <span className="h-2 w-2 rounded-full led-cyan" aria-hidden="true" />
          <span>STUDIO CONSOLE READY</span>
        </div>
        <div className="flex items-center justify-center gap-3 mb-3">
          <img
            src="./icon.png"
            alt="VoxRack Logo"
            width={40}
            height={40}
            className="h-10 w-10 rounded-xl shadow-lg"
          />
          <h1 className="text-3xl font-bold tracking-tight text-white">VoxRack</h1>
        </div>
        <p className="text-sm text-slate-400">
          跨平台实时人声机架调音台 · Real-Time Vocal Rack &amp; Live Mixer
        </p>
      </main>
    </div>
  );
}

export default App;
