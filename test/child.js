const { spawnSync } = require('node:child_process');
const path = require('node:path');

const entry = path.resolve(__dirname, '..', 'index.js');

// Run `body` in its own Node process, so a crash or a hang shows up as a
// failed assertion instead of taking down the test worker. Values passed to
// `out()` come back as `values`.
function run(body, { timeout = 60000 } = {}) {
  const script = `
    const entry = ${JSON.stringify(entry)};
    const libxml = require(entry);
    const out = (v) => process.stdout.write(JSON.stringify(v) + '\\n');
    const throws = (fn) => {
      try { fn(); return null; } catch (e) { return e.constructor.name; }
    };
    // Node-API runs finalizers on a later turn, so yield between GCs.
    const collect = async (cycles = 6) => {
      for (let i = 0; i < cycles; i++) {
        gc();
        await new Promise((resolve) => setImmediate(resolve));
      }
    };
    ${body}
  `;
  const res = spawnSync(process.execPath, ['--expose-gc', '-e', script], {
    encoding: 'utf8',
    timeout,
  });
  const lines = res.stdout.trim().split('\n').filter(Boolean);
  return {
    status: res.status,
    signal: res.signal,
    stderr: res.stderr,
    values: lines.map((l) => JSON.parse(l)),
  };
}

// libxml2 may print diagnostics to stderr; only the exit matters here.
function expectClean(res) {
  expect({ status: res.status, signal: res.signal }, res.stderr).toEqual({
    status: 0,
    signal: null,
  });
}

module.exports = { run, expectClean };
