"""T19: the network demo end to end, as two players would run it - separate game processes on this machine, joined over
the LAN (-nosteam) through the canvas lobby's session calls (AdvancedSessions' route, Source/SpallHost/SpallSession.*).
Editor build `-game` processes, never a packaged build (the owner tests those). Each game reads its own command file
(-SpallDevCommands=) and writes its own log (-abslog=).

    python Tools/net_check.py [--keep-shots]      (the editor closed; about three minutes)

What it does and checks (SPEC-spall-net, T19):
  1. A host opens the lobby, hosts L_Showcase as a listen server.            HOST up
  2. Client A finds the session from its lobby and joins it.                 JOIN ok
  3. Both shoot the stud wall in the same moments (A's hits are predicted and reported; the host's go straight into the
     log), A also claims a hit far outside the panel (rejected and undone). Every panel's confirmed hash must be the
     same on both, with nothing pending.                                       AGREE after hits
  4. Client B joins late - after the hits - and must catch up from the log.   LATE JOIN agree
  5. The host lands 60 more hits: the panel's items compact into one snapshot; all three agree.   AGREE after compaction
  6. The small game (before 4): the host shoots A through the stud wall - A has 100 - 35 x 0.85 x 0.85 left on its own
     machine, drew the host's tracer, dies on the fourth shot, everyone hears the kill, A respawns at full health; each
     machine draws the others' bodies (B, joined late, both).
  7. Screenshots with the UI (the lobby with the session found, each HUD, A dead, B looking at a player) in
     Saved/Screenshots/net_check/.
Prints NET ok=1|0 at the end; exit code 0 only when every check held.
"""
import glob, os, re, shutil, subprocess, sys, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ENGINE = subprocess.check_output([
    'powershell.exe', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-Command',
    '[Console]::OutputEncoding = [Text.Encoding]::UTF8; & .\\Tools\\resolve_engine.ps1 '
    '-RequiredFile Engine\\Binaries\\Win64\\UnrealEditor.exe'
], cwd=ROOT, encoding='utf-8-sig').strip()
EXE = os.path.join(ENGINE, 'Engine', 'Binaries', 'Win64', 'UnrealEditor.exe')
SAVED = os.path.join(ROOT, 'Saved')
SHOTS = os.path.join(SAVED, 'Screenshots')
OUT = os.path.join(SHOTS, 'net_check')
START = time.time()
RESULTS = []
REACHED_END = False  # set by the last step; a wait that gives up without a check() must still fail the run


def stamp():
    return f'[{time.time() - START:6.1f}s]'


def check(name, ok, detail=''):
    RESULTS.append((name, ok))
    print(f'{stamp()} CHECK {name}: {"ok" if ok else "FAILED"}{(" - " + detail) if detail else ""}', flush=True)
    return ok


def pngs():
    return set(glob.glob(os.path.join(SHOTS, '**', '*.png'), recursive=True))


class Game:
    def __init__(self, name):
        self.name = name
        self.log = os.path.join(SAVED, 'Logs', f'Net_{name}.log')
        self.cmd_name = f'SpallDev_{name}.txt'
        self.cmd = os.path.join(SAVED, self.cmd_name)
        self.proc = None
        self.rejected = -1

    def launch(self, x):
        for path in (self.cmd, self.log):
            if os.path.exists(path):
                os.remove(path)
        self.proc = subprocess.Popen([EXE, os.path.join(ROOT, 'SpallHost.uproject'), '-game', '-RenderOffscreen', '-ForceRes',
                                      '-resx=1280', '-resy=720', f'-WinX={x}', '-WinY=40', '-nosteam', '-NoSound', '-log',
                                      f'-abslog={self.log}', f'-SpallDevCommands={self.cmd_name}'])
        print(f'{stamp()} {self.name} launched', flush=True)

    def text(self):
        try:
            with open(self.log, encoding='utf-8-sig', errors='replace') as f:
                return f.read()
        except OSError:
            return ''

    def wait_for(self, pattern, timeout, what, at_least=1, since=0):
        t0 = time.time()
        while time.time() - t0 < timeout:
            if len(re.findall(pattern, self.text()[since:])) >= at_least:
                print(f'{stamp()} {self.name}: {what}', flush=True)
                return True
            if self.proc.poll() is not None:
                print(f'{stamp()} {self.name} exited early ({self.proc.returncode}) waiting for {what}', flush=True)
                return False
            time.sleep(0.25)
        print(f'{stamp()} {self.name}: TIMED OUT waiting for {what}', flush=True)
        return False

    def send(self, *lines):
        with open(self.cmd, 'w', encoding='utf-8') as f:
            f.write('\n'.join(lines) + '\n')
        t0 = time.time()
        while os.path.exists(self.cmd) and time.time() - t0 < 10 and self.proc.poll() is None:
            time.sleep(0.1)
        if os.path.exists(self.cmd):
            print(f'{stamp()} {self.name} <- {lines} (NOT consumed)', flush=True)

    def hashes(self):
        """Every panel's confirmed hash: {id: (hash, pending, busy)}, and the log's item count."""
        self.rejected = -1
        before = len(self.text())
        self.send('SpallHashes')
        if not self.wait_for(r'SPALL_HASHES', 10, 'hashes', since=before):
            return {}, -1
        fresh = self.text()[before:]
        panels = {int(i): (h, int(p), int(b)) for i, h, p, b in re.findall(r'SPALL_HASH (-?\d+) ([0-9a-f]{16}) pending=(\d+) busy=(\d)', fresh)}
        summary = re.search(r'SPALL_HASHES (\d+) (-?\d+) \w+ rejected=(\d+)', fresh)
        if not summary or len(panels) != int(summary.group(1)):
            return {}, -1
        self.rejected = int(summary.group(3))
        return panels, int(summary.group(2))

    def input_state(self):
        """The viewport's mouse capture, the cursor and the lobby: {'capture': ..., 'cursor': '0|1', 'lobby': '0|1'}."""
        before = len(self.text())
        self.send('SpallInputState')
        if not self.wait_for(r'SPALL_INPUT', 10, 'input state', since=before):
            return {}
        m = re.search(r'SPALL_INPUT capture=(\w+) cursor=(\d) lobby=(\d)', self.text()[before:])
        return {'capture': m.group(1), 'cursor': m.group(2), 'lobby': m.group(3)} if m else {}

    def status(self):
        """This player's health, death, score, the other bodies this machine draws and the tracers it drew."""
        before = len(self.text())
        self.send('SpallStatus')
        if not self.wait_for(r'SPALL_STATUS', 10, 'status', since=before):
            return {}
        m = re.search(r'SPALL_STATUS health=(-?[\d.]+) dead=(\d) kills=(-?\d+) deaths=(-?\d+) others=(\d+) tracers=(\d+)', self.text()[before:])
        keys = ('health', 'dead', 'kills', 'deaths', 'others', 'tracers')
        return {k: (float(v) if k == 'health' else int(v)) for k, v in zip(keys, m.groups())} if m else {}

    def shot(self, label):
        known = pngs()
        self.send('shot showui')
        t0 = time.time()
        while time.time() - t0 < 20 and self.proc.poll() is None:
            new = pngs() - known
            if new:
                time.sleep(1.0)
                path = max(new, key=os.path.getmtime)
                os.makedirs(OUT, exist_ok=True)
                dest = os.path.join(OUT, f'{label}.png')
                shutil.copyfile(path, dest)
                print(f'{stamp()} {self.name}: screenshot {dest}', flush=True)
                return dest
            time.sleep(0.25)
        print(f'{stamp()} {self.name}: no screenshot for {label}', flush=True)
        return None

    def quit(self):
        if self.proc is None:
            return
        if self.proc.poll() is None:
            try:
                self.send('quit')
                self.proc.wait(timeout=60)
            except Exception:
                pass
        if self.proc.poll() is None:
            print(f'{self.name}: would not quit; killed', flush=True)
            self.proc.kill()
        self.proc.wait()
        text = self.text()
        ensures = re.findall(r'Ensure condition failed: ([^\n\[]*)', text)
        errors = re.findall(r'(LogSpall\w*: Error: [^\n]*)', text)
        print(f'{self.name} exit code {self.proc.returncode}; ensures {len(ensures)}; Spall errors {len(errors)}'
              + ''.join('\n    ' + e.strip() for e in (ensures + errors)[:6]), flush=True)
        RESULTS.append((f'{self.name} exited cleanly', self.proc.returncode == 0 and not ensures and not errors))


def agree(games, what, tries=20):
    """Waits until every game reports every panel idle with nothing pending, then compares them with the first."""
    for attempt in range(tries):
        reports = [g.hashes() for g in games]
        settled = all(r[0] and all(p == 0 and b == 0 for _, p, b in r[0].values()) for r in reports)
        same = settled and all({i: v[0] for i, v in r[0].items()} == {i: v[0] for i, v in reports[0][0].items()} for r in reports[1:])
        if same:
            return check(f'AGREE {what}', True, f'{len(reports[0][0])} panels, log items {[r[1] for r in reports]}')
        time.sleep(0.5)
    for g, r in zip(games, reports):
        print(f'    {g.name}: items {r[1]}: ' + ', '.join(f'{i}={h[:8]}{"*" if p or b else ""}' for i, (h, p, b) in sorted(r[0].items())), flush=True)
    return check(f'AGREE {what}', False, 'hashes differ or never settled')


HOST, A, B = Game('host'), Game('clientA'), Game('clientB')
if os.path.isdir(OUT) and '--keep-shots' not in sys.argv:
    shutil.rmtree(OUT)
try:
    HOST.launch(0)
    ok = HOST.wait_for(r'Spall demo: lobby open', 300, 'lobby up')
    if ok:
        HOST.send('DisableAllScreenMessages', 'SpallHost Showcase')
        ok = check('HOST up', HOST.wait_for(r'Online \(LAN\): Hosting', 60, 'hosting')
                   and HOST.wait_for(r'Server: the net router is in \(\d+ panels', 120, 'L_Showcase up as a listen server'))
    if ok:
        A.launch(660)
        ok = check('clientA: lobby up', A.wait_for(r'Spall demo: lobby open', 300, 'lobby up'))
    if ok:
        A.send('DisableAllScreenMessages', 'SpallFind')
        ok = check('clientA: found the session', A.wait_for(r'Online \(LAN\): Found 1 session', 30, 'found the session'))
        if ok:
            A.shot('lobby_session_found')
            A.send('SpallJoin 0')
            ok = check('JOIN ok', A.wait_for(r'Client: the net router is in \(\d+ panels', 120, 'joined, L_Showcase up')
                       and HOST.wait_for(r'Join succeeded|Login request', 30, 'the host saw the join'))
    if ok:
        time.sleep(3.0)  # the net state replicates
        for i in range(6):
            A.send(f'SpallFireAt StudWall {200 + i * 30} {250 + (i % 3) * 20} 2')
            HOST.send(f'SpallFireAt StudWall {215 + i * 30} {265 + (i % 2) * 25} 2')
        A.send('SpallFireAt StudWall -200 300 3')  # far outside the panel: the server rejects it
        agree([HOST, A], 'after hits (host + client A)')
        A.hashes()
        check('the out-of-panel claim was rejected', A.rejected == 1, f'client A heard {A.rejected} rejection(s)')
        # The owner's playtest (2026-10-23): after hosting the camera turned only with a mouse button held - the lobby's
        # capture-on-click mode survived the travel. A game with the lobby closed must capture the mouse, cursor hidden.
        for g in (HOST, A):
            mode = g.input_state()
            check(f'{g.name}: looks around without a button held', bool(mode) and mode['capture'] != 'CaptureDuringMouseDown'
                  and mode['cursor'] == '0' and mode['lobby'] == '0', str(mode))
        # ... and the per-frame correction must not fight the lobby: M (SpallLobby) frees the cursor, M again takes it back.
        HOST.send('SpallLobby')
        time.sleep(0.5)
        mode = HOST.input_state()
        check('host: M opens the lobby with a free cursor', bool(mode) and mode['capture'] == 'CaptureDuringMouseDown'
              and mode['cursor'] == '1' and mode['lobby'] == '1', str(mode))
        HOST.send('SpallLobby')
        time.sleep(0.5)
        mode = HOST.input_state()
        check('host: M again closes it and the mouse looks again', bool(mode) and mode['capture'] != 'CaptureDuringMouseDown'
              and mode['cursor'] == '0' and mode['lobby'] == '0', str(mode))
        HOST.send('SpallLookAt StudWall')
        A.send('SpallLookAt StudWall')
        time.sleep(0.5)
        HOST.shot('hud_host')
        A.shot('hud_clientA')

        # The small game (the owner's pick after the first Steam playtest, 2026-10-24). The host three metres in front of
        # the stud wall, A a metre behind it, on one line between two studs (SpallStage). The host's High bullet (35)
        # crosses both intact drywall sheets (keep 0.85 each); the next ones go through its hole: 74.71, 39.71, 4.71, dead.
        HOST.send('SpallStage 0')
        A.send('SpallStage 1')
        time.sleep(1.5)
        sh, sa = HOST.status(), A.status()
        check('each draws the other player\'s body', sh.get('others') == 1 and sa.get('others') == 1, f'host {sh}, A {sa}')
        tracers = sa.get('tracers', -1)
        HOST.send('SpallFireAtPlayer')
        time.sleep(1.0)
        sa = A.status()
        check('wallbang: A has 100 - 35 x 0.85 x 0.85 left, on its own machine', abs(sa.get('health', -1) - (100 - 35 * 0.85 * 0.85)) < 0.01, str(sa))
        check('A drew the host\'s tracer', sa.get('tracers', -1) == tracers + 1, f'{tracers} -> {sa.get("tracers")}')
        before_host, before_a = len(HOST.text()), len(A.text())
        for _ in range(3):
            HOST.send('SpallFireAtPlayer')
            time.sleep(0.4)
        sh, sa = HOST.status(), A.status()
        # The pawn and PlayerState replicate separately. Wait briefly for the score
        # while the pawn is still down. The post-respawn state must never satisfy this check.
        deadline = time.monotonic() + 1.5
        while sa.get('dead') == 1 and sa.get('deaths') == 0 and time.monotonic() < deadline:
            sa = A.status()
        check('the fourth shot killed A: one kill, one death', sa.get('dead') == 1 and sa.get('deaths') == 1 and sh.get('kills') == 1, f'host {sh}, A {sa}')
        A.shot('dead_clientA')
        check('the kill feed reached the host and A', bool(re.search(r'SPALL_FEED .+', HOST.text()[before_host:]))
              and bool(re.search(r'SPALL_FEED .+', A.text()[before_a:])))
        time.sleep(3.0)  # the 3 s respawn
        sa = A.status()
        check('A respawned at full health', sa.get('dead') == 0 and abs(sa.get('health', -1) - 100.0) < 0.01, str(sa))

        B.launch(330)
        if check('clientB: lobby up', B.wait_for(r'Spall demo: lobby open', 300, 'lobby up')):
            B.send('DisableAllScreenMessages', 'SpallFind')
            if check('clientB: found the session', B.wait_for(r'Online \(LAN\): Found 1 session', 30, 'found the session')):
                B.send('SpallJoin 0')
                if check('LATE JOIN joined', B.wait_for(r'Client: the net router is in \(\d+ panels', 120, 'joined late')):
                    time.sleep(3.0)
                    agree([HOST, A, B], 'LATE JOIN (client B caught up from the log)')
                    mode = B.input_state()
                    check('clientB: looks around without a button held', bool(mode) and mode['capture'] != 'CaptureDuringMouseDown'
                          and mode['cursor'] == '0' and mode['lobby'] == '0', str(mode))
                    for i in range(60):
                        HOST.send(f'SpallFireAt StudWall {40 + (i % 12) * 45} {40 + (i // 12) * 110} 1')
                    agree([HOST, A, B], 'after compaction (60 more host hits)', tries=40)
                    _, items = HOST.hashes()
                    check('compaction bounded the log', 0 < items <= 48 + 8, f'{items} items')
                    # The first Steam playtest's host log: 80 x "FNetGUIDCache::SupportsObject: SpallLayerComponent ...
                    # NOT Supported" - a player stood on a panel, and the server could not name the tile it stood on to
                    # the clients (a character's movement base replicates). Stand the host on the floor panel for 3 s.
                    before = len(HOST.text())
                    HOST.send('SpallStandOn Floor')
                    HOST.wait_for(r'SpallStandOn: .* dropped onto panel', 10, 'on the floor panel', since=before)
                    time.sleep(3.0)
                    bad = re.findall(r'SupportsObject: (\w+) \S*SpallPanel\S* NOT Supported', HOST.text()[before:])
                    check('standing on a panel: the server can name it to clients', not bad,
                          f'{len(bad)} warnings ({", ".join(sorted(set(bad)))})' if bad else 'no SupportsObject warnings')
                    B.send('SpallLookAt StudWall')
                    time.sleep(0.5)
                    B.shot('hud_clientB')
                    sb = B.status()
                    check('clientB (joined late) draws both other bodies', sb.get('others') == 2, str(sb))
                    B.send('SpallLookAtPlayer')  # A respawned by the starts, where B came in
                    time.sleep(0.5)
                    B.shot('players_clientB')
                    REACHED_END = True
finally:
    for g in (B, A, HOST):
        g.quit()

# 2026-10-24: client A hung at start-up, the lobby wait gave up without a check(), and the run printed ok=1 with 3 checks.
check('every step ran (none skipped by a wait that gave up)', REACHED_END)
failed = [n for n, ok in RESULTS if not ok]
print(f'NET ok={0 if failed else 1} checks={len(RESULTS)} failed={len(failed)}' + ''.join(f'\n    FAILED: {n}' for n in failed), flush=True)
sys.exit(1 if failed else 0)
