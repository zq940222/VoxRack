import { useCallback, useEffect, useRef, useState } from 'react';

export type CopyStatus = 'idle' | 'copied' | 'unavailable';

/**
 * Copies text to the system clipboard without throwing when `navigator.clipboard`
 * is unavailable (e.g. non-HTTPS contexts, older browsers, or denied permissions).
 */
export async function safeCopyToClipboard(text: string): Promise<CopyStatus> {
  try {
    if (
      typeof navigator !== 'undefined' &&
      navigator.clipboard &&
      typeof navigator.clipboard.writeText === 'function'
    ) {
      await navigator.clipboard.writeText(text);
      return 'copied';
    }
  } catch {
    // Clipboard API rejected; fall through to legacy execCommand best-effort fallback.
  }

  try {
    if (typeof document !== 'undefined' && typeof document.execCommand === 'function') {
      const textarea = document.createElement('textarea');
      textarea.value = text;
      textarea.setAttribute('readonly', '');
      textarea.style.position = 'fixed';
      textarea.style.opacity = '0';
      document.body.appendChild(textarea);
      textarea.select();
      const succeeded = document.execCommand('copy');
      document.body.removeChild(textarea);
      if (succeeded) {
        return 'copied';
      }
    }
  } catch {
    // Ignore execCommand failures in sandboxed or headless environments.
  }

  return 'unavailable';
}

/**
 * Manages transient UI copy feedback with unmount-safe timer cleanup.
 */
export function useCopyFeedback(resetDelayMs = 2000): {
  status: CopyStatus;
  copy: (text: string) => Promise<void>;
} {
  const [status, setStatus] = useState<CopyStatus>('idle');
  const timerRef = useRef<ReturnType<typeof setTimeout> | null>(null);
  const mountedRef = useRef(true);

  useEffect(() => {
    mountedRef.current = true;
    return () => {
      mountedRef.current = false;
      if (timerRef.current !== null) {
        clearTimeout(timerRef.current);
      }
    };
  }, []);

  const copy = useCallback(
    async (text: string) => {
      const result = await safeCopyToClipboard(text);
      if (!mountedRef.current) {
        return;
      }
      setStatus(result);
      if (timerRef.current !== null) {
        clearTimeout(timerRef.current);
      }
      timerRef.current = setTimeout(() => {
        if (mountedRef.current) {
          setStatus('idle');
        }
      }, resetDelayMs);
    },
    [resetDelayMs]
  );

  return { status, copy };
}

export function getCopyStatusLabel(
  status: CopyStatus,
  lang: 'zh' | 'en',
  idleLabel: string,
  copiedLabel: string
): string {
  if (status === 'copied') {
    return copiedLabel;
  }
  if (status === 'unavailable') {
    return lang === 'zh' ? '请手动复制' : 'Copy manually';
  }
  return idleLabel;
}
