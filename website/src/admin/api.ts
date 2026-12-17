export const statuses = {
  new: '待处理', planned: '已计划', in_progress: '处理中', resolved: '已解决', closed: '已关闭',
};
export const categories = { bug: 'Bug', feature: '功能需求', other: '意见建议' };
export const sources = { desktop: '客户端', website: '官网' };
export type Status = keyof typeof statuses;
export interface Report {
  id: string;
  status: Status;
  category: keyof typeof categories;
  source: keyof typeof sources;
  title: string;
  details: string;
  environment: string;
  contact: string;
  created_at: string;
  updated_at: string | null;
  note: string;
  revision: number;
}
export interface Results {
  counts: Partial<Record<Status | 'spam', number>>;
  total: number;
  size: number;
  rows: Report[];
}

export class AdminError extends Error {
  constructor(public status: number) {
    super(status === 401 ? '密码不正确，请重试。' :
      status === 429 ? '登录过于频繁，请 10 分钟后重试。' :
      status === 409 ? '这条反馈有新修改。请复制未保存的备注，再刷新查看。' :
      '服务暂时不可用，请稍后重试。');
  }
}

export async function request<T>(action: string, data: object = {}, signal?: AbortSignal): Promise<T> {
  const response = await fetch('/api/admin', {
    method: 'POST', headers: { 'Content-Type': 'application/json', 'X-VoxRack-Admin': '1' },
    credentials: 'same-origin', cache: 'no-store', redirect: 'error', signal,
    body: JSON.stringify({ ...data, action }),
  });
  if (!response.ok) throw new AdminError(response.status);
  return response.json();
}
