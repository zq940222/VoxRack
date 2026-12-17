import { useEffect, useState, type FormEvent } from 'react';
import { createRoot } from 'react-dom/client';
import { AudioLines, LockKeyhole, LogOut } from 'lucide-react';
import { AdminError, request } from './api';
import { Inbox } from './Inbox';
import './style.css';

const official = location.origin === 'https://voxrack.qzai.org';
const local = ['127.0.0.1', 'localhost'].includes(location.hostname);
const brand = <div className="brand"><AudioLines size={28} />VoxRack</div>;

function Admin() {
  const [expires, setExpires] = useState(0);
  const [busy, setBusy] = useState(true);
  const [error, setError] = useState('');

  async function authenticate(action: 'session' | 'login', password?: string) {
    setError('');
    setBusy(true);
    try {
      const session = await request<{ expires: number }>(action, { password });
      setExpires(session.expires);
    } catch (err) {
      if (!(action === 'session' && err instanceof AdminError && err.status === 401))
        setError(err instanceof AdminError ? err.message : '连接失败，请检查网络。');
    } finally {
      setBusy(false);
    }
  }

  function expire() {
    setExpires(0);
    setError('登录已过期，请重新登录。');
  }

  useEffect(() => {
    void authenticate('session');
    // Recheck the server when returning from the back/forward cache.
    const restore = (e: PageTransitionEvent) => { if (e.persisted) location.reload(); };
    window.addEventListener('pageshow', restore);
    return () => window.removeEventListener('pageshow', restore);
  }, []);

  useEffect(() => {
    if (!expires) return;
    const timer = window.setTimeout(expire, Math.max(0, expires * 1000 - Date.now()));
    const logout = () => setExpires(0);
    const channel = new BroadcastChannel('vr-admin');
    channel.onmessage = logout;
    return () => { clearTimeout(timer); channel.close(); };
  }, [expires]);

  async function signOut() {
    setBusy(true);
    try {
      await request('logout');
    } catch (err) {
      if (!(err instanceof AdminError && err.status === 401)) {
        setError('退出失败，请检查网络后重试。');
        return;
      }
    } finally {
      setBusy(false);
    }
    const channel = new BroadcastChannel('vr-admin');
    channel.postMessage('logout');
    channel.close();
    setExpires(0);
    setError('');
  }

  function login(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    const form = event.currentTarget;
    void authenticate('login', String(new FormData(form).get('password')).trim());
    form.reset();
  }

  if (!expires) return (
    <main className="login">
      <form onSubmit={login} className="panel">
        {brand}
        <h1>反馈管理</h1>
        <label htmlFor="password"><LockKeyhole size={15} />管理员密码</label>
        <input type="hidden" name="username" autoComplete="username" value="owner" />
        <input id="password" type="password" name="password" required maxLength={100} aria-label="管理员密码"
          autoComplete="current-password" placeholder="输入专属密码" disabled={busy} />
        {error && <p role="alert">{error}</p>}
        <button className="primary" disabled={busy}>{busy ? '正在验证…' : '登录'}</button>
      </form>
    </main>
  );

  return (
    <>
      <header><div className="frame">{brand}<span>反馈管理</span>
        <button onClick={signOut} disabled={busy}><LogOut size={16} />退出登录</button>
      </div></header>
      {error && <p className="frame" role="alert">{error}</p>}
      <Inbox onExpire={expire} />
    </>
  );
}

createRoot(document.getElementById('root')!).render(official || local
  ? <Admin /> : <main className="login"><a href="https://voxrack.qzai.org/admin/">前往 VoxRack 官网管理反馈</a></main>);
