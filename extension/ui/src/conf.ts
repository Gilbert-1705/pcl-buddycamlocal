// camera.conf for pcl-buddycamlocal, built in the browser.
//
// The rules here mirror the firmware: firmware/src/config.c (camd) and the
// checks in firmware/sdcard/lp_app.sh (boot script). A value this module
// accepts is one both of them accept; firmware/tests checks the generated
// file against camd's parser. Nothing here is sent anywhere or stored.

export interface CameraSettings {
  hostname: string;
  wifi_ssid: string;
  wifi_psk: string;
  ip_mode: 'dhcp' | 'static';
  static_ip: string;
  static_netmask: string;
  static_gateway: string;
  static_dns: string;
  lan_only: boolean;
  ntp_server: string;
  /** The default time server was seen and accepted (not written to the file). */
  ntp_ok: boolean;
  timezone: string;
  still_user: string;
  still_password: string;
  still_port: number;
  still_quality: number;
  still_min_interval_ms: number;
  still_max_clients: number;
  width: number;
  height: number;
  flip: number;
  ircut: boolean;
  led: boolean;
  /** Connect Local; an empty pcl_url keeps the camera from calling out. */
  pcl_url: string;
  pcl_pin: string;
  /** How the camera trusts Connect Local: the pinned fingerprint, or a CA
   * certificate the person puts on the card as buddycam/pcl-ca.pem. */
  pcl_trust: 'pin' | 'ca';
}

/** Prefilled time server: public, reachable wherever the camera may go to the internet. */
export const DEFAULT_NTP = 'pool.ntp.org';

export const defaults = (): CameraSettings => ({
  hostname: 'buddycam',
  wifi_ssid: '',
  wifi_psk: '',
  ip_mode: 'dhcp',
  static_ip: '',
  static_netmask: '255.255.255.0',
  static_gateway: '',
  static_dns: '',
  lan_only: false,
  ntp_server: DEFAULT_NTP,
  ntp_ok: false,
  timezone: zoneFor(),
  still_user: 'camera',
  still_password: '',
  still_port: 80,
  still_quality: 80,
  still_min_interval_ms: 150,
  still_max_clients: 4,
  width: 1920,
  height: 1080,
  flip: 0,
  ircut: true,
  led: true,
  pcl_url: '',
  pcl_pin: '',
  pcl_trust: 'pin',
});

/** Offsets east of UTC in minutes, January and July, of the offered zones. */
const zoneOffsets: Record<string, readonly [number, number]> = {
  UTC0: [0, 0],
  'CET-1CEST,M3.5.0,M10.5.0/3': [60, 120],
  'GMT0BST,M3.5.0/1,M10.5.0': [0, 60],
  'EET-2EEST,M3.5.0/3,M10.5.0/4': [120, 180],
  'EST5EDT,M3.2.0,M11.1.0': [-300, -240],
  'PST8PDT,M3.2.0,M11.1.0': [-480, -420],
};

/**
 * The offered zone whose offsets in January and July match the given ones
 * (by default the browser's), or UTC0. UTC0 and GMT/BST differ in July.
 */
export const zoneFor = (
  january = -new Date(2026, 0, 15).getTimezoneOffset(),
  july = -new Date(2026, 6, 15).getTimezoneOffset(),
): string => {
  for (const [zone, [jan, jul]] of Object.entries(zoneOffsets)) if (jan === january && jul === july) return zone;
  return 'UTC0';
};

/** The picture sizes offered; the sensor has 1920x1080. */
export const sizes: ReadonlyArray<readonly [number, number]> = [
  [1920, 1080],
  [1280, 720],
  [960, 540],
  [640, 360],
];

/** A few POSIX time zones; any other valid one can be typed. */
export const timezones: ReadonlyArray<readonly [string, string]> = [
  ['UTC0', 'UTC'],
  ['CET-1CEST,M3.5.0,M10.5.0/3', 'Central Europe'],
  ['GMT0BST,M3.5.0/1,M10.5.0', 'United Kingdom'],
  ['EET-2EEST,M3.5.0/3,M10.5.0/4', 'Eastern Europe'],
  ['EST5EDT,M3.2.0,M11.1.0', 'US Eastern'],
  ['PST8PDT,M3.2.0,M11.1.0', 'US Pacific'],
];

/** Keys of the error messages, by setting. Translated by the page. */
export type Problems = Partial<Record<keyof CameraSettings, string>>;

const controlChars = /[\u0000-\u001f\u007f]/;
const utf8Length = (s: string): number => new TextEncoder().encode(s).length;

const isHostname = (s: string): boolean =>
  s.length >= 1 && s.length <= 63 && /^[a-z0-9-]+$/.test(s) && !s.startsWith('-') && !s.endsWith('-');

export const isIPv4 = (s: string): boolean => {
  const parts = s.split('.');
  return (
    parts.length === 4 &&
    parts.every((p) => /^[0-9]{1,3}$/.test(p) && Number(p) <= 255)
  );
};

const isServerName = (s: string): boolean =>
  s.length <= 253 && /^[A-Za-z0-9.-]+$/.test(s) && !s.startsWith('-');

const isTimezone = (s: string): boolean => s.length >= 1 && s.length <= 64 && /^[A-Za-z0-9,.:+/<>-]+$/.test(s);

const isWholeIn = (n: number, min: number, max: number): boolean => Number.isInteger(n) && n >= min && n <= max;

export const check = (s: CameraSettings): Problems => {
  const p: Problems = {};

  if (!isHostname(s.hostname)) p.hostname = 'error.hostname';

  if (!s.wifi_ssid || utf8Length(s.wifi_ssid) > 32 || controlChars.test(s.wifi_ssid)) p.wifi_ssid = 'error.ssid';

  const rawKey = s.wifi_psk.length === 64 && /^[0-9a-fA-F]+$/.test(s.wifi_psk);
  if (!rawKey) {
    if (s.wifi_psk.length < 8 || s.wifi_psk.length > 63) p.wifi_psk = 'error.pskLength';
    else if (/["\\]/.test(s.wifi_psk) || controlChars.test(s.wifi_psk)) p.wifi_psk = 'error.pskChars';
  }

  if (s.ip_mode === 'static') {
    if (!isIPv4(s.static_ip)) p.static_ip = 'error.ipv4';
    if (!isIPv4(s.static_netmask)) p.static_netmask = 'error.ipv4';
    if (s.static_gateway && !isIPv4(s.static_gateway)) p.static_gateway = 'error.ipv4';
    if (s.static_dns && !isIPv4(s.static_dns)) p.static_dns = 'error.ipv4';
  }

  if (s.ntp_server && !isServerName(s.ntp_server)) p.ntp_server = 'error.server';
  // The prefilled server only counts once someone has looked at it.
  else if (s.ntp_server === DEFAULT_NTP && !s.ntp_ok) p.ntp_ok = 'error.ntpConfirm';
  if (!isTimezone(s.timezone)) p.timezone = 'error.timezone';

  if (!/^[A-Za-z0-9._-]{1,32}$/.test(s.still_user)) p.still_user = 'error.user';
  if (s.still_password.length < 12 || s.still_password.length > 64) p.still_password = 'error.passwordLength';
  else if (controlChars.test(s.still_password)) p.still_password = 'error.passwordChars';

  if (!isWholeIn(s.still_port, 1, 65535)) p.still_port = 'error.port';
  if (!isWholeIn(s.still_quality, 1, 99)) p.still_quality = 'error.quality';
  if (!isWholeIn(s.still_min_interval_ms, 0, 10000)) p.still_min_interval_ms = 'error.interval';
  if (!isWholeIn(s.still_max_clients, 1, 8)) p.still_max_clients = 'error.clients';
  if (!sizes.some(([w, h]) => w === s.width && h === s.height)) p.width = 'error.size';
  if (!isWholeIn(s.flip, 0, 3)) p.flip = 'error.flip';

  if (s.pcl_url) {
    if (s.pcl_url.length > 127 || !isPclUrl(s.pcl_url)) p.pcl_url = 'error.pclUrl';
    // Without a fingerprint or a CA file the camera trusts no server and
    // never reports: no file that cannot work.
    if (s.pcl_trust === 'pin') {
      if (!s.pcl_pin) p.pcl_pin = 'error.pclPinMissing';
      else if (!/^[0-9a-f]{64}$/.test(normalPin(s.pcl_pin))) p.pcl_pin = 'error.pclPin';
    }
  }

  return p;
};

/**
 * One value in double quotes. The firmware strips one pair of surrounding
 * quotes and takes everything between as it is, so no escaping is needed;
 * check() has already refused control characters.
 */
const q = (v: string): string => `"${v}"`;

/** https://host[:port] as camd takes it (valid_url in config.c). */
export const isPclUrl = (s: string): boolean => {
  const m = /^https:\/\/(\[[0-9A-Fa-f:.]+\]|[A-Za-z0-9.-]+)(?::([0-9]{1,5}))?\/?$/.exec(s);
  if (!m) return false;
  return m[2] === undefined || (Number(m[2]) >= 1 && Number(m[2]) <= 65535);
};

/** The pin as camd takes it: 64 hex digits, colons and spaces dropped. */
export const normalPin = (s: string): string => s.replace(/[\s:]/g, '').toLowerCase();

/** The address this page was loaded from, when the camera can use it. */
export const pclUrlFrom = (origin: string): string => (isPclUrl(origin) ? origin : '');

/** The file, or undefined while a setting is not valid. */
export const render = (s: CameraSettings): string | undefined => {
  if (Object.keys(check(s)).length) return undefined;

  const lines = [
    '# pcl-buddycamlocal settings, made with BuddyCam Local in Prusa Connect Local.',
    '# Holds your Wi-Fi and picture passwords: keep this file and the card to yourself.',
    '',
    `hostname=${q(s.hostname)}`,
    `wifi_ssid=${q(s.wifi_ssid)}`,
    `wifi_psk=${q(s.wifi_psk)}`,
    `ip_mode=${q(s.ip_mode)}`,
  ];
  if (s.ip_mode === 'static') {
    lines.push(
      `static_ip=${q(s.static_ip)}`,
      `static_netmask=${q(s.static_netmask)}`,
      `static_gateway=${q(s.static_gateway)}`,
      `static_dns=${q(s.static_dns)}`,
    );
  }
  lines.push(
    `lan_only=${s.lan_only ? 1 : 0}`,
    `ntp_server=${q(s.ntp_server)}`,
    `timezone=${q(s.timezone)}`,
    '',
    `still_user=${q(s.still_user)}`,
    `still_password=${q(s.still_password)}`,
    `still_port=${s.still_port}`,
    `still_quality=${s.still_quality}`,
    `still_min_interval_ms=${s.still_min_interval_ms}`,
    `still_max_clients=${s.still_max_clients}`,
    `width=${s.width}`,
    `height=${s.height}`,
    `flip=${s.flip}`,
    '',
    `ircut=${s.ircut ? 1 : 0}`,
    `led=${s.led ? 1 : 0}`,
    '',
  );
  if (s.pcl_url) {
    lines.push(
      '# Connect Local: the camera reports here (docs/device-api.md).',
      `pcl_url=${q(s.pcl_url)}`,
    );
    if (s.pcl_trust === 'pin') lines.push(`pcl_pin=${q(normalPin(s.pcl_pin))}`);
    else lines.push('# Trust: the CA certificate on this card, buddycam/pcl-ca.pem.');
    lines.push('');
  }
  // CRLF is fine for the firmware; LF keeps the file plain.
  return lines.join('\n');
};

/**
 * The address a program on the network uses for pictures. The password is
 * percent-encoded so any character in it survives in a URL.
 */
export const pictureAddress = (s: CameraSettings, host: string): string => {
  const port = s.still_port === 80 ? '' : `:${s.still_port}`;
  return `http://${encodeURIComponent(s.still_user)}:${encodeURIComponent(s.still_password)}@${host}${port}/still`;
};

/** A picture password from the browser's cryptographic random source. */
export const newPassword = (length = 24): string => {
  // Letters and digits without look-alikes (0/O, 1/l/I), easy to type if needed.
  const alphabet = 'ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789';
  const out: string[] = [];
  const buf = new Uint8Array(1);
  // Rejection sampling: no bias towards the first letters.
  const limit = 256 - (256 % alphabet.length);
  while (out.length < length) {
    crypto.getRandomValues(buf);
    if (buf[0]! < limit) out.push(alphabet[buf[0]! % alphabet.length]!);
  }
  return out.join('');
};
