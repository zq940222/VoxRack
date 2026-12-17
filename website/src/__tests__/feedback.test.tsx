import { fireEvent, render, screen } from '@testing-library/react';
import { afterEach, expect, it, vi } from 'vitest';
import { FeedbackSection } from '../components/FeedbackSection';

afterEach(() => vi.restoreAllMocks());

it('keeps a private draft through errors and clears it only after receiving a valid receipt', async () => {
  const post = vi.spyOn(globalThis, 'fetch')
    .mockResolvedValueOnce(new Response('<html>Static fallback</html>'))
    .mockResolvedValueOnce(new Response('', { status: 429 }))
    .mockResolvedValueOnce(Response.json({ id: 'ABCDEF1234567890' }));
  render(<FeedbackSection />);
  const send = screen.getByRole('button', { name: '提交反馈' });
  const title = screen.getByLabelText('标题');
  const details = screen.getByLabelText('详细描述');
  fireEvent.change(title, { target: { value: '   ' } });
  fireEvent.change(details, { target: { value: '音量显示不明显' } });
  fireEvent.click(send);
  expect(post).not.toHaveBeenCalled();
  fireEvent.click(screen.getByRole('button', { name: '意见建议' }));
  fireEvent.change(title, { target: { value: ' 改进界面 ' } });
  fireEvent.click(send);
  expect(send).toBeDisabled();
  await screen.findByText(/未收到提交确认/);
  expect(details).toHaveValue('音量显示不明显');
  fireEvent.click(send);
  await screen.findByText(/请勿重复提交/);
  fireEvent.click(send);
  await screen.findByText('ABCDEF1234567890');
  expect(post).toHaveBeenCalledTimes(3);
  const [url, options] = post.mock.calls[0];
  expect(url).toBe('/api/feedback');
  expect(options?.method).toBe('POST');
  expect(JSON.parse(String(options?.body))).toEqual({
    source: 'website', category: 'other', requestId: expect.stringMatching(/^[0-9a-f]{32}$/),
    title: '改进界面', details: '音量显示不明显', environment: '', contact: '', company: '',
  });
  expect(post.mock.calls[2][1]?.body).toBe(options?.body);
  fireEvent.click(screen.getByRole('button', { name: '再写一条' }));
  expect(screen.getByLabelText('标题')).toHaveValue('');
  expect(screen.getByLabelText('详细描述')).toHaveValue('');
});
