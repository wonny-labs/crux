// The mock's GET /api/v1/events, as the specification describes it. Every answer passes through the
// conformance check, and each test ends by asserting that the check found nothing.
import assert from 'node:assert/strict';
import { afterEach, beforeEach, test } from 'node:test';
import { caller } from './support.ts';
import type { Caller } from './support.ts';

let h: Caller;

beforeEach(async () => {
  h = await caller();
});
afterEach(async () => {
  await h.mock.close();
  assert.deepEqual(h.mock.conformanceProblems, []);
});

function record(seq: number): Record<string, unknown> {
  return {
    seq,
    event: 'access.login_failed',
    result: 'denied',
    uptime_ms: String(seq * 1000),
    clock: 'none',
    channel: 'web',
    source: '192.0.2.7',
  };
}

test('the events route needs a session and events.read', async () => {
  const anonymous = await h.call('GET', '/api/v1/events');
  assert.equal(anonymous.status, 401);
  assert.deepEqual(anonymous.body, { code: 'unauthorized' });
  await h.login('viewer');
  const viewer = await h.call('GET', '/api/v1/events');
  assert.equal(viewer.status, 403);
  assert.deepEqual(viewer.body, { code: 'permission_denied' });
});

test('a logged-out cookie gets 401', async () => {
  await h.login();
  assert.equal((await h.call('DELETE', '/api/v1/session')).status, 200);
  const reply = await h.call('GET', '/api/v1/events');
  assert.equal(reply.status, 401);
  assert.deepEqual(reply.body, { code: 'unauthorized' });
});

test('an empty ring gives an empty page that keeps the cursor', async () => {
  await h.login();
  h.mock.control.set({ securityEvents: [] });
  assert.deepEqual((await h.call('GET', '/api/v1/events')).body, { events: [], next: 0, more: false });
});

// As on the device: a page reads from the cursor on, and next is the first sequence it did not return.
test('the pages read from the cursor on, and more says another page is waiting', async () => {
  await h.login();
  h.mock.control.set({ securityEvents: [1, 2, 3].map(record), eventsPerPage: 2 });
  assert.deepEqual((await h.call('GET', '/api/v1/events')).body, {
    events: [record(1), record(2)],
    next: 3,
    more: true,
  });
  assert.deepEqual((await h.call('GET', '/api/v1/events?cursor=3')).body, {
    events: [record(3)],
    next: 4,
    more: false,
  });
  assert.deepEqual((await h.call('GET', '/api/v1/events?cursor=4')).body, { events: [], next: 4, more: false });
});

test('a cursor names the first record it reads', async () => {
  await h.login();
  h.mock.control.set({ securityEvents: [1, 2, 3].map(record) });
  assert.deepEqual((await h.call('GET', '/api/v1/events?cursor=2')).body, {
    events: [record(2), record(3)],
    next: 4,
    more: false,
  });
});

test('a cursor ahead of the numbering starts again at the oldest record', async () => {
  await h.login();
  h.mock.control.set({ securityEvents: [5, 6].map(record) });
  assert.deepEqual((await h.call('GET', '/api/v1/events?cursor=4294967295')).body, {
    events: [record(5), record(6)],
    next: 7,
    more: false,
  });
});

test('the default records use identifiers that the device has', async () => {
  await h.login();
  const events = ((await h.call('GET', '/api/v1/events')).body as { events: { event: string }[] }).events;
  assert.deepEqual(
    events.map((entry) => entry.event),
    ['access.login_failed', 'access.login_ok', 'config.saved'],
  );
});

test('a malformed query gets 400 bad_request', async () => {
  await h.login();
  for (const query of ['cursor=', 'cursor=-1', 'cursor=4294967296', 'cursor=12345678901', 'limit=1', 'cursor=1&x=2']) {
    const reply = await h.call('GET', `/api/v1/events?${query}`);
    assert.equal(reply.status, 400, query);
    assert.deepEqual(reply.body, { code: 'bad_request' }, query);
  }
});
