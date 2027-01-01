"""Clicks through the launcher on a real Windows (GitHub runner), without the game and without a disc image.

python windows_gui.py <package folder> <output folder>
The package is a normal Windows package. The game is a small stand-in program that crashes or ends normally. The window is
driven through the debugging port of WebView2, so everything else is what a player has: launcher, start script, setup, reports.
"""
import json
import os
import re
import subprocess
import sys
import time
import zipfile

from playwright.sync_api import sync_playwright

PKG, OUT = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
APP = os.path.join(PKG, 'app')
CFG = os.path.join(os.environ['APPDATA'], 'ts2-recomp')
os.makedirs(OUT, exist_ok=True)
os.makedirs(CFG, exist_ok=True)
results = []


def check(name, ok, text=''):
    results.append(bool(ok))
    print(f'{"PASS" if ok else "FAIL"}  {name}  {text}', flush=True)


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)


class Launcher:
    def __init__(self, p):
        env = dict(os.environ, WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS='--remote-debugging-port=9222')
        env.pop('TS2_ROOT', None)
        self.proc = subprocess.Popen([os.path.join(PKG, 'TS2-Launcher.exe')], env=env, cwd=PKG)
        for _ in range(60):
            try:
                self.browser = p.chromium.connect_over_cdp('http://127.0.0.1:9222')
                self.page = self.browser.contexts[0].pages[0]
                break
            except Exception:
                time.sleep(1)
        else:
            raise SystemExit('FAIL  the launcher window did not open')
        self.page.wait_for_function('() => document.querySelector("#playLabel").textContent !== ""', timeout=30000)
        time.sleep(3)

    def shot(self, name):
        self.page.screenshot(path=os.path.join(OUT, name + '.png'))

    def text(self, sel):
        return self.page.inner_text(sel).strip()

    def close(self):
        subprocess.run(['taskkill', '/T', '/F', '/PID', str(self.proc.pid)], capture_output=True)
        time.sleep(3)


def dialog(w, seconds):
    try:
        w.page.wait_for_selector('#setup.on .prob, #setup.on #setupBox.prob', timeout=seconds * 1000)
        w.page.wait_for_function('() => { const b = document.querySelector("#prGh"); return b && !b.disabled; }', timeout=30000)
        time.sleep(1)
        return True
    except Exception as e:
        print(str(e).splitlines()[0])
        return False


def private():
    return [x for x in (os.environ.get('USERNAME', ''), os.environ.get('COMPUTERNAME', '')) if len(x) > 2]


with sync_playwright() as p:
    # 1. a fresh package
    w = Launcher(p)
    st = w.page.evaluate('API.status()')
    print(json.dumps(st))
    check('fresh package', not st['ready'] and st['platform'] == 'windows', w.text('#playLabel'))
    w.shot('1_fresh')
    w.close()

    # 2. a game that was built from other files, and a disc image that is none
    game = os.path.join(APP, 'build', 'ts2')
    os.makedirs(game, exist_ok=True)
    write(os.path.join(game, 'CURRENT'), 'game\n')
    write(os.path.join(APP, 'build', 'region.txt'), 'usa\nSLUS_203.14\nSLUS-20314\n')
    os.makedirs(os.path.join(APP, 'disc', 'files'), exist_ok=True)
    disc = os.path.join(os.environ['USERPROFILE'], 'Documents', 'my disc.iso')
    write(disc, 'not a disc\n' * 5000)
    write(os.path.join(CFG, 'iso_path'), disc + '\n')
    exe = os.path.join(game, 'ps2EntryRunner_game.exe')
    subprocess.run(['cmd', '/c', 'copy', '/y', os.environ['TS2_STANDIN'], exe], check=True, capture_output=True)
    w = Launcher(p)
    st = w.page.evaluate('API.status()')
    check('old game with new files is noticed', st['ready'] and st['stale'], w.text('#playLabel'))
    w.shot('2_build_again')
    w.page.click('#playBtn')
    ok = dialog(w, 120)
    check('failed setup opens the window', ok, w.text('#setupBox')[:260].replace('\n', ' | ') if ok else '')
    w.shot('3_setup_failed')
    if ok:
        check('it says what to do', 'This image does not fit' in w.text('#setupBox'))
    w.close()

    # 3. the game crashes: the launcher has to see the real code
    write(os.path.join(game, 'BUILT_FOR'), open(os.path.join(APP, 'BUILD_ID')).read().strip() + ' disc\n')
    write(os.path.join(APP, 'build', 'standin.txt'), 'crash')
    w = Launcher(p)
    st = w.page.evaluate('API.status()')
    check('game that fits', st['ready'] and not st['stale'], w.text('#playLabel'))
    w.page.click('#playBtn')
    ok = dialog(w, 120)
    t = w.text('#setupBox') if ok else ''
    check('crash opens the window', ok and '0xC0000005' in t, t[:200].replace('\n', ' | '))
    w.shot('4_crash')
    r = w.page.evaluate('API.reportMake("game", "The game crashed", "", "")')
    print(json.dumps({k: r[k] for k in ('name', 'files', 'system', 'graphics', 'built')}))
    check('report facts', r['system'].startswith('Windows') and '(build' in r['system'], r['system'] + ' / ' + r['graphics'])
    check('issue address', r['url'].startswith('https://github.com/Destinity13/') and len(r['url']) <= 2000, str(len(r['url'])))
    z = zipfile.ZipFile(r['path'])
    whole = '\n'.join(z.read(n).decode('utf-8', 'replace') for n in z.namelist())
    found = [x for x in private() if re.search(r'(?<!\w)' + re.escape(x) + r'(?!\w)', whole, re.I)]
    check('nothing private in the zip', not found and 'play.log' in z.namelist(), ', '.join(z.namelist()))
    w.page.click('#prClose')
    time.sleep(1)
    w.shot('5_home_after')
    check('the error stays on the start page', 'closed right after the start' in w.text('#feed'))

    # 4. a normal end is no error
    write(os.path.join(APP, 'build', 'standin.txt'), 'ok')
    w.page.click('#playBtn')
    time.sleep(25)
    check('a normal end is no error', not w.page.evaluate('document.querySelector("#setup").classList.contains("on")') and w.text('#playLabel').lower() == 'start game', w.text('#playLabel'))
    w.shot('6_after_normal_end')

    # 5. own server, then straight to Co-op Story (#60)
    w.page.click('[data-view=online]')
    w.page.fill('#playerName', 'Tester')
    w.page.click('#hBtn')
    try:
        w.page.wait_for_selector('#joinCoop:not([disabled])', timeout=30000)
        there = True
    except Exception as e:
        there = False
        print(str(e).splitlines()[0])
    lan = w.page.evaluate('API.lanSearch()')
    check('own server is listed and picked', there, w.text('#srvDet')[:60].replace('\n', ' | '))
    check('the address for the other PC is there', len(lan['own']) > 0 and lan['own'][0] in w.text('#hNote'), f"{len(lan['own'])} address(es)")
    w.shot('7_own_server')
    if there:
        w.page.click('#joinCoop')
        time.sleep(25)
        log = open(os.path.join(APP, 'build', 'play.log'), encoding='utf-8', errors='replace').read()
        check('the game is told to open Co-op Story', 'online page "2"' in log)

        # 6. a server with a password (#60): the own one is known, from another PC a wrong one does not start the game
        started = lambda: w.page.evaluate('S.running')
        def wait_started(limit=25):   # the password check and the start take a moment: wait for it instead of a fixed time
            t0 = time.time()
            while time.time() - t0 < limit and not started(): time.sleep(0.5)
            return '%.1f s' % (time.time() - t0)
        w.page.click('#hBtn')
        time.sleep(3)
        w.page.fill('#hPw', 'geheim \u00e4 1')
        w.page.click('#hBtn')
        w.page.wait_for_function('() => S.servers.some((s) => s.addr === "localhost" && s.ok && s.pw)', timeout=30000)
        w.page.click('#joinCoop')
        took = wait_started()
        check('own password is filled in', started() and not w.page.is_visible('#pwDlg'), w.page.evaluate('S.ini.online_passwort') + ' | ' + took + ' | ' + w.text('#toast') if w.page.query_selector('#toast') else took)
        t0 = time.time()
        while time.time() - t0 < 40 and started(): time.sleep(0.5)
        w.page.evaluate('() => { S.hostPw = ""; S.ini.online_passwort = ""; S.ini.online_host_passwort = ""; }')   # as from another PC: nothing known about the password
        w.page.click('#joinCoop')
        w.page.fill('#pwInp', 'wrong')
        w.page.click('#pwOk')
        time.sleep(4)
        check('wrong password is refused', w.page.is_visible('#pwDlg') and 'rong password' in w.text('#pwErr') and not started(), w.text('#pwErr'))
        w.shot('8_wrong_password')
        w.page.fill('#pwInp', 'geheim \u00e4 1')
        w.page.click('#pwOk')
        took = wait_started()
        check('right password starts the game', started(), took)
        time.sleep(20)
        second = subprocess.run([os.path.join(PKG, 'server', 'ts2-server.exe'), '--no-update-check'], capture_output=True, timeout=20)
        old = tuple(int(x) for x in re.findall(r'\d+', open(os.path.join(PKG, 'VERSION')).read())[:3]) < (1, 6, 11)   # a push tests the server of the last release
        check('no second server on the same port', old or second.returncode != 0, str(second.returncode) + (' (server before 1.7.0)' if old else ''))

    # 7. looking for updates by hand (#71)
    w.page.click('[data-view=home]')
    w.page.click('#sbVer [data-act=updnow]')
    try:
        w.page.wait_for_function('() => document.querySelector("#toast").classList.contains("on") || document.querySelector("#updNow")', timeout=60000)
        answer = True
    except Exception:
        answer = False
    check('looking for updates gives an answer', answer, w.text('#toast'))
    w.shot('9_update_check')
    w.close()

for n in ('launcher.log', 'play.log', 'setup.log'):
    f = os.path.join(APP, 'build', n)
    if os.path.isfile(f):
        print(f'--- {n}')
        print(open(f, encoding='utf-8', errors='replace').read()[-2500:])
print(f'{sum(results)} of {len(results)} passed')
sys.exit(0 if all(results) else 1)
