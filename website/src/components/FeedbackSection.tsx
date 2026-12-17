import { Bug, CheckCircle2, Lightbulb, LockKeyhole, MessageSquareText, Send } from 'lucide-react';
import { useEffect, useRef, useState, type FormEvent } from 'react';
import { useI18n } from '../i18n/I18nContext';

const categories = [
  { value: 'bug', icon: Bug, zh: '报告 Bug', en: 'Report a bug',
    hint: { zh: '做了哪些操作？预期和实际结果分别是什么？能否重复出现？',
      en: 'What steps reproduce the problem? What did you expect, and what happened instead?' } },
  { value: 'feature', icon: Lightbulb, zh: '功能需求', en: 'Request a feature',
    hint: { zh: '想在哪个场景下使用这个功能？现在遇到了什么困难？',
      en: 'When would you use this feature? What gets in your way today?' } },
  { value: 'other', icon: MessageSquareText, zh: '意见建议', en: 'Other feedback',
    hint: { zh: '有哪些体验可以改进？欢迎分享具体例子。', en: 'What could we improve? An example helps.' } },
];

export function FeedbackSection() {
  const { lang } = useI18n();
  const zh = lang === 'zh';
  const [category, setCategory] = useState(categories[0]);
  const [sending, setSending] = useState(false);
  const [error, setError] = useState('');
  const [receipt, setReceipt] = useState('');
  const requestId = useRef('');

  useEffect(() => {
    if (location.hash === '#feedback') document.getElementById('feedback')?.scrollIntoView();
  }, []);

  async function submit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    if (sending) return;
    const fields = new FormData(event.currentTarget);
    const field = (name: string) => String(fields.get(name) ?? '').trim();
    const title = field('title');
    const details = field('details');
    if (!title || !details) {
      setError(zh ? '请填写标题和详细描述。' : 'Enter a title and a description.');
      return;
    }

    setSending(true);
    setError('');
    const controller = new AbortController();
    const timer = window.setTimeout(() => controller.abort(), 15000);
    try {
      requestId.current ||= crypto.randomUUID().replaceAll('-', '');
      const endpoint = location.origin === 'https://zq940222.github.io'
        ? 'https://voxrack.qzai.org/api/feedback' : '/api/feedback';
      const response = await fetch(endpoint, {
        method: 'POST', headers: { 'Content-Type': 'application/json' },
        credentials: 'omit', redirect: 'error', signal: controller.signal,
        body: JSON.stringify({
          requestId: requestId.current, source: 'website', category: category.value,
          title, details, company: field('company'), environment: field('environment'), contact: field('contact'),
        }),
      });
      if (response.status === 400) {
        setError(zh ? '请检查内容，减少重复链接并用文字描述问题。' : 'Check your feedback. Include a description and remove excessive links.');
        return;
      }
      if (response.status === 429) {
        setError(zh ? '请勿重复提交。如需再次提交，请在 10 分钟后重试。' : 'Too many submissions. Try again in 10 minutes.');
        return;
      }
      const result = await response.json();
      if (!response.ok || typeof result?.id !== 'string' || !/^[0-9A-F]{16}$/.test(result.id))
        throw new Error('Missing receipt');
      setReceipt(result.id);
      requestId.current = '';
    } catch {
      setError(zh ? '未收到提交确认，内容已保留在本页。请稍后重试。'
        : 'No confirmation received. Your draft is still here. Please try again.');
    } finally {
      window.clearTimeout(timer);
      setSending(false);
    }
  }

  return (
    <section className="wrap block-section" id="feedback" aria-labelledby="feedback-title">
      <div>
        <h2 id="feedback-title">{zh ? '用户反馈' : 'Feedback'}</h2>
        <p className="section-lead">{zh ? '发现问题，或有想用的新功能？告诉我们，帮助改进 VoxRack。'
          : 'Found a problem or missing a feature? Tell us how we can improve VoxRack.'}</p>
        <p className="feedback-privacy"><LockKeyhole size={17} aria-hidden />
          {zh ? '无需登录。反馈仅供维护团队查看，请勿填写密码、密钥或配对码。'
            : 'No sign-in required. Only the maintainers can read your feedback. Leave out passwords, keys and pairing codes.'}
        </p>
      </div>
      {receipt ? (
        <div className="studio-panel feedback-receipt" role="status">
          <CheckCircle2 size={32} aria-hidden />
          <h3>{zh ? '已收到，谢谢你的反馈！' : 'Thanks for your feedback!'}</h3>
          <p>{zh ? '反馈编号' : 'Reference'} <code>{receipt}</code></p>
          <button className="action" onClick={() => setReceipt('')}>{zh ? '再写一条' : 'Send another'}</button>
        </div>
      ) : (
        <form className="studio-panel" onSubmit={submit}>
          <fieldset disabled={sending}>
            <legend className="sr-only">{zh ? '反馈类型' : 'Feedback type'}</legend>
            <input name="company" aria-hidden="true" tabIndex={-1} autoComplete="off" hidden />
            <div className="feedback-categories">
              {categories.map(item => (
                <button key={item.value} type="button" aria-pressed={category === item}
                  onClick={() => setCategory(item)}>
                  <item.icon size={17} aria-hidden />{item[lang]}
                </button>
              ))}
            </div>
            <label>{zh ? '标题' : 'Title'}
              <input name="title" required maxLength={120} placeholder={zh ? '一句话概括' : 'A short summary'} />
            </label>
            <label>{zh ? '详细描述' : 'Description'}
              <textarea name="details" required maxLength={4000} rows={5} placeholder={category.hint[lang]} />
            </label>
            <div className="feedback-extras">
              <label>{zh ? '使用环境（选填）' : 'Environment (optional)'}
                <input name="environment" maxLength={160} placeholder={zh ? '系统、版本、声卡或浏览器' : 'OS, version, device or browser'} />
              </label>
              <label>{zh ? '联系方式（选填）' : 'Contact (optional)'}
                <input name="contact" maxLength={160} placeholder={zh ? '如需回复，可留邮箱' : 'Email for follow-up'} />
              </label>
            </div>
            {error && <p role="alert">{error}</p>}
            <button className="action primary" type="submit"><Send size={16} aria-hidden />
              {sending ? (zh ? '提交中…' : 'Sending…') : (zh ? '提交反馈' : 'Send feedback')}
            </button>
          </fieldset>
        </form>
      )}
    </section>
  );
}
