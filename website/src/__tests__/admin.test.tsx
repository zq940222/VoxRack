import { fireEvent, render, screen, waitFor } from '@testing-library/react';
import { afterEach, expect, it, vi } from 'vitest';
import { Inbox } from '../admin/Inbox';

afterEach(() => vi.restoreAllMocks());

it('filters the private inbox, treats submissions as text, saves a revision and handles expired sessions', async () => {
  const report = {
    id: '0123456789ABCDEF', category: 'bug', source: 'desktop', status: 'new',
    environment: 'macOS', contact: '', note: '', title: '声卡', details: '<img src=x onerror=alert(1)>',
    created_at: '2026-12-17 11:00:00', updated_at: null, revision: 0,
  };
  const list = () => Response.json({ rows: [report], counts: { new: 1 }, total: 1, size: 20 });
  const fetch = vi.spyOn(globalThis, 'fetch').mockResolvedValueOnce(list()).mockResolvedValueOnce(list())
    .mockResolvedValueOnce(Response.json({ ok: true })).mockResolvedValueOnce(new Response(null, { status: 401 }));
  const expire = vi.fn();
  render(<Inbox onExpire={expire} />);
  expect(await screen.findByText(report.details)).toBeInTheDocument();
  expect(document.querySelector('img')).toBeNull();
  fireEvent.change(screen.getByLabelText('搜索反馈'), { target: { value: '声卡' } });
  fireEvent.click(screen.getByText('搜索'));
  await screen.findByText(report.details);
  expect(fetch.mock.calls[1][0]).toBe('/api/admin');
  expect(JSON.parse(String(fetch.mock.calls[1][1]?.body))).toMatchObject({ action: 'list', query: '声卡' });
  fireEvent.change(screen.getByLabelText('内部备注'), { target: { value: '已复现' } });
  fireEvent.click(screen.getByText('保存修改'));
  await waitFor(() => expect(expire).toHaveBeenCalledOnce());
  expect(JSON.parse(String(fetch.mock.calls[2][1]?.body))).toMatchObject({
    action: 'update', revision: 0, id: report.id, note: '已复现', spam: false,
  });
});
