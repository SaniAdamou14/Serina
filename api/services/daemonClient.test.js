const DaemonClient = require('./daemonClient');

describe('DaemonClient line framing', () => {
  it('reassembles large responses split anywhere, even inside an accented letter', () => {
    const client = new DaemonClient('127.0.0.1', 0);
    const received = [];
    for (const id of [7, 8]) client.pending.set(id, { resolve: (m) => received.push(m), timeout: null });

    const text = 'é'.repeat(5000);
    const bytes = Buffer.from(`${JSON.stringify({ id: 7, text })}\n${JSON.stringify({ id: 8 })}\n`, 'utf8');
    for (let i = 0; i < bytes.length; i += 1001) client._onData(bytes.subarray(i, i + 1001));

    expect(received.map((m) => m.id)).toEqual([7, 8]);
    expect(received[0].text).toBe(text);
  });
});
