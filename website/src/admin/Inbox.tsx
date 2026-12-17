import { useEffect, useState } from 'react';
import { ArchiveRestore, ArrowLeft, Bug, Check, ChevronLeft, ChevronRight, Inbox as Tray,
  Lightbulb, MessageSquareText, RefreshCw, Search, ShieldBan } from 'lucide-react';
import { AdminError, categories, request, sources, statuses, type Report, type Results, type Status } from './api';

const initial = { query: '', status: '', source: '', category: '', spam: false, page: 1 };
const icons = { bug: Bug, feature: Lightbulb, other: MessageSquareText };
const time = (utc: string) => new Date(utc.replace(' ', 'T') + 'Z').toLocaleString('zh-CN', {
  month: '2-digit', day: '2-digit', year: 'numeric', hour: '2-digit', minute: '2-digit', hour12: false,
});
function options(values: Record<string, string>) {
  return Object.entries(values).map(([key, label]) => <option key={key} value={key}>{label}</option>);
}

export function Inbox({ onExpire }: { onExpire: () => void }) {
  const [filters, setFilters] = useState(initial);
  const [search, setSearch] = useState('');
  const [data, setData] = useState<Results>();
  const [selected, setSelected] = useState('');
  const [loading, setLoading] = useState(true);
  const [saving, setSaving] = useState(false);
  const [error, setError] = useState('');
  const [notice, setNotice] = useState('');
  const [dirty, setDirty] = useState(false);
  const report = data?.rows.find(r => r.id === selected) ?? data?.rows[0];
  const pages = data ? Math.ceil(data.total / data.size) : 0;

  function fail(err: unknown) {
    if (err instanceof AdminError && err.status === 401) return onExpire();
    setError(err instanceof AdminError ? err.message : '连接失败，请检查网络并重试。');
  }

  useEffect(() => {
    const controller = new AbortController();
    setLoading(true);
    setError('');
    request<Results>('list', filters, controller.signal).then(result => {
      if (controller.signal.aborted) return;
      if (!result.rows.length && filters.page > 1) {
        setFilters({ ...filters, page: Math.max(1, Math.ceil(result.total / result.size)) });
        return;
      }
      setData(result);
      setSelected(id => result.rows.some(row => row.id === id) ? id : '');
    }).catch(err => {
      if (!controller.signal.aborted) { setData(undefined); fail(err); }
    }).finally(() => { if (!controller.signal.aborted) setLoading(false); });
    return () => controller.abort();
  }, [filters]);

  function discard() {
    if (dirty && !window.confirm('有尚未保存的修改，确认放弃吗？')) return false;
    setDirty(false);
    setError('');
    setNotice('');
    return true;
  }

  function change(patch: Partial<typeof filters>) {
    if (!discard()) return;
    if (patch.query !== undefined) setSearch(patch.query);
    setSelected('');
    setData(undefined);
    setFilters({ ...filters, page: 1, ...patch });
  }

  async function save(status: Status, note: string, spam: boolean) {
    if (!report || saving || loading) return;
    setSaving(true);
    setNotice('');
    setError('');
    try {
      await request('update', { id: report.id, revision: report.revision, status, note, spam });
      setDirty(false);
      setNotice(spam !== filters.spam ? (spam ? '已移入垃圾箱' : '已恢复到收件箱') : '修改已保存');
      setFilters({ ...filters });
    } catch (err) { fail(err); }
    finally { setSaving(false); }
  }

  const counts = data?.counts;
  const total = Object.keys(statuses).reduce((n, s) => n + (counts?.[s as Status] ?? 0), 0);
  const busy = saving || loading;
  return (
    <main className="frame inbox">
      <div className="heading">
        <h1>{filters.spam ? '垃圾箱' : '反馈收件箱'}</h1>
        <button onClick={() => change({ ...initial, spam: !filters.spam })} disabled={busy}>
          {filters.spam ? <><Tray size={17} />收件箱 {total}</> : <><ShieldBan size={17} />垃圾箱 {counts?.spam ?? 0}</>}
        </button>
        <button aria-label="刷新" onClick={() => change(filters)} disabled={busy}><RefreshCw size={16} /></button>
      </div>
      {!filters.spam && <nav aria-label="处理状态">
        {Object.entries({ '': '全部', ...statuses }).map(([key, label]) =>
          <button key={key} aria-pressed={filters.status === key} disabled={busy}
            onClick={() => change({ status: key })}>{label}
            <span>{key ? counts?.[key as Status] ?? 0 : total}</span>
          </button>)}
      </nav>}
      <form className="filters" onSubmit={e => { e.preventDefault(); change({ query: search.trim() }); }}>
        <div className="search"><Search size={17} />
          <input type="search" aria-label="搜索反馈" value={search} maxLength={120}
            placeholder="搜索编号、内容、联系方式或备注" onChange={e => setSearch(e.target.value)} />
          <button disabled={busy}>搜索</button>
        </div>
        <select aria-label="反馈类型" disabled={busy} value={filters.category}
          onChange={e => change({ category: e.target.value })}>
          <option value="">全部类型</option>{options(categories)}
        </select>
        <select aria-label="反馈来源" disabled={busy} value={filters.source}
          onChange={e => change({ source: e.target.value })}>
          <option value="">全部来源</option>{options(sources)}
        </select>
        <button type="button" disabled={busy} onClick={() => change({ ...initial, spam: filters.spam })}>重置</button>
      </form>
      {error && <p role="alert">{error}</p>}
      {notice && <p role="status"><Check size={16} />{notice}</p>}
      {loading && !data && <p className="empty">正在读取反馈…</p>}
      {data && !report && <div className="panel empty"><Tray size={34} />
        <h2>{filters.query || filters.category || filters.status || filters.source
          ? '没有符合筛选条件的反馈' : filters.spam ? '垃圾箱是空的' : '暂无反馈'}</h2>
      </div>}
      {data && report && <div className="split" data-detail={!!selected}>
        <section className="panel queue" aria-label="反馈列表">
          <div className="pagination">
            <span>共 {data.total} 条</span>
            <button aria-label="上一页" disabled={busy || filters.page <= 1}
              onClick={() => change({ page: filters.page - 1 })}><ChevronLeft size={16} /></button>
            {filters.page} / {pages}
            <button aria-label="下一页" disabled={busy || filters.page >= pages}
              onClick={() => change({ page: filters.page + 1 })}><ChevronRight size={16} /></button>
          </div>
          <div className="entries">
            {data.rows.map(row => {
              const Icon = icons[row.category];
              return <button className="entry" key={row.id} aria-pressed={report.id === row.id} disabled={busy}
                onClick={() => {
                  if (report.id === row.id || discard()) { setSelected(row.id); setNotice(''); }
                }}>
                <span className={'meta ' + row.category}><Icon size={15} />{categories[row.category]}
                  <small>{time(row.created_at)}</small>
                </span>
                <strong>{row.title}</strong>
                <span className="meta">{sources[row.source]}<span className={'dot ' + row.status} />{statuses[row.status]}</span>
              </button>;
            })}
          </div>
        </section>
        <article className="panel detail">
          <button className="back" disabled={busy} onClick={() => { change(filters) }}>
            <ArrowLeft size={16} />返回列表
          </button>
          <div className="meta">{categories[report.category]} · {sources[report.source]} · {time(report.created_at)}</div>
          <h2>{report.title}</h2>
          <code>#{report.id}</code>
          <p className="message">{report.details}</p>
          <dl>
            <dt>使用环境</dt><dd>{report.environment || '未填写'}</dd>
            <dt>联系方式</dt><dd>{report.contact || '未填写'}</dd>
          </dl>
          <Editor key={report.id + report.revision} report={report} spam={filters.spam}
            disabled={busy} onSave={save} onDirty={setDirty} />
        </article>
      </div>}
    </main>
  );
}

function Editor({ report, spam, disabled, onSave, onDirty }: {
  report: Report; spam: boolean; disabled: boolean;
  onSave: (status: Status, note: string, spam: boolean) => void; onDirty: (dirty: boolean) => void;
}) {
  const [status, setStatus] = useState(report.status);
  const [note, setNote] = useState(report.note);
  const dirty = status !== report.status || note !== report.note;
  useEffect(() => {
    onDirty(dirty);
    if (!dirty) return;
    const prevent = (e: BeforeUnloadEvent) => e.preventDefault();
    window.addEventListener('beforeunload', prevent);
    return () => window.removeEventListener('beforeunload', prevent);
  }, [dirty, onDirty]);
  return (
    <fieldset disabled={disabled}>
      <label>处理状态<select value={status} onChange={e => setStatus(e.target.value as Status)}>
        {options(statuses)}
      </select></label>
      <label>内部备注<textarea rows={4} value={note} placeholder="记录复现结果、修复版本或后续安排" maxLength={2000}
        onChange={e => setNote(e.target.value)} /></label>
      {report.updated_at && <small>上次更新于 {time(report.updated_at)}</small>}
      <div className="actions">
        <button onClick={() => {
          if (spam || window.confirm('移入垃圾箱后，将拦截标题和正文相同的反馈。可在垃圾箱恢复。')) onSave(status, note, !spam);
        }}>{spam ? <><ArchiveRestore size={16} />恢复反馈</> : <><ShieldBan size={16} />标记垃圾</>}</button>
        <button className="primary" disabled={!dirty} onClick={() => onSave(status, note, spam)}>保存修改</button>
      </div>
    </fieldset>
  );
}
