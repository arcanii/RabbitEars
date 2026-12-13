# SPDX-License-Identifier: GPL-3.0-or-later
r'''Agent control (MCP) end to end on Windows — docs/AGENT_CONTROL.md.

Drives the dev build (build\Win32\RabbitEars.exe) through build\Win32\rabbitears-mcp.exe exactly as an MCP client
would, in a SCRATCH profile (RABBITEARS_DATA_DIR in a temp folder) seeded with a playlist that points at a local
HTTP server — so it never touches the real library or the installed app. A RabbitEars window appears and plays
silence for a minute or two; it is closed with WM_CLOSE (never killed) at the end.

  python -u scripts/agent-control-e2e.py

What it checks: launch on the first tool call; playing and error states in background panes of the split view;
recording (reported at once, then by the recorder itself); a layout switch refused while a pane records, and
"still stopping" (never the user's dialog) while its recorder closes; no call over 10 s;
guide search -> schedule_recording (and its note: a profile never wakes the PC); add_series_rule;
favourites; volume, mute and unmute; stop; an unknown channel; the relaunch after the app is closed; and that no
reply carries a credential-shaped string, the local address or "http". Needs a built tree (build\Win32's
RabbitEars.exe, rabbitears-mcp.exe and RabbitEarsCli.exe, build\generated\version.h), Python 3 and PowerShell (to find
the dev app's process); the test stream is a silent WAV it writes itself (no ffmpeg). Deletes the recording it made
(and says so) and, best effort, the scratch profile.
'''
import http.server, json, os, queue, re, shutil, socketserver, sqlite3, subprocess, sys, tempfile, threading, time, wave
import ctypes
from ctypes import wintypes

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
BUILD = os.path.join(ROOT, 'build', 'Win32')
RELAY = os.path.join(BUILD, 'rabbitears-mcp.exe')
CLI = os.path.join(BUILD, 'RabbitEarsCli.exe')
APP = os.path.join(BUILD, 'RabbitEars.exe')
VER = re.search(r'RE_VERSION_FULL_W L"([^"]+)"', open(os.path.join(ROOT, 'build', 'generated', 'version.h')).read()).group(1)
SECRETS = ['SECRETPW', 'USERX', '127.0.0.1', 'http']
ok_all = True
last_call = ['']
def check(cond, what):
    global ok_all
    print(('  [ok]  ' if cond else '  [FAIL] ') + what, flush=True)
    if not cond and last_call[0]: print('         the last call: ' + last_call[0], flush=True)
    ok_all = ok_all and bool(cond)
    return cond

# ---- scratch profile + media ---------------------------------------------------------------------
scratch = tempfile.mkdtemp(prefix='re-agent-e2e-')
data = os.path.join(scratch, 'data'); media = os.path.join(scratch, 'media')
os.makedirs(data); os.makedirs(os.path.join(media, 'live', 'USERX', 'SECRETPW'))
def silence(path, seconds):
    with wave.open(path, 'wb') as w:
        w.setnchannels(1); w.setsampwidth(1); w.setframerate(8000)
        w.writeframes(b'\x80' * 8000 * seconds)
silence(os.path.join(media, 'test.wav'), 1200)
shutil.copy(os.path.join(media, 'test.wav'), os.path.join(media, 'live', 'USERX', 'SECRETPW', '101.wav'))

class Quiet(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *a, **k): super().__init__(*a, directory=media, **k)
    def log_message(self, *a): pass
httpd = socketserver.ThreadingTCPServer(('127.0.0.1', 0), Quiet)
httpd.daemon_threads = True
port = httpd.server_address[1]
threading.Thread(target=httpd.serve_forever, daemon=True).start()
base = f'http://127.0.0.1:{port}'

m3u = os.path.join(scratch, 'e2e.m3u')
open(m3u, 'w', encoding='utf-8').write(
    f'#EXTM3U x-tvg-url="{base}/xmltv.php?username=USERX&password=SECRETPW"\n'
    f'#EXTINF:-1 tvg-id="e2e.one" tvg-logo="{base}/USERX/SECRETPW/logo.png" group-title="E2E",E2E One\n'
    f'{base}/live/USERX/SECRETPW/101.wav\n'
    f'#EXTINF:-1 tvg-id="e2e.two" group-title="E2E",E2E Two\n{base}/test.wav\n'
    f'#EXTINF:-1 tvg-id="e2e.three" group-title="E2E",E2E Three\n{base}/test.wav?token=SECRETPW\n'
    f'#EXTINF:-1 group-title="E2E",E2E Dead\n{base}/missing.wav\n')
env = dict(os.environ, RABBITEARS_DATA_DIR=data)
imp = subprocess.run([CLI, '--import', m3u], env=env, capture_output=True, timeout=60)
check(imp.returncode == 0, 'scratch profile: playlist imported (' + imp.stdout.decode('utf-8', 'replace').strip().splitlines()[-1] + ')')

now = int(time.time())
db = sqlite3.connect(os.path.join(data, 'rabbitears.db'))
for k, v in (('tos_accepted', VER), ('agent_control', '1'), ('support_prompt_due', 'never'), ('resume_last', '0')):
    db.execute('INSERT OR REPLACE INTO settings(key, value) VALUES(?, ?)', (k, v))
pid = db.execute('SELECT id FROM playlists').fetchone()[0]
for (s, e, t) in ((now - 600, now + 1800, 'E2E News'), (now + 3600, now + 5400, 'E2E Film'),
                  (now + 9000, now + 10800, 'E2E Film')):
    db.execute('INSERT INTO epg_programmes(playlist_id, channel_id, start_utc, stop_utc, title, descr) '
               'VALUES(?,?,?,?,?,?)', (pid, 'e2e.one', s, e, t, f'About {t}'))
db.commit(); db.close()

# ---- the relay, as an MCP client drives it --------------------------------------------------------
relay = subprocess.Popen([RELAY], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env)
replies = queue.Queue()
threading.Thread(target=lambda: [replies.put(l) for l in iter(relay.stdout.readline, b'')], daemon=True).start()
stderr_lines = []
threading.Thread(target=lambda: [stderr_lines.append(l.decode('utf-8', 'replace')) for l in iter(relay.stderr.readline, b'')],
                 daemon=True).start()
all_text = []
nid = [0]
def rpc(method, params=None, wait=75):
    nid[0] += 1
    msg = {'jsonrpc': '2.0', 'id': nid[0], 'method': method}
    if params is not None: msg['params'] = params
    relay.stdin.write((json.dumps(msg) + '\n').encode()); relay.stdin.flush()
    line = replies.get(timeout=wait)
    all_text.append(line.decode('utf-8'))
    return json.loads(line)
slow_calls = []
def tool(name, args=None, wait=75):
    t0 = time.time()
    r = rpc('tools/call', {'name': name, 'arguments': args or {}}, wait)['result']
    took = time.time() - t0
    text = r['content'][0]['text']
    last_call[0] = f'{name} {json.dumps(args or {})} -> {"ERROR " if r.get("isError") else ""}{text[:300]} ({took:.1f} s)'
    # A call that waits on a dialog (or anything else on the user) shows up here. The launch is allowed its time.
    if took > 10 and not launching[0]: slow_calls.append(last_call[0])
    return (r.get('isError', False), json.loads(text) if not r.get('isError') else text)
launching = [False]
def pane(st, i): return st['panes'][i]
def poll(pred, timeout=20):
    end = time.time() + timeout
    while time.time() < end:
        err, st = tool('get_status')
        if not err and pred(st): return st
        time.sleep(0.5)
    return st

app_pids = lambda: [int(x) for x in subprocess.run(
    ['powershell', '-NoProfile', '-Command',
     f"Get-Process RabbitEars -ErrorAction SilentlyContinue | Where-Object {{ $_.Path -eq '{APP}' }} | ForEach-Object Id"],
    capture_output=True, text=True).stdout.split()]

user32 = ctypes.WinDLL('user32', use_last_error=True)
def close_app(pid_):
    '''WM_CLOSE to the dev instance's main window (never a kill), then wait for the process to end.'''
    found = []
    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def cb(hwnd, _):
        p = wintypes.DWORD(); user32.GetWindowThreadProcessId(hwnd, ctypes.byref(p))
        cls = ctypes.create_unicode_buffer(64); user32.GetClassNameW(hwnd, cls, 64)
        if p.value == pid_ and cls.value == 'RabbitEarsMain': found.append(hwnd)
        return True
    user32.EnumWindows(cb, 0)
    for h in found: user32.PostMessageW(h, 0x0010, 0, 0)  # WM_CLOSE
    end = time.time() + 20
    while time.time() < end and pid_ in app_pids(): time.sleep(0.5)
    return bool(found) and pid_ not in app_pids()

print(f'== agent e2e: build {VER}, scratch {scratch}, media on port {port}', flush=True)
recording_files = []
try:
    r = rpc('initialize', {'protocolVersion': '2025-06-18', 'capabilities': {}, 'clientInfo': {'name': 'e2e', 'version': '1'}})
    check(r['result']['serverInfo']['name'] == 'rabbitears', 'initialize (answered by the relay)')
    check(not app_pids(), 'the dev app is not running before the first call')
    t0 = time.time()
    launching[0] = True
    err, st = tool('get_status')
    launching[0] = False
    check(not err and st['layout'] == 'single' and pane(st, 0)['state'] == 'idle',
          f'launch-on-first-call: get_status answered after {time.time() - t0:.1f} s (relay launched the app)')
    pids = app_pids()
    check(len(pids) == 1, f'one dev app process ({pids})')

    err, sc = tool('search_channels', {'query': 'E2E'})
    ids = {c['name']: c['id'] for c in (sc['channels'] if not err else [])}
    check(len(ids) == 4, f'search_channels: 4 channels ({sorted(ids)})')

    err, pl = tool('play_channel', {'channel_id': ids['E2E One']})
    check(not err, 'play_channel into the active pane')
    st = poll(lambda s: pane(s, 0)['state'] == 'playing')
    check(pane(st, 0)['state'] == 'playing' and pane(st, 0)['channel']['id'] == ids['E2E One'] and
          pane(st, 0).get('on_now', {}).get('title') == 'E2E News', 'get_status: playing, with the programme on now')

    err, v = tool('set_view', {'layout': 'split'})
    check(not err and v['panes'] == 4, 'set_view split -> 4 panes')
    tool('play_channel', {'channel_id': ids['E2E Two'], 'pane': 1})
    tool('play_channel', {'channel_id': ids['E2E Dead'], 'pane': 2})
    st = poll(lambda s: pane(s, 1)['state'] == 'playing' and pane(s, 2)['state'] == 'error')
    check(pane(st, 1)['state'] == 'playing', 'pane 1 (a background pane) plays')
    check(pane(st, 2)['state'] == 'error', 'pane 2 (a dead stream, a background pane) reports error')

    err, rec = tool('set_recording', {'recording': True, 'pane': 1})
    check(not err and rec.get('recording') and rec.get('file', '').lower().endswith('.ts'),
          'set_recording in pane 1: recording, file reported at once')
    if not err and rec.get('file'): recording_files.append(rec['file'])
    time.sleep(6)  # past the latch: what get_status says now is the recorder's own state
    err, st = tool('get_status')
    check(pane(st, 1)['recording'] and pane(st, 1).get('recording_file') == rec.get('file'),
          'get_status after the latch: the recorder itself reports recording, same file')
    err, why = tool('set_view', {'layout': 'single'})
    check(err and 'would stop the recording' in why, 'set_view single while pane 1 records: refused, no dialog')
    err, st = tool('get_status')
    check(st['layout'] == 'split', 'the layout did not change')
    err, rec2 = tool('set_recording', {'recording': False, 'pane': 1})
    check(not err and not rec2.get('recording'), 'set_recording off in pane 1')
    # The reply reports the stop at once, but the recorder closes on its worker thread a moment later. A layout
    # switch asked for straight away, in that moment, is refused with "still stopping" — never the user's
    # confirmation dialog (which would hold the call until someone answers it: see the 10 s check below).
    refusals = []
    end = time.time() + 15
    while True:
        err, v = tool('set_view', {'layout': 'single'})
        if not err or time.time() > end: break
        refusals.append(v)
        time.sleep(0.5)
    check(all('still stopping a recording' in r for r in refusals),
          f'while the recorder closes, set_view is refused with "still stopping" ({len(refusals)} time(s))')
    check(not err and v['layout'] == 'single', 'then set_view single goes ahead')

    err, sg = tool('search_guide', {'query': 'E2E Film'})
    progs = sg['programmes'] if not err else []
    check(len(progs) == 2 and progs[0]['channel']['id'] == ids['E2E One'], 'search_guide finds the film twice, on E2E One')
    if progs:
        err, sr = tool('schedule_recording', {'channel_id': ids['E2E One'], 'start': progs[0]['start'],
                                              'end': progs[0]['end'], 'title': 'E2E Film'})
        check(not err and sr['scheduled']['id'] > 0, 'schedule_recording from a guide result')
        check(not err and 'only while RabbitEars is open' in sr.get('note', ''),
              'its note: a side profile cannot wake the PC (canWakeToRecord false), so "only while open"')
    err, ru = tool('add_series_rule', {'channel_id': ids['E2E One'], 'title': 'E2E Film'})
    check(not err and ru['rule']['id'] > 0, f"add_series_rule (queued {ru['recordings_queued'] if not err else '-'})")
    err, lr = tool('list_recordings')
    check(not err and len(lr['recordings']) >= 2 and len(lr['series_rules']) == 1, 'list_recordings: the queue and the rule')

    err, fv = tool('set_favourite', {'channel_id': ids['E2E Two'], 'favourite': True})
    check(not err and fv['channel']['favourite'], 'set_favourite')
    err, fo = tool('search_channels', {'favourites_only': True})
    check(not err and [c['id'] for c in fo['channels']] == [ids['E2E Two']], 'search_channels favourites_only')

    err, a = tool('set_audio', {'volume': 30})
    check(not err and a['volume'] == 30 and not a['muted'], 'set_audio volume 30')
    err, a = tool('set_audio', {'muted': True})
    check(not err and a['muted'] and a['volume'] == 0, 'mute = volume 0')
    err, a = tool('set_audio', {'muted': False})
    check(not err and not a['muted'] and a['volume'] == 30, 'unmute restores 30')

    err, sp = tool('stop_playback')
    check(not err and sp['stopped'], 'stop_playback')
    err, st = tool('get_status')
    check(pane(st, 0)['state'] == 'idle', 'the pane is idle')
    err, bad = tool('play_channel', {'channel_id': 987654})
    check(err and 'No channel has id' in bad, 'an unknown channel is refused')

    # Close-and-relaunch: WM_CLOSE the dev app (never a kill), then the next call brings it back.
    pids = app_pids()
    check(len(pids) == 1 and close_app(pids[0]), 'the dev app closed (WM_CLOSE)')
    t0 = time.time()
    err, st = tool('get_status')
    check(not err and len(app_pids()) == 1, f'the next call relaunched it ({time.time() - t0:.1f} s)')

    check(not slow_calls, f'no call took over 10 s (a dialog waiting on the user would): {slow_calls}')
    joined = ''.join(all_text)
    leaks = [s for s in SECRETS if s in joined]
    check(not leaks, f'🔒 no reply carries {SECRETS} (found: {leaks})')
finally:
    for p in app_pids(): close_app(p)
    try:
        relay.stdin.close(); relay.wait(timeout=10)
    except Exception:
        relay.kill()
    httpd.shutdown()
    for f in recording_files:  # the test's own recording, in Videos\RabbitEars
        try:
            os.remove(f); print('  removed test recording', f)
        except OSError as e:
            print('  could not remove', f, e)
    shutil.rmtree(scratch, ignore_errors=True)
    if stderr_lines: print('relay stderr:', ''.join(stderr_lines).strip())
print('ALL OK' if ok_all else 'SOME FAILED', flush=True)
sys.exit(0 if ok_all else 1)
