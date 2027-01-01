// The driver of one live om-emu session: starts the emulator's player, sets breakpoints and watches, presses keys,
// turns dials, reads and writes memory through the player's debug API and prints every answer, one line each.
//   node drive.mjs <om-emu folder> <scenario.json>
// scenario: {model, main?, record?, playArgs?, breaks: [addr...], watches: [{addr, len, kind, action}],
//            steps: [{input: {...}} | {debug: {...}} | {token: '...'} | {frame: 'file.png'} | {sleep: ms} |
//                    {goto: {item, cell, key, wait, max}} | {pick: {cell, value, dial, detents, wait, max}}]}
// goto: press the key (down by default) until the UI cell (2148: the item under the cursor) reads the item; pick: turn
// the dial a few detents at a time until the cell reads the value. Each reads the cell first and after every step; the
// values are logged, and a value not reached in max steps is an ERROR line (the case fails), so a scenario says where
// it goes in the menus and not how many presses it takes.
// main: the patched firmware file (the update file a camera would take), given to the player as --main; a path relative
// to the scenario's folder, or OMK_EMU_MAIN. The player runs with --nvram off: no camera state is kept between sessions,
// and with --cpu-faults strict: a divide by zero, an undefined flag read or a store into the flash view stops the
// session, as the emulator did by default before its lenient mode came, instead of being counted and run past.
import { spawn } from 'node:child_process';
import fs from 'node:fs';

const [dir, scenFile] = process.argv.slice(2);
const scen = JSON.parse(fs.readFileSync(scenFile, 'utf8'));
const rel = (p) => new URL(p, `file://${scenFile}`).pathname;
const mainBin = process.env.OMK_EMU_MAIN || (scen.main ? rel(scen.main) : null);
const child = spawn(process.execPath, ['emu/bin/play.mjs', '--model', scen.model, '--no-browser', '--debug-api', '--idle', 'off',
  '--nvram', 'off', '--cpu-faults', 'strict', ...(mainBin ? ['--main', mainBin] : []), ...(scen.playArgs ?? [])],
  { cwd: dir, stdio: ['ignore', 'pipe', 'pipe'], env: process.env });
let base = null, token = null, out = '';
const ready = new Promise((resolve, reject) => {
  const onData = (d) => {
    out += d.toString();
    const m = /http:\/\/127\.0\.0\.1:(\d+)\/\?t=([0-9a-zA-Z_-]+)/.exec(out);
    if (m && !base) { base = `http://127.0.0.1:${m[1]}`; token = m[2]; resolve(); }
  };
  child.stdout.on('data', onData); child.stderr.on('data', onData);
  child.on('exit', (c) => reject(new Error(`play exited ${c}: ${out.slice(-2000)}`)));
});
const log = (...a) => console.log(new Date().toISOString().slice(11, 23), ...a);
const post = async (path, body, query = '') => {
  const r = await fetch(`${base}${path}${query}`, { method: 'POST', headers: { 'X-Token': token, 'Content-Type': 'application/json' }, body: JSON.stringify(body) });
  return r.json();
};
const get = async (path) => (await fetch(`${base}${path}`, { headers: { 'X-Token': token } })).json();
const lab = (tok) => post('/api/token', { token: tok }, '?sync=1&timeout=120');
const cell = async (id) => (await lab(`GET:${id}`))?.result?.record?.get?.value;
const input = (i) => post('/api/input', i, '?sync=1&timeout=60');
try {
  await ready;
  log('play at', base);
  let st = await get('/api/status?after=-1');
  for (let i = 0; i < 120 && !(st.phase && st.phase !== 'start' && st.phase !== 'loading'); i++) st = await get(`/api/status?after=${st.seq ?? -1}`);
  log('status phase', st.phase, st.error ?? '');
  if (scen.breaks?.length) log('break', JSON.stringify(await post('/api/debug', { id: 'b', op: 'break', pcs: scen.breaks })));
  if (scen.watches?.length) log('watch', JSON.stringify(await post('/api/debug', { id: 'w', op: 'watch', list: scen.watches })));
  for (const s of scen.steps) {
    if (s.sleep) await new Promise((r) => setTimeout(r, s.sleep));
    else if (s.frame) {
      // the screen: the last frame as PNG into the file s.frame (relative to the scenario's folder)
      const r = await fetch(`${base}/api/frame?after=-1`, { headers: { 'X-Token': token } });
      const file = rel(s.frame);
      if (r.status === 200) { fs.writeFileSync(file, Buffer.from(await r.arrayBuffer())); log('frame', file, r.headers.get('x-device')); }
      else log('frame', r.status);
    }
    else if (s.goto || s.pick) {
      const g = s.goto ?? s.pick, want = s.goto ? g.item : g.value, max = g.max ?? 12;
      const what = s.goto ? `goto ${want} by ${g.key ?? 'down'}` : `pick ${g.cell}=${want} by ${g.dial} ${g.detents ?? 1}`;
      const seen = [await cell(g.cell)];
      while (seen.at(-1) !== want && seen.length <= max) {
        if (s.goto) {
          const key = g.key ?? 'down';
          await input({ type: 'key', id: key, action: 'down' }); await lab('WAIT:200');
          await input({ type: 'key', id: key, action: 'up' });
        } else await input({ type: 'dial', id: g.dial, detents: g.detents ?? 1 });
        await lab(`WAIT:${g.wait ?? 1500}`);
        seen.push(await cell(g.cell));
      }
      if (seen.at(-1) === want) log(what, 'after', seen.length - 1, 'steps:', seen.join(' '));
      else log('ERROR', what, 'not reached in', max, 'steps:', seen.join(' '));
    }
    else if (s.token) log('token', s.token, JSON.stringify(await post('/api/token', { token: s.token }, '?sync=1&timeout=120')).slice(0, s.max ?? 300));
    else if (s.input) {
      const r = await post('/api/input', s.input, '?sync=1&timeout=60');
      // scen.record: a JSON-lines file of the full answers (relative to the scenario's folder)
      if (scen.record) fs.appendFileSync(rel(scen.record), JSON.stringify({ input: s.input, r }) + '\n');
      log('input', JSON.stringify(s.input), JSON.stringify(r).slice(0, s.max ?? 300));
    }
    else if (s.debug) {
      const r = await post('/api/debug', s.debug, `?timeout=${s.timeout ?? 120}`);
      if (scen.record) fs.appendFileSync(rel(scen.record), JSON.stringify({ debug: s.debug, r }) + '\n');
      log('debug', s.debug.op, JSON.stringify(r).slice(0, s.max ?? 1500));
    }
  }
  // The session's summary from the player's status: the strict mode's findings (OM_STRICT=1: misaligned accesses, stores
  // into the firmware image, reads of a boot copy's source) and the patch audit, one JSON line each, for the checks
  const fin = await get('/api/status?after=-1');
  if (fin.strict) log('strict', JSON.stringify(fin.strict));
  if (fin.dcache_wbinv) log('dcache_wbinv', JSON.stringify(fin.dcache_wbinv));
  if (fin.patch_audit) log('patch_audit', JSON.stringify(fin.patch_audit));
} catch (e) {
  log('ERROR', e.message);
} finally {
  // The player ends its session on 'quit' within a few hundredths of a second: the driver ends with it. Three seconds
  // are only the limit for a player that does not end by itself
  const done = () => process.exit(0);
  if (child.exitCode !== null || child.signalCode !== null) done();
  child.on('exit', done);
  try { await post('/api/input', { type: 'control', op: 'quit' }); } catch {}
  setTimeout(() => { log('player still running 3 s after quit: killed'); child.kill(); done(); }, 3000);
}
