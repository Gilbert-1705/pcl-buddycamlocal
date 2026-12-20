// Tests of the camera.conf generator: node --experimental-strip-types --test
// With CONF_OUT=<file>, also writes a valid file for the firmware's parser
// test (firmware/tests/check_conf).
import assert from 'node:assert/strict';
import { writeFileSync } from 'node:fs';
import { test } from 'node:test';

import { check, DEFAULT_NTP, defaults, newPassword, pclUrlFrom, pictureAddress, render, timezones, zoneFor } from './conf.ts';

const valid = () => ({
  ...defaults(),
  hostname: 'cam-1',
  wifi_ssid: 'My "Net" \\ $(reboot)',
  wifi_psk: 'pass word;rm -rf /',
  still_password: 'correct horse battery',
  ntp_ok: true,
  pcl_url: 'https://pcl.example:8443',
  pcl_pin: '00:11:22:33:44:55:66:77:88:99:AA:BB:CC:DD:EE:FF:00:11:22:33:44:55:66:77:88:99:AA:BB:CC:DD:EE:FF',
});

test('time zone from the browser', () => {
  assert.equal(zoneFor(60, 120), 'CET-1CEST,M3.5.0,M10.5.0/3');
  assert.equal(zoneFor(0, 60), 'GMT0BST,M3.5.0/1,M10.5.0');
  assert.equal(zoneFor(0, 0), 'UTC0');
  assert.equal(zoneFor(330, 330), 'UTC0'); // not offered: UTC
  for (const [zone] of timezones) assert.ok(timezones.some(([z]) => z === zoneFor(...offsetsOf(zone))));
  assert.ok(timezones.some(([z]) => z === defaults().timezone));
});

const offsetsOf = (zone: string): [number, number] => {
  const table: Record<string, [number, number]> = {
    UTC0: [0, 0],
    'CET-1CEST,M3.5.0,M10.5.0/3': [60, 120],
    'GMT0BST,M3.5.0/1,M10.5.0': [0, 60],
    'EET-2EEST,M3.5.0/3,M10.5.0/4': [120, 180],
    'EST5EDT,M3.2.0,M11.1.0': [-300, -240],
    'PST8PDT,M3.2.0,M11.1.0': [-480, -420],
  };
  return table[zone];
};

test('defaults need a network and a password', () => {
  const p = check(defaults());
  assert.ok(p.wifi_ssid && p.wifi_psk && p.still_password);
  assert.equal(render(defaults()), undefined);
});

test('a valid setup renders every key once', () => {
  const file = render(valid());
  assert.ok(file);
  const keys = file.split('\n').filter((l) => l && !l.startsWith('#')).map((l) => l.split('=')[0]);
  assert.equal(new Set(keys).size, keys.length);
  assert.ok(keys.includes('still_password') && !keys.includes('static_ip'));
  assert.match(file, /^wifi_ssid="My "Net" \\ \$\(reboot\)"$/m);
  if (process.env.CONF_OUT) writeFileSync(process.env.CONF_OUT, file);
});

test('static address', () => {
  const s = { ...valid(), ip_mode: 'static' as const, static_ip: '192.0.2.20', static_gateway: '' };
  assert.deepEqual(check(s), {});
  assert.match(render(s)!, /^static_ip="192.0.2.20"$/m);
  assert.ok(check({ ...s, static_ip: '192.0.2.300' }).static_ip);
  assert.ok(check({ ...s, static_ip: '192.0.2' }).static_ip);
  assert.ok(check({ ...s, static_dns: 'x' }).static_dns);
});

test('refusals mirror the firmware', () => {
  const v = valid();
  assert.ok(check({ ...v, hostname: 'Camera One' }).hostname);
  assert.ok(check({ ...v, hostname: '-cam' }).hostname);
  assert.ok(check({ ...v, wifi_ssid: 'x'.repeat(33) }).wifi_ssid);
  assert.ok(check({ ...v, wifi_ssid: 'ä'.repeat(17) }).wifi_ssid); // 34 bytes
  assert.ok(check({ ...v, wifi_ssid: 'a\nb' }).wifi_ssid);
  assert.ok(check({ ...v, wifi_psk: 'short' }).wifi_psk);
  assert.ok(check({ ...v, wifi_psk: 'has "quote" inside' }).wifi_psk);
  assert.deepEqual(check({ ...v, wifi_psk: 'a'.repeat(64) }), {}); // raw key
  assert.ok(check({ ...v, wifi_psk: 'g'.repeat(64) }).wifi_psk);
  assert.ok(check({ ...v, ntp_server: 'x;reboot' }).ntp_server);
  assert.ok(check({ ...v, timezone: 'UTC0;reboot' }).timezone);
  assert.ok(check({ ...v, still_user: 'a:b' }).still_user);
  assert.ok(check({ ...v, still_password: 'x'.repeat(11) }).still_password);
  assert.ok(check({ ...v, still_password: 'x'.repeat(65) }).still_password);
  assert.ok(check({ ...v, still_password: 'tab\there-long-enough' }).still_password);
  assert.ok(check({ ...v, still_quality: 100 }).still_quality);
  assert.ok(check({ ...v, still_port: Number.NaN }).still_port);
  assert.ok(check({ ...v, width: 1000, height: 1080 }).width);
});

test('picture address encodes the credentials', () => {
  const s = { ...valid(), still_password: 'p@ss:word/with?chars' };
  // A made-up test password at a documentation address (RFC 5737), not a secret.
  // nosemgrep: generic.secrets.security.detected-username-and-password-in-uri.detected-username-and-password-in-uri
  assert.equal(pictureAddress(s, '192.0.2.20'), 'http://camera:p%40ss%3Aword%2Fwith%3Fchars@192.0.2.20/still');
  assert.equal(pictureAddress({ ...s, still_port: 8080 }, 'cam').includes('@cam:8080/still'), true);
});

test('new passwords are long, valid and differ', () => {
  const a = newPassword();
  const b = newPassword();
  assert.equal(a.length, 24);
  assert.notEqual(a, b);
  assert.deepEqual(check({ ...valid(), still_password: a }), {});
});

test('Connect Local', () => {
  const file = render(valid())!;
  assert.match(file, /^pcl_pin="00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"$/m);
  // Off: no pcl_ line at all, pin not checked.
  const off = { ...valid(), pcl_url: '', pcl_pin: 'y' };
  assert.deepEqual(check(off), {});
  assert.doesNotMatch(render(off)!, /^pcl_/m);
  // A fingerprint is needed unless the CA file is chosen (then no pcl_pin).
  assert.equal(check({ ...valid(), pcl_pin: '' }).pcl_pin, 'error.pclPinMissing');
  assert.equal(render({ ...valid(), pcl_pin: '' }), undefined);
  const ca = render({ ...valid(), pcl_pin: '', pcl_trust: 'ca' })!;
  assert.doesNotMatch(ca, /^pcl_pin/m);
  assert.match(ca, /pcl-ca\.pem/);
  assert.doesNotMatch(render({ ...valid(), pcl_trust: 'ca' })!, /^pcl_pin/m);
  for (const url of ['http://pcl.example', 'https://pcl.example/api', 'https://a@pcl.example', 'https://pcl.example:70000'])
    assert.ok(check({ ...valid(), pcl_url: url }).pcl_url, url);
  // No token since 0.2.1: the camera proves itself with its paired key.
  assert.doesNotMatch(render(valid())!, /pcl_token/);
  assert.ok(check({ ...valid(), pcl_pin: 'abcd' }).pcl_pin);
  assert.equal(pclUrlFrom('https://pcl.example:8443'), 'https://pcl.example:8443');
  assert.equal(pclUrlFrom('http://localhost:8080'), '');
});

test('the prefilled time server must be confirmed', () => {
  const v = valid();
  assert.equal(defaults().ntp_server, DEFAULT_NTP);
  assert.ok(check({ ...v, ntp_ok: false }).ntp_ok);
  assert.equal(render({ ...v, ntp_ok: false }), undefined);
  assert.match(render(v)!, new RegExp(`^ntp_server="${DEFAULT_NTP.replace(/\./g, '\\.')}"$`, 'm'));
  // Another server or none needs no tick; ntp_ok never reaches the file.
  assert.deepEqual(check({ ...v, ntp_ok: false, ntp_server: 'time.example' }), {});
  assert.deepEqual(check({ ...v, ntp_ok: false, ntp_server: '' }), {});
  assert.doesNotMatch(render(v)!, /ntp_ok/);
});
