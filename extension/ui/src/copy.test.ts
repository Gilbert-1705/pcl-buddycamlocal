import assert from 'node:assert/strict';
import { test } from 'node:test';

import { copyFrom, copySources, hasCopyable } from './copy.ts';

test('takes the settings over, but not mounting, user and password', () => {
  const from = { width: 1280, height: 720, still_quality: 70, rtsp: 1, flip: 3, still_user: 'other' };
  const to = { still_quality: 90, led: 0, flip: 1, still_user: 'mine', still_password: 'typed just now' };
  assert.deepEqual(copyFrom(from, to), {
    width: 1280, height: 720, still_quality: 70, rtsp: 1, flip: 1, still_user: 'mine', still_password: 'typed just now',
  });
  assert.equal(from.flip, 3);
  assert.equal(to.led, 0);
});

test('a mounting the target has from its card stays there', () => {
  assert.deepEqual(copyFrom({ led: 1, flip: 2 }, {}), { led: 1 });
});

test('knows when there is nothing to take over', () => {
  assert.equal(hasCopyable({}), false);
  assert.equal(hasCopyable({ flip: 1, still_user: 'x' }), false);
  assert.equal(hasCopyable({ led: 0 }), true);
});

test('only the cameras the same person paired are offered', () => {
  const mine = { id: 'a', may_change: true };
  const second = { id: 'b', may_change: true };
  const others = { id: 'c', may_change: false };
  assert.deepEqual(copySources('a', [mine, second, others]), [second]);
  assert.deepEqual(copySources('a', [mine, others]), []);
});
