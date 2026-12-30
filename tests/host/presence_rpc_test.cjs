'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const http2 = require('node:http2');
const os = require('node:os');
const path = require('node:path');
const {test} = require('node:test');
const {leaseActive, controlEnabled, rpcOnce, createWorker} = require('../../host/presence_rpc.cjs');

function fixture(t) {
  const directory = fs.mkdtempSync(path.join(os.tmpdir(), 'csos-presence-'));
  t.after(() => fs.rmSync(directory, {recursive: true}));
  const file = path.join(directory, 'state.json');
  return {file, write: value => fs.writeFileSync(file, JSON.stringify(value))};
}

test('only a current source process and unexpired authentic lease is active', t => {
  const {file, write} = fixture(t);
  const record = {at: 100, pid: 7, owner: 'session-one', source_start: '12345'};
  const process = {alive: pid => pid === 7, start: () => '12345'};
  write(record);
  assert.equal(leaseActive(file, 100, process), true);
  assert.equal(leaseActive(file, 129.999, process), true);
  for (const now of [99, 130, Infinity, NaN]) assert.equal(leaseActive(file, now, process), false);
  assert.equal(leaseActive(file, 101, {...process, start: () => '54321'}), false);
  assert.equal(leaseActive(file, 101, {...process, alive: () => false}), false);
  for (const change of [{at: -1}, {pid: 0}, {pid: 1.5}, {owner: ''}, {source_start: null}, {source_start: 'invalid'}]) {
    write({...record, ...change});
    assert.equal(leaseActive(file, 101, process), false);
  }
  fs.writeFileSync(file, 'invalid');
  assert.equal(leaseActive(file, 101, process), false);
  fs.writeFileSync(file, JSON.stringify(record) + ' '.repeat(4096));
  assert.equal(leaseActive(file, 101, process), false);
});

test('pause, invalid version and expiry today fail inactive; explicit no-expiry works', t => {
  const {file, write} = fixture(t);
  const now = Date.parse('2026-12-02T12:00:00Z');
  const policy = {version: 1, enabled: true, token_expires: '2026-12-03', token_has_no_expiry: false};
  write(policy);
  assert.equal(controlEnabled(file, now), true);
  for (const change of [{enabled: false}, {version: 2}, {version: true}, {token_expires: '2026-12-02'},
    {token_expires: '2026-12-01'}, {token_expires: '2026-02-30'}, {token_expires: null},
    {token_has_no_expiry: true}]) {
    write({...policy, ...change});
    assert.equal(controlEnabled(file, now), false);
  }
  write({...policy, token_has_no_expiry: true, token_expires: null});
  assert.equal(controlEnabled(file, now), true);
  fs.writeFileSync(file, JSON.stringify(policy) + ' '.repeat(4096));
  assert.equal(controlEnabled(file, now), false);
});

test('worker does not synthesize presence, overlaps no call and throttles failed attempts', async () => {
  let active = false, calls = 0, release;
  const worker = createWorker({active: () => active, log: () => {}, rpc: () => {
    calls++;
    return new Promise(resolve => { release = resolve; });
  }});
  await worker.tick(0);
  assert.equal(calls, 0);
  active = true;
  const first = worker.tick(1);
  await worker.tick(70);
  assert.equal(calls, 1);
  release(false);
  await first;
  await worker.tick(60.999);
  assert.equal(calls, 1);
  const second = worker.tick(61);
  assert.equal(calls, 2);
  release(true);
  await second;
  active = false;
  await worker.tick(130);
  assert.equal(calls, 2);
});

test('actual HTTP2 RPC validates source request, trailers, framing, failures and cleanup', async t => {
  for (const mode of ['success', 'http-failure', 'grpc-failure', 'malformed', 'oversized', 'timeout']) {
    await t.test(mode, async () => {
      const server = http2.createServer();
      const requests = [], sessions = new Set();
      let received = Buffer.alloc(0), sessionClosed;
      const closed = new Promise(resolve => { sessionClosed = resolve; });
      server.on('session', session => {
        sessions.add(session);
        session.on('error', () => {});
        session.on('close', () => {sessions.delete(session); sessionClosed();});
      });
      server.on('stream', (stream, headers) => {
        requests.push(headers);
        stream.on('error', () => {});
        stream.on('data', data => { received = Buffer.concat([received, data]); });
        stream.on('end', () => {
          if (mode === 'timeout') return;
          stream.respond({':status': mode === 'http-failure' ? 500 : 200,
            'content-type': 'application/grpc'}, {waitForTrailers: true});
          stream.on('wantTrailers', () => stream.sendTrailers({'grpc-status': mode === 'grpc-failure' ? '7' : '0'}));
          stream.end(mode === 'oversized' ? Buffer.alloc(4097) :
            Buffer.from(mode === 'malformed' ? [0, 0, 0, 0, 2, 8, 0] : [0, 0, 0, 0, 2, 8, 1]));
        });
      });
      await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
      try {
        const result = await rpcOnce({connect: () => http2.connect(`http://127.0.0.1:${server.address().port}`),
          timeoutMs: mode === 'timeout' ? 100 : 2000});
        assert.equal(result, mode === 'success');
        assert.equal(requests.length, 1);
        assert.equal(requests[0][':method'], 'POST');
        assert.equal(requests[0][':path'], '/Codespaces.Grpc.CodespaceHostService.v1.CodespaceHost/NotifyCodespaceOfClientActivity');
        assert.equal(requests[0]['content-type'], 'application/grpc');
        assert.equal(requests[0]['grpc-timeout'], '3S');
        assert.deepEqual([...received], [0, 0, 0, 0, 15, 10, 2, 103, 104, 18, 9, 107, 101, 101, 112, 65, 108, 105, 118, 101]);
        let timer;
        try {
          await Promise.race([closed, new Promise((_, reject) => {
            timer = setTimeout(() => reject(new Error('RPC retained its HTTP2 session')), 2000);
          })]);
        } finally {clearTimeout(timer);}
      } finally {
        for (const session of sessions) session.destroy();
        await new Promise(resolve => server.close(resolve));
      }
    });
  }
});
