// The module's own routes (docs/device-api.md), called with the person's
// session. The bundle is served from /api/v1/modules/<namespace>/ui/ui/index.js
// and the routes are under /api/v1/modules/<namespace>/, so the base is taken
// from the bundle's own address.
const base = ((): string => {
  const path = new URL(import.meta.url).pathname;
  const cut = path.indexOf('/ui/');
  return cut > 0 ? path.slice(0, cut) : path.replace(/\/[^/]*$/, '');
})();

/** The module's namespace, the last part of that address. */
export const namespace = base.slice(base.lastIndexOf('/') + 1);

/** An answer that was not 2xx, with the problem's code and setting. */
export class Refused extends Error {
  constructor(
    readonly status: number,
    readonly code: string,
    readonly key: string,
    detail: string,
  ) {
    super(detail);
  }
}

const call = async <T>(method: string, path: string, body?: unknown, signal?: AbortSignal): Promise<T> => {
  const init: RequestInit = { method, credentials: 'same-origin', signal: signal ?? null };
  if (body instanceof Blob) {
    // A file goes as its bytes; the server stages it.
    init.body = body;
    init.headers = { 'Content-Type': 'application/octet-stream' };
  } else if (body !== undefined) {
    init.body = JSON.stringify(body);
    init.headers = { 'Content-Type': 'application/json' };
  }
  // eslint-disable-next-line no-restricted-globals
  const response = await fetch(`${base}${path}`, init);
  const text = await response.text();
  if (!response.ok) {
    let code = '';
    let key = '';
    let detail = text;
    try {
      const p = JSON.parse(text) as { code?: string; detail?: string; title?: string; params?: { key?: string } };
      code = p.code ?? '';
      key = p.params?.key ?? '';
      detail = p.detail || p.title || text;
    } catch {
      // Not JSON: the text is the message.
    }
    throw new Refused(response.status, code, key, detail);
  }
  return (text ? JSON.parse(text) : undefined) as T;
};

export interface Status {
  firmware: string;
  uptime_s: number;
  fps: number;
  mem_available_kb: number;
  rssi_dbm: number;
  ip: string;
  pictures: number;
  width: number;
  height: number;
  settings_error: string;
  settings_rev: number;
  seen_at: string;
  online: boolean;
}

export interface Settings {
  width?: number;
  height?: number;
  flip?: number;
  still_quality?: number;
  still_min_interval_ms?: number;
  still_max_clients?: number;
  still_user?: string;
  ircut?: number;
  led?: number;
  rtsp?: number;
  rtsp_fps?: number;
  rtsp_kbps?: number;
}

export interface Pairing {
  state: 'paired' | 'pending' | 'none';
  paired_at?: string;
  paired_by_you?: boolean;
  pending_expires?: string;
}

export interface Camera {
  id: string;
  name: string;
  firmware: string;
  first_seen: string;
  last_seen: string;
  settings_rev: number;
  settings: Settings;
  password_pending: boolean;
  password_set_at?: string;
  live: Status | null;
  update?: UpdateView;
  /** Own address of a camera asking to be paired, for the link to its picture. */
  address?: string;
  pairing: Pairing;
  log_asked: boolean;
  log?: { at: string; boot: string; camd: string };
  may_change: boolean;
}

const at = (id: string, rest = ''): string => `/cameras/${encodeURIComponent(id)}${rest}`;

export interface CameraList {
  cameras: Camera[];
  /** Update packages can be uploaded: data directory granted and key set. */
  updates: boolean;
}

export const readCameras = (signal?: AbortSignal): Promise<CameraList> =>
  call<CameraList>('GET', '/cameras', undefined, signal);
export const renameCamera = (id: string, name: string): Promise<unknown> => call('PATCH', at(id), { name });
export const forgetCamera = (id: string): Promise<unknown> => call('DELETE', at(id));
export const pairCamera = (id: string, code: string): Promise<Pairing> => call('POST', at(id, '/pair'), { code });
export const unpairCamera = (id: string): Promise<Pairing> => call('DELETE', at(id, '/pair'));
export const saveSettings = (id: string, s: Settings & { still_password?: string }): Promise<{ settings_rev: number }> =>
  call('PUT', at(id, '/settings'), s);
export const askLog = (id: string): Promise<unknown> => call('POST', at(id, '/log'));
export const restart = (id: string, what: 'camd' | 'camera'): Promise<unknown> =>
  call('POST', at(id, '/restart'), { what });

export interface UpdateOffer {
  version: string;
  sha256: string;
  size: number;
  files: string[];
  at: string;
}

export interface UpdateResult {
  version: string;
  ok: boolean;
  reason?: string;
  at: string;
}

export interface UpdateView {
  offer?: UpdateOffer;
  result?: UpdateResult;
}

export const uploadUpdate = (id: string, file: File): Promise<{ offer: UpdateOffer }> =>
  call('PUT', at(id, '/update'), file);
export const withdrawUpdate = (id: string): Promise<unknown> => call('DELETE', at(id, '/update'));
